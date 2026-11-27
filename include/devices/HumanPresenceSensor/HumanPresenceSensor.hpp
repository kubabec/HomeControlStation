#ifndef HUMAN_PRESENCE_SENSOR_HPP
#define HUMAN_PRESENCE_SENSOR_HPP

#include "devices/device.hpp"
#include <HardwareSerial.h>
#include <functional>

class HumanPresenceSensor : public Device
{
public:
    HumanPresenceSensor(DeviceConfigSlotType config, std::function<void(uint8_t)> callback);
    ~HumanPresenceSensor() override;
    static bool isConfigurationValid(const DeviceConfigSlotType& config);

    void init() override;
    void cyclic() override;
    DeviceDescription getDeviceDescription() override;
    uint8_t getDeviceIdentifier() override;
    uint8_t getDeviceType() override;
    uint16_t getExtendedMemoryLength() override;
    ServiceRequestErrorCode service(DeviceServicesType) override;
    ServiceRequestErrorCode service(DeviceServicesType, ServiceParameters_set1) override;
    ServiceRequestErrorCode service(DeviceServicesType, ServiceParameters_set2) override;
    ServiceRequestErrorCode service(DeviceServicesType, ServiceParameters_set3) override;

private:
    enum class Phase : uint8_t { Disabled, Enable, Version, Read, Write, Verify, End, Streaming, Retry };
    DeviceConfigSlotType config;
    std::function<void(uint8_t)> fireDeviceEvent;
    HardwareSerial* serial = nullptr;
    Phase phase = Phase::Disabled;
    uint32_t phaseAt = 0;
    uint32_t lastReportAt = 0;
    uint32_t absentSince = 0;
    bool initialized = false;
    bool available = false;
    bool occupied = false;
    bool rawPresence = false;
    bool counting = false;
    uint8_t frame[96] = {};
    uint8_t frameSize = 0;
    uint8_t params[24] = {};
    uint16_t goneSeconds = 0;

    void sample(bool present, uint32_t now);
    void startCommand(Phase next, uint16_t command, const uint8_t* data, uint8_t size, uint32_t now);
    void handleAck(const uint8_t* data, uint16_t size, uint32_t now);
    void consumeByte(uint8_t value, uint32_t now);
    void fail(const char* reason, uint32_t now);
};

#endif
