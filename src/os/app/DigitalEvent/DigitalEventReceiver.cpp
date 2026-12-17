#include <os/app/DigitalEvent/DigitalEventReceiver.hpp>
#include <os/drivers/networkdriver.hpp>
#include "generated/GeneratedDigitalEventActions.hpp"
#include "generated/GeneratedEnablingConditions.hpp"
#include "os/Logger.hpp"
#include <algorithm>

/**
 * @file src/os/app/DigitalEvent/DigitalEventReceiver.cpp
 * @brief Digital event processing for the Home Control Station.
 */


std::vector<std::pair<uint64_t, DigitalEvent::Event>> DigitalEventReceiver::digitalEventsMapping;
std::vector<DigitalEvent::EnablingCondition> DigitalEventReceiver::enablingConditions;
std::vector<DigitalEvent::MappingConditions> DigitalEventReceiver::mappingConditions;
std::queue<DigitalEventOccurrence> DigitalEventReceiver::eventsQueue;
std::vector<DigitalEventOccurrence> DigitalEventReceiver::unmappedEvents;
std::list<PendingDigitalEventAction> DigitalEventReceiver::pendingActions;
PendingDigitalEventAction *DigitalEventReceiver::conditionOwner = nullptr;
std::vector<DigitalEventActionStatus> DigitalEventReceiver::actionHistory;
uint32_t DigitalEventReceiver::actionSequence = 0;

std::vector<std::pair<uint32_t, uint8_t>> DigitalEventReceiver::receivedTransmissionIds;
std::vector<DigitalEventReceiver::V2Transmission> DigitalEventReceiver::receivedV2Transmissions;

namespace
{
constexpr size_t MAX_PENDING_EVENTS = 32;
constexpr size_t MAX_PENDING_ACTIONS = 128;
constexpr size_t MAX_ACTION_HISTORY = 128;
constexpr unsigned long ACTION_BUSY_TIMEOUT_MS = 30000;
}

const uint8_t NVM_VALID = 0xCD;
const uint8_t LEGACY_ROOM_TYPE = 11;
const uint8_t LEGACY_DEVICE_TYPE = 12;

template <typename Record>
static void restoreFixedTable(PersistentDatablockID firstBlock, PersistentDatablockID lastBlock,
                              uint8_t maximumRecords, std::vector<Record> &records)
{
    const uint16_t size = (lastBlock - firstBlock + 1) * PERSISTENT_DATABLOCK_SIZE;
    const uint8_t physicalCapacity = (size - 2) / sizeof(Record);
    std::vector<uint8_t> data(size, 0);
    uint16_t offset = 0;
    for (uint8_t block = firstBlock; block <= lastBlock; ++block, offset += PERSISTENT_DATABLOCK_SIZE)
    {
        std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(
            DataContainer::getSignalValue(CBK_GET_NVM_DATABLOCK))(
            static_cast<PersistentDatablockID>(block), &data[offset]);
    }
    if (data[0] != NVM_VALID) return;
    const uint8_t count = std::min(data[1], std::min(maximumRecords, physicalCapacity));
    for (uint8_t index = 0; index < count; ++index)
    {
        Record record{};
        memcpy(&record, &data[2 + index * sizeof(Record)], sizeof(Record));
        records.push_back(record);
    }
    Logger::log("DigitalEventReceiver:// Restored " + String((int)count) +
                " records from NVM blocks " + String((int)firstBlock) + "-" + String((int)lastBlock));
}

template <typename Record>
static void saveFixedTable(PersistentDatablockID firstBlock, PersistentDatablockID lastBlock,
                           const std::vector<Record> &records)
{
    const uint16_t size = (lastBlock - firstBlock + 1) * PERSISTENT_DATABLOCK_SIZE;
    const size_t physicalCapacity = (size - 2) / sizeof(Record);
    const size_t count = std::min(records.size(), physicalCapacity);
    std::vector<uint8_t> data(size, 0);
    data[0] = NVM_VALID;
    data[1] = static_cast<uint8_t>(count);
    for (size_t index = 0; index < count; ++index)
    {
        memcpy(&data[2 + index * sizeof(Record)], &records[index], sizeof(Record));
    }
    uint16_t offset = 0;
    for (uint8_t block = firstBlock; block <= lastBlock; ++block, offset += PERSISTENT_DATABLOCK_SIZE)
    {
        std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(
            DataContainer::getSignalValue(CBK_SET_NVM_DATABLOCK))(
            static_cast<PersistentDatablockID>(block), &data[offset]);
    }
    Logger::log("DigitalEventReceiver:// Saved " + String((int)count) +
                " records to NVM blocks " + String((int)firstBlock) + "-" + String((int)lastBlock));
}

static uint8_t nextMappingId(const std::vector<std::pair<uint64_t, DigitalEvent::Event>> &mappings)
{
    for (uint16_t candidate = 1; candidate <= 255; ++candidate)
    {
        if (candidate == LEGACY_ROOM_TYPE || candidate == LEGACY_DEVICE_TYPE) continue;
        bool used = false;
        for (const auto &mapping : mappings)
        {
            if (mapping.second.mappingId == candidate)
            {
                used = true;
                break;
            }
        }
        if (!used) return static_cast<uint8_t>(candidate);
    }
    return 0;
}

void DigitalEventReceiver::init()
{
    Logger::log("DigitalEventReceiver init ...");
    digitalEventsMapping.clear();
    enablingConditions.clear();
    mappingConditions.clear();
    eventsQueue = {};
    pendingActions.clear();
    conditionOwner = nullptr;
    actionHistory.clear();
    actionSequence = 0;
    receivedTransmissionIds.clear();
    receivedV2Transmissions.clear();
    DataContainer::setSignalValue(SIG_LAST_DIGITAL_EVENT, DigitalEventOccurrence{0, "", ""});

    /* Read NVM data for DigitalEventReceiver application */
    uint16_t sizeOfNvm = (e_BLOCK_DIGITAL_EVENT_6 - e_BLOCK_DIGITAL_EVENT_1 + 1) * PERSISTENT_DATABLOCK_SIZE;
    /* Allocate memory for NVM data */
    uint8_t *nvmData = (uint8_t *)malloc(sizeOfNvm);
    uint8_t offset = 0;
    if (nvmData != nullptr)
    {
        for (uint8_t blockID = e_BLOCK_DIGITAL_EVENT_1; blockID <= e_BLOCK_DIGITAL_EVENT_6; blockID++)
        {
            /* call GET_NVM_DATABLOCK for current datablock to read NVM data */
            std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(
                DataContainer::getSignalValue(CBK_GET_NVM_DATABLOCK))(
                (PersistentDatablockID)blockID, // Datablock ID
                (uint8_t *)&nvmData[offset]     // local memory buffer for datablock data
            );

            /* Shift the offset, that next datablock will be written next to previous in 'nvmData' */
            offset += PERSISTENT_DATABLOCK_SIZE;
        }
        // check if FIRST byte of NVM contains validity flag
        if (nvmData[0] == NVM_VALID)
        {
            const uint8_t numberOfElementsInNvm =
                std::min(nvmData[1], DigitalEvent::MAX_EVENT_MAPPINGS);

            // Are there any Event events saved in nvm?
            if (numberOfElementsInNvm > 0)
            {
                for (uint8_t i = 0; i < numberOfElementsInNvm; i++)
                {
                    uint64_t EventUniqueId = 0x00;
                    DigitalEvent::Event event;

                    // Copy corresponding EventUniqueId
                    memcpy(&EventUniqueId, &(nvmData[2 + (i * (sizeof(EventUniqueId) + sizeof(event)))]), sizeof(uint64_t));

                    // Copy corresponding Event event
                    memcpy(&event, &(nvmData[2 + (i * (sizeof(EventUniqueId) + sizeof(event))) + sizeof(EventUniqueId)]), sizeof(event));

                    if (event.mappingId == LEGACY_ROOM_TYPE)
                    {
                        Logger::log("DigitalEventReceiver:// Ignoring legacy room mapping");
                        continue;
                    }
                    if (event.mappingId == LEGACY_DEVICE_TYPE)
                    {
                        event.mappingId = nextMappingId(digitalEventsMapping);
                    }
                    if (event.mappingId != 0)
                    {
                        digitalEventsMapping.push_back(std::pair<uint64_t, DigitalEvent::Event>(EventUniqueId, event));
                    }
                }

                Logger::log("DigitalEventReceiver:// Restored " + String((int)numberOfElementsInNvm) + " Event events");
            }
        }

        free(nvmData);
    }

    restoreFixedTable(e_BLOCK_ENABLING_CONDITIONS_1, e_BLOCK_ENABLING_CONDITIONS_3,
                      DigitalEvent::MAX_ENABLING_CONDITIONS, enablingConditions);
    restoreFixedTable(e_BLOCK_DIGITAL_EVENT_CONDITIONS_1, e_BLOCK_DIGITAL_EVENT_CONDITIONS_3,
                      DigitalEvent::MAX_EVENT_MAPPINGS, mappingConditions);

    DataContainer::setSignalValue(SIG_DIGITAL_EVNT_MAPPING, digitalEventsMapping);
    DataContainer::setSignalValue(CBK_UPDATE_DIG_EVNT_TABLE, std::function<void(String &)>(updateDigitalEventMappingViaJson));
    DataContainer::setSignalValue(CBK_STAGE_DIGITAL_EVENT_CONFIG, std::function<void()>{stageConfigurationForSave});

    DataContainer::setSignalValue(
        CBK_FIRE_DIGITAL_EVENT,
        std::function<void(uint64_t)>(static_cast<void (*)(uint64_t)>(&DigitalEventReceiver::fireEvent)));
    DataContainer::setSignalValue(
        CBK_FIRE_DIGITAL_EVENT_WITH_SOURCE,
        std::function<void(uint64_t, const String &)>(
            static_cast<void (*)(uint64_t, const String &)>(&DigitalEventReceiver::fireEvent)));

    Logger::log("... done");
}

void DigitalEventReceiver::updateDigitalEventMappingViaJson(String &json)
{

    // Logger::log("  ");
    // Logger::log(json);

    JsonDocument doc;
    DeserializationError success = deserializeJson(doc, json.c_str());
    if (success == DeserializationError::Code::Ok)
    {
        digitalEventsMapping.clear();
        mappingConditions.clear();
        // oczekujemy tablicy na rootzie
        JsonArray arr = doc.as<JsonArray>();

        // iteracja po tablicy obiektów
        for (JsonObject obj : arr)
        {
            if (!obj.containsKey("eventId") || !obj.containsKey("deviceId") || !obj.containsKey("actionId"))
            {
                Logger::log("DigitalEventReceiver:// Missing keys in JSON object, skipping");
                continue;
            }

            if (digitalEventsMapping.size() < DigitalEvent::MAX_EVENT_MAPPINGS)
            {
                uint64_t eventId = obj["eventId"].as<uint64_t>();
                uint32_t deviceId = obj["deviceId"].as<uint32_t>();
                uint8_t actionId = obj["actionId"].as<uint8_t>();
                uint8_t mappingId = obj.containsKey("mappingId") ? obj["mappingId"].as<uint8_t>() : nextMappingId(digitalEventsMapping);
                if (mappingId == 0 || mappingId == LEGACY_ROOM_TYPE || mappingId == LEGACY_DEVICE_TYPE)
                {
                    mappingId = nextMappingId(digitalEventsMapping);
                }

                uint8_t deviceType = 255;
                auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
                for (const auto &device : devices)
                {
                    if (device.deviceId == deviceId)
                    {
                        deviceType = device.deviceType;
                        break;
                    }
                }
                if (mappingId == 0 || GeneratedDigitalEventActions::find(deviceType, actionId) == nullptr)
                {
                    Logger::log("DigitalEventReceiver:// Invalid device or action, skipping mapping");
                    continue;
                }
                bool duplicateMappingId = false;
                for (const auto &mapping : digitalEventsMapping)
                {
                    if (mapping.second.mappingId == mappingId) duplicateMappingId = true;
                }
                if (duplicateMappingId)
                {
                    Logger::log("DigitalEventReceiver:// Duplicate mapping ID, skipping mapping");
                    continue;
                }

                DigitalEvent::Event event{mappingId, deviceId, actionId};
                Logger::log("DigitalEventReceiver:// Adding mapping ID: " + String((int)mappingId) + " device ID: " + String((int)deviceId) + " action ID: " + String((int)actionId));
                digitalEventsMapping.push_back({eventId, event});

                DigitalEvent::MappingConditions assignment{};
                assignment.mappingId = mappingId;
                JsonArray conditionIds = obj["conditionIds"].as<JsonArray>();
                uint8_t conditionIndex = 0;
                for (JsonVariant conditionValue : conditionIds)
                {
                    if (conditionIndex >= DigitalEvent::MAX_CONDITIONS_PER_MAPPING) break;
                    const uint8_t conditionId = conditionValue.as<uint8_t>();
                    const bool exists = SystemCondition::isKnownId(conditionId) ||
                                        std::any_of(enablingConditions.begin(), enablingConditions.end(),
                                                    [conditionId](const auto &condition) { return condition.conditionId == conditionId; });
                    const bool duplicate = std::find(std::begin(assignment.conditionIds), std::end(assignment.conditionIds), conditionId) != std::end(assignment.conditionIds);
                    if (conditionId != 0 && exists && !duplicate) assignment.conditionIds[conditionIndex++] = conditionId;
                }
                mappingConditions.push_back(assignment);
            }else {
                UserInterfaceNotification notif;
                notif.title = "Problem occured";
                notif.body = "Too many digital event mappings. Some mappings have been skipped.";
                notif.type = UserInterfaceNotification::ERROR;
                std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
            }
        }

        unmappedEvents.erase(
            std::remove_if(unmappedEvents.begin(), unmappedEvents.end(), [](const DigitalEventOccurrence &occurrence)
                           {
                               return std::any_of(digitalEventsMapping.begin(), digitalEventsMapping.end(),
                                                  [&occurrence](const auto &mapping)
                                                  { return mapping.first == occurrence.eventId; });
                           }),
            unmappedEvents.end());

        // Update data container
        DataContainer::setSignalValue(SIG_DIGITAL_EVNT_MAPPING, digitalEventsMapping);

        // Start NVM save countdown
        std::any_cast<std::function<void()>>(DataContainer::getSignalValue(CBK_START_NVM_SAVE_TIMER))();
    }
    else
    {
        Logger::log("DigitalEventReceiver:// Invalid JSON received");
    }
    // Logger::log("  ");
}

void DigitalEventReceiver::cyclic()
{
    processEvents();
    processPendingActions();
}

void DigitalEventReceiver::fireEvent(uint64_t eventId)
{
    fireEvent(eventId, "Legacy");
}

void DigitalEventReceiver::fireEvent(uint64_t eventId, const String &source)
{
    enqueueEvent(eventId, source);
}

bool DigitalEventReceiver::enqueueEvent(uint64_t eventId, const String &source)
{
    if (eventsQueue.size() >= MAX_PENDING_EVENTS)
    {
        reportFailure("Digital event queue is full; event " + String((unsigned long long)eventId) + " was not accepted.");
        return false;
    }
    String normalizedSource = source.length() ? source.substring(0, DIGITAL_EVENT_SOURCE_MAX_LENGTH) : "Unknown";
    Logger::log("DigitalEventReceiver:// Event with ID: " + String((unsigned long long)eventId) + " fired by " + normalizedSource);
    const auto clockCallback = DataContainer::getSignalValue(CBK_GET_CURRENT_TIME);
    const auto *getTime = std::any_cast<std::function<RtcTime()>>(&clockCallback);
    const String timestamp = getTime && *getTime ? (*getTime)().toString() : String{};
    DigitalEventOccurrence occurrence{eventId, normalizedSource, timestamp};
    eventsQueue.push(occurrence);
    DataContainer::setSignalValue(SIG_LAST_DIGITAL_EVENT, occurrence);
    return true;
}

const std::vector<DigitalEventOccurrence> &DigitalEventReceiver::getUnmappedEvents()
{
    return unmappedEvents;
}

const std::vector<DigitalEventActionStatus> &DigitalEventReceiver::getActionHistory()
{
    return actionHistory;
}

void DigitalEventReceiver::updateActionStatus(const PendingDigitalEventAction &action, const String &state, int result)
{
    auto it = std::find_if(actionHistory.begin(), actionHistory.end(), [&action](const auto &entry)
                           { return entry.sequence == action.sequence; });
    if (it != actionHistory.end())
    {
        it->state = state;
        it->result = result;
    }
}

void DigitalEventReceiver::reportFailure(const String &message)
{
    Logger::log(message);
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
const std::vector<DigitalEvent::EnablingCondition> &DigitalEventReceiver::getEnablingConditions()
{
    return enablingConditions;
}

const std::vector<DigitalEvent::MappingConditions> &DigitalEventReceiver::getMappingConditions()
{
    return mappingConditions;
}

void DigitalEventReceiver::updateEnablingConditionsViaJson(String &json)
{
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok || !doc.is<JsonArray>())
    {
        Logger::log("DigitalEventReceiver:// Invalid enabling conditions JSON");
        return;
    }

    std::vector<DigitalEvent::EnablingCondition> updated;
    const auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
    for (JsonObject object : doc.as<JsonArray>())
    {
        if (updated.size() >= DigitalEvent::MAX_ENABLING_CONDITIONS) break;
        const uint8_t conditionId = object["conditionId"].as<uint8_t>();
        const uint32_t deviceId = object["deviceId"].as<uint32_t>();
        const uint8_t predicateId = object["predicateId"].as<uint8_t>();
        if (conditionId == 0 || conditionId > SystemCondition::MAX_USER_CONDITION_ID || deviceId == 0 || predicateId == 0) continue;
        const bool duplicate = std::any_of(updated.begin(), updated.end(), [conditionId](const auto &condition)
                                           { return condition.conditionId == conditionId; });
        auto device = std::find_if(devices.begin(), devices.end(), [deviceId](const auto &item)
                                   { return item.deviceId == deviceId; });
        if (duplicate || device == devices.end() || GeneratedEnablingConditions::find(device->deviceType, predicateId) == nullptr)
        {
            Logger::log("DigitalEventReceiver:// Invalid or duplicate enabling condition, skipping");
            continue;
        }
        updated.push_back({conditionId, deviceId, predicateId});
    }
    enablingConditions = std::move(updated);
    for (auto &assignment : mappingConditions)
    {
        for (uint8_t &conditionId : assignment.conditionIds)
        {
            const bool exists = std::any_of(enablingConditions.begin(), enablingConditions.end(),
                                            [conditionId](const auto &condition) { return condition.conditionId == conditionId; });
            if (!exists && !SystemCondition::isKnownId(conditionId)) conditionId = 0;
        }
    }
    std::any_cast<std::function<void()>>(DataContainer::getSignalValue(CBK_START_NVM_SAVE_TIMER))();
}

void DigitalEventReceiver::deinit()
{
    stageConfigurationForSave();
}

void DigitalEventReceiver::stageConfigurationForSave()
{
    uint16_t sizeOfNvm = (e_BLOCK_DIGITAL_EVENT_6 - e_BLOCK_DIGITAL_EVENT_1 + 1) * PERSISTENT_DATABLOCK_SIZE;
    /* Allocate memory for NVM data */
    uint8_t *nvmData = static_cast<uint8_t *>(calloc(sizeOfNvm, sizeof(uint8_t)));
    if (nvmData == nullptr) return;

    // Data validity indicator
    nvmData[0] = NVM_VALID;
    // Number of mappings present in the system
    const size_t mappingCount = std::min(digitalEventsMapping.size(), static_cast<size_t>(DigitalEvent::MAX_EVENT_MAPPINGS));
    nvmData[1] = mappingCount;

    uint8_t i = 0;
    // Serialize map to nvmData raw memory
    for (auto it = digitalEventsMapping.begin(); it != digitalEventsMapping.begin() + mappingCount; ++it, ++i)
    {
        memcpy(&(nvmData[2 + i * (sizeof(uint64_t) + sizeof(DigitalEvent::Event))]), &(it->first), sizeof(uint64_t));
        memcpy(&(nvmData[2 + (i * (sizeof(uint64_t) + sizeof(DigitalEvent::Event)) + sizeof(uint64_t))]), &(it->second), sizeof(DigitalEvent::Event));
    }

    // Copy raw memory to datablocks
    uint8_t offset = 0;
    for (uint8_t blockID = e_BLOCK_DIGITAL_EVENT_1; blockID <= e_BLOCK_DIGITAL_EVENT_6; blockID++)
    {
        /* call GET_NVM_DATABLOCK for current datablock to read NVM data */
        std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(
            DataContainer::getSignalValue(CBK_SET_NVM_DATABLOCK))(
            (PersistentDatablockID)blockID, // Datablock ID
            (uint8_t *)&nvmData[offset]     // local memory buffer for datablock data
        );

        /* Shift the offset, that next datablock will be written next to previous in 'nvmData' */
        offset += PERSISTENT_DATABLOCK_SIZE;
    }

    /* release heap buffer */
    free(nvmData);

    saveFixedTable(e_BLOCK_ENABLING_CONDITIONS_1, e_BLOCK_ENABLING_CONDITIONS_3, enablingConditions);
    saveFixedTable(e_BLOCK_DIGITAL_EVENT_CONDITIONS_1, e_BLOCK_DIGITAL_EVENT_CONDITIONS_3, mappingConditions);
}

void DigitalEventReceiver::receiveUDP(MessageUDP &msg)
{
    auto &payload = msg.getPayload();
    if (msg.getId() == DIGITAL_EVENT_CAPABILITY_REQUEST_MSG_ID && payload.size() == sizeof(uint32_t))
    {
        MessageUDP reply(DIGITAL_EVENT_CAPABILITY_RESPONSE_MSG_ID, msg.getIPAddress(), 9001);
        reply.pushData(payload.data(), payload.size());
        NetworkDriver::send(reply);
        return;
    }
    if (msg.getId() == DIGITAL_EVENT_V2_FIRED_MSG_ID)
    {
        constexpr size_t headerSize = sizeof(uint32_t) * 2 + sizeof(uint64_t);
        if (payload.size() < headerSize || payload.size() > headerSize + DIGITAL_EVENT_SOURCE_MAX_LENGTH) return;
        uint32_t session = 0, sequence = 0;
        uint64_t event = 0;
        memcpy(&session, payload.data(), sizeof(session));
        memcpy(&sequence, payload.data() + sizeof(session), sizeof(sequence));
        memcpy(&event, payload.data() + sizeof(session) + sizeof(sequence), sizeof(event));
        if (session == 0 || sequence == 0 || event == 0) return;
        const auto &ip = msg.getIPAddress();
        const uint32_t sender = (static_cast<uint32_t>(ip.octet1) << 24) |
                                (static_cast<uint32_t>(ip.octet2) << 16) |
                                (static_cast<uint32_t>(ip.octet3) << 8) | ip.octet4;
        auto found = std::find_if(receivedV2Transmissions.begin(), receivedV2Transmissions.end(),
                                  [sender, session, sequence](const auto &entry)
                                  { return entry.sender == sender && entry.session == session && entry.sequence == sequence; });
        if (found == receivedV2Transmissions.end())
        {
            String source;
            for (size_t i = headerSize; i < payload.size(); ++i) source += static_cast<char>(payload[i]);
            if (!enqueueEvent(event, source.length() ? source : "Remote")) return;
            if (receivedV2Transmissions.size() >= 128) receivedV2Transmissions.erase(receivedV2Transmissions.begin());
            receivedV2Transmissions.push_back({sender, session, sequence});
        }
        MessageUDP ack(DIGITAL_EVENT_V2_CONFIRMED_MSG_ID, msg.getIPAddress(), 9001);
        ack.pushData(payload.data(), sizeof(session) + sizeof(sequence));
        NetworkDriver::send(ack);
        return;
    }
    /* Received UDP Message */
    // Process the received digital Event message here
    if (msg.getId() == DIGITAL_EVENT_FIRED_MSG_ID || msg.getId() == DIGITAL_EVENT_FIRED_WITH_SOURCE_MSG_ID)
    {
        const size_t legacyPayloadSize = sizeof(uint8_t) + sizeof(uint64_t);
        const bool legacyMessage = msg.getId() == DIGITAL_EVENT_FIRED_MSG_ID;
        if ((legacyMessage && payload.size() == legacyPayloadSize) ||
            (!legacyMessage && payload.size() > legacyPayloadSize &&
             payload.size() <= legacyPayloadSize + DIGITAL_EVENT_SOURCE_MAX_LENGTH))
        {
            uint8_t transmissionIdentfier = 0x00;
            memcpy(&transmissionIdentfier, &(payload.at(0)), sizeof(transmissionIdentfier));
            uint64_t triggeredEvent = 0;
            memcpy(&triggeredEvent, &(payload.at(1)), sizeof(triggeredEvent));

            const auto &sender = msg.getIPAddress();
            const uint32_t senderKey = (static_cast<uint32_t>(sender.octet1) << 24) |
                                       (static_cast<uint32_t>(sender.octet2) << 16) |
                                       (static_cast<uint32_t>(sender.octet3) << 8) |
                                       sender.octet4;
            auto senderState = std::find_if(receivedTransmissionIds.begin(), receivedTransmissionIds.end(),
                                            [senderKey](const auto &entry) { return entry.first == senderKey; });
            if (senderState == receivedTransmissionIds.end() || senderState->second != transmissionIdentfier)
            {
                String source = "Legacy remote";
                if (!legacyMessage)
                {
                    source = "";
                    for (size_t i = legacyPayloadSize; i < payload.size(); ++i) source += static_cast<char>(payload[i]);
                }
                Logger::log("DigitalEventReceiver:// Received digital event ID: " + String((unsigned long long)triggeredEvent) + " from " + source + " with transmission ID: " + String((int)transmissionIdentfier));
                if (!enqueueEvent(triggeredEvent, source)) return;
                if (senderState == receivedTransmissionIds.end())
                {
                    if (receivedTransmissionIds.size() >= 32) receivedTransmissionIds.erase(receivedTransmissionIds.begin());
                    receivedTransmissionIds.push_back({senderKey, transmissionIdentfier});
                }
                else
                {
                    senderState->second = transmissionIdentfier;
                }
            }

            // Re-acknowledge duplicate retries as well. Processing remains idempotent.
            MessageUDP confirmationMessage(DIGITAL_EVENT_CONFIRMED_MSG_ID, msg.getIPAddress(), 9001);
            confirmationMessage.pushData((uint8_t *)&triggeredEvent, sizeof(uint64_t));
            NetworkDriver::send(confirmationMessage);
        }
        else
        {
            Logger::log("DigitalEventReceiver:// Invalid length of received DigitalEvent message");
        }
    }
}

void DigitalEventReceiver::processEvents()
{
    if (!eventsQueue.empty())
    {
        DigitalEventOccurrence occurrence = eventsQueue.front();
        const size_t count = std::count_if(digitalEventsMapping.begin(), digitalEventsMapping.end(),
                                           [&occurrence](const auto &mapping) { return mapping.first == occurrence.eventId; });
        if (pendingActions.size() + count > MAX_PENDING_ACTIONS) return;
        bool found = false;
        for (auto &mapping : digitalEventsMapping)
        {
            if (mapping.first == occurrence.eventId)
            {
                auto assignment = std::find_if(mappingConditions.begin(), mappingConditions.end(), [&mapping](const auto &item)
                                               { return item.mappingId == mapping.second.mappingId; });
                PendingDigitalEventAction pending{};
                pending.action = mapping.second;
                pending.sequence = ++actionSequence;
                if (assignment != mappingConditions.end())
                    std::copy(std::begin(assignment->conditionIds), std::end(assignment->conditionIds), pending.conditionIds);
                if (actionHistory.size() >= MAX_ACTION_HISTORY) actionHistory.erase(actionHistory.begin());
                actionHistory.push_back({pending.sequence, occurrence.eventId, mapping.second.mappingId,
                                         mapping.second.deviceId, occurrence.time, "queued", -1});
                pendingActions.push_back(pending);
                found = true;
            }
        }

        if(!found){
            unmappedEvents.insert(unmappedEvents.begin(), occurrence);
            if (unmappedEvents.size() > 10) unmappedEvents.pop_back();
        }

        eventsQueue.pop();
    }
}

void DigitalEventReceiver::processPendingActions()
{
    std::vector<uint32_t> visited;
    for (auto it = pendingActions.begin(); it != pendingActions.end();)
    {
    PendingDigitalEventAction &pending = *it;
    if (std::find(visited.begin(), visited.end(), pending.action.deviceId) != visited.end())
    {
        ++it;
        continue;
    }
    visited.push_back(pending.action.deviceId);
    while (pending.conditionIndex < DigitalEvent::MAX_CONDITIONS_PER_MAPPING &&
           pending.conditionIds[pending.conditionIndex] == 0)
    {
        ++pending.conditionIndex;
    }
    if (pending.conditionIndex >= DigitalEvent::MAX_CONDITIONS_PER_MAPPING)
    {
        const auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
        auto device = std::find_if(devices.begin(), devices.end(), [&pending](const auto &item)
                                   { return item.deviceId == pending.action.deviceId; });
        const auto *eventAction = device == devices.end() ? nullptr :
            GeneratedDigitalEventActions::find(device->deviceType, pending.action.actionId);
        if ((!pending.servicePending && eventAction == nullptr) || pending.action.deviceId > 254)
        {
            updateActionStatus(pending, "unsupported or missing target", SERV_NOT_SUPPORTED);
            reportFailure("Mapping " + String((int)pending.action.mappingId) + ": target or action unavailable.");
            it = pendingActions.erase(it);
            continue;
        }
        if (!pending.servicePending)
        {
            pending.serviceType = eventAction->service;
            pending.parameters = eventAction->parameters;
            if (eventAction->toggleState)
                pending.parameters.a = (device->deviceType == type_LED_STRIP || device->deviceType == type_SEGMENTED_LED_STRIP)
                    ? 2 : !device->isEnabled;
        }
        const auto remoteValue = DataContainer::getSignalValue(SIG_REMOTE_COLLECTION);
        const auto *remoteDevices = std::any_cast<std::vector<DeviceDescription>>(&remoteValue);
        const bool remote = remoteDevices != nullptr &&
            std::any_of(remoteDevices->begin(), remoteDevices->end(), [&pending](const auto &item)
                        { return item.deviceId == pending.action.deviceId; });
        auto apiValue = DataContainer::getSignalValue(pending.servicePending
            ? (pending.serviceRemote ? SIG_REMOTE_DEVICE_SERVICES : SIG_LOCAL_DEVICE_SERVICES)
            : SIG_DEVICE_SERVICES);
        const auto *api = std::any_cast<DeviceServicesAPI>(&apiValue);
        if (api == nullptr || !api->serviceCall_set1)
        {
            updateActionStatus(pending, "service unavailable");
            if (!pending.unavailableReported)
                reportFailure("Mapping " + String((int)pending.action.mappingId) + ": service API unavailable.");
            pending.unavailableReported = true;
            ++it;
            continue;
        }
        pending.unavailableReported = false;
        const auto result = api->serviceCall_set1_owned
            ? api->serviceCall_set1_owned(static_cast<uint8_t>(pending.action.deviceId),
                                         pending.serviceType, pending.parameters, &pending)
            : api->serviceCall_set1(static_cast<uint8_t>(pending.action.deviceId),
                                    pending.serviceType, pending.parameters);
        if (result == SERV_PENDING)
        {
            if (!pending.servicePending) pending.serviceRemote = remote;
            pending.servicePending = true;
            pending.busy = false;
            updateActionStatus(pending, "pending", result);
            ++it;
            continue;
        }
        if (result == SERV_BUSY)
        {
            if (!pending.busy) { pending.busy = true; pending.busySince = millis(); }
            if (!pending.servicePending && millis() - pending.busySince >= ACTION_BUSY_TIMEOUT_MS)
            {
                updateActionStatus(pending, "busy timeout", result);
                reportFailure("Mapping " + String((int)pending.action.mappingId) + ": service busy timeout.");
                it = pendingActions.erase(it);
            }
            else
            {
                updateActionStatus(pending, "busy", result);
                ++it;
            }
            continue;
        }
        updateActionStatus(pending, result == SERV_SUCCESS ? "success" : "failed", result);
        if (result != SERV_SUCCESS)
            reportFailure("Mapping " + String((int)pending.action.mappingId) + ": service failed, code " + String((int)result) + ".");
        it = pendingActions.erase(it);
        continue;
    }

    const uint8_t conditionId = pending.conditionIds[pending.conditionIndex];
    if (SystemCondition::isSystemId(conditionId))
    {
        /* System conditions are owned by TimeMaster; missing provider or unconfigured day time never blocks the mapping */
        bool met = true;
        std::any evaluator = DataContainer::getSignalValue(CBK_EVALUATE_SYSTEM_CONDITION);
        if (auto cbk = std::any_cast<std::function<bool(uint8_t)>>(&evaluator))
        {
            met = (*cbk)(conditionId);
        }
        if (!met)
        {
            Logger::log("DigitalEventReceiver:// Mapping " + String((int)pending.action.mappingId) + " blocked by system condition " + String((int)conditionId));
            updateActionStatus(pending, "condition blocked");
            it = pendingActions.erase(it);
            continue;
        }
        ++pending.conditionIndex;
        ++it;
        continue;
    }

    if (pending.activeDeviceId == 0)
    {
        auto condition = std::find_if(enablingConditions.begin(), enablingConditions.end(), [conditionId](const auto &item)
                                      { return item.conditionId == conditionId; });
        if (condition == enablingConditions.end())
        {
            Logger::log("DigitalEventReceiver:// Mapping blocked by missing enabling condition");
            updateActionStatus(pending, "missing condition");
            reportFailure("Mapping " + String((int)pending.action.mappingId) + ": enabling condition unavailable.");
            it = pendingActions.erase(it);
            continue;
        }
        pending.activeDeviceId = condition->deviceId;
        pending.activePredicateId = condition->predicateId;
    }

    if (conditionOwner != nullptr && conditionOwner != &pending)
    {
        ++it;
        continue;
    }
    if (!pending.requestPending) pending.result = 0;
    ServiceParameters_set3 parameters;
    parameters.buff = &pending.result;
    parameters.size = 1;
    parameters.additionalParam = pending.activePredicateId;
    parameters.direction = e_OUT_from_DEVICE;
    const auto remoteValue = DataContainer::getSignalValue(SIG_REMOTE_COLLECTION);
    const auto *remoteDevices = std::any_cast<std::vector<DeviceDescription>>(&remoteValue);
    const bool remote = remoteDevices != nullptr &&
        std::any_of(remoteDevices->begin(), remoteDevices->end(), [&pending](const auto &device)
                    { return device.deviceId == pending.activeDeviceId; });
    auto apiValue = DataContainer::getSignalValue(pending.requestPending
        ? (pending.requestRemote ? SIG_REMOTE_DEVICE_SERVICES : SIG_LOCAL_DEVICE_SERVICES)
        : SIG_DEVICE_SERVICES);
    const auto *api = std::any_cast<DeviceServicesAPI>(&apiValue);
    if (api == nullptr || !api->serviceCall_set3)
    {
        updateActionStatus(pending, "condition service unavailable");
        if (!pending.unavailableReported)
            reportFailure("Mapping " + String((int)pending.action.mappingId) + ": condition service API unavailable.");
        pending.unavailableReported = true;
        ++it;
        continue;
    }
    pending.unavailableReported = false;
    const ServiceRequestErrorCode result =
        api->serviceCall_set3(pending.activeDeviceId, DEVSERVICE_CHECK_ENABLING_CONDITION, parameters);

    if (result == SERV_BUSY)
    {
        if (!pending.busy) { pending.busy = true; pending.busySince = millis(); }
        if (!pending.requestPending && millis() - pending.busySince >= ACTION_BUSY_TIMEOUT_MS)
        {
            updateActionStatus(pending, "condition busy timeout", result);
            reportFailure("Mapping " + String((int)pending.action.mappingId) + ": condition busy timeout.");
            it = pendingActions.erase(it);
        }
        else ++it;
        continue;
    }
    if (result == SERV_PENDING)
    {
        if (!pending.requestPending) pending.requestRemote = remote;
        pending.requestPending = true;
        conditionOwner = &pending;
        pending.busy = false;
        updateActionStatus(pending, "condition pending", result);
        ++it;
        continue;
    }
    if (conditionOwner == &pending) conditionOwner = nullptr;
    if (result == SERV_NOT_SUPPORTED)
    {
        const auto devices = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
        auto device = std::find_if(devices.begin(), devices.end(), [&pending](const auto &item)
                                   { return item.deviceId == pending.activeDeviceId; });
        pending.result = device != devices.end() &&
                         GeneratedEnablingConditions::evaluate(*device, pending.activePredicateId);
        Logger::log("DigitalEventReceiver:// Using advertised-state fallback for a legacy condition device");
    }
    if ((result != SERV_SUCCESS && result != SERV_NOT_SUPPORTED) || pending.result == 0)
    {
        Logger::log("DigitalEventReceiver:// Mapping " + String((int)pending.action.mappingId) + " blocked by enabling condition " + String((int)conditionId));
        updateActionStatus(pending, "condition blocked", result);
        it = pendingActions.erase(it);
        continue;
    }

    pending.requestPending = false;
    pending.activeDeviceId = 0;
    pending.activePredicateId = 0;
    pending.busy = false;
    ++pending.conditionIndex;
    ++it;
    }
}
