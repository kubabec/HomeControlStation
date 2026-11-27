#include <os/drivers/NetworkDriver.hpp>
#include <os/app/remoteControl/RemoteControlServer.hpp>
#include <os/app/remoteControl/RemoteControlClient.hpp>
#include <os/app/DigitalEvent/DigitalEventReceiver.hpp>
#include <os/app/DigitalEvent/DigitalEventTransmitter.hpp>
#include <os/app/display/DisplayServer.hpp>
#if defined(HCS_TARGET_DISPLAY_S3_4INCH)
#include <os/app/display/DisplayClient.hpp>
#endif
#include <esp_wifi.h>
#ifdef SUPERMINI
#include <esp_mac.h>
#endif
#include <os/drivers/ota.hpp>
#include <os/drivers/softwareupdater.hpp>
#include "os/Logger.hpp"

/**
 * @file src/os/drivers/networkdriver.cpp
 * @brief Driver implementations for the Home Control Station OS.
 */

bool NetworkDriver::networkCredentialsAvailable = false;
bool NetworkDriver::isWifiFirstConnectionTry = false;

std::vector<int> NetworkDriver::packetRanges;
std::queue<MessageUDP> NetworkDriver::pendingToSendPackets;
std::vector<std::function<void(MessageUDP &)>> NetworkDriver::packetReceivers;
std::function<void(void)> NetworkDriver::pendingPacketsBehavior;

void dummyTobeRemoved(MessageUDP &data)
{
}

void NetworkDriver::deinit()
{
}

void NetworkDriver::init()
{
    Logger::log("NetworkDriver init ...");

    SoftwareUpdater::init();

    WiFiAdapter::init();

    /* Try to access device configuration to extract WiFi credentials */
    {
        std::any nodeConfiguration = DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION);
        if (auto p = std::any_cast<NodeConfiguration>(&nodeConfiguration))
        {
            NodeConfiguration config = *p;
            networkCredentialsAvailable = config.networkCredentialsAvailable;

            // Is config valid?
            if (networkCredentialsAvailable)
            {
                /* Try connect to known network with active wait flag */
                WiFiAdapter::connectToNetwork(config.networkSSID, config.networkPassword, true);
            }
            else
            {
                // Connect to defaults
                /* Host accesspoint */
                Logger::log("Starting AP due to invalid WiFi credentials");
                WiFiAdapter::createAccessPoint();
            }
        }
        else
        {
            Logger::log("Starting AP due to SIG_DEVICE_CONFIGURATION unreachable");
            WiFiAdapter::createAccessPoint();
        }
    }

    /*******     UDP communication section       ******/
    // Register callback that UDPAdapter will be able to call when new packet will arrive
    UDPAdapter::registerOnUdpReceiveCallback(NetworkDriver::udpReceive);

    // Initialize listening on the UDP port
    UDPAdapter::init();

    // packetReceivers.insert({RESPONSE_NODE_INITIAL_DATA, RemoteControlServer::receiveNodeInitialData});
    packetRanges.push_back(SERVICE_RANGE_BEGIN);
    packetReceivers.push_back(dummyTobeRemoved);

    std::any isRCServerRunning = DataContainer::getSignalValue(SIG_IS_RC_SERVER);
    bool isRcServer = std::any_cast<bool>(isRCServerRunning);

    packetRanges.push_back(RCS_RANGE_BEGIN);
    if (isRcServer)
    {
        packetReceivers.push_back(RemoteControlServer::receiveUDP);
    }
    else
    {
        packetReceivers.push_back(RemoteControlClient::receiveUDP);
    }

    packetRanges.push_back(DIGITAL_BUTTON_RANGE);
    if (isRcServer)
    {
        packetReceivers.push_back(DigitalEventReceiver::receiveUDP);
    }
    else
    {
        packetReceivers.push_back(DigitalEventTransmitter::receiveUdp);
    }

#if defined(HCS_TARGET_DISPLAY_S3_4INCH)
    packetRanges.push_back(DISPLAY_CONTROLS_RANGE);
    packetReceivers.push_back(DisplayClient::receiveUDP);
#else
    if (isRcServer)
    {
        packetRanges.push_back(DISPLAY_CONTROLS_RANGE);
        packetReceivers.push_back(DisplayServer::receiveUDP);
    }
#endif

    packetRanges.push_back(USR_DATA_RANGE_BEGIN);
    packetReceivers.push_back(dummyTobeRemoved);

    // esp_err_t ret = esp_wifi_get_mac(WIFI_IF_STA, mac.bytes);
    uint64_t _chipmacid = 0LL;
    // #ifdef SUPERMINI
    // // WiFi.macAddress((uint8_t *)(&_chipmacid));
    // // LOGGER::log("MAC address: " + String((long)_chipmacid));
    // // fix MAC issue
    // _chipmacid = 1234567LL;
    //     // _chipmacid = ESP.getEfuseMac();
    // #else
    esp_efuse_mac_get_default((uint8_t *)(&_chipmacid));
    // #endif

    Logger::log(String((long)_chipmacid));

    if (0LL != _chipmacid)
    {
        DataContainer::setSignalValue(SIG_MAC_ADDRESS, static_cast<uint64_t>(_chipmacid));
    }

    DataContainer::setSignalValue(CBK_RECONNECT_WIFI, static_cast<std::function<void()>>(NetworkDriver::networkReconnect));

    // OTA initialization
    OTA::init("HomeControlStation-" + String((uint32_t)_chipmacid, HEX), "HCS2025");

    Logger::log("... done");
}

void NetworkDriver::networkReconnect()
{
    std::any nodeConfiguration = DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION);
    NodeConfiguration config = std::any_cast<NodeConfiguration>(nodeConfiguration);
    networkCredentialsAvailable = config.networkCredentialsAvailable;
    // Ensure both ssid and password are configured
    if (networkCredentialsAvailable && config.networkSSID != "" && config.networkPassword != "")
    {
        WiFiAdapter::reconnect(config.networkSSID, config.networkPassword);
    }
    else
    {
        Logger::log("Unable to reconnect, wifi not configured");
    }
}

void NetworkDriver::cyclic()
{
    /*******     WiFi connection section       ******/
    // Update WiFi Adapter to be updated with connection lost status
    WiFiAdapter::task();

    if (isWifiFirstConnectionTry && WiFi.status() == WL_CONNECTED)
    {
        isWifiFirstConnectionTry = false;
        WiFiAdapter::retryCount = 0;
        Logger::log("WiFi credentials accepted; rollback protection disabled.");
    }
    else if (isWifiFirstConnectionTry && WiFiAdapter::retryCount > 10)
    {
        // We need to restore legacy WiFi credentials as it looks like
        // newly applied WiFi credentials are not working or network is unreachable.
        isWifiFirstConnectionTry = false;
        Logger::log("WiFi credentials connection failed; restoring previous credentials.");
        std::any_cast<std::function<void()>>(DataContainer::getSignalValue(CBK_RESTORE_OLD_WIFI_CREDENTIALS_AND_REBOOT))();
    }

    /*******     UDP communication section       ******/
    // Update UDP task to be able to receive UDP packets
    UDPAdapter::task();

    if (UDPAdapter::sendingAllowed())
    {
        static uint8_t retryCount = 0;
        // Send one pending packet per cyclic
        if (pendingToSendPackets.size() > 0)
        {
            // Send one pending packet per cyclic
            if (UDPAdapter::send(pendingToSendPackets.front()))
            {
                pendingToSendPackets.pop();
                retryCount = 0;
            }
            else
            {
                Logger::log("NetworkDriver:// Sending UDP packet (MsgId : " + String((int)pendingToSendPackets.front().getId()) + ") to host " + pendingToSendPackets.front().getIPAddress().toString() + " failed.");
                retryCount++;
                if (retryCount > 5)
                {
                    Serial.println("NetworkDriver: UDP send failed after retries");
                    pendingToSendPackets.pop();
                    retryCount = 0;
                }
            }
        }
    }

    SoftwareUpdater::cyclic();

    // Update OTA task to be able to process OTA requests
    OTA::cyclic();
}

/*This function is called when new UDP packet arrived*/
/*It needs to be registered as onreceive callback for UDPAdapter*/
void NetworkDriver::udpReceive(MessageUDP data)
{
    mapReceivedPacketToInternalReceiver(data);
}

/*This is accessor function for UDPAdapter.send()*/
bool NetworkDriver::send(MessageUDP &data)
{
    if (WiFiAdapter::isConnected())
    {
        constexpr size_t MAX_PENDING_PACKETS = 256;
        if (pendingToSendPackets.size() >= MAX_PENDING_PACKETS)
        {
            Serial.println("NetworkDriver: UDP send queue full");
            return false;
        }
        // Logger::log("Sending data via UDP");
        // Logger::log("NetworkDriver:// Queuing UDP packet (MsgId : " + String((int)data.getId()) + ") to host " + data.getIPAddress().toString());
        pendingToSendPackets.push(std::move(data));
        return true;
    }
    else
    {
        Logger::log("No network connection. Sending data failed.");
        Serial.println("NetworkDriver: no network connection");
        return false;
    }
}

bool NetworkDriver::sendBroadcast(MessageUDP &data)
{
    if (!WiFiAdapter::isConnected())
    {
        Serial.println("NetworkDriver: cannot broadcast without WiFi");
        return false;
    }
    const IPAddress address = WiFi.localIP();
    const IPAddress mask = WiFi.subnetMask();
    if (address == IPAddress(0, 0, 0, 0) || mask == IPAddress(0, 0, 0, 0))
    {
        Serial.println("NetworkDriver: cannot broadcast without an IP address and subnet mask");
        return false;
    }
    MessageUDP::IPAddr destination{
        static_cast<uint8_t>(address[0] | static_cast<uint8_t>(~mask[0])),
        static_cast<uint8_t>(address[1] | static_cast<uint8_t>(~mask[1])),
        static_cast<uint8_t>(address[2] | static_cast<uint8_t>(~mask[2])),
        static_cast<uint8_t>(address[3] | static_cast<uint8_t>(~mask[3]))};
    data.setIpAddress(destination);
    return send(data);
}

void NetworkDriver::mapReceivedPacketToInternalReceiver(MessageUDP &packet)
{
    int packetId = packet.getId();

    /* Find the range of packetId */
    for (uint8_t i = 1; i < packetRanges.size(); i++)
    {
        uint8_t nextRangeStart = packetRanges.at(i);
        if (packetId < nextRangeStart)
        {
            /* Call the receiver function */
            packetReceivers.at(i - 1)(packet);
            return;
        }
    }
    Logger::log("Packet out of range received , Id : " + String(packetId));
}
