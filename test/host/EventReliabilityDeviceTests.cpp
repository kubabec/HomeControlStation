#include "TestHarness.hpp"
#include "Arduino.h"
#include "devices/OnOffDevice/OnOffDevice.hpp"
#include "devices/WarmColdLedStrip/WarmColdLedStrip.hpp"
#include "devices/LedWS1228bDeviceType/LedWS1228bDeviceType.hpp"

TEST_CASE("Dimmable devices restore the last nonzero brightness")
{
    ArduinoFake::reset();
    DeviceConfigSlotType cfg;
    cfg.deviceId = 2; cfg.pinNumber = 6;
    cfg.customBytes[0] = 1; cfg.customBytes[1] = 1; cfg.customBytes[3] = 255;
    OnOffDevice dimmer(cfg); dimmer.init();
    dimmer.changeBrightness(60);
    dimmer.off();
    dimmer.on();
    EXPECT_EQ(dimmer.getBrightnessLevelTarget(), 60);
    dimmer.changeBrightness(0);
    dimmer.off();
    dimmer.on();
    EXPECT_EQ(dimmer.getBrightnessLevelTarget(), 60);

    DeviceConfigSlotType warmCfg;
    warmCfg.deviceId = 1; warmCfg.pinNumber = 41;
    warmCfg.customBytes[0] = 1; warmCfg.customBytes[4] = 255;
    warmCfg.customBytes[6] = 255; warmCfg.customBytes[7] = 42;
    WarmColdLedStrip warm(warmCfg, []() {}); warm.init();
    warm.changeBrightness(60);
    warm.changeBrightness(0);
    warm.turnOn();
    EXPECT_EQ(warm.getTargetBrightness(), 60);
}

TEST_CASE("LED strip does not report successful switching before content initialization")
{
    DeviceConfigSlotType cfg;
    cfg.deviceId = 2; cfg.pinNumber = 6;
    uint16_t count = 3;
    std::memcpy(cfg.customBytes, &count, sizeof(count));
    LedWS1228bDeviceType strip(cfg, []() {});
    EXPECT_EQ(strip.service(DEVSERVICE_STATE_SWITCH, ServiceParameters_set1{.a = 1}), SERV_EXECUTION_FAILURE);
}
