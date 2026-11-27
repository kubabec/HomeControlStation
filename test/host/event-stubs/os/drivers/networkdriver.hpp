#pragma once
#include "os/tools/messageUDP.hpp"

static const MessageUDP::IPAddr NETWORK_BROADCAST{192, 168, 1, 255};
class NetworkDriver
{
public:
    static bool send(MessageUDP& message);
    static bool sendBroadcast(MessageUDP& message);
};
