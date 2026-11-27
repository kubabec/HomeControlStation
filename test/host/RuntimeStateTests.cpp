#include "TestHarness.hpp"
#include "os/HwDependency/RFPressTracker.hpp"
#include "os/tools/RuntimeNodeHash.hpp"

TEST_CASE("Node hash distinguishes presence and availability byte transitions")
{
    DeviceDescription device;
    device.deviceType = type_HUMAN_PRESENCE_SENSOR;
    device.isEnabled = 2;
    device.customBytes[0] = 1;
    device.customBytes[2] = 0;
    RuntimeNodeHash before;
    before.addDevice(device);
    device.customBytes[0] = 0;
    device.customBytes[2] = 1;
    RuntimeNodeHash after;
    after.addDevice(device);
    EXPECT_TRUE(before.get() != after.get());
    device.customBytes[0] = 1;
    RuntimeNodeHash occupied;
    occupied.addDevice(device);
    EXPECT_TRUE(after.get() != occupied.get());
}

TEST_CASE("RF press tracker uses reception times across delayed main-loop processing")
{
    RFPressTracker tracker;
    EXPECT_EQ(tracker.receive(100, 2000), 0u);
    EXPECT_EQ(tracker.receive(100, 2100), 0u);
    EXPECT_EQ(tracker.advance(2299), 0u);
    EXPECT_EQ(tracker.advance(2300), 101u);
    EXPECT_EQ(tracker.receive(100, 4000), 0u);
    EXPECT_EQ(tracker.receive(100, 4300), 0u);
    for (uint32_t t = 4400; t <= 5000; t += 100) tracker.receive(100, t);
    EXPECT_EQ(tracker.advance(5200), 102u);
    EXPECT_EQ(tracker.advance(6000), 0u);
}

TEST_CASE("RF press tracker handles gaps, different buttons and clock rollover")
{
    RFPressTracker tracker;
    tracker.suppressUntil(0xfffff000u);
    tracker.receive(10, 0xffffff00u);
    tracker.receive(10, 0xffffff80u);
    EXPECT_EQ(tracker.advance(0x00000047u), 0u);
    EXPECT_EQ(tracker.advance(0x00000048u), 11u);
    tracker.receive(10, 0x00000818u);
    tracker.receive(20, 0x00000850u);
    EXPECT_EQ(tracker.advance(0x00000918u), 21u);
}
