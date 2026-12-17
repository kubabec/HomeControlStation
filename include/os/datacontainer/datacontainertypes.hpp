/**
 * @file include/os/datacontainer/datacontainertypes.hpp
 * @brief Operating-system runtime and networking support for the Home Control Station.
 */

#ifndef DATA_CONTAINER_TYPES_H
#define DATA_CONTAINER_TYPES_H

#include "DeviceControlApi.hpp"
#include "os/app/remoteControl/RC_publicDataTypes.hpp"
#include "devices/device.hpp"
#include "os/datacontainer/NvmConfigSlotDefinition.hpp"
#include "os/tools/messageUDP.hpp"
#include <ArduinoJson.h>
#include <functional>
#include <map>

#define PERSISTENT_DATABLOCK_SIZE 50
#define NUMBER_OF_CONFIG_SLOTS 6

using RoomNamesMapping = std::map<uint8_t, String>;

/** Restart causes stored in ConfigData. Keep the assigned values stable. */
enum class RestartReason : uint8_t
{
    Unknown = 0,
    OnDemand = 1,
    GpioConfigUpdate = 2,
    NodeConfigUpdate = 3,
    ConfigImport = 4,
    CredentialsUpdate = 5,
    WifiCredentialsRollback = 6,
    ExtendedMemorySetup = 7,
    FirmwareUpdate = 8,
    FactoryReset = 9,
    ScheduledMaintenance = 10,
    RemoteNodeLayoutReset = 11
};

using ResetDeviceCallback = std::function<void(uint16_t, RestartReason)>;

// aktualny stan przerabianego requesta
/* State of request processing */
enum RequestProcessingState {
    eNO_REQUEST,
    eREQUEST_PENDING,
    eREQUEST_COMPLETED
};

enum class HardwareNodeType : uint8_t
{
    Esp32S3C1 = 10,
    Esp32S3SuperMini = 11,
    Esp32S34InchDisplay = 12
};

constexpr uint8_t UNDEFINED_HARDWARE_NODE_TYPE = 255;
constexpr uint8_t CONFIGURATION_INITIALIZED_MARKER = 0xA5;

#if defined(HCS_TARGET_ESP32_S3_C1)
constexpr HardwareNodeType COMPILED_HARDWARE_NODE_TYPE = HardwareNodeType::Esp32S3C1;
#elif defined(SUPERMINI)
constexpr HardwareNodeType COMPILED_HARDWARE_NODE_TYPE = HardwareNodeType::Esp32S3SuperMini;
#elif defined(HCS_TARGET_DISPLAY_S3_4INCH)
constexpr HardwareNodeType COMPILED_HARDWARE_NODE_TYPE = HardwareNodeType::Esp32S34InchDisplay;
#else
#error "No HomeControlStation hardware target was selected"
#endif

constexpr uint8_t compiledHardwareNodeType()
{
    return static_cast<uint8_t>(COMPILED_HARDWARE_NODE_TYPE);
}

constexpr bool isHardwareNodeType(uint8_t nodeType)
{
    return nodeType >= static_cast<uint8_t>(HardwareNodeType::Esp32S3C1) &&
           nodeType <= static_cast<uint8_t>(HardwareNodeType::Esp32S34InchDisplay);
}

inline const char* hardwareNodeTypeName(uint8_t nodeType)
{
    switch (static_cast<HardwareNodeType>(nodeType))
    {
    case HardwareNodeType::Esp32S3C1:
        return "ESP32-S3-c1";
    case HardwareNodeType::Esp32S3SuperMini:
        return "ESP32-S3-SuperMini";
    case HardwareNodeType::Esp32S34InchDisplay:
        return "ESP32-S3-4InchDisplay";
    default:
        return "UNDEFINED";
    }
}

typedef struct{
    uint8_t morningStart_hh = 255;
    uint8_t morningStart_mm = 255;
    uint8_t morningEnd_hh = 255;
    uint8_t morningEnd_mm = 255;
    uint8_t eveningStart_hh = 255;
    uint8_t eveningStart_mm = 255;
    uint8_t eveningEnd_hh = 255;
    uint8_t eveningEnd_mm = 255;
}DayTimeRanges;

namespace DayTime
{
    inline constexpr int8_t DEFAULT_TIME_ZONE = 2;
    inline constexpr int8_t MIN_TIME_ZONE = -12;
    inline constexpr int8_t MAX_TIME_ZONE = 14;
    /* Time zone is stored in NVM as a non-negative byte: stored = zone + TIME_ZONE_NVM_BIAS */
    inline constexpr uint8_t TIME_ZONE_NVM_BIAS = 128;

    inline bool isTimeZoneValid(int zone) { return zone >= MIN_TIME_ZONE && zone <= MAX_TIME_ZONE; }

    inline bool isUnset(const DayTimeRanges& r)
    {
        const uint8_t* b = &r.morningStart_hh;
        for (uint8_t i = 0; i < sizeof(DayTimeRanges); i++) if (b[i] != 255) return false;
        return true;
    }

    /* All fields set and morningStart < morningEnd <= eveningStart < eveningEnd */
    inline bool isValid(const DayTimeRanges& r)
    {
        const uint8_t hh[4] = {r.morningStart_hh, r.morningEnd_hh, r.eveningStart_hh, r.eveningEnd_hh};
        const uint8_t mm[4] = {r.morningStart_mm, r.morningEnd_mm, r.eveningStart_mm, r.eveningEnd_mm};
        uint16_t t[4];
        for (uint8_t i = 0; i < 4; i++)
        {
            if (hh[i] > 23 || mm[i] > 59) return false;
            t[i] = hh[i] * 60 + mm[i];
        }
        return t[0] < t[1] && t[1] <= t[2] && t[2] < t[3];
    }
}

/* Enabling-condition IDs: 1..MAX_USER_CONDITION_ID belong to the user, the rest is system-owned and never stored in NVM tables */
namespace SystemCondition
{
    inline constexpr uint8_t MAX_USER_CONDITION_ID = 150;
    inline constexpr uint8_t MORNING = 201;
    inline constexpr uint8_t DAY_TIME = 202;
    inline constexpr uint8_t EVENING = 203;
    inline constexpr uint8_t NIGHT = 204;

    inline bool isSystemId(uint8_t id) { return id > MAX_USER_CONDITION_ID; }
    inline bool isKnownId(uint8_t id) { return id >= MORNING && id <= NIGHT; }
    inline const char* label(uint8_t id)
    {
        switch (id)
        {
        case MORNING: return "Morning";
        case DAY_TIME: return "Day time";
        case EVENING: return "Evening";
        case NIGHT: return "Night";
        default: return "";
        }
    }
}

/* Basic node (ESP32) configuration data */
typedef struct {
    bool isHttpServer = 1;
    bool isRcServer = 1;
    bool networkCredentialsAvailable = false;
    bool configurationInitialized = false;
    uint8_t nodeType = compiledHardwareNodeType();
    String networkSSID = "";
    String networkPassword = "";
    String panelPassword = "";
    DayTimeRanges dayTimeRanges;
    int8_t timeZoneOffset = DayTime::DEFAULT_TIME_ZONE;
}NodeConfiguration;

/* NVM datablocks identifiers */
typedef enum
{
    e_PERSISTENT_BLOCK_FIRST = 0,
    e_BLOCK_DEVICE_1 = e_PERSISTENT_BLOCK_FIRST,
    e_BLOCK_DEVICE_2,
    e_BLOCK_DEVICE_3,
    e_BLOCK_DEVICE_4,
    e_BLOCK_DEVICE_5,
    e_BLOCK_DEVICE_6,
    e_BLOCK_HTTP_FIRST,
    e_BLOCK_HTTP_1 = e_BLOCK_HTTP_FIRST,
    e_BLOCK_HTTP_2,
    e_BLOCK_HTTP_3,
    e_BLOCK_HTTP_4,
    e_BLOCK_HTTP_5,
    e_BLOCK_HTTP_6,
    e_BLOCK_HTTP_7,
    e_BLOCK_HTTP_8,
    e_BLOCK_HTTP_LAST = e_BLOCK_HTTP_8,
    e_BLOCK_EXT_MEMORY_METADATA,
    e_BLOCK_RDM_1,
    e_BLOCK_RDM_2,
    e_BLOCK_RDM_3,
    e_BLOCK_RDM_4,
    e_BLOCK_RDM_5,
    e_BLOCK_DIGITAL_EVENT_1,
    e_BLOCK_DIGITAL_EVENT_2,
    e_BLOCK_DIGITAL_EVENT_3,
    e_BLOCK_DIGITAL_EVENT_4,
    e_BLOCK_DIGITAL_EVENT_5,
    e_BLOCK_DIGITAL_EVENT_6,
    e_BLOCK_RFMANAGER_1,
    e_BLOCK_RFMANAGER_2,
    e_BLOCK_ENABLING_CONDITIONS_1,
    e_BLOCK_ENABLING_CONDITIONS_2,
    e_BLOCK_ENABLING_CONDITIONS_3,
    e_BLOCK_DIGITAL_EVENT_CONDITIONS_1,
    e_BLOCK_DIGITAL_EVENT_CONDITIONS_2,
    e_BLOCK_DIGITAL_EVENT_CONDITIONS_3,
    e_PERSISTENT_BLOCK_LAST = e_BLOCK_DIGITAL_EVENT_CONDITIONS_3,
    e_NUMBER_OF_PERSISTENT_BLOCKS = (e_PERSISTENT_BLOCK_LAST + 1)
}PersistentDatablockID;

inline constexpr uint8_t LEGACY_PERSISTENT_BLOCK_COUNT = 28;
inline constexpr uint8_t CONDITION_LAYOUT_BLOCK_COUNT = 34;
static_assert(e_BLOCK_RFMANAGER_2 + 1 == LEGACY_PERSISTENT_BLOCK_COUNT,
              "Legacy NVM block IDs must remain unchanged");
static_assert(e_BLOCK_ENABLING_CONDITIONS_1 == LEGACY_PERSISTENT_BLOCK_COUNT,
              "New NVM blocks must be appended after the legacy layout");
static_assert(e_BLOCK_DIGITAL_EVENT_CONDITIONS_3 + 1 == CONDITION_LAYOUT_BLOCK_COUNT,
              "Condition-layout NVM block IDs must remain unchanged");
static_assert(e_NUMBER_OF_PERSISTENT_BLOCKS == CONDITION_LAYOUT_BLOCK_COUNT,
              "Persistent block count does not match the deployed condition layout");

/* Array of available configuration slots wrapper */
typedef struct {
    std::array<DeviceConfigSlotType, NUMBER_OF_CONFIG_SLOTS> slots;
}ConfigSlotsDataType;

/* Generic datatype for NVM PERSISTENT_DATABLOCK_SIZE-bytes long block */
typedef struct
{
    uint8_t data[PERSISTENT_DATABLOCK_SIZE];

    static size_t getSize() {
        return PERSISTENT_DATABLOCK_SIZE;
    }
}PersistentDataBlock;

static_assert(sizeof(PersistentDataBlock) == PERSISTENT_DATABLOCK_SIZE,
              "Persistent block wrapper must not contain padding");

typedef struct
{
    uint8_t occurrenceCount = 0;
    String comment = "none";
    uint64_t lastOccurrenceTime = 0;
    String timeOfOccurrence = "";
}SystemErrorType;


typedef struct
{
    std::function<ServiceRequestErrorCode(uint8_t, DeviceServicesType)> serviceCall_NoParams;
    std::function<ServiceRequestErrorCode(uint8_t, DeviceServicesType, ServiceParameters_set1 param)> serviceCall_set1;
    std::function<ServiceRequestErrorCode(uint8_t, DeviceServicesType, ServiceParameters_set2 param)> serviceCall_set2;
    std::function<ServiceRequestErrorCode(uint8_t, DeviceServicesType, ServiceParameters_set3 param)> serviceCall_set3;
    std::function<ServiceRequestErrorCode(uint8_t, DeviceServicesType, ServiceParameters_set1 param, const void* owner)> serviceCall_set1_owned;
}DeviceServicesAPI;


typedef struct{
    std::function<bool(uint8_t, uint16_t)>  requestNewExtendedMemorySpace;
    std::function<void(uint8_t)>            releaseExtendedMemorySpace;
    std::function<uint8_t*(uint8_t, uint16_t*)>  getExtMemoryPtrByDeviceId;
    std::function<uint16_t(void)>           getCurrentMemoryUsage;
}ExtendedMemoryCtrlAPI;

typedef enum
{
    e_ACCESS_LEVEL_NONE = 10,
    e_ACCESS_LEVEL_SERVICE_MODE
}SecurityAccessLevelType;

typedef struct
{
    enum Type{
        INFO,
        WARNING,
        ERROR
    };

    String title;
    String body;
    String time;
    Type type = INFO;

    String toJson(){
        String json = "";
        json += "{";
        json += "\"title\": \""+ title +"\",";
        json += "\"body\": \""+ body +"\",";
        json += "\"time\": \""+ time +"\",";
        json += "\"type\": "+ String((int)type);
        json += "}";
        return json;
    }
}UserInterfaceNotification;

typedef struct{
    std::function<bool(UserInterfaceNotification&)> createNotification;
    std::function<bool(UserInterfaceNotification&, uint32_t)> createNotificationWithTimeout;
    std::function<uint8_t(void)> getActiveNotificationsCount;
    std::function<UserInterfaceNotification(void)> getOldestNotification;
}UINotificationsControlAPI;
/**
 * @class RFButtonsControlAPI
 * @brief Controls RF learning and reports the current state of the button registry.
 */

struct RFButtonsControlAPI{
    std::function<void()> startLearningMode;
    std::function<void()> resetConnectedButtons;
    std::function<void(uint32_t)> deleteConnectedButton;
    std::function<size_t()> getConnectedButtonCount;
    std::function<bool()> isLearningActive;
};


typedef struct
{
    std::function<bool(String&)> setDeviceCfgViaJson;
    std::function<String()> getDeviceCfgJson;
    std::function<bool(JsonDocument&)> loadConfigFromFile;
}DeviceConfigManipulationAPI;
/**
 * @class NetworkNodeInfo
 * @brief Represents the Network Node Info data structure.
 */

struct NetworkNodeInfo{
    enum NodeType{
        Master,
        Slave,
        Unknown
    } nodeType;
    MessageUDP::IPAddr nodeIP;
};
/**
 * @class ServiceInformation
 * @brief Represents the Service Information data structure.
 */

struct ServiceInformation{
    uint32_t ramTotal = 0;
    uint32_t ramFree = 0;
    uint32_t ramUsed = 0;
    float coreTemperature = 0.0f;
};

namespace DigitalEvent{
    struct __attribute__((packed)) Event{
        uint8_t mappingId;
        uint32_t deviceId;
        uint8_t actionId;
    };

    static_assert(sizeof(Event) == 6, "DigitalEvent NVM record size must remain backwards compatible");
    static_assert(offsetof(Event, mappingId) == 0 && offsetof(Event, deviceId) == 1 && offsetof(Event, actionId) == 5,
                  "DigitalEvent NVM field offsets must not change");

    inline constexpr uint8_t MAX_ENABLING_CONDITIONS = 20;
    inline constexpr uint8_t MAX_CONDITIONS_PER_MAPPING = 3;
    inline constexpr uint8_t MAX_EVENT_MAPPINGS =
        ((e_BLOCK_DIGITAL_EVENT_6 - e_BLOCK_DIGITAL_EVENT_1 + 1) * PERSISTENT_DATABLOCK_SIZE - 2) /
        (sizeof(uint64_t) + sizeof(Event));

    struct __attribute__((packed)) EnablingCondition
    {
        uint8_t conditionId = 0;
        uint32_t deviceId = 0;
        uint8_t predicateId = 0;
    };

    struct __attribute__((packed)) MappingConditions
    {
        uint8_t mappingId = 0;
        uint8_t conditionIds[MAX_CONDITIONS_PER_MAPPING] = {0, 0, 0};
    };

    static_assert(sizeof(EnablingCondition) == 6, "Enabling-condition NVM record must remain compact");
    static_assert(sizeof(MappingConditions) == 4, "Mapping-condition NVM record must remain compact");
}

namespace RtcEvent
{
    inline constexpr uint8_t MAX_EVENTS = 10;

    enum class Recurrence : uint8_t
    {
        ONCE = 0,
        INTERVAL_HOURS = 1,
        DAILY = 2,
        WEEKLY = 3
    };

    struct __attribute__((packed)) Schedule
    {
        uint64_t eventId = 0;
        uint32_t anchorEpoch = 0;
        uint16_t intervalHours = 0;
        Recurrence recurrence = Recurrence::ONCE;
        uint8_t weekdayMask = 0;
    };

    static_assert(sizeof(Schedule) == 16, "RTC event NVM record size must remain stable");
}

#endif
