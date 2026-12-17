#include "TestHarness.hpp"
#include "Arduino.h"
#include "os/app/DigitalEvent/DigitalEventReceiver.hpp"
#include "os/app/DigitalEvent/DigitalEventTransmitter.hpp"
#include "os/drivers/networkdriver.hpp"

#include <array>
#include <cstring>

namespace
{
std::array<uint8_t, 300> mappings;
std::vector<uint8_t> calls;
int busyDevice = -1;
int failedDevice = -1;
int pendingDevice = -1;
int pendingCalls = 0;
int acknowledgements = 0;
int conditionCalls = 0;
uint8_t* conditionBuffer = nullptr;
const void* serviceOwner = nullptr;
bool conditional = false;
std::vector<MessageUDP> sentPackets;

void setup(const std::vector<std::pair<uint64_t, DigitalEvent::Event>>& records, bool withCondition = false)
{
    ArduinoFake::reset();
    calls.clear();
    busyDevice = failedDevice = pendingDevice = -1;
    pendingCalls = 0;
    acknowledgements = 0;
    conditionCalls = 0;
    conditionBuffer = nullptr;
    serviceOwner = nullptr;
    conditional = withCondition;
    sentPackets.clear();
    mappings.fill(0);
    mappings[0] = 0xcd;
    mappings[1] = static_cast<uint8_t>(records.size());
    size_t offset = 2;
    for (const auto& record : records)
    {
        std::memcpy(mappings.data() + offset, &record.first, sizeof(record.first));
        offset += sizeof(record.first);
        std::memcpy(mappings.data() + offset, &record.second, sizeof(record.second));
        offset += sizeof(record.second);
    }
    DataContainer::setSignalValue(CBK_GET_NVM_DATABLOCK,
        std::function<bool(PersistentDatablockID, uint8_t*)>([](PersistentDatablockID block, uint8_t* data) {
            std::memset(data, 0, PERSISTENT_DATABLOCK_SIZE);
            if (block >= e_BLOCK_DIGITAL_EVENT_1 && block <= e_BLOCK_DIGITAL_EVENT_6)
                std::memcpy(data, mappings.data() + (block - e_BLOCK_DIGITAL_EVENT_1) * PERSISTENT_DATABLOCK_SIZE,
                            PERSISTENT_DATABLOCK_SIZE);
            if (conditional && block == e_BLOCK_ENABLING_CONDITIONS_1)
            {
                DigitalEvent::EnablingCondition condition{1, 3, 1};
                data[0] = 0xcd;
                data[1] = 1;
                std::memcpy(data + 2, &condition, sizeof(condition));
            }
            if (conditional && block == e_BLOCK_DIGITAL_EVENT_CONDITIONS_1)
            {
                DigitalEvent::MappingConditions assignment{1, {1, 0, 0}};
                data[0] = 0xcd;
                data[1] = 1;
                std::memcpy(data + 2, &assignment, sizeof(assignment));
            }
            return true;
        }));
    std::vector<DeviceDescription> devices;
    for (uint8_t id = 1; id <= 4; ++id)
    {
        DeviceDescription device;
        device.deviceId = id;
        device.deviceType = type_ONOFFDEVICE;
        device.isEnabled = 0;
        devices.push_back(device);
    }
    DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, devices);
    DataContainer::setSignalValue(SIG_REMOTE_COLLECTION, devices);
    DeviceServicesAPI api{};
    api.serviceCall_set1 = [](uint8_t id, DeviceServicesType, ServiceParameters_set1 params) {
        calls.push_back(id);
        if (id == busyDevice) return SERV_BUSY;
        if (id == failedDevice) return SERV_EXECUTION_FAILURE;
        if (id == pendingDevice && pendingCalls++ == 0) return SERV_PENDING;
        auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
        for (auto& device : devices) if (device.deviceId == id) device.isEnabled = params.a;
        DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, devices);
        return SERV_SUCCESS;
    };
    api.serviceCall_set3 = [](uint8_t, DeviceServicesType, ServiceParameters_set3 params) {
        if (conditionCalls++ == 0) { conditionBuffer = params.buff; return SERV_PENDING; }
        EXPECT_TRUE(params.buff == conditionBuffer);
        *params.buff = 1;
        return SERV_SUCCESS;
    };
    api.serviceCall_set1_owned = [service = api.serviceCall_set1](
        uint8_t id, DeviceServicesType type, ServiceParameters_set1 params, const void* owner) {
        EXPECT_TRUE(owner != nullptr);
        if (id == pendingDevice)
        {
            if (serviceOwner != nullptr) EXPECT_TRUE(serviceOwner == owner);
            serviceOwner = owner;
        }
        return service(id, type, params);
    };
    DataContainer::setSignalValue(SIG_DEVICE_SERVICES, api);
    DataContainer::setSignalValue(SIG_REMOTE_DEVICE_SERVICES, api);
    DataContainer::setSignalValue(SIG_LOCAL_DEVICE_SERVICES, api);
    DigitalEventReceiver::init();
}
}

bool NetworkDriver::send(MessageUDP& message) { ++acknowledgements; sentPackets.push_back(message); return true; }
bool NetworkDriver::sendBroadcast(MessageUDP& message) { sentPackets.push_back(message); return true; }

TEST_CASE("Digital event timestamps use the current time callback when available")
{
    setup({});
    DataContainer::setSignalValue(CBK_GET_CURRENT_TIME, std::function<RtcTime()>{[] {
        return RtcTime{.sec = 56, .min = 34, .hour = 12, .mday = 5, .mon = 4, .year = 2026};
    }});
    DigitalEventReceiver::fireEvent(42);
    auto latest = std::any_cast<DigitalEventOccurrence>(DataContainer::getSignalValue(SIG_LAST_DIGITAL_EVENT));
    EXPECT_EQ(latest.time, String("2026.04.05 12:34:56"));

    DataContainer::setSignalValue(CBK_GET_CURRENT_TIME, std::any{});
    DigitalEventReceiver::fireEvent(43);
    latest = std::any_cast<DigitalEventOccurrence>(DataContainer::getSignalValue(SIG_LAST_DIGITAL_EVENT));
    EXPECT_EQ(latest.eventId, uint64_t(43));
    EXPECT_EQ(latest.time, String(""));
}

TEST_CASE("Digital event staging callback writes mappings and conditions to the NVM mirror")
{
    setup({{42, {1, 1, 21}}}, true);
    std::array<uint8_t, e_NUMBER_OF_PERSISTENT_BLOCKS> recordCounts{};
    DataContainer::setSignalValue(CBK_SET_NVM_DATABLOCK,
        std::function<bool(PersistentDatablockID, uint8_t*)>{[&recordCounts](PersistentDatablockID block, uint8_t *data) {
            recordCounts[block] = data[1];
            return true;
        }});
    const auto stageConfig = std::any_cast<std::function<void()>>(DataContainer::getSignalValue(CBK_STAGE_DIGITAL_EVENT_CONFIG));
    stageConfig();
    DataContainer::setSignalValue(CBK_SET_NVM_DATABLOCK, std::any{});

    EXPECT_EQ(recordCounts[e_BLOCK_DIGITAL_EVENT_1], uint8_t(1));
    EXPECT_EQ(recordCounts[e_BLOCK_ENABLING_CONDITIONS_1], uint8_t(1));
    EXPECT_EQ(recordCounts[e_BLOCK_DIGITAL_EVENT_CONDITIONS_1], uint8_t(1));
}

TEST_CASE("Digital event dispatch bypasses busy devices without losing local actions")
{
    setup({{42, {1, 1, 21}}, {42, {2, 2, 21}}, {42, {3, 3, 21}}, {42, {4, 4, 21}}});
    busyDevice = 1;
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 4u);
    const auto& history = DigitalEventReceiver::getActionHistory();
    EXPECT_TRUE(history[0].state == String("busy"));
    EXPECT_TRUE(history[1].state == String("success"));
    EXPECT_TRUE(history[2].state == String("success"));
    EXPECT_TRUE(history[3].state == String("success"));
    busyDevice = -1;
    DigitalEventReceiver::cyclic();
    EXPECT_TRUE(history[0].state == String("success"));
}

TEST_CASE("Digital event actions preserve device order and evaluate toggles at execution")
{
    setup({{42, {1, 1, 21}}, {42, {2, 1, 23}}});
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 1u);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 2u);
    const auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    EXPECT_EQ(devices[0].isEnabled, 0);
}

TEST_CASE("Warm cold strip digital event toggles in both directions")
{
    setup({{42, {1, 1, 87}}});
    auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    devices[0].deviceType = type_WARMCOLDLEDSTRIP;
    DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, devices);
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    EXPECT_EQ(devices[0].isEnabled, 1);
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    EXPECT_EQ(devices[0].isEnabled, 0);
}

TEST_CASE("Digital event failure is recorded and does not stop other devices")
{
    setup({{42, {1, 1, 21}}, {42, {2, 2, 21}}});
    failedDevice = 1;
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    const auto& history = DigitalEventReceiver::getActionHistory();
    EXPECT_TRUE(history[0].state == String("failed"));
    EXPECT_EQ(history[0].result, SERV_EXECUTION_FAILURE);
    EXPECT_TRUE(history[1].state == String("success"));
}

TEST_CASE("Busy actions time out without blocking later actions for the same device")
{
    setup({{42, {1, 1, 21}}, {42, {2, 1, 22}}, {42, {3, 2, 21}}});
    busyDevice = 1;
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    ArduinoFake::advanceMillis(30000);
    DigitalEventReceiver::cyclic();
    const auto& history = DigitalEventReceiver::getActionHistory();
    EXPECT_TRUE(history[0].state == String("busy timeout"));
    EXPECT_TRUE(history[2].state == String("success"));
    busyDevice = -1;
    DigitalEventReceiver::cyclic();
    EXPECT_TRUE(history[1].state == String("success"));
}

TEST_CASE("Pending actions do not prevent an independent device from executing")
{
    setup({{42, {1, 1, 21}}, {42, {2, 2, 21}}});
    pendingDevice = 1;
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    const auto& history = DigitalEventReceiver::getActionHistory();
    EXPECT_TRUE(history[0].state == String("pending"));
    EXPECT_TRUE(history[1].state == String("success"));
    DigitalEventReceiver::cyclic();
    EXPECT_TRUE(history[0].state == String("success"));
}

TEST_CASE("A pending remote action is consumed even if its device disappears")
{
    setup({{42, {1, 1, 21}}});
    pendingDevice = 1;
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, std::vector<DeviceDescription>{});
    DataContainer::setSignalValue(SIG_REMOTE_COLLECTION, std::vector<DeviceDescription>{});
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 2u);
    EXPECT_TRUE(DigitalEventReceiver::getActionHistory()[0].state == String("success"));
}

TEST_CASE("Pending conditions preserve device ordering and survive a disappearing condition device")
{
    setup({{42, {1, 1, 21}}, {42, {2, 1, 22}}, {42, {3, 2, 21}}}, true);
    DigitalEventReceiver::fireEvent(42);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(conditionCalls, 1);
    EXPECT_EQ(calls.size(), 1u);
    EXPECT_EQ(calls[0], 2);
    auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    devices.erase(devices.begin() + 2);
    DataContainer::setSignalValue(SIG_DEVICE_COLLECTION, devices);
    DataContainer::setSignalValue(SIG_REMOTE_COLLECTION, devices);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(conditionCalls, 2);
    EXPECT_EQ(calls.size(), 1u);
    DigitalEventReceiver::cyclic();
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 3u);
    EXPECT_EQ(calls[1], 1);
    EXPECT_EQ(calls[2], 1);
}

TEST_CASE("Digital event admission acknowledges duplicates but not a full queue")
{
    setup({});
    MessageUDP message(DIGITAL_EVENT_FIRED_MSG_ID, {192, 168, 1, 20}, 9001);
    uint8_t transmission = 1;
    uint64_t event = 42;
    message.pushData(transmission);
    message.pushData(reinterpret_cast<uint8_t*>(&event), sizeof(event));
    DigitalEventReceiver::receiveUDP(message);
    DigitalEventReceiver::receiveUDP(message);
    EXPECT_EQ(acknowledgements, 2);
    for (int i = 0; i < 31; ++i) DigitalEventReceiver::fireEvent(42);
    MessageUDP next(DIGITAL_EVENT_FIRED_MSG_ID, {192, 168, 1, 20}, 9001);
    next.pushData(static_cast<uint8_t>(2));
    next.pushData(reinterpret_cast<uint8_t*>(&event), sizeof(event));
    DigitalEventReceiver::receiveUDP(next);
    EXPECT_EQ(acknowledgements, 2);
    DigitalEventReceiver::cyclic();
    DigitalEventReceiver::receiveUDP(next);
    EXPECT_EQ(acknowledgements, 3);
}

TEST_CASE("Legacy source-aware and fallback packets produce one occurrence")
{
    setup({{42, {1, 1, 21}}});
    MessageUDP sourced(DIGITAL_EVENT_FIRED_WITH_SOURCE_MSG_ID, {192, 168, 1, 20}, 9001);
    uint8_t transmission = 1;
    uint64_t event = 42;
    sourced.pushData(transmission);
    sourced.pushData(reinterpret_cast<uint8_t*>(&event), sizeof(event));
    char source[] = "button";
    sourced.pushData(reinterpret_cast<uint8_t*>(source), sizeof(source) - 1);
    MessageUDP legacy(DIGITAL_EVENT_FIRED_MSG_ID, {192, 168, 1, 20}, 9001);
    legacy.pushData(transmission);
    legacy.pushData(reinterpret_cast<uint8_t*>(&event), sizeof(event));
    DigitalEventReceiver::receiveUDP(sourced);
    DigitalEventReceiver::receiveUDP(legacy);
    EXPECT_EQ(acknowledgements, 2);
    DigitalEventReceiver::cyclic();
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 1u);
}

TEST_CASE("Legacy event packets remain unchanged without capability response")
{
    setup({});
    DataContainer::setSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR, MessageUDP::IPAddr{192, 168, 1, 1});
    DigitalEventTransmitter::init();
    DigitalEventTransmitter::fireEvent(42, "button");
    EXPECT_EQ(sentPackets.size(), 2u);
    EXPECT_EQ(sentPackets[0].getId(), DIGITAL_EVENT_FIRED_WITH_SOURCE_MSG_ID);
    EXPECT_EQ(sentPackets[1].getId(), DIGITAL_EVENT_FIRED_MSG_ID);
    EXPECT_EQ(sentPackets[0].getPayload().size(), 15u);
    EXPECT_EQ(sentPackets[1].getPayload().size(), 9u);
    EXPECT_EQ(sentPackets[0].getPayload()[0], sentPackets[1].getPayload()[0]);
    uint64_t event = 0;
    std::memcpy(&event, sentPackets[1].getPayload().data() + 1, sizeof(event));
    EXPECT_EQ(event, 42u);
}

TEST_CASE("Negotiated events retry the same occurrence and accept only matching acknowledgements")
{
    setup({{42, {1, 1, 21}}});
    const MessageUDP::IPAddr master{192, 168, 1, 1};
    const MessageUDP::IPAddr slave{192, 168, 1, 20};
    DataContainer::setSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR, master);
    DigitalEventTransmitter::init();
    DigitalEventTransmitter::cyclic();
    EXPECT_EQ(sentPackets.size(), 1u);
    auto probe = sentPackets.back();
    EXPECT_EQ(probe.getId(), DIGITAL_EVENT_CAPABILITY_REQUEST_MSG_ID);
    probe.setIpAddress(slave);
    DigitalEventReceiver::receiveUDP(probe);
    auto response = sentPackets.back();
    EXPECT_EQ(response.getId(), DIGITAL_EVENT_CAPABILITY_RESPONSE_MSG_ID);
    response.setIpAddress(master);
    DigitalEventTransmitter::receiveUdp(response);
    sentPackets.clear();

    DigitalEventTransmitter::fireEvent(42, "button");
    EXPECT_EQ(sentPackets.size(), 1u);
    auto event = sentPackets.back();
    EXPECT_EQ(event.getId(), DIGITAL_EVENT_V2_FIRED_MSG_ID);
    EXPECT_EQ(event.getPayload().size(), 22u);
    event.setIpAddress(slave);
    DigitalEventReceiver::receiveUDP(event);
    auto ack = sentPackets.back();
    EXPECT_EQ(ack.getId(), DIGITAL_EVENT_V2_CONFIRMED_MSG_ID);
    DigitalEventReceiver::receiveUDP(event);
    DigitalEventReceiver::cyclic();
    EXPECT_EQ(calls.size(), 1u);

    ack.setIpAddress(master);
    auto wrongAck = ack;
    wrongAck.getPayload()[4] ^= 1;
    DigitalEventTransmitter::receiveUdp(wrongAck);
    auto wrongSender = ack;
    wrongSender.setIpAddress(slave);
    DigitalEventTransmitter::receiveUdp(wrongSender);
    sentPackets.clear();
    ArduinoFake::advanceMillis(2000);
    DigitalEventTransmitter::cyclic();
    EXPECT_EQ(sentPackets.size(), 1u);
    EXPECT_TRUE(sentPackets[0].getPayload() == event.getPayload());
    DigitalEventTransmitter::receiveUdp(ack);
    sentPackets.clear();
    ArduinoFake::advanceMillis(2000);
    DigitalEventTransmitter::cyclic();
    EXPECT_EQ(sentPackets.size(), 0u);
}

TEST_CASE("Negotiated event is acknowledged only after admission")
{
    setup({});
    for (int i = 0; i < 32; ++i) DigitalEventReceiver::fireEvent(42);
    MessageUDP event(DIGITAL_EVENT_V2_FIRED_MSG_ID, {192, 168, 1, 20}, 9001);
    uint32_t session = 1, sequence = 2;
    uint64_t id = 42;
    event.pushData(reinterpret_cast<uint8_t*>(&session), sizeof(session));
    event.pushData(reinterpret_cast<uint8_t*>(&sequence), sizeof(sequence));
    event.pushData(reinterpret_cast<uint8_t*>(&id), sizeof(id));
    DigitalEventReceiver::receiveUDP(event);
    EXPECT_EQ(sentPackets.size(), 0u);
    DigitalEventReceiver::cyclic();
    DigitalEventReceiver::receiveUDP(event);
    EXPECT_EQ(sentPackets.size(), 1u);
    EXPECT_EQ(sentPackets[0].getId(), DIGITAL_EVENT_V2_CONFIRMED_MSG_ID);
}

TEST_CASE("Negotiated events exhaust retries without accepting a legacy acknowledgement")
{
    setup({});
    MessageUDP::IPAddr master{192, 168, 1, 1};
    DataContainer::setSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR, master);
    DigitalEventTransmitter::init();
    DigitalEventTransmitter::cyclic();
    MessageUDP capability(DIGITAL_EVENT_CAPABILITY_RESPONSE_MSG_ID, master, 9001);
    capability.pushData(sentPackets[0].getPayload().data(), sentPackets[0].getPayload().size());
    DigitalEventTransmitter::receiveUdp(capability);
    sentPackets.clear();
    DigitalEventTransmitter::fireEvent(42);
    MessageUDP legacyAck(DIGITAL_EVENT_CONFIRMED_MSG_ID, master, 9001);
    uint64_t id = 42;
    legacyAck.pushData(reinterpret_cast<uint8_t*>(&id), sizeof(id));
    DigitalEventTransmitter::receiveUdp(legacyAck);
    for (int i = 0; i < 8; ++i)
    {
        ArduinoFake::advanceMillis(2000);
        DigitalEventTransmitter::cyclic();
    }
    size_t v2Count = 0;
    for (auto& packet : sentPackets) if (packet.getId() == DIGITAL_EVENT_V2_FIRED_MSG_ID) ++v2Count;
    EXPECT_EQ(v2Count, 8u);
    sentPackets.clear();
    ArduinoFake::advanceMillis(50);
    DigitalEventTransmitter::fireEvent(43);
    EXPECT_EQ(sentPackets.size(), 1u);
    EXPECT_EQ(sentPackets[0].getId(), DIGITAL_EVENT_FIRED_MSG_ID);
}
