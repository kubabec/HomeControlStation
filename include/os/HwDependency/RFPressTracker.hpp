#ifndef RF_PRESS_TRACKER_HPP
#define RF_PRESS_TRACKER_HPP

#include <stdint.h>

class RFPressTracker
{
    uint32_t button = 0;
    uint32_t started = 0;
    uint32_t lastSeen = 0;
    uint32_t completed = 0;

public:
    static constexpr uint32_t gapMs = 200;
    static constexpr uint32_t cooldownMs = 2000;
    static constexpr uint32_t longPressMs = 600;

    uint64_t advance(uint32_t now)
    {
        if (button == 0 || static_cast<uint32_t>(now - lastSeen) < gapMs) return 0;
        const uint64_t event = static_cast<uint64_t>(button) +
            (static_cast<uint32_t>(lastSeen - started) < longPressMs ? 1 : 2);
        completed = lastSeen + gapMs;
        button = 0;
        return event;
    }

    uint64_t receive(uint32_t code, uint32_t now)
    {
        const uint64_t event = advance(now);
        if (code == 0) return event;
        if (button != 0 && button != code)
        {
            button = 0;
        }
        if (button == 0)
        {
            if (static_cast<uint32_t>(now - completed) < cooldownMs) return event;
            button = code;
            started = now;
        }
        lastSeen = now;
        return event;
    }

    void reset() { button = 0; }
    void suppressUntil(uint32_t now) { button = 0; completed = now; }
};

#endif
