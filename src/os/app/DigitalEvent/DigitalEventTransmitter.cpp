#include <os/app/DigitalEvent/DigitalEventTransmitter.hpp>
#include <os/drivers/networkdriver.hpp>
#include <esp_system.h>

/**
 * @file src/os/app/DigitalEvent/DigitalEventTransmitter.cpp
 * @brief Digital event processing for the Home Control Station.
 */


std::queue<DigitalEventTransmitter::PendingEvent> DigitalEventTransmitter::pendingEvents;
uint64_t DigitalEventTransmitter::lastTransmittedId = 0;
String DigitalEventTransmitter::lastTransmittedSource = "";
long long DigitalEventTransmitter::lastTransmittedTime = 0;
bool DigitalEventTransmitter::wasRequestRepeated = false;

uint8_t DigitalEventTransmitter::transmissionIdentifier = 1;
unsigned long DigitalEventTransmitter::nextTransmissionTime = 0;
uint32_t DigitalEventTransmitter::sessionId = 0;
uint32_t DigitalEventTransmitter::eventSequence = 0;
uint8_t DigitalEventTransmitter::v2Attempts = 0;
bool DigitalEventTransmitter::activeV2 = false;
bool DigitalEventTransmitter::masterSupportsV2 = false;
MessageUDP::IPAddr DigitalEventTransmitter::v2MasterIp{0, 0, 0, 0};
MessageUDP::IPAddr DigitalEventTransmitter::activeV2MasterIp{0, 0, 0, 0};
unsigned long DigitalEventTransmitter::lastCapabilityProbe = 0;

namespace
{
constexpr size_t MAX_PENDING_EVENTS = 32;
constexpr unsigned long TRANSMISSION_HANDOFF_DELAY_MS = 50;
constexpr unsigned long CAPABILITY_PROBE_INTERVAL_MS = 15000;
constexpr unsigned long V2_RETRY_INTERVAL_MS = 2000;
constexpr uint8_t V2_MAX_ATTEMPTS = 8;

void reportTransmissionFailure(uint64_t eventId, const char *reason)
{
    String message = "Digital event " + String((unsigned long long)eventId) + ": " + reason;
    Serial.println(message);
    std::any value = DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL);
    if (auto api = std::any_cast<UINotificationsControlAPI>(&value))
    {
        UserInterfaceNotification notification;
        notification.title = "Digital event failure";
        notification.body = message;
        notification.type = UserInterfaceNotification::ERROR;
        if (api->createNotification) api->createNotification(notification);
    }
}
}

void DigitalEventTransmitter::init()
{
    Serial.println("DigitalEventTransmitter init ...");
    sessionId = esp_random();
    if (sessionId == 0) sessionId = 1;
    pendingEvents = {};
    lastTransmittedId = 0;
    lastTransmittedSource = "";
    lastTransmittedTime = 0;
    wasRequestRepeated = false;
    transmissionIdentifier = 1;
    nextTransmissionTime = millis();
    eventSequence = 0;
    masterSupportsV2 = false;
    activeV2 = false;
    lastCapabilityProbe = millis() - CAPABILITY_PROBE_INTERVAL_MS;

    DataContainer::setSignalValue(
        CBK_FIRE_DIGITAL_EVENT,
        std::function<void(uint64_t)>(static_cast<void (*)(uint64_t)>(&DigitalEventTransmitter::fireEvent)));
    DataContainer::setSignalValue(
        CBK_FIRE_DIGITAL_EVENT_WITH_SOURCE,
        std::function<void(uint64_t, const String &)>(
            static_cast<void (*)(uint64_t, const String &)>(&DigitalEventTransmitter::fireEvent)));

    Serial.println("... done");
}

void DigitalEventTransmitter::receiveUdp(MessageUDP &msg)
{
    auto &payload = msg.getPayload();
    if (msg.getId() == DIGITAL_EVENT_CAPABILITY_RESPONSE_MSG_ID && payload.size() == sizeof(sessionId))
    {
        uint32_t echoedSession = 0;
        memcpy(&echoedSession, payload.data(), sizeof(echoedSession));
        const std::any value = DataContainer::getSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR);
        const auto known = std::any_cast<MessageUDP::IPAddr>(&value);
        if (echoedSession == sessionId &&
            (known == nullptr || *known == NETWORK_BROADCAST ||
             *known == MessageUDP::IPAddr{0, 0, 0, 0} || *known == msg.getIPAddress()))
        {
            v2MasterIp = msg.getIPAddress();
            masterSupportsV2 = true;
        }
        return;
    }
    if (msg.getId() == DIGITAL_EVENT_V2_CONFIRMED_MSG_ID && activeV2 &&
        msg.getIPAddress() == activeV2MasterIp && payload.size() == sizeof(uint32_t) * 2)
    {
        uint32_t session = 0, sequence = 0;
        memcpy(&session, payload.data(), sizeof(session));
        memcpy(&sequence, payload.data() + sizeof(session), sizeof(sequence));
        if (session == sessionId && sequence == eventSequence) completeActiveEvent();
        return;
    }
    /* Received UDP Message */
    // Check if we received confirmation that our event was handled
    if (msg.getId() == DIGITAL_EVENT_CONFIRMED_MSG_ID && !activeV2)
    {
        if (payload.size() == sizeof(uint64_t))
        {
            uint64_t triggeredEvent = 0;
            memcpy(&triggeredEvent, &(payload.at(0)), sizeof(triggeredEvent));

            if (lastTransmittedId == triggeredEvent)
            {
                completeActiveEvent();
            }
        }
    }
}

void DigitalEventTransmitter::cyclic()
{
    if (millis() - lastCapabilityProbe >= CAPABILITY_PROBE_INTERVAL_MS) probeCapability();
    if (lastTransmittedId != 0)
    {
        if (activeV2 && millis() - static_cast<unsigned long>(lastTransmittedTime) >= V2_RETRY_INTERVAL_MS)
        {
            if (v2Attempts < V2_MAX_ATTEMPTS) sendActiveEvent();
            else
            {
                reportTransmissionFailure(lastTransmittedId, "no confirmation received");
                masterSupportsV2 = false;
                completeActiveEvent();
            }
        }
        else if (!activeV2 && !wasRequestRepeated && ((millis() - lastTransmittedTime) > 2000))
        {
            sendActiveEvent();
            wasRequestRepeated = true;
        }

        if (!activeV2 && wasRequestRepeated && ((millis() - lastTransmittedTime) > 4000))
        {
            reportTransmissionFailure(lastTransmittedId, "no confirmation received");
            completeActiveEvent();
        }
    }

    startNextEvent();
}

void DigitalEventTransmitter::deinit()
{
}

void DigitalEventTransmitter::fireEvent(uint64_t eventId)
{
    enqueueEvent(eventId, "", false);
}

void DigitalEventTransmitter::fireEvent(uint64_t eventId, const String &source)
{
    enqueueEvent(eventId, source.length() ? source.substring(0, DIGITAL_EVENT_SOURCE_MAX_LENGTH) : "Unknown", true);
}

void DigitalEventTransmitter::enqueueEvent(uint64_t eventId, const String &source, bool sourceAware)
{
    if (eventId == 0)
    {
        reportTransmissionFailure(eventId, "invalid event ID");
        return;
    }
    if (pendingEvents.size() >= MAX_PENDING_EVENTS)
    {
        reportTransmissionFailure(eventId, "pending queue full");
        return;
    }

    pendingEvents.push({eventId, source, sourceAware});
    startNextEvent();
}

void DigitalEventTransmitter::startNextEvent()
{
    if (lastTransmittedId != 0 || pendingEvents.empty() ||
        static_cast<long>(millis() - nextTransmissionTime) < 0)
    {
        return;
    }

    PendingEvent event = pendingEvents.front();
    pendingEvents.pop();
    lastTransmittedId = event.eventId;
    lastTransmittedSource = event.sourceAware ? event.source : "";
    wasRequestRepeated = false;
    const std::any value = DataContainer::getSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR);
    const auto known = std::any_cast<MessageUDP::IPAddr>(&value);
    activeV2 = masterSupportsV2 &&
               (known == nullptr || *known == NETWORK_BROADCAST ||
                *known == MessageUDP::IPAddr{0, 0, 0, 0} || *known == v2MasterIp);
    if (activeV2) activeV2MasterIp = v2MasterIp;
    ++eventSequence;
    if (eventSequence == 0) ++eventSequence;
    v2Attempts = 0;
    sendActiveEvent();
}

void DigitalEventTransmitter::completeActiveEvent()
{
    lastTransmittedId = 0;
    lastTransmittedSource = "";
    lastTransmittedTime = 0;
    wasRequestRepeated = false;
    activeV2 = false;
    transmissionIdentifier++;
    if (transmissionIdentifier == 0) transmissionIdentifier++;
    nextTransmissionTime = millis() + TRANSMISSION_HANDOFF_DELAY_MS;
}

void DigitalEventTransmitter::sendActiveEvent()
{
    if (lastTransmittedId == 0) return;

    uint64_t eventId = lastTransmittedId;
    if (activeV2)
    {
        MessageUDP msg(DIGITAL_EVENT_V2_FIRED_MSG_ID, activeV2MasterIp, 9001);
        msg.pushData(reinterpret_cast<uint8_t *>(&sessionId), sizeof(sessionId));
        msg.pushData(reinterpret_cast<uint8_t *>(&eventSequence), sizeof(eventSequence));
        msg.pushData(reinterpret_cast<uint8_t *>(&eventId), sizeof(eventId));
        if (lastTransmittedSource.length())
            msg.pushData(reinterpret_cast<uint8_t *>(const_cast<char *>(lastTransmittedSource.c_str())),
                         lastTransmittedSource.length());
        NetworkDriver::send(msg);
        ++v2Attempts;
        lastTransmittedTime = millis();
        return;
    }
    std::any localAny{DataContainer::getSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR)};
    MessageUDP::IPAddr destination = NETWORK_BROADCAST;
    bool direct = false;
    if (auto p = std::any_cast<MessageUDP::IPAddr>(&localAny))
    {
        destination = *p;
        direct = !(destination == NETWORK_BROADCAST) && !(destination == MessageUDP::IPAddr{0, 0, 0, 0});
    }
    if (lastTransmittedSource.length())
    {
        MessageUDP msg(DIGITAL_EVENT_FIRED_WITH_SOURCE_MSG_ID, destination, 9001);
        msg.pushData((uint8_t *)&transmissionIdentifier, sizeof(uint8_t));
        msg.pushData((uint8_t *)&eventId, sizeof(uint64_t));
        msg.pushData((uint8_t *)lastTransmittedSource.c_str(), lastTransmittedSource.length());
        if (direct) NetworkDriver::send(msg); else NetworkDriver::sendBroadcast(msg);

        MessageUDP legacyMessage(DIGITAL_EVENT_FIRED_MSG_ID, destination, 9001);
        legacyMessage.pushData((uint8_t *)&transmissionIdentifier, sizeof(uint8_t));
        legacyMessage.pushData((uint8_t *)&eventId, sizeof(uint64_t));
        if (direct) NetworkDriver::send(legacyMessage); else NetworkDriver::sendBroadcast(legacyMessage);
    }
    else
    {
        MessageUDP msg(DIGITAL_EVENT_FIRED_MSG_ID, destination, 9001);
        msg.pushData((uint8_t *)&transmissionIdentifier, sizeof(uint8_t));
        msg.pushData((uint8_t *)&eventId, sizeof(uint64_t));
        if (direct) NetworkDriver::send(msg); else NetworkDriver::sendBroadcast(msg);
    }

    Logger::log("DigitalEventTransmitter:// Firing event ID: " + String((unsigned long long)eventId) +
                " with transmission ID: " + String((int)transmissionIdentifier) +
                " to " + destination.toString());
    lastTransmittedTime = millis();
}

void DigitalEventTransmitter::probeCapability()
{
    const std::any value = DataContainer::getSignalValue(SIG_LAST_KNOWN_MASTER_IP_ADDR);
    const auto known = std::any_cast<MessageUDP::IPAddr>(&value);
    const bool direct = known != nullptr && !(*known == NETWORK_BROADCAST) &&
                        !(*known == MessageUDP::IPAddr{0, 0, 0, 0});
    if (direct && masterSupportsV2 && !(*known == v2MasterIp)) masterSupportsV2 = false;
    MessageUDP probe(DIGITAL_EVENT_CAPABILITY_REQUEST_MSG_ID, direct ? *known : NETWORK_BROADCAST, 9001);
    probe.pushData(reinterpret_cast<uint8_t *>(&sessionId), sizeof(sessionId));
    if (direct) NetworkDriver::send(probe); else NetworkDriver::sendBroadcast(probe);
    lastCapabilityProbe = millis();
}
