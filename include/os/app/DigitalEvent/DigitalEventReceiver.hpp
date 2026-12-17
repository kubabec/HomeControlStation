#ifndef DIGITAL_Event_RECEIVER_H
#define DIGITAL_Event_RECEIVER_H
#include <Arduino.h>
#include <os/datacontainer/DataContainer.hpp>
#include <os/app/DigitalEvent/DigitalEventDefinitions.hpp>
#include <vector>
#include <queue>
#include <list>
/**
 * @struct ServiceCallData
 * @brief Captures a device action that should be triggered when a digital event is received.
 */

struct DigitalEventActionStatus
{
    uint32_t sequence = 0;
    uint64_t eventId = 0;
    uint8_t mappingId = 0;
    uint32_t deviceId = 0;
    String time;
    String state;
    int result = -1;
};

struct PendingDigitalEventAction
{
    DigitalEvent::Event action{};
    uint32_t sequence = 0;
    uint8_t conditionIds[DigitalEvent::MAX_CONDITIONS_PER_MAPPING] = {0};
    uint8_t conditionIndex = 0;
    uint8_t result = 0;
    uint32_t activeDeviceId = 0;
    uint8_t activePredicateId = 0;
    bool requestPending = false;
    bool servicePending = false;
    bool requestRemote = false;
    bool serviceRemote = false;
    bool unavailableReported = false;
    bool busy = false;
    unsigned long busySince = 0;
    DeviceServicesType serviceType = DEVSERVICE_INVALID;
    ServiceParameters_set1 parameters{};
};
/**
 * @class DigitalEventReceiver
 * @brief Receives digital-event packets, maps them to actions, and dispatches the matching service calls.
 */

class DigitalEventReceiver
{
    /**
     * Mapping between event IDs and their associated digital-action payloads.
     */
    static std::vector<std::pair<uint64_t, DigitalEvent::Event>> digitalEventsMapping;

    /** Reusable device-backed conditions configured by the user. */
    static std::vector<DigitalEvent::EnablingCondition> enablingConditions;

    /** Up to three condition IDs assigned to each mapping ID. */
    static std::vector<DigitalEvent::MappingConditions> mappingConditions;

    /**
     * Queue of event IDs waiting to be processed.
     */
    static std::queue<DigitalEventOccurrence> eventsQueue;

    /** Last ten unmapped event occurrences from the current power cycle. */
    static std::vector<DigitalEventOccurrence> unmappedEvents;

    /**
     * Queue of executable service calls produced by the processed events.
     */
    static std::list<PendingDigitalEventAction> pendingActions;
    static PendingDigitalEventAction *conditionOwner;
    static std::vector<DigitalEventActionStatus> actionHistory;
    static uint32_t actionSequence;

    /** Latest transmission byte observed for each remote IPv4 sender. */
    static std::vector<std::pair<uint32_t, uint8_t>> receivedTransmissionIds;
    struct V2Transmission
    {
        uint32_t sender;
        uint32_t session;
        uint32_t sequence;
    };
    static std::vector<V2Transmission> receivedV2Transmissions;

    static void stageConfigurationForSave();

public:
    /**
     * Initializes the digital-event receiver and registers its input handling.
     */
    static void init();

    /**
     * Runs the periodic event-processing loop.
     */
    static void cyclic();

    /**
     * Releases runtime state used by the digital-event receiver.
     */
    static void deinit();

    /**
     * Receives and queues a UDP message carrying an incoming digital event.
     * @param msg UDP packet describing the digital event.
     */
    static void receiveUDP(MessageUDP &msg);

    /**
     * Updates the event mapping from a JSON definition payload.
     * @param json Serialized event mapping data.
     */
    static void updateDigitalEventMappingViaJson(String &json);

    /**
     * Fires a locally known event by its identifier.
     * @param eventId Event ID to execute.
     */
    static void fireEvent(uint64_t eventId);

    /**
     * Fires a locally known event with diagnostic source information.
     * @param eventId Event ID to execute.
     * @param source Human-readable application, device, or abstraction name.
     */
    static void fireEvent(uint64_t eventId, const String &source);

    /** @return Read-only snapshot of recent unmapped events in newest-first order. */
    static const std::vector<DigitalEventOccurrence> &getUnmappedEvents();
    static const std::vector<DigitalEventActionStatus> &getActionHistory();

    /** @return Configured reusable enabling conditions. */
    static const std::vector<DigitalEvent::EnablingCondition> &getEnablingConditions();

    /** @return Persisted condition assignments for event mappings. */
    static const std::vector<DigitalEvent::MappingConditions> &getMappingConditions();

    /** Replaces the enabling-condition table from a JSON array. */
    static void updateEnablingConditionsViaJson(String &json);

private:
    /**
     * Executes the action payload described by a digital event.
     * @param action Event action to execute.
     */
    static bool enqueueEvent(uint64_t eventId, const String &source);
    static void updateActionStatus(const PendingDigitalEventAction &action, const String &state, int result = -1);
    static void reportFailure(const String &message);

    /**
     * Drains the pending event queue and dispatches the resulting actions.
     */
    static void processEvents();

    /** Requests and combines live device condition results before dispatching an action. */
    static void processPendingActions();
};

#endif
