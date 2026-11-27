#pragma once

#include <cstdint>
#include <cstddef>
#include <deque>
#include <vector>

#define SERIAL_8N1 0

class HardwareSerial
{
public:
    void begin(unsigned long, uint32_t, int, int) { running = true; }
    void end() { running = false; }
    int available() const { return static_cast<int>(input.size()); }
    int read() { int value = input.front(); input.pop_front(); return value; }
    size_t write(const uint8_t* bytes, size_t count)
    {
        output.insert(output.end(), bytes, bytes + count);
        return count;
    }
    void feed(const std::vector<uint8_t>& bytes) { input.insert(input.end(), bytes.begin(), bytes.end()); }
    void reset() { input.clear(); output.clear(); running = false; }
    std::deque<uint8_t> input;
    std::vector<uint8_t> output;
    bool running = false;
};

inline HardwareSerial Serial1;
inline HardwareSerial Serial2;
