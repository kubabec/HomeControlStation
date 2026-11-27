#ifndef RUNTIME_NODE_HASH_HPP
#define RUNTIME_NODE_HASH_HPP

#include "devices/device.hpp"

class RuntimeNodeHash
{
    uint16_t value = 0xffff;

public:
    void addByte(uint8_t byte)
    {
        value ^= static_cast<uint16_t>(byte) << 8;
        for (int bit = 0; bit < 8; ++bit)
            value = (value & 0x8000) ? static_cast<uint16_t>((value << 1) ^ 0x1021)
                                     : static_cast<uint16_t>(value << 1);
    }

    void addString(const String& text)
    {
        for (unsigned int i = 0; i < text.length(); ++i) addByte(static_cast<uint8_t>(text.c_str()[i]));
        addByte(0);
    }

    void addDevice(const DeviceDescription& device)
    {
        addByte(device.deviceType);
        for (unsigned int shift = 0; shift < 64; shift += 8)
            addByte(static_cast<uint8_t>(device.macAddress >> shift));
        addByte(device.deviceId);
        addByte(device.roomId);
        addByte(device.isEnabled);
        for (uint8_t byte : device.customBytes) addByte(byte);
        addString(device.deviceName);
    }

    uint16_t get() const { return value; }
};

#endif
