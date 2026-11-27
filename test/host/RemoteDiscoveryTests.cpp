#include "TestHarness.hpp"
#include "Arduino.h"
#include "os/app/remoteControl/remoteControlClient.hpp"
#include "os/app/remoteControl/remotecontrolserver.hpp"

#include <algorithm>

namespace
{
const MessageUDP::IPAddr slaveIp{192, 168, 1, 20};
const MessageUDP::IPAddr masterIp{192, 168, 1, 1};
constexpr uint64_t slaveMac = 123456;
std::vector<MessageUDP> sent;

MessageUDP take(int id)
{
    auto it = std::find_if(sent.begin(), sent.end(), [id](MessageUDP& msg) { return msg.getId() == id; });
    EXPECT_TRUE(it != sent.end());
    MessageUDP result = *it;
    sent.erase(it);
    return result;
}

void initializeClient()
{
    ArduinoFake::reset();
    ArduinoFake::setMillis(100);
    sent.clear();
    DataContainer::setSignalValue(SIG_MAC_ADDRESS, slaveMac);
    DataContainer::setSignalValue(SIG_RUNTIME_NODE_HASH, static_cast<uint16_t>(7));
    DeviceDescription device;
    device.deviceId = 1;
    device.deviceType = type_ONOFFDEVICE;
    device.roomId = 1;
    device.isEnabled = 0;
    device.deviceName = "lamp";
    DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, std::vector<DeviceDescription>{device});
    RemoteControlClient::init();
}

void toClient(MessageUDP msg)
{
    msg.setIpAddress(masterIp);
    RemoteControlClient::receiveUDP(msg);
    RemoteControlClient::cyclic();
}

void toServer(MessageUDP msg)
{
    msg.setIpAddress(slaveIp);
    RemoteControlServer::receiveUDP(msg);
    RemoteControlServer::cyclic();
}
}

bool NetworkDriver::send(MessageUDP& message) { sent.push_back(message); return true; }
bool NetworkDriver::sendBroadcast(MessageUDP& message) { sent.push_back(message); return true; }

TEST_CASE("Slave retries discovery every 500 ms despite unrelated master activity")
{
    initializeClient();
    RemoteControlClient::cyclic();
    EXPECT_EQ(take(DISCOVER_ME_MESSAGE).getPayload().size(), 0u);
    ArduinoFake::advanceMillis(499);
    RemoteControlClient::cyclic();
    EXPECT_TRUE(sent.empty());
    MessageUDP initial(REQUEST_NODE_INITIAL_DATA, masterIp, 9001);
    toClient(initial);
    sent.clear();
    ArduinoFake::advanceMillis(1);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);
}

TEST_CASE("Master completes discovery during startup and repeats lost confirmation")
{
    initializeClient();
    RemoteControlServer::init();
    RemoteControlClient::cyclic();
    toServer(take(DISCOVER_ME_MESSAGE));
    toClient(take(REQUEST_NODE_INITIAL_DATA));
    ArduinoFake::advanceMillis(21);
    RemoteControlClient::cyclic();
    toServer(take(RESPONSE_NODE_INITIAL_DATA));
    toClient(take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE));
    ArduinoFake::advanceMillis(21);
    RemoteControlClient::cyclic();
    toServer(take(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE));
    auto confirmation = take(NODE_DISCOVERY_COMPLETE);
    EXPECT_EQ(confirmation.getPayload().size(), sizeof(slaveMac));

    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    toServer(take(DISCOVER_ME_MESSAGE));
    toClient(take(REQUEST_NODE_INITIAL_DATA));
    ArduinoFake::advanceMillis(21);
    RemoteControlClient::cyclic();
    toServer(take(RESPONSE_NODE_INITIAL_DATA));
    auto repeated = take(NODE_DISCOVERY_COMPLETE);
    auto wrong = repeated;
    wrong.getPayload()[0] ^= 1;
    toClient(wrong);
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);
    auto wrongSource = repeated;
    wrongSource.setIpAddress({192, 168, 1, 2});
    RemoteControlClient::receiveUDP(wrongSource);
    RemoteControlClient::cyclic();
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);
    toClient(repeated);
    sent.clear();
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    EXPECT_TRUE(sent.empty());

    constexpr uint64_t secondMac = 987654;
    NodeInitialData secondNode;
    secondNode.macAddress = secondMac;
    secondNode.nodeHash = 1;
    secondNode.numberOfDevices = 2;
    MessageUDP secondInitial(RESPONSE_NODE_INITIAL_DATA, slaveIp, 9001);
    secondInitial.pushData(reinterpret_cast<uint8_t*>(&secondNode), sizeof(secondNode));
    toServer(secondInitial);
    take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);
    EXPECT_TRUE(std::none_of(sent.begin(), sent.end(), [](MessageUDP& msg) {
        return msg.getId() == NODE_DISCOVERY_COMPLETE;
    }));
    DeviceDescription description;
    description.deviceType = type_ONOFFDEVICE;
    description.macAddress = secondMac;
    description.deviceId = 1;
    description.roomId = 1;
    description.isEnabled = 0;
    description.deviceName = "light";
    std::vector<uint8_t> bytes(description.getSize());
    EXPECT_TRUE(description.toByteArray(bytes.data(), bytes.size()));
    MessageUDP detail(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, slaveIp, 9001);
    detail.pushData(bytes.data(), bytes.size());
    toServer(detail);
    EXPECT_TRUE(std::none_of(sent.begin(), sent.end(), [](MessageUDP& msg) {
        return msg.getId() == NODE_DISCOVERY_COMPLETE;
    }));
    secondNode.nodeHash = 2;
    secondNode.numberOfDevices = 3;
    MessageUDP changedInitial(RESPONSE_NODE_INITIAL_DATA, slaveIp, 9001);
    changedInitial.pushData(reinterpret_cast<uint8_t*>(&secondNode), sizeof(secondNode));
    toServer(changedInitial);
    take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);
    description.deviceId = 2;
    EXPECT_TRUE(description.toByteArray(bytes.data(), bytes.size()));
    MessageUDP detail2(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, slaveIp, 9001);
    detail2.pushData(bytes.data(), bytes.size());
    toServer(detail2);
    toServer(detail2);
    EXPECT_TRUE(std::none_of(sent.begin(), sent.end(), [](MessageUDP& msg) {
        return msg.getId() == NODE_DISCOVERY_COMPLETE;
    }));
    toServer(detail);
    description.deviceId = 3;
    EXPECT_TRUE(description.toByteArray(bytes.data(), bytes.size()));
    MessageUDP detail3(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, slaveIp, 9001);
    detail3.pushData(bytes.data(), bytes.size());
    toServer(detail3);
    take(NODE_DISCOVERY_COMPLETE);

    NodeInitialData emptyNode;
    emptyNode.macAddress = 5555;
    emptyNode.nodeHash = 2;
    emptyNode.numberOfDevices = 0;
    MessageUDP emptyInitial(RESPONSE_NODE_INITIAL_DATA, slaveIp, 9001);
    emptyInitial.pushData(reinterpret_cast<uint8_t*>(&emptyNode), sizeof(emptyNode));
    toServer(emptyInitial);
    auto emptyAck = take(NODE_DISCOVERY_COMPLETE);
    uint64_t confirmed = 0;
    std::memcpy(&confirmed, emptyAck.getPayload().data(), sizeof(confirmed));
    EXPECT_EQ(confirmed, emptyNode.macAddress);

    ArduinoFake::advanceMillis(TIME_TO_ASK_FOR_DISCOVERY + 1);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);

    RemoteControlServer::cyclic();
    RemoteControlServer::cyclic();
    for (int i = 0; i < 20; ++i)
    {
        RcRequest request(1, secondMac, SERVICE_CALL_REQ);
        RemoteControlServer::createRcRequest(request);
    }
    KeepAliveData alive;
    alive.mac = secondMac;
    alive.nodeHash = secondNode.nodeHash;
    for (int i = 0; i < 85; ++i)
    {
        ArduinoFake::advanceMillis(1000);
        if (i % 10 == 0)
        {
            MessageUDP response(RESPONSE_KEEP_ALIVE, slaveIp, 9001);
            response.pushData(reinterpret_cast<uint8_t*>(&alive), sizeof(alive));
            toServer(response);
        }
        else
        {
            RemoteControlServer::cyclic();
        }
    }
    const auto devices = std::any_cast<std::vector<DeviceDescription>>(
        DataContainer::getSignalValue(SIG_RC_DEVICES_INTERNAL_TUNNEL));
    EXPECT_EQ(devices.size(), 3u);
    EXPECT_TRUE(std::all_of(devices.begin(), devices.end(), [](const DeviceDescription& device) {
        return device.macAddress == secondMac;
    }));
    EXPECT_EQ(std::any_cast<std::vector<NetworkNodeInfo>>(
        DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO)).size(), 1u);

    for (int i = 0; i < 200; ++i)
    {
        ArduinoFake::advanceMillis(1001);
        if (i % 10 == 0)
        {
            MessageUDP response(RESPONSE_KEEP_ALIVE, slaveIp, 9001);
            response.pushData(reinterpret_cast<uint8_t*>(&alive), sizeof(alive));
            toServer(response);
        }
        else RemoteControlServer::cyclic();
    }
    MessageUDP keepAlive(RESPONSE_KEEP_ALIVE, slaveIp, 9001);
    keepAlive.pushData(reinterpret_cast<uint8_t*>(&alive), sizeof(alive));
    toServer(keepAlive);
    RcRequest request(1, secondMac, SERVICE_CALL_REQ);
    const uint8_t requestId = RemoteControlServer::createRcRequest(request);
    RemoteControlServer::cyclic();
    ArduinoFake::advanceMillis(79000);
    RcResponse rcResponse(requestId, secondMac, SERVICE_CALL_REQ, POSITIVE_RESP);
    std::vector<uint8_t> responseBytes(rcResponse.getSize());
    EXPECT_TRUE(rcResponse.toByteArray(responseBytes.data(), responseBytes.size()));
    MessageUDP responseMessage(RC_RESPONSE, slaveIp, 9001);
    responseMessage.pushData(responseBytes.data(), responseBytes.size());
    toServer(responseMessage);
    ArduinoFake::advanceMillis(79000);
    RemoteControlServer::cyclic();
    EXPECT_EQ(std::any_cast<std::vector<NetworkNodeInfo>>(
        DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO)).size(), 1u);
    ArduinoFake::advanceMillis(1001);
    RemoteControlServer::cyclic();
    EXPECT_TRUE(std::any_cast<std::vector<NetworkNodeInfo>>(
        DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO)).empty());

    sent.clear();
    ArduinoFake::setMillis(0xfffffff0UL);
    NodeInitialData wrappingNode;
    wrappingNode.macAddress = 7777;
    wrappingNode.nodeHash = 1;
    wrappingNode.numberOfDevices = 0;
    MessageUDP wrappingInitial(RESPONSE_NODE_INITIAL_DATA, slaveIp, 9001);
    wrappingInitial.pushData(reinterpret_cast<uint8_t*>(&wrappingNode), sizeof(wrappingNode));
    toServer(wrappingInitial);
    ArduinoFake::setMillis(30);
    RemoteControlServer::cyclic();
    EXPECT_EQ(std::any_cast<std::vector<NetworkNodeInfo>>(
        DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO)).size(), 1u);
    ArduinoFake::advanceMillis(80000);
    RemoteControlServer::cyclic();
    EXPECT_TRUE(std::any_cast<std::vector<NetworkNodeInfo>>(
        DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO)).empty());
}

TEST_CASE("Legacy master keep-alive completes discovery only after detailed request")
{
    initializeClient();
    RemoteControlClient::cyclic();
    sent.clear();
    MessageUDP keepAlive(REQUEST_KEEP_ALIVE, masterIp, 9001);
    toClient(keepAlive);
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    take(DISCOVER_ME_MESSAGE);
    MessageUDP detailed(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, masterIp, 9001);
    toClient(detailed);
    toClient(keepAlive);
    sent.clear();
    ArduinoFake::advanceMillis(500);
    RemoteControlClient::cyclic();
    EXPECT_TRUE(std::none_of(sent.begin(), sent.end(), [](MessageUDP& msg) {
        return msg.getId() == DISCOVER_ME_MESSAGE;
    }));
}

TEST_CASE("A service response with a new node hash refreshes all remote devices")
{
    initializeClient();
    RemoteControlServer::init();
    constexpr uint64_t mac = 876543;
    NodeInitialData initial;
    initial.macAddress = mac;
    initial.nodeHash = 10;
    initial.numberOfDevices = 2;
    MessageUDP initialMessage(RESPONSE_NODE_INITIAL_DATA, slaveIp, 9001);
    initialMessage.pushData(reinterpret_cast<uint8_t*>(&initial), sizeof(initial));
    toServer(initialMessage);
    take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);

    DeviceDescription light;
    light.deviceType = type_ONOFFDEVICE;
    light.macAddress = mac;
    light.deviceId = 1;
    light.roomId = 1;
    light.isEnabled = 0;
    light.deviceName = "light";
    DeviceDescription presence = light;
    presence.deviceId = 2;
    presence.deviceType = type_HUMAN_PRESENCE_SENSOR;
    presence.isEnabled = 2;
    auto sendDescription = [](DeviceDescription& device) {
        std::vector<uint8_t> bytes(device.getSize());
        EXPECT_TRUE(device.toByteArray(bytes.data(), bytes.size()));
        MessageUDP message(RESPONSE_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE, slaveIp, 9001);
        message.pushData(bytes.data(), bytes.size());
        toServer(message);
    };
    sendDescription(light);
    sendDescription(presence);
    take(NODE_DISCOVERY_COMPLETE);
    sent.clear();

    light.isEnabled = 1;
    RemoteControlServer::updateSlaveInformation(light, 11);
    RemoteControlServer::cyclic();
    take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);
    sendDescription(light);
    light.isEnabled = 0;
    RemoteControlServer::updateSlaveInformation(light, 12);
    sendDescription(presence);
    take(REQUEST_NODE_DETAILED_DATA_FROM_SPECIFIC_SLAVE);
    presence.customBytes[0] = 1;
    sendDescription(light);
    sendDescription(presence);
    const auto devices = std::any_cast<std::vector<DeviceDescription>>(
        DataContainer::getSignalValue(SIG_RC_DEVICES_INTERNAL_TUNNEL));
    const auto found = std::find_if(devices.begin(), devices.end(), [](const DeviceDescription& device) {
        return device.macAddress == mac && device.deviceId == 2;
    });
    EXPECT_TRUE(found != devices.end());
    EXPECT_EQ(found->customBytes[0], 1);
}
