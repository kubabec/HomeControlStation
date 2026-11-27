#include "TestHarness.hpp"
#include "Arduino.h"
#include "devices/HumanPresenceSensor/HumanPresenceSensor.hpp"
#include "generated/GeneratedDigitalEventTriggers.hpp"

namespace
{
DeviceConfigSlotType presenceConfig(uint8_t mode = 0)
{
    DeviceConfigSlotType cfg;
    cfg.deviceType = type_HUMAN_PRESENCE_SENSOR;
    cfg.isActive = true;
    cfg.deviceId = 1;
    cfg.pinNumber = 4;
    cfg.customBytes[0] = mode;
    cfg.customBytes[1] = 5;
    cfg.customBytes[2] = 2;
    cfg.customBytes[4] = 0;
    cfg.customBytes[5] = 4;
    return cfg;
}

void ack(HumanPresenceSensor& sensor, uint16_t command, const std::vector<uint8_t>& data = {})
{
    const uint16_t size = static_cast<uint16_t>(data.size() + 4);
    std::vector<uint8_t> frame{0xfd, 0xfc, 0xfb, 0xfa, static_cast<uint8_t>(size), 0,
                               static_cast<uint8_t>(command), static_cast<uint8_t>(command >> 8), 0, 0};
    frame.insert(frame.end(), data.begin(), data.end());
    frame.insert(frame.end(), {4, 3, 2, 1});
    Serial1.feed(frame);
    sensor.cyclic();
}

std::vector<uint8_t> radarParams(uint8_t far)
{
    std::vector<uint8_t> values(24, 0);
    values[0] = far;
    values[8] = 10;
    values[12] = 20;
    values[16] = 20;
    values[20] = 5;
    return values;
}

void expectCommand(uint16_t command)
{
    const auto& output = Serial1.output;
    EXPECT_TRUE(output.size() >= 12);
    EXPECT_EQ(output[0], 0xfd);
    EXPECT_EQ(output[6], static_cast<uint8_t>(command));
    EXPECT_EQ(output[7], static_cast<uint8_t>(command >> 8));
    Serial1.output.clear();
}

void configureRadar(HumanPresenceSensor& sensor)
{
    expectCommand(0xff);
    ack(sensor, 0x1ff);
    expectCommand(0);
    ack(sensor, 0x100, {0, 0x80, 0, 0, 1, 0, 1, 0, 1, 0});
    expectCommand(0x71);
    ack(sensor, 0x171, radarParams(8));
    EXPECT_EQ(Serial1.output.size(), 48u);
    EXPECT_EQ(Serial1.output[8], 5);
    EXPECT_EQ(Serial1.output[10], 4);
    EXPECT_EQ(Serial1.output[14], 10);
    EXPECT_EQ(Serial1.output[16], 0);
    EXPECT_EQ(Serial1.output[22], 10);
    expectCommand(0x70);
    ack(sensor, 0x170);
    expectCommand(0x71);
    ack(sensor, 0x171, radarParams(4));
    expectCommand(0xfe);
    ack(sensor, 0x1fe);
}

void report(HumanPresenceSensor& sensor, uint8_t state)
{
    Serial1.feed({0x6e, state, 0, 0, 0x62});
    sensor.cyclic();
}
}

TEST_CASE("HumanPresenceSensor delays and cancels absence without duplicate events")
{
    ArduinoFake::reset();
    ArduinoFake::setDigitalInput(4, LOW);
    std::vector<uint8_t> events;
    HumanPresenceSensor sensor(presenceConfig(), [&](uint8_t id) { events.push_back(id); });
    sensor.init();
    EXPECT_TRUE(events.empty());
    EXPECT_EQ(ArduinoFake::pinModeOf(4), INPUT);
    ArduinoFake::setDigitalInput(4, HIGH); sensor.cyclic(); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u); EXPECT_EQ(events[0], 1);
    ArduinoFake::setDigitalInput(4, LOW); sensor.cyclic();
    ArduinoFake::advanceMillis(1999); sensor.cyclic();
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[0], 1);
    uint8_t result = 0;
    ServiceParameters_set3 p; p.buff = &result; p.size = 1; p.direction = e_OUT_from_DEVICE; p.additionalParam = 1;
    EXPECT_EQ(sensor.service(DEVSERVICE_CHECK_ENABLING_CONDITION, p), SERV_SUCCESS);
    EXPECT_EQ(result, 1);
    ArduinoFake::setDigitalInput(4, HIGH); sensor.cyclic();
    ArduinoFake::advanceMillis(2000); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u);
    ArduinoFake::setDigitalInput(4, LOW); sensor.cyclic();
    ArduinoFake::advanceMillis(1999); sensor.cyclic(); EXPECT_EQ(events.size(), 1u);
    ArduinoFake::advanceMillis(1); sensor.cyclic();
    EXPECT_EQ(events.size(), 2u); EXPECT_EQ(events[1], 2);
    sensor.cyclic(); EXPECT_EQ(events.size(), 2u);
}

TEST_CASE("HumanPresenceSensor samples initial presence silently and handles zero and rollover")
{
    ArduinoFake::reset(); ArduinoFake::setMillis(0xffffff00u);
    ArduinoFake::setDigitalInput(4, HIGH);
    std::vector<uint8_t> events;
    auto cfg = presenceConfig(); cfg.customBytes[2] = 1;
    HumanPresenceSensor sensor(cfg, [&](uint8_t id) { events.push_back(id); });
    sensor.init(); EXPECT_TRUE(events.empty());
    ArduinoFake::setDigitalInput(4, LOW); sensor.cyclic();
    ArduinoFake::setMillis(0x000002e8u); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u); EXPECT_EQ(events[0], 2);

    cfg.customBytes[2] = 0; ArduinoFake::setDigitalInput(4, HIGH);
    HumanPresenceSensor immediate(cfg, [&](uint8_t id) { events.push_back(id); });
    immediate.init(); ArduinoFake::setDigitalInput(4, LOW); immediate.cyclic();
    EXPECT_EQ(events.size(), 2u); EXPECT_EQ(events[1], 2);
}

TEST_CASE("HumanPresenceSensor UART verifies settings and reports offline without false absence")
{
    ArduinoFake::reset(); Serial1.reset();
    std::vector<uint8_t> events;
    HumanPresenceSensor sensor(presenceConfig(1), [&](uint8_t id) { events.push_back(id); });
    sensor.init(); configureRadar(sensor);
    report(sensor, 0);
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 1);
    report(sensor, 2); EXPECT_EQ(events.size(), 1u);
    report(sensor, 0); ArduinoFake::advanceMillis(10000); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u);
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 0);
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[0], 1);
    uint8_t result = 0;
    ServiceParameters_set3 p; p.buff = &result; p.size = 1; p.direction = e_OUT_from_DEVICE; p.additionalParam = 1;
    EXPECT_EQ(sensor.service(DEVSERVICE_CHECK_ENABLING_CONDITION, p), SERV_EXECUTION_FAILURE);
    ArduinoFake::advanceMillis(10000); sensor.cyclic(); configureRadar(sensor);
    report(sensor, 0); ArduinoFake::advanceMillis(1999); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u);
    ArduinoFake::advanceMillis(1); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u);
    report(sensor, 0);
    EXPECT_EQ(events.size(), 2u); EXPECT_EQ(events[1], 2);
}

TEST_CASE("HumanPresenceSensor rejects invalid radar settings and failed readback")
{
    ArduinoFake::reset(); Serial1.reset();
    auto cfg = presenceConfig(1);
    EXPECT_TRUE(HumanPresenceSensor::isConfigurationValid(cfg));
    cfg.customBytes[4] = 4; EXPECT_FALSE(HumanPresenceSensor::isConfigurationValid(cfg));
    cfg.customBytes[4] = 0; cfg.customBytes[1] = cfg.pinNumber;
    EXPECT_FALSE(HumanPresenceSensor::isConfigurationValid(cfg));
    cfg = presenceConfig(1);
    HumanPresenceSensor sensor(cfg, [](uint8_t) {});
    sensor.init();
    ack(sensor, 0x1ff);
    ack(sensor, 0x100, {0, 0x80, 0, 0, 1, 0, 1, 0, 1, 0});
    ack(sensor, 0x171, radarParams(8));
    ack(sensor, 0x170);
    ack(sensor, 0x171, radarParams(8));
    report(sensor, 2);
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 0);
}

TEST_CASE("HumanPresenceSensor rejects oversized frames and unsupported firmware")
{
    ArduinoFake::reset(); Serial1.reset();
    HumanPresenceSensor sensor(presenceConfig(1), [](uint8_t) {});
    sensor.init();
    Serial1.feed({0xfd, 0xfc, 0xfb, 0xfa, 0xff, 0xff, 0, 0, 0});
    sensor.cyclic();
    ack(sensor, 0x1ff);
    ack(sensor, 0x100, {0, 0x80, 0, 0, 2, 0, 0, 0, 0, 0});
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 0);
    report(sensor, 2);
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 0);
}

TEST_CASE("HumanPresenceSensor claims and releases hardware UARTs")
{
    ArduinoFake::reset(); Serial1.reset(); Serial2.reset();
    {
        HumanPresenceSensor first(presenceConfig(1), [](uint8_t) {});
        HumanPresenceSensor duplicate(presenceConfig(1), [](uint8_t) {});
        HumanPresenceSensor other(presenceConfig(2), [](uint8_t) {});
        first.init();
        const auto written = Serial1.output.size();
        duplicate.init();
        EXPECT_EQ(Serial1.output.size(), written);
        other.init();
        EXPECT_TRUE(Serial2.running);
        EXPECT_EQ(duplicate.getDeviceDescription().customBytes[2], 0);
    }
    EXPECT_FALSE(Serial1.running); EXPECT_FALSE(Serial2.running);
    HumanPresenceSensor replacement(presenceConfig(1), [](uint8_t) {});
    replacement.init(); EXPECT_TRUE(Serial1.running);
}

TEST_CASE("HumanPresenceSensor accepts fragmented standard reports and rejects bad frames")
{
    ArduinoFake::reset(); Serial1.reset();
    std::vector<uint8_t> events;
    HumanPresenceSensor sensor(presenceConfig(1), [&](uint8_t id) { events.push_back(id); });
    sensor.init(); configureRadar(sensor);
    std::vector<uint8_t> frame{0xf4, 0xf3, 0xf2, 0xf1, 67, 0, 0, 0, 0};
    frame.resize(73, 0);
    frame.insert(frame.end(), {0xf8, 0xf7, 0xf6, 0xf5});
    Serial1.feed({frame.begin(), frame.begin() + 4}); sensor.cyclic();
    Serial1.feed({frame.begin() + 4, frame.end()}); sensor.cyclic();
    EXPECT_EQ(sensor.getDeviceDescription().customBytes[2], 1);
    frame[6] = 3;
    frame.back() = 0;
    Serial1.feed(frame); sensor.cyclic();
    EXPECT_TRUE(events.empty());
    frame.back() = 0xf5;
    Serial1.feed(frame); sensor.cyclic();
    EXPECT_EQ(events.size(), 1u); EXPECT_EQ(events[0], 1);
}

TEST_CASE("HumanPresenceSensor trigger IDs bind stable distinct event identities")
{
    ArduinoFake::reset(); ArduinoFake::setDigitalInput(4, LOW);
    std::vector<uint64_t> ids;
    std::vector<String> sources;
    auto callback = GeneratedDigitalEventTriggers::bind(
        type_HUMAN_PRESENCE_SENSOR, 1, "Office", []() { return uint64_t{0x1234}; },
        [&](uint64_t id, const String& source) { ids.push_back(id); sources.push_back(source); });
    auto cfg = presenceConfig(); cfg.customBytes[2] = 0;
    HumanPresenceSensor sensor(cfg, callback);
    sensor.init();
    ArduinoFake::setDigitalInput(4, HIGH); sensor.cyclic();
    ArduinoFake::setDigitalInput(4, LOW); sensor.cyclic();
    EXPECT_EQ(ids.size(), 2u);
    EXPECT_EQ(ids[0], GeneratedDigitalEventTriggers::makeEventId(0x1234, type_HUMAN_PRESENCE_SENSOR, 1, 1));
    EXPECT_EQ(ids[1], GeneratedDigitalEventTriggers::makeEventId(0x1234, type_HUMAN_PRESENCE_SENSOR, 1, 2));
    EXPECT_TRUE(ids[0] != ids[1]);
    EXPECT_TRUE(ids[0] != GeneratedDigitalEventTriggers::makeEventId(0x1234, type_HUMAN_PRESENCE_SENSOR, 2, 1));
    EXPECT_TRUE(sources[0] == String("Office"));
}
