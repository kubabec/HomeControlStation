#include <os/app/remoteControl/RemoteControlClient.hpp>
#include <os/datacontainer/DataContainer.hpp>
#include <os/datacontainer/SigMessages.hpp>
#include "os/Logger.hpp"
#include "esp_heap_caps.h"

/**
 * @file src/os/app/remoteControl/remoteControlClient.cpp
 * @brief Remote-control protocol implementation for the Home Control Station.
 */


static ClientState currentState;
std::queue<MessageUDP> RemoteControlClient::receivedBuffer;
std::array<std::function<bool(RcRequest &)>, REQ_COUNT> RemoteControlClient::requestReceivers;
std::queue<RcResponse> RemoteControlClient::vecResponseMessage;
std::queue<MessageUDP> RemoteControlClient::pendingTxQueue;
uint8_t RemoteControlClient::lastReceivedRequestId = 0xFF;
unsigned long RemoteControlClient::lastMasterActivityTime = 0;
unsigned long RemoteControlClient::lastDiscoveryRequestTime = 0;
bool RemoteControlClient::discoveryComplete = false;
bool RemoteControlClient::detailedRequestReceived = false;
MessageUDP::IPAddr RemoteControlClient::lastKnownMasterIp{NETWORK_BROADCAST};
Transaction RemoteControlClient::currentTransaction {};

uint64_t RemoteControlClient::localNodeMACAddress;

void RemoteControlClient::deinit()
{
}

void RemoteControlClient::init()
{
    Logger::log("RemoteControlClient init ...");
    DataContainer::setSignalValue(CBK_REGISTER_REQUEST_RECEIVER, static_cast<std::function<bool(RequestType, std::function<bool(RcRequest &)>)>>(RemoteControlClient::registerRequestReceiver));

    DataContainer::setSignalValue(CBK_RESPONSE, static_cast<std::function<bool(RcResponse &)>>(RemoteControlClient::sendResponse));

    currentState = STATE_NODE_INITIAL_DATA;
    localNodeMACAddress = std::any_cast<uint64_t>(DataContainer::getSignalValue(SIG_MAC_ADDRESS));
    receivedBuffer = {};
    pendingTxQueue = {};
    vecResponseMessage = {};
    discoveryComplete = false;
    detailedRequestReceived = false;
    lastDiscoveryRequestTime = millis() - DISCOVERY_RETRY_INTERVAL_MS;
    updateLastKnownMasterIp(NETWORK_BROADCAST);

    Logger::log("... done");
}

void RemoteControlClient::cyclic()
{
    // Sprawdzenie czy jest coś w receivedBuffer
    if (!receivedBuffer.empty())
    {
        processUDPRequest(receivedBuffer.front());
        receivedBuffer.pop();
    }

    processResponse();
    processPendingTxData();


    if (discoveryComplete && millis() - lastMasterActivityTime > TIME_TO_ASK_FOR_DISCOVERY)
    {
        discoveryComplete = false;
        detailedRequestReceived = false;
    }
    if (!discoveryComplete && millis() - lastDiscoveryRequestTime >= DISCOVERY_RETRY_INTERVAL_MS)
    {
        MessageUDP discoverMeMsg(DISCOVER_ME_MESSAGE, NETWORK_BROADCAST, 9001);
        NetworkDriver::sendBroadcast(discoverMeMsg);
        lastDiscoveryRequestTime = millis();
    }
}

void RemoteControlClient::processPendingTxData()
{
    static long lastTxSendTime = 0;
    const uint8_t frameTransmissionDelay = 20; /* ms */

    if (!pendingTxQueue.empty())
    {
        /* Tx data waiting to be sent */
        if (millis() - lastTxSendTime > frameTransmissionDelay)
        {
            NetworkDriver::send(pendingTxQueue.front());
            pendingTxQueue.pop();

            lastTxSendTime = millis();
        }
    }
}

void RemoteControlClient::updateLastKnownMasterIp(MessageUDP::IPAddr address){
    if (!(lastKnownMasterIp == address))
    {
        discoveryComplete = false;
        detailedRequestReceived = false;
    }
    lastMasterActivityTime = millis();
    lastKnownMasterIp = address;
    DataContainer::setSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR, lastKnownMasterIp);
}

void RemoteControlClient::processUDPRequest(MessageUDP &msg)
{
    switch (msg.getId())
    {
    case RC_REQUEST:
        // Logger::log("-> Dostałem UDP type RC_REQUEST");
        Logger::log("RemoteControlClient:// Received RC_REQUEST message.");
        updateLastKnownMasterIp(msg.getIPAddress());
        processGenericRequest(msg);

        break;

    case REQUEST_NODE_INITIAL_DATA:
        // Logger::log("-> Dostałem UDP REQUEST_NODE_INITIAL_DATA");
        Logger::log("RemoteControlClient:// Received REQUEST_NODE_INITIAL_DATA message.");
        updateLastKnownMasterIp(msg.getIPAddress());
        sendInitialDataResponse();

        break;

    case REQUEST_KEEP_ALIVE:
        // Logger::log("-> Dostałem UDP REQUEST_KEEP_ALIVE");
        Logger::log("RemoteControlClient:// Received REQUEST_KEEP_ALIVE message.");
        updateLastKnownMasterIp(msg.getIPAddress());
        if (detailedRequestReceived) discoveryComplete = true;
        sendKeepAlive();
        break;

    case REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE:
        // Logger::log("-> Dostałem UDP REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE");
        Logger::log("RemoteControlClient:// Received REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE message.");
        updateLastKnownMasterIp(msg.getIPAddress());
        detailedRequestReceived = true;
        sendDetailedDataResponse(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);
        break;

    case NODE_DISCOVERY_COMPLETE:
        if (msg.getIPAddress() == lastKnownMasterIp && msg.getPayload().size() == sizeof(localNodeMACAddress))
        {
            uint64_t confirmedMac = 0;
            memcpy(&confirmedMac, msg.getPayload().data(), sizeof(confirmedMac));
            if (confirmedMac == localNodeMACAddress)
            {
                lastMasterActivityTime = millis();
                discoveryComplete = true;
            }
        }
        break;

    default:
        break;
    }
}

void RemoteControlClient::processGenericRequest(MessageUDP &msg)
{
    RcRequest newRequest;
    newRequest.fromByteArray(msg.getPayload().data(), msg.getPayload().size());

    // newRequest.print();
    // Is request targeted to us AND we did not start the processing of this one already (repeat request received)
    if (newRequest.getRequestNodeMAC() == localNodeMACAddress)
    {
        if (lastReceivedRequestId != newRequest.getRequestId())
        {
            if (newRequest.getRequestType() >= REQ_FIRST && newRequest.getRequestType() < UNKNOWN_REQ)
            {
                currentTransaction.request = newRequest;
                currentTransaction.response.reset();

                lastReceivedRequestId = newRequest.getRequestId();
                // sprawdzenie czy istnieje funkcja w tablicy do obslugi danego typu requestu
                if (requestReceivers.at(newRequest.getRequestType()))
                {
                    // requestReceivers to tablica, newRequest.type to typ zadania, requestReceivers.at(newRequest.type) pobiera odpowiednią funkcję z tablicy requestReceivers na podstawie typu żądania.
                    (requestReceivers.at(newRequest.getRequestType()))(newRequest);
                }
            }
        }
        else
        {
            // We probably received repeated request, resend last response
            if(currentTransaction.response.has_value()){
                Logger::log("RemoteControlClient:// Repeated request received, resending last response.");
                sendResponse(currentTransaction.response.value());
            }else {
                // Retry to ask the application for the responce once again
                if (requestReceivers.at(newRequest.getRequestType()))
                {
                    // requestReceivers to tablica, newRequest.type to typ zadania, requestReceivers.at(newRequest.type) pobiera odpowiednią funkcję z tablicy requestReceivers na podstawie typu żądania.
                    (requestReceivers.at(newRequest.getRequestType()))(newRequest);
                }
            }
        }
    }
}

void RemoteControlClient::receiveUDP(MessageUDP &msg)
{
    receivedBuffer.push(msg);

    if (msg.getId() == RC_REQUEST)
    {
        // MessageUDP::serialPrintMessageUDP(msg);
    }
}

void RemoteControlClient::handleNodeInitialDataState()
{
    currentState = STATE_NODE_DETAILED_DATA;
}

void RemoteControlClient::handleNodeDetailedDataState()
{
    currentState = STATE_SLAVE_KEEP_ALIVE;
}

void RemoteControlClient::handleKeepAliveState()
{
}

void RemoteControlClient::sendInitialDataResponse()
{
    MessageUDP initialDataResponse(RESPONSE_NODE_INITIAL_DATA, lastKnownMasterIp, 9001);

    NodeInitialData initialData = {
        .macAddress = localNodeMACAddress,
        .nodeHash = std::any_cast<uint16_t>(DataContainer::getSignalValue(SIG_RUNTIME_NODE_HASH)),
        .numberOfDevices = 0};

    std::any localAny = DataContainer::getSignalValue(SIG_DEVICE_COLLECTION);
    if (auto p = std::any_cast<std::vector<DeviceDescription>>(&localAny))
    {
        std::vector<DeviceDescription> deviceDescriptionVector = *p;
        /* Paste number of Slave devices */
        initialData.numberOfDevices = deviceDescriptionVector.size();
    }
    else
    {
    }

    // Logger::log("InitialData hash content: " + String((int)initialData.nodeHash));

    initialDataResponse.pushData((byte *)&initialData, sizeof(NodeInitialData)); // wkleja do payload

    Logger::log("<-Remote Control Client - ! Wysyłam Initial Data!");
    // MessageUDP::serialPrintMessageUDP(initialDataResponse);

    /* TX transmission will be handled in the available time from cyclic() context */
    pendingTxQueue.push(initialDataResponse);
}

void RemoteControlClient::sendDetailedDataResponse(UdpFrames_RCS udpHeaderValue)
{
    std::any deviceCollection = DataContainer::getSignalValue(SIG_DEVICE_COLLECTION);

    if (auto p = std::any_cast<std::vector<DeviceDescription>>(&deviceCollection))
    {
        std::vector<DeviceDescription> deviceDescriptionVector = *p;

        uint8_t *bufferForDeviceDescription = nullptr;
        for (DeviceDescription &deviceDescription : deviceDescriptionVector)
        {
            deviceDescription.macAddress = localNodeMACAddress;
            MessageUDP detailedDataResponse(udpHeaderValue, lastKnownMasterIp, 9001);

            /* serialize device description to byte array */
            if (bufferForDeviceDescription == nullptr)
            {
                /* allocate buffer only once for the first DD */
                bufferForDeviceDescription = (uint8_t *)malloc(deviceDescription.getSize());
            }
            /* Serialize to byte array */
            if (deviceDescription.toByteArray(bufferForDeviceDescription, deviceDescription.getSize()))
            {
                detailedDataResponse.pushData((byte *)bufferForDeviceDescription, deviceDescription.getSize());

                /* TX transmission will be handled in the available time from cyclic() context */
                pendingTxQueue.push(detailedDataResponse);
            }
            else
            {
                Logger::log("RemoteControlClient:// Error during DeviceDescription serialization.");
            }
        }
        /* release resources if needed */
        if (bufferForDeviceDescription != nullptr)
        {
            free(bufferForDeviceDescription);
        }
    }
    else
    {
    }
}

void RemoteControlClient::sendKeepAlive()
{
    KeepAliveData keepAlive;
    keepAlive.mac = localNodeMACAddress;

    /* pobranie wartości Hash informujacej czy cos na ESP sie nie zmienilo*/
    keepAlive.nodeHash = std::any_cast<uint16_t>(DataContainer::getSignalValue(SIG_RUNTIME_NODE_HASH));
    // Logger::log(" Node Hash :" + String(keepAlive.nodeHash));
    // Logger::log("keepAlive.nodeHash : " + String((int)keepAlive.nodeHash ));

    MessageUDP keepAliveResponse(RESPONSE_KEEP_ALIVE, lastKnownMasterIp, 9001);
    keepAliveResponse.pushData((byte *)&keepAlive, sizeof(keepAlive));

    /* TX transmission will be handled in the available time from cyclic() context */
    pendingTxQueue.push(keepAliveResponse);
}

bool RemoteControlClient::registerRequestReceiver(RequestType request, std::function<bool(RcRequest &)> receiverCallback)
{
    if (request >= REQ_FIRST && request < UNKNOWN_REQ)
    {
        if (requestReceivers.at(request))
        {
            // receiver allready registered
            return false;
        }
        else
        {
            requestReceivers.at(request) = receiverCallback;
            return true;
        }
    }
    return false;
}

bool RemoteControlClient::sendResponse(RcResponse &response)
{
    if(currentTransaction.request.getRequestId() != response.getResponseId()){
        Logger::log("RemoteControlClient:// Warning! Sending response with mismatched request ID!");
    }else {
        currentTransaction.response = response;
    }

    vecResponseMessage.push(std::move(response));

    return true;
}
// checking if the vector containing the response to the request has an entry
bool RemoteControlClient::processResponse()
{
    if (!vecResponseMessage.empty())
    {
        // Logger::log("!!! RemoteControlClient - processResponse - ");
        RcResponse &remoteControlResponse = vecResponseMessage.front();
        uint8_t *serializedResponse = (uint8_t *)malloc(remoteControlResponse.getSize());

        if (serializedResponse != nullptr)
        {
            // Logger::log("!!! RemoteControlClient - processResponse - serializedResponse != nullptr - ");
            remoteControlResponse.toByteArray(serializedResponse, remoteControlResponse.getSize());

            MessageUDP msg(RC_RESPONSE, lastKnownMasterIp, 9001);
            // Logger::log("!!! RemoteControlClient - processResponse - msg - ");
            // Logger::log("Size of serializedResponse: " + String(remoteControlResponse.getSize()));
            msg.pushData((byte *)serializedResponse, remoteControlResponse.getSize());
            // Logger::log("!!! RemoteControlClient - processResponse - msg.pushData - ");

            /* TX transmission will be handled in the available time from cyclic() context */
            pendingTxQueue.push(std::move(msg));

            // Logger::log("!!! RemoteControlClient - processResponse - pendingTxQueue.push - ");

            free(serializedResponse);
            // Logger::log("!!! RemoteControlClient - processResponse - free(serializedResponse) - ");

            vecResponseMessage.pop();
            return true;
        }
        else
        {
            vecResponseMessage.pop();
            return false;
        }
    }
    else
    {

        return false;
    }
    return false;
}
