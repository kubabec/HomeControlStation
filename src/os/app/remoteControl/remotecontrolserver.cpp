#include <os/app/remoteControl/RemoteControlServer.hpp>
#include "os/Logger.hpp"

/**
 * @file src/os/app/remoteControl/remotecontrolserver.cpp
 * @brief Remote-control protocol implementation for the Home Control Station.
 */


unsigned long requestInitialDataTimer = 0;
unsigned long requestDetailedDataTimer = 0;
unsigned long requestKeepAliveTimer = 0;
unsigned long initialDataExitTimer = 0;

std::map<uint64_t, RemoteNodeInformation> RemoteControlServer::remoteNodes;
std::array<std::function<bool(RcResponse &)>, REQ_COUNT> RemoteControlServer::responseReceivers;

ServerState RemoteControlServer::currentState = STATE_REQUEST_NODE_INITIAL_DATA;
std::queue<MessageUDP> RemoteControlServer::receivedBuffer;

std::queue<RcRequest> RemoteControlServer::pendingRequestsQueue;
std::queue<uint64_t> RemoteControlServer::pendingDDRefreshNodeMACs;

RequestProcessor RemoteControlServer::requestProcessor;
uint64_t RemoteControlServer::detailedDataPendingNodeMAC;

uint8_t RemoteControlServer::requestIdCounter = 0; // Inicjalizacja zmiennej statycznej poza klasą^^^^^^^^^^^^^^^^^^^^^^
uint32_t RemoteControlServer::lastKeepAliveRequestTime = 0;

#define KEEP_ALIVE_INTERVAL 2300              // 2,3s
#define TIME_TO_REPEAT_DISCOVERY_REQUEST 30000 // 30s

void RemoteControlServer::deinit()
{
}

void RemoteControlServer::init()
{

    Logger::log("RemoteControlServer init ...");
    DataContainer::setSignalValue(
        CBK_REGISTER_RESPONSE_RECEIVER,
        static_cast<std::function<bool(RequestType, std::function<bool(RcResponse &)>)>>(RemoteControlServer::registerResponseReceiver));

    DataContainer::setSignalValue(
        CBK_CREATE_RC_REQUEST,
        static_cast<std::function<uint8_t(RcRequest &)>>(RemoteControlServer::createRcRequest));
    DataContainer::setSignalValue(
        CBK_UPDATE_RC_SLAVE_INFORMATION,
        static_cast<std::function<void(DeviceDescription &, uint16_t)>>(RemoteControlServer::updateSlaveInformation));

    requestIdCounter = 0; // inicjalizacja zmiennej do trzymania countera requestów^^^^^^^^^^^^^^^^^^^

    requestInitialDataTimer = millis();
    requestDetailedDataTimer = millis();
    requestKeepAliveTimer = millis();
    initialDataExitTimer = millis();
    updateNetworkNodesInformationSignal();

    Logger::log("... done");
}

void RemoteControlServer::cyclic()
{
    /* stub test code */
    // auto pos = remoteNodes.find(765432);
    // pos->second.lastKeepAliveReceivedTime = millis();
    /*stub test code */

    /* did we receive any UDP ? */

    if (!receivedBuffer.empty())
    {
        // Logger::log("Starting processing of udp message");
        processUDPMessage(receivedBuffer.front());
        receivedBuffer.pop();
    }

    /* is there anything we can send ? */
    if (!pendingRequestsQueue.empty())
    {
        // Logger::log("Pending request processing ongoing");
        /* This call will return true as long as message is being processed, otherwise it will return false */
        if (processPendingRequest(pendingRequestsQueue.front()) == false)
        {
            /* In this case processing returned true due to timeouted request */

            /* we must notify the request sender that processing of the request is completed */
            /* TODO : return status relevant to message timeout */

            RcResponse emptyResponse(
                pendingRequestsQueue.front().getRequestId(),
                0LL,
                pendingRequestsQueue.front().getRequestType(),
                INVALID_REQ_RESP);

            if (emptyResponse.getRequestType() >= REQ_FIRST && emptyResponse.getRequestType() < UNKNOWN_REQ)
            {
                if (responseReceivers.at(emptyResponse.getRequestType()) != nullptr)
                {
                    /* forward response in a callback to the request sender */
                    responseReceivers.at(emptyResponse.getRequestType())(emptyResponse);
                }
                else
                {
                }
            }

            /* it must be removed from pendign requests queue */
            pendingRequestsQueue.pop();
        }

        // Logger::log("Pending request processing ongoing");
    }

    switch (currentState)
    {
    case STATE_REQUEST_NODE_INITIAL_DATA:
        handleRequestNodeInitialDataState();
        break;

    case STATE_REQUEST_NODE_DETAILED_DATA:
        handleRequestNodeDetailedDataState();
        break;

    case STATE_KEEP_ALIVE:

        handleKeepAliveState();

        break;
    }
}

void RemoteControlServer::requestNodeInitialData()
{
    Logger::log("{DISCOVERY}Requesting initial data from nodes ...");
    static uint8_t msgCount = 0;
    MessageUDP msg(REQUEST_NODE_INITIAL_DATA, NETWORK_BROADCAST, 9001);
    msg.pushData(msgCount);
    NetworkDriver::sendBroadcast(msg);
    msgCount++;
}

void RemoteControlServer::requestKeepAliveData()
{
    // Find node for which we will send keep alive request
    MessageUDP::IPAddr targetNodeIp{0, 0, 0, 0};
    bool anyNeedToSendKeepAlive = false;

    for (auto &node : remoteNodes)
    {
        if (node.second.isDeviceCollectionCompleted &&
            (static_cast<uint32_t>(millis()) - node.second.lastKeepAliveRequestedTime) > TIME_TO_REPEAT_KEEP_ALIVE_REQEST)
        {
            targetNodeIp = node.second.nodeIpAddress;
            node.second.lastKeepAliveRequestedTime = millis();
            anyNeedToSendKeepAlive = true;
            break;
        }
    }

    if (!anyNeedToSendKeepAlive)
    {
        return;
    }

    Logger::log("{RCServer}Requesting keep alive data from node IP : " + targetNodeIp.toString());
    MessageUDP msg(REQUEST_KEEP_ALIVE, targetNodeIp, 9001);
    NetworkDriver::send(msg);
}
// Funkcja obsługująca stan zadznia danych poczatkowych
void RemoteControlServer::handleRequestNodeInitialDataState()
{
    std::vector<uint64_t> nodesToBeRemoved;
    handleDetailedDataRefreshMech(nodesToBeRemoved);
    for (uint64_t mac : nodesToBeRemoved)
    {
        Logger::log("RCServer:// Removing node after discovery refresh failed");
        remoteNodes.erase(mac);
        updateDeviceDescriptionSignal();
        updateNetworkNodesInformationSignal();
    }

    if ((millis() - requestInitialDataTimer) > TIME_TO_REPEAT_INITIAL_DATA_REQEST)
    {
        requestNodeInitialData();
        requestInitialDataTimer = millis();
    }

    if ((millis() - initialDataExitTimer) > TIME_TO_SWITCH_FROM_INITIAL_TO_DETAILED)
    {
        currentState = STATE_REQUEST_NODE_DETAILED_DATA;

        String discoveredIPs = "";
        for (auto &node : remoteNodes)
        {
            discoveredIPs += node.second.nodeIpAddress.toString() + " ";
        }
        Logger::log("Switching to detailed data request state, discovered node IPs: " + discoveredIPs);
        initialDataExitTimer = millis();
    }
}

// Funkcja obsługująca stan żądania danych szczegółowych
void RemoteControlServer::handleRequestNodeDetailedDataState()
{

    // unsigned long currentTime = millis();
    std::vector<uint64_t> nodesToBeRemoved;

    handleDetailedDataRefreshMech(nodesToBeRemoved);

    if (nodesToBeRemoved.size() > 0)
    {
        for (auto MAC : nodesToBeRemoved)
        {
            remoteNodes.erase(MAC);
            char macStr[18];
            snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
                     (uint8_t)(MAC >> 56), (uint8_t)(MAC >> 48),
                     (uint8_t)(MAC >> 40), (uint8_t)(MAC >> 32),
                     (uint8_t)(MAC >> 24), (uint8_t)(MAC >> 16),
                     (uint8_t)(MAC >> 8), (uint8_t)(MAC));
            Logger::log("Removing Node MAC : " + String(macStr) + ", unable to finish handshake");
            UserInterfaceNotification notif;
            notif.title = "Node disconnected";
            notif.body = "Node with MAC" + String(MAC) + " disconnected.";
            notif.type = UserInterfaceNotification::WARNING;
            // std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
        }

        updateDeviceDescriptionSignal();
        updateNetworkNodesInformationSignal();
    }

    // This will either wait for all to complete or timeout after specific number of repeat requests
    for (auto &node : remoteNodes)
    {
        if (!node.second.isDeviceCollectionCompleted)
        {
            return;
        }
    }
    String listOfNodeIps = "";
    for (auto &node : remoteNodes)
    {
        listOfNodeIps += node.second.nodeIpAddress.toString() + " ";
    }
    Logger::log("Handshake completed, list of node IPs: " + listOfNodeIps);
    currentState = STATE_KEEP_ALIVE;
}

// Funkcja obsługująca stan keep alive
void RemoteControlServer::handleKeepAliveState()
{
    std::vector<uint64_t> nodesToBeRemoved;

    // Keep some time distance between subsequent keep alive requests

    if ((static_cast<uint32_t>(millis()) - lastKeepAliveRequestTime) > KEEP_ALIVE_INTERVAL)
    {
        requestKeepAliveData();
        lastKeepAliveRequestTime = millis();
    }

    for (auto &node : remoteNodes)
    {
        if (static_cast<uint32_t>(millis()) - node.second.lastKeepAliveReceivedTime > (4 * TIME_TO_REPEAT_KEEP_ALIVE_REQEST))
        {
            nodesToBeRemoved.push_back(node.first);
        }
    }

    /* Handle refresh of specific node detailed data update if ongoing */
    handleDetailedDataRefreshMech(nodesToBeRemoved);

    if (nodesToBeRemoved.size() > 0)
    {
        for (auto MAC : nodesToBeRemoved)
        {
            if (remoteNodes.find(MAC) != remoteNodes.end())
            {
                if (detailedDataPendingNodeMAC == MAC) detailedDataPendingNodeMAC = 0;
                remoteNodes.erase(MAC);

                char macStr[18];
                snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
                         (uint8_t)(MAC >> 56), (uint8_t)(MAC >> 48),
                         (uint8_t)(MAC >> 40), (uint8_t)(MAC >> 32),
                         (uint8_t)(MAC >> 24), (uint8_t)(MAC >> 16),
                         (uint8_t)(MAC >> 8), (uint8_t)(MAC));
                Logger::log("Removing Node due to lack of communication MAC : " + String(macStr));
                UserInterfaceNotification notif;
                notif.title = "Node disconnected";
                notif.body = "Node with MAC" + String(MAC) + " disconnected.";
                notif.type = UserInterfaceNotification::WARNING;
            }

            // std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
        }

        updateDeviceDescriptionSignal();
        updateNetworkNodesInformationSignal();
    }

    static unsigned long lastDiscoveryRequestTime = 0;
    if ((millis() - lastDiscoveryRequestTime) > TIME_TO_REPEAT_DISCOVERY_REQUEST)
    {
        requestNodeInitialData();
        lastDiscoveryRequestTime = millis();
    }
}

void RemoteControlServer::handleDetailedDataRefreshMech(std::vector<uint64_t> &nodesToBeRemoved)
{
    static unsigned long lastDetailedDataRequestTime = 0;
    static uint8_t detailedDataRefresh_retryCount = 0;
    if (detailedDataPendingNodeMAC == 0 && /* No refresh ongoing */
        !pendingDDRefreshNodeMACs.empty() /* There is at least some node waiting for refresh */)
    {
        auto node = remoteNodes.find(pendingDDRefreshNodeMACs.front());
        if (node != remoteNodes.end() && !node->second.isDeviceCollectionCompleted)
        {
            Logger::log("{RCServer}Starting detailed data refresh for node IP : " + remoteNodes.find(pendingDDRefreshNodeMACs.front())->second.nodeIpAddress.toString());
            detailedDataPendingNodeMAC = pendingDDRefreshNodeMACs.front(); /* Start refresh for first in the queue */
            pendingDDRefreshNodeMACs.pop();                                /* Remove already processed */

            remoteNodes.find(detailedDataPendingNodeMAC)->second.devicesCollection.clear(); // czyścimy wektor z urzadzeniami na danym MAC
            detailedDataRefresh_retryCount = 0;
            lastDetailedDataRequestTime = millis() - 1001;
        }
        else
        {
            // Node not found, remove from queue
            Logger::log("{RCServer} Node for detailed data refresh is absent or already complete, removing from queue.");
            pendingDDRefreshNodeMACs.pop();
        }
    }

    /* Detailed data from specific slave must be collected ?*/
    if (detailedDataPendingNodeMAC != 0)
    {
        /* Enough time passed since last request try? */
        if (millis() - lastDetailedDataRequestTime > 1000)
        {
            if (detailedDataRefresh_retryCount > 5)
            {
                /* Maximum number of times to ask for detailed data exceeded */
                /* Node to be removed from the list */
                nodesToBeRemoved.push_back(detailedDataPendingNodeMAC);
                if (remoteNodes.find(detailedDataPendingNodeMAC) != remoteNodes.end())
                {
                    MessageUDP::IPAddr ip = remoteNodes.find(detailedDataPendingNodeMAC)->second.nodeIpAddress;
                    String ipString = String((int)ip.octet1) + "." + String((int)ip.octet2) + "." + String((int)ip.octet3) + "." + String((int)ip.octet4);
                    Logger::log("Removing slave {" + ipString + "} due to detailed data refresh failure");
                }
                else
                {
                    Logger::log("Removing slave due to detailed data refresh failure");
                }
                detailedDataPendingNodeMAC = 0;
            }
            else
            {
                refreshRemoteNodeInfo(detailedDataPendingNodeMAC);
                lastDetailedDataRequestTime = millis();

                detailedDataRefresh_retryCount++;
            }
        }
    }
    else
    {
        detailedDataRefresh_retryCount = 0;
        lastDetailedDataRequestTime = 0;
    }
}

void RemoteControlServer::receiveUDP(MessageUDP &msg)
{
    /* Received UDP Message */
    receivedBuffer.push(std::move(msg));
}

void RemoteControlServer::processUDPMessage(MessageUDP &msg)
{

    // is handshake message ?
    if (msg.getId() == RESPONSE_NODE_INITIAL_DATA)
    {
        handleHandShakeCommunication(msg);
    }

    if (msg.getId() == RESPONSE_KEEP_ALIVE && currentState == STATE_KEEP_ALIVE)
    {

        handleSlaveAliveMonitoring(msg);
    }

    if (msg.getId() == RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE)
    {
        handleDetailedDataUpdate(msg);
    }

    /* Process response from the slave */
    if (msg.getId() == RC_RESPONSE)
    {
        /* Process RcResponse */
        Logger::log("{RCServer} Received RC_RESPONSE message.");
        processReceivedRcResponse(msg);
        // Logger::log("<-RC_RESPONSE");
    }

    if (msg.getId() == DISCOVER_ME_MESSAGE)
    {
        MessageUDP::IPAddr ip = msg.getIPAddress();
        Logger::log("{RCServer} Received DISCOVER_ME_MESSAGE, sending discovery request to " + ip.toString());
        MessageUDP msg(REQUEST_NODE_INITIAL_DATA, ip, 9001);
        NetworkDriver::send(msg);
    }
}

void RemoteControlServer::handleHandShakeCommunication(MessageUDP &msg)
{
    // This discovery will work either in INITIAL or KEEP_ALIVE state
    NodeInitialData receivedInitialData = getInitialDataFromPayload(msg);

    if (receivedInitialData.isValid())
    {
        // czy w mapie jest już node od ktorego dostalismy wiadomosc receivedInitialData
        if (remoteNodes.find(receivedInitialData.macAddress) == remoteNodes.end())
        {
            // not found - brak info o node, dodajemy info do mapy
            RemoteNodeInformation nodeInfo{
                .numberOfDevices = receivedInitialData.numberOfDevices,
                .nodeIpAddress = msg.getIPAddress(),
                .lastKeepAliveRequestedTime = static_cast<uint32_t>(millis()),
                .lastKeepAliveReceivedTime = static_cast<uint32_t>(millis()),
                .lastKnownNodeHash = receivedInitialData.nodeHash};

            remoteNodes.insert({receivedInitialData.macAddress, nodeInfo});
            updateNetworkNodesInformationSignal();
            String ipString = String((int)nodeInfo.nodeIpAddress.octet1) + "." + String((int)nodeInfo.nodeIpAddress.octet2) + "." + String((int)nodeInfo.nodeIpAddress.octet3) + "." + String((int)nodeInfo.nodeIpAddress.octet4);
            Logger::log("New Node discovered : {" + ipString + "}");

            if (receivedInitialData.numberOfDevices == 0)
            {
                remoteNodes[receivedInitialData.macAddress].isDeviceCollectionCompleted = true;
                sendDiscoveryComplete(receivedInitialData.macAddress);
            }
            else
            {
                triggerDDRefresh(receivedInitialData.macAddress);
            }
        }
        else
        {
            auto &node = remoteNodes.find(receivedInitialData.macAddress)->second;
            node.lastKeepAliveReceivedTime = millis();
            if (!(node.nodeIpAddress == msg.getIPAddress()))
            {
                node.nodeIpAddress = msg.getIPAddress();
                updateNetworkNodesInformationSignal();
            }
            if (node.numberOfDevices != receivedInitialData.numberOfDevices ||
                node.lastKnownNodeHash != receivedInitialData.nodeHash)
            {
                node.numberOfDevices = receivedInitialData.numberOfDevices;
                node.lastKnownNodeHash = receivedInitialData.nodeHash;
                if (detailedDataPendingNodeMAC == receivedInitialData.macAddress)
                    detailedDataPendingNodeMAC = 0;
                node.devicesCollection.clear();
                if (node.numberOfDevices == 0)
                {
                    node.isDeviceCollectionCompleted = true;
                    updateDeviceDescriptionSignal();
                }
                else triggerDDRefresh(receivedInitialData.macAddress);
            }
            if (node.isDeviceCollectionCompleted) sendDiscoveryComplete(receivedInitialData.macAddress);
        }
    }
    else
    {
        Logger::log("RemoteControlServer:// Invalid NodeInitialData received during handshake");
    }
}

void RemoteControlServer::handleDetailedDataUpdate(MessageUDP &msg)
{

    DeviceDescription receivedDescription;
    /* Size of payload (DeviceDescription only) and receivedDescription must be equal, otherwise message is incorrect */
    if (msg.getPayload().size() == receivedDescription.getSize())
    {
        /* Try to deserialize DeviceDescription from received payload */
        if (receivedDescription.fromByteArray(msg.getPayload().data(), receivedDescription.getSize()))
        {

            /* sprawdz czy jest w mapie Node dla ktorego dostalismy description*/
            if (remoteNodes.find(receivedDescription.macAddress) == remoteNodes.end() ||
                detailedDataPendingNodeMAC != receivedDescription.macAddress)
            {
                // not found
                Logger::log("Received Node ID Not Found");
            }
            else
            {
                // found
                /* do zmiennej collectionVecRef przypisujemy referencje do wlasciwej kolekcji (wektora) device'ow dla otrzymanego MAC */
                std::vector<DeviceDescription> &collectionVecRef = remoteNodes.find(receivedDescription.macAddress)->second.devicesCollection;
                remoteNodes.find(receivedDescription.macAddress)->second.lastKeepAliveReceivedTime = millis();
                bool isDeviceAlreadyInCollection = false;
                /* prawdz czy otrzymanego dvice nie ma juz w kolekcji*/
                for (auto &device : collectionVecRef)
                {
                    if (device.deviceId == receivedDescription.deviceId)
                    {
                        isDeviceAlreadyInCollection = true;
                        // Logger::log("Mam go w kolekcji");
                        break;
                    }
                }
                /* dodaj do kolekcji jesli nie istnieje*/
                if (!isDeviceAlreadyInCollection)
                {
                    collectionVecRef.push_back(receivedDescription);
                    if (remoteNodes.find(receivedDescription.macAddress)->second.numberOfDevices == collectionVecRef.size())
                    {
                        detailedDataPendingNodeMAC = 0; /* reset ID to do not repeat the requests anymore */
                        remoteNodes.find(receivedDescription.macAddress)->second.isDeviceCollectionCompleted = true;
                        auto pending = pendingDDRefreshNodeMACs;
                        while (!pending.empty())
                        {
                            if (pending.front() == receivedDescription.macAddress)
                                remoteNodes.find(receivedDescription.macAddress)->second.isDeviceCollectionCompleted = false;
                            pending.pop();
                        }
                        updateDeviceDescriptionSignal();
                        sendDiscoveryComplete(receivedDescription.macAddress);
                    }
                }
                else
                {
                    Logger::log("Device allready PRESENT");
                }
            }
        }
        else
        {
            Logger::log("RemoteControlServer:// Problem during DeviceDescription deserialization");
        }
    }
    else
    {
        Logger::log("RemoteControlServer:// Invalid length of received DeviceDescription message");
    }
}

NodeInitialData RemoteControlServer::getInitialDataFromPayload(MessageUDP &msg)
{
    NodeInitialData returnValue;
    std::vector<uint8_t> &payload = msg.getPayload();
    if (payload.size() == sizeof(NodeInitialData))
    {
        memcpy(&returnValue, &(payload.at(0)), sizeof(NodeInitialData)); // gdzie, skad, wielkosc
    }

    return returnValue;
}

void RemoteControlServer::handleSlaveAliveMonitoring(MessageUDP &msg)
{
    KeepAliveData receivedKeepAlive;

    std::vector<uint8_t> &payload = msg.getPayload();
    if (payload.size() == sizeof(receivedKeepAlive))
    {
        memcpy(&receivedKeepAlive, &(payload.at(0)), sizeof(receivedKeepAlive)); // gdzie, skad, wielkosc
        // Do we know this node ?
        if (remoteNodes.find(receivedKeepAlive.mac) != remoteNodes.end())
        {
            remoteNodes.find(receivedKeepAlive.mac)->second.lastKeepAliveReceivedTime = millis();
            auto &ip = remoteNodes.find(receivedKeepAlive.mac)->second.nodeIpAddress;
            String ipString = String((int)ip.octet1) + "." + String((int)ip.octet2) + "." + String((int)ip.octet3) + "." + String((int)ip.octet4);
            Logger::log("Keep alive received from node {" + ipString + "}");
            // Logger::log("<-Received Node ID :" + String(receivedKeepAlive.mac) + " Received Hash :" + String(receivedKeepAlive.nodeHash));

            /* Node hash validation */
            if (remoteNodes.find(receivedKeepAlive.mac)->second.lastKnownNodeHash != receivedKeepAlive.nodeHash)
            {
                Logger::log("RCServer//: Detected slave state change, update triggered ...");
                /* Detailed data collection refresh needed */
                triggerDDRefresh(receivedKeepAlive.mac);

                /* Update last known hash */
                remoteNodes.find(receivedKeepAlive.mac)->second.lastKnownNodeHash = receivedKeepAlive.nodeHash;
            }
        }
    }
}

void RemoteControlServer::updateDeviceDescriptionSignal()
{
    std::vector<DeviceDescription> mergedTunneledDevices;
    for (auto &remoteNode : remoteNodes)
    {
        for (auto device : remoteNode.second.devicesCollection)
        {
            mergedTunneledDevices.push_back(device);
        }
    }
    DataContainer::setSignalValue(
        SIG_RC_DEVICES_INTERNAL_TUNNEL,
        mergedTunneledDevices);
}

void RemoteControlServer::triggerDDRefresh(uint64_t macAddr)
{
    /* Add node id for which DetailedData shall be refreshed ,
    Refresh procedure takes place in handleDetailedDataRefreshMech() */
    auto node = remoteNodes.find(macAddr);
    if (node != remoteNodes.end())
    {
        node->second.isDeviceCollectionCompleted = false;
        auto pending = pendingDDRefreshNodeMACs;
        while (!pending.empty())
        {
            if (pending.front() == macAddr) return;
            pending.pop();
        }
        pendingDDRefreshNodeMACs.push(macAddr);
    }
}

void RemoteControlServer::sendDiscoveryComplete(uint64_t mac)
{
    auto node = remoteNodes.find(mac);
    if (node == remoteNodes.end() || !node->second.isDeviceCollectionCompleted) return;
    MessageUDP message(NODE_DISCOVERY_COMPLETE, node->second.nodeIpAddress, 9001);
    message.pushData(reinterpret_cast<uint8_t *>(&mac), sizeof(mac));
    NetworkDriver::send(message);
}

bool RemoteControlServer::processPendingRequest(RcRequest &request)
{
    // get target node IP based on MAC
    MessageUDP::IPAddr targetNodeIp{NETWORK_BROADCAST};
    if (remoteNodes.find(request.getRequestNodeMAC()) != remoteNodes.end())
    {
        targetNodeIp = remoteNodes.find(request.getRequestNodeMAC())->second.nodeIpAddress;
    }

    // Logger::log("{RCServer} Processing pending request ID: " + String((int)request.getRequestId()) + " to node IP: " + targetNodeIp.toString());
    return requestProcessor.processReqest(request, targetNodeIp);
}

void RemoteControlServer::processReceivedRcResponse(MessageUDP &msg)
{
    /* TODO : Unpack payload MessageUdp -> RcResponse */
    RcResponse response;

    /* Try to construct response from the payload data */
    if (response.fromByteArray(msg.getPayload().data(), msg.getPayload().size()))
    {
        // Logger::log("Receiver response, checking validity ...");
        // response.print();

        if (response.isValid())
        {
            /* Does received response match currently processed request? */
            if (!pendingRequestsQueue.empty() &&
                pendingRequestsQueue.front().getRequestId() == response.getResponseId() &&
                pendingRequestsQueue.front().getRequestType() == response.getRequestType() &&
                pendingRequestsQueue.front().getRequestNodeMAC() == response.getResponseNodeMAC())
            {
                auto node = remoteNodes.find(response.getResponseNodeMAC());
                if (node != remoteNodes.end()) node->second.lastKeepAliveReceivedTime = millis();
                /* remove processed request as we received the response */
                pendingRequestsQueue.pop();
                Logger::log("RCS:// Request response received");
                /* Do we have receiver registered for this type of the request ? */
                if (responseReceivers.at(response.getRequestType()))
                {
                    Logger::log("RCS:// Forwarding response to the request author...");
                    /* forward response in a callback to the request sender */
                    responseReceivers.at(response.getRequestType())(response);
                }
                else
                {
                    Logger::log("RCS:// No receiver registered for this type of request");
                }
            }
        }
        else
        {
            Logger::log("Invalid response received!");
        }
    }
    else
    {
        Logger::log("Unable to unpack the response");
    }

    /* TODO : Drop incorrect response (e.g. wrong service type, wrong slave ID, wrong CRC ) */
    /* TODO : Call the request source application (e.g. DeviceProvider) to provide the response but remember to
              map the type into RcResponse -> SystemResponse */
}

bool RemoteControlServer::registerResponseReceiver(RequestType request, std::function<bool(RcResponse &)> receiverCallback)
{
    if (request >= REQ_FIRST && request < UNKNOWN_REQ)
    {
        if (responseReceivers.at(request))
        {
            // receiver allready registered
            return false;
        }
        else
        {
            responseReceivers.at(request) = receiverCallback;
            return true;
        }
    }
    return false;
}

uint8_t RemoteControlServer::generateRequestId()
{
    return requestIdCounter++;
}
/* funkcja służy do update urzadzen i stanow na danym node (np po otrzymaniu pakietu response) */
void RemoteControlServer::refreshRemoteNodeInfo(uint64_t macAddr)
{
    // get IP address
    MessageUDP::IPAddr nodeIp{NETWORK_BROADCAST};
    if (remoteNodes.find(macAddr) == remoteNodes.end())
    {
        Logger::log("RCServer:// Trying to refresh non existing node info");
        return;
    }
    else
    {
        nodeIp = remoteNodes.find(macAddr)->second.nodeIpAddress;
    }

    MessageUDP msg(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, nodeIp, 9001);
    msg.pushData((byte *)&macAddr, sizeof(uint64_t));

    NetworkDriver::send(msg);
    // Logger::log("->RCS - wysylam o detailed data dla node, MAC:" + String(int(macAddr)));
    // msg.serialPrintMessageUDP(msg);
}

uint8_t RemoteControlServer::createRcRequest(RcRequest &newRequest)
{
    newRequest.setID(generateRequestId());

    /* Creating new request */
    Logger::log("RCServer| Creating new request with ID " + String((int)newRequest.getRequestId()));
    newRequest.print();
    pendingRequestsQueue.push(std::move(newRequest));
    // Logger::log("RCServer| Request with ID "+ String((int)newRequest.getRequestId()) + " added to the queue");

    return newRequest.getRequestId();
}

void RemoteControlServer::updateSlaveInformation(DeviceDescription &deviceDescription, uint16_t newNodeHash)
{
    uint64_t macOfUpdatedSlave = deviceDescription.macAddress;
    Logger::log(String((int)macOfUpdatedSlave));

    if (remoteNodes.find(macOfUpdatedSlave) != remoteNodes.end())
    {
        std::vector<DeviceDescription> &slaveDevices = remoteNodes.find(macOfUpdatedSlave)->second.devicesCollection;
        if (remoteNodes.find(macOfUpdatedSlave)->second.lastKnownNodeHash != newNodeHash)
        {
            triggerDDRefresh(macOfUpdatedSlave);
            remoteNodes.find(macOfUpdatedSlave)->second.lastKnownNodeHash = newNodeHash;
        }
        for (auto &device : slaveDevices)
        {
            if (device.deviceId == deviceDescription.deviceId)
            {                               /* device found in the list */
                device = deviceDescription; /* overwrite description */
                updateDeviceDescriptionSignal();
                break;
            }
        }
    }
    else
    {
        /* Slave not found */
        Logger::log("Trying to update information about non existing slave");
    }
}

void RemoteControlServer::updateNetworkNodesInformationSignal()
{
    std::vector<NetworkNodeInfo> networkNodes;
    std::any localAny = DataContainer::getSignalValue(SIG_IP_ADDRESS);
    if (auto p = std::any_cast<uint32_t>(&localAny))
    {
        uint32_t localIpAddress = *p;

        NetworkNodeInfo localNodeInfo;
        localNodeInfo.nodeType = NetworkNodeInfo::NodeType::Master;
        uint8_t *ip = (uint8_t *)&localIpAddress;
        localNodeInfo.nodeIP = {
            ip[0],
            ip[1],
            ip[2],
            ip[3]};
        networkNodes.push_back(localNodeInfo);
    }
    else
    {
        Logger::log("Error: Unable to get IP address from DataContainer");
        // return;
    }

    for (auto &node : remoteNodes)
    {
        NetworkNodeInfo nodeInfo;
        nodeInfo.nodeType = NetworkNodeInfo::NodeType::Slave;
        nodeInfo.nodeIP = node.second.nodeIpAddress;
        networkNodes.push_back(nodeInfo);
    }

    DataContainer::setSignalValue(SIG_NETWORK_NODES_INFO, static_cast<std::vector<NetworkNodeInfo>>(networkNodes));
}