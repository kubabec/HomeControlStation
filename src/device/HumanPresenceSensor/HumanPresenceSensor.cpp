#include "devices/HumanPresenceSensor/HumanPresenceSensor.hpp"
#include "generated/GeneratedEnablingConditions.hpp"
#include <cstring>

namespace
{
constexpr uint32_t COMMAND_TIMEOUT_MS = 1500;
constexpr uint32_t REPORT_TIMEOUT_MS = 10000;
constexpr uint32_t RETRY_MS = 10000;
constexpr uint8_t commandHeader[] = {0xfd, 0xfc, 0xfb, 0xfa};
constexpr uint8_t commandTail[] = {0x04, 0x03, 0x02, 0x01};
constexpr uint8_t reportHeader[] = {0xf4, 0xf3, 0xf2, 0xf1};
constexpr uint8_t reportTail[] = {0xf8, 0xf7, 0xf6, 0xf5};
constexpr uint8_t parameterIds[] = {5, 10, 6, 2, 12, 11};
bool uartInUse[3] = {};

uint16_t read16(const uint8_t* data)
{
    return static_cast<uint16_t>(data[0]) | (static_cast<uint16_t>(data[1]) << 8);
}

bool safePin(uint8_t pin)
{
    return pin == 1 || pin == 2 || (pin >= 4 && pin <= 10);
}
}

HumanPresenceSensor::HumanPresenceSensor(DeviceConfigSlotType cfg, std::function<void(uint8_t)> callback)
    : config(cfg), fireDeviceEvent(callback),
      goneSeconds(read16(&cfg.customBytes[2]))
{
}

HumanPresenceSensor::~HumanPresenceSensor()
{
    if (serial != nullptr)
    {
        serial->end();
        uartInUse[config.customBytes[0]] = false;
    }
}

bool HumanPresenceSensor::isConfigurationValid(const DeviceConfigSlotType& cfg)
{
#ifdef HCS_TARGET_DISPLAY_S3_4INCH
    return false;
#else
    const uint8_t mode = cfg.customBytes[0];
    if (mode > 2 || !safePin(cfg.pinNumber)) return false;
    if (mode == 0) return true;
    return safePin(cfg.customBytes[1]) && cfg.pinNumber != cfg.customBytes[1] &&
           cfg.customBytes[4] <= 15 && cfg.customBytes[5] >= 1 && cfg.customBytes[5] <= 16 &&
           cfg.customBytes[4] < cfg.customBytes[5];
#endif
}

void HumanPresenceSensor::init()
{
    if (!isConfigurationValid(config))
    {
        Logger::log("HumanPresenceSensor: invalid configuration");
        return;
    }
    const uint8_t mode = config.customBytes[0];
    if (mode == 0)
    {
        pinMode(config.pinNumber, INPUT);
        sample(digitalRead(config.pinNumber) == HIGH, static_cast<uint32_t>(millis()));
        return;
    }
    if (uartInUse[mode])
    {
        Logger::log("HumanPresenceSensor: UART already in use");
        return;
    }
    uartInUse[mode] = true;
    serial = mode == 1 ? &Serial1 : &Serial2;
    serial->begin(115200, SERIAL_8N1, config.pinNumber, config.customBytes[1]);
    const uint8_t version[] = {2, 0};
    startCommand(Phase::Enable, 0xff, version, sizeof(version), static_cast<uint32_t>(millis()));
}

void HumanPresenceSensor::sample(bool present, uint32_t now)
{
    rawPresence = present;
    available = true;
    if (!initialized)
    {
        initialized = true;
        occupied = present;
        return;
    }
    if (present)
    {
        counting = false;
        if (!occupied)
        {
            occupied = true;
            if (fireDeviceEvent) fireDeviceEvent(1);
        }
    }
    else if (occupied)
    {
        if (!counting)
        {
            counting = true;
            absentSince = now;
        }
        if (static_cast<uint32_t>(now - absentSince) >= static_cast<uint32_t>(goneSeconds) * 1000u)
        {
            occupied = false;
            counting = false;
            if (fireDeviceEvent) fireDeviceEvent(2);
        }
    }
}

void HumanPresenceSensor::startCommand(Phase next, uint16_t command, const uint8_t* data, uint8_t size, uint32_t now)
{
    uint8_t packet[48] = {};
    const uint16_t length = static_cast<uint16_t>(size) + 2;
    std::memcpy(packet, commandHeader, sizeof(commandHeader));
    packet[4] = static_cast<uint8_t>(length);
    packet[5] = static_cast<uint8_t>(length >> 8);
    packet[6] = static_cast<uint8_t>(command);
    packet[7] = static_cast<uint8_t>(command >> 8);
    if (size != 0) std::memcpy(packet + 8, data, size);
    std::memcpy(packet + 8 + size, commandTail, sizeof(commandTail));
    phase = next;
    phaseAt = now;
    if (serial->write(packet, static_cast<size_t>(size) + 12) != static_cast<size_t>(size) + 12)
        fail("UART write failed", now);
}

void HumanPresenceSensor::fail(const char* reason, uint32_t now)
{
    Logger::log("HumanPresenceSensor: " + String(reason));
    if (serial != nullptr && phase != Phase::Streaming && phase != Phase::Retry && phase != Phase::Disabled)
    {
        const uint8_t exitConfig[] = {0xfd, 0xfc, 0xfb, 0xfa, 2, 0, 0xfe, 0, 4, 3, 2, 1};
        if (serial->write(exitConfig, sizeof(exitConfig)) != sizeof(exitConfig))
            Logger::log("HumanPresenceSensor: failed to exit radar configuration mode");
    }
    available = false;
    counting = false;
    frameSize = 0;
    phase = Phase::Retry;
    phaseAt = now;
}

void HumanPresenceSensor::handleAck(const uint8_t* data, uint16_t size, uint32_t now)
{
    if (size < 4) return;
    uint16_t expected = 0;
    switch (phase)
    {
    case Phase::Enable: expected = 0x1ff; break;
    case Phase::Version: expected = 0x100; break;
    case Phase::Read:
    case Phase::Verify: expected = 0x171; break;
    case Phase::Write: expected = 0x170; break;
    case Phase::End: expected = 0x1fe; break;
    default: return;
    }
    if (read16(data) != expected) return;
    if (read16(data + 2) != 0)
    {
        fail("radar rejected a configuration command", now);
        return;
    }
    if (phase == Phase::Enable)
    {
        startCommand(Phase::Version, 0, nullptr, 0, now);
    }
    else if (phase == Phase::Version)
    {
        if (size < 14 || read16(data + 8) != 1 || read16(data + 10) != 1)
        {
            fail("unsupported or malformed radar firmware version (requires 1.1.x)", now);
            return;
        }
        uint8_t request[12] = {};
        for (size_t i = 0; i < 6; ++i) request[2 * i] = parameterIds[i];
        startCommand(Phase::Read, 0x71, request, sizeof(request), now);
    }
    else if (phase == Phase::Read)
    {
        if (size < 28)
        {
            fail("invalid radar parameter response", now);
            return;
        }
        std::memcpy(params, data + 4, sizeof(params));
        params[0] = config.customBytes[5]; params[1] = params[2] = params[3] = 0;
        params[4] = config.customBytes[4]; params[5] = params[6] = params[7] = 0;
        uint8_t values[36] = {};
        for (size_t i = 0; i < 6; ++i)
        {
            values[i * 6] = parameterIds[i];
            std::memcpy(values + i * 6 + 2, params + i * 4, 4);
        }
        startCommand(Phase::Write, 0x70, values, sizeof(values), now);
    }
    else if (phase == Phase::Write)
    {
        uint8_t request[12] = {};
        for (size_t i = 0; i < 6; ++i) request[2 * i] = parameterIds[i];
        startCommand(Phase::Verify, 0x71, request, sizeof(request), now);
    }
    else if (phase == Phase::Verify)
    {
        if (size < 28 || std::memcmp(data + 4, params, sizeof(params)) != 0)
        {
            fail("radar parameter verification failed", now);
            return;
        }
        startCommand(Phase::End, 0xfe, nullptr, 0, now);
    }
    else
    {
        phase = Phase::Streaming;
        phaseAt = lastReportAt = now;
    }
}

void HumanPresenceSensor::consumeByte(uint8_t value, uint32_t now)
{
    if (frameSize == 0 && value != 0xfd && value != 0xf4 && value != 0x6e) return;
    if (frameSize >= sizeof(frame)) frameSize = 0;
    frame[frameSize++] = value;
    if (frame[0] == 0x6e)
    {
        if (frameSize == 5)
        {
            if (frame[4] == 0x62 && frame[1] <= 3 && phase == Phase::Streaming)
            {
                lastReportAt = now;
                sample(frame[1] >= 2, now);
            }
            frameSize = 0;
        }
        return;
    }
    const bool command = frame[0] == 0xfd;
    const uint8_t* header = command ? commandHeader : reportHeader;
    if (frameSize <= 4 && frame[frameSize - 1] != header[frameSize - 1])
    {
        frameSize = 0;
        consumeByte(value, now);
        return;
    }
    if (frameSize < 6) return;
    const uint16_t payloadSize = read16(frame + 4);
    if (payloadSize == 0 || payloadSize > sizeof(frame) - 10)
    {
        frameSize = 0;
        return;
    }
    const uint16_t total = static_cast<uint16_t>(payloadSize + 10);
    if (frameSize < total) return;
    const uint8_t* tail = command ? commandTail : reportTail;
    if (std::memcmp(frame + 6 + payloadSize, tail, 4) == 0)
    {
        if (command) handleAck(frame + 6, payloadSize, now);
        else if (phase == Phase::Streaming && payloadSize >= 67 && frame[6] <= 3)
        {
            lastReportAt = now;
            sample(frame[6] >= 2, now);
        }
    }
    frameSize = 0;
}

void HumanPresenceSensor::cyclic()
{
    const uint32_t now = static_cast<uint32_t>(millis());
    if (config.customBytes[0] == 0 && initialized)
    {
        sample(digitalRead(config.pinNumber) == HIGH, now);
        return;
    }
    if (serial == nullptr) return;
    for (unsigned int i = 0; i < 256 && serial->available() > 0; ++i)
        consumeByte(static_cast<uint8_t>(serial->read()), now);
    if (phase == Phase::Streaming)
    {
        if (static_cast<uint32_t>(now - lastReportAt) >= REPORT_TIMEOUT_MS)
            fail("radar report timeout", now);
    }
    else if (phase == Phase::Retry)
    {
        if (static_cast<uint32_t>(now - phaseAt) >= RETRY_MS)
        {
            const uint8_t version[] = {2, 0};
            startCommand(Phase::Enable, 0xff, version, sizeof(version), now);
        }
    }
    else if (phase != Phase::Disabled && static_cast<uint32_t>(now - phaseAt) >= COMMAND_TIMEOUT_MS)
        fail("radar command timeout", now);
}

DeviceDescription HumanPresenceSensor::getDeviceDescription()
{
    DeviceDescription description;
    description.deviceType = getDeviceType();
    description.deviceId = config.deviceId;
    description.roomId = config.roomId;
    description.deviceName = config.deviceName;
    description.isEnabled = 2;
    description.customBytes[0] = occupied;
    description.customBytes[1] = rawPresence;
    description.customBytes[2] = available;
    return description;
}

uint8_t HumanPresenceSensor::getDeviceIdentifier() { return config.deviceId; }
uint8_t HumanPresenceSensor::getDeviceType() { return type_HUMAN_PRESENCE_SENSOR; }
uint16_t HumanPresenceSensor::getExtendedMemoryLength() { return 0; }
ServiceRequestErrorCode HumanPresenceSensor::service(DeviceServicesType) { return SERV_NOT_SUPPORTED; }
ServiceRequestErrorCode HumanPresenceSensor::service(DeviceServicesType, ServiceParameters_set1) { return SERV_NOT_SUPPORTED; }
ServiceRequestErrorCode HumanPresenceSensor::service(DeviceServicesType, ServiceParameters_set2) { return SERV_NOT_SUPPORTED; }
ServiceRequestErrorCode HumanPresenceSensor::service(DeviceServicesType serviceType, ServiceParameters_set3 parameters)
{
    if (serviceType != DEVSERVICE_CHECK_ENABLING_CONDITION) return SERV_NOT_SUPPORTED;
    if (!available) return SERV_EXECUTION_FAILURE;
    return GeneratedEnablingConditions::evaluateService(getDeviceDescription(), parameters);
}
