#ifndef SIGNALS_H
#define SIGNALS_H

#define NUMBER_OF_SIGNALS 63

/**
 * @file include/os/datacontainer/signals.hpp
 * @brief Data container and persistence definitions for the Home Control Station operating system.
 */

enum Signal
{
    /* Type: bool , somme description */
    SIG_KEEP_ALIVE_RECEIVED = 0,
    /* Type: int , not used yet */
    SIG_CONNECTION_STATUS,    
    /* Type: std::vector<DeviceDescription> - zbiór lokalnych Devices information*/
    SIG_LOCAL_COLLECTION,
    /* Type: std::vector<DeviceDescription> - Devices information*/
    SIG_DEVICE_COLLECTION,
    /* Type: std::vector<DeviceDescription> - zbior urządzeń na innych nodach */
    SIG_REMOTE_COLLECTION,
    /* Type: bool - is http server running*/
    SIG_IS_HTTP_SERVER,
    /* Type: bool - is controll remote server or client, TRUE-server, FALSE-client */
    SIG_IS_RC_SERVER,
    /* Type: NodeConfiguration - value of device configuration provided by ConfigProvider when EEPROM data read succeeded */
    SIG_DEVICE_CONFIGURATION,
    /* Type: DeviceConfigManipulationAPI - callback to parse and apply device configuration using String class */
    SIG_SET_CONFIG_VIA_JSON_STRING,
    /* Type: String - current IP Address */
    SIG_IP_ADDRESS_STRING,
    /* Type: uint32 - current IP Address  as 4 bytes */
    SIG_IP_ADDRESS,
    /* Type: std:function<bool(PersistentDatablockID, uint8_t*)> - change/set NVM datablock with given ID */
    CBK_SET_NVM_DATABLOCK,
    /* Type: std:function<bool(PersistentDatablockID, uint8_t*)> - read NVM datablock with given ID */
    CBK_GET_NVM_DATABLOCK,
    /* TYpe: ConfigSlotsDataType - container with hardware pins configuration and logical devices extraction */
    SIG_CONFIG_SLOTS,
    /* Type: ResetDeviceCallback - callback to reboot after a delay in milliseconds */
    CBK_RESET_DEVICE,
    /* TYpe: std::array<SystemErrorType, ERR_MONT_ERROR_COUNT> - container with actual system error data */
    SIG_SYSTEM_ERROR_LIST,
    /* Reserved former erase callback slot */
    SIG_RESERVED_MASS_ERASE,
    /* Type: std:function<bool(RequestType, bool)> - callback to signal receivers */
    CBK_REGISTER_REQUEST_RECEIVER,
    /* Type: std:function<bool(ResponseType, bool)> - callback to signal receivers */
    CBK_REGISTER_RESPONSE_RECEIVER,


    /* Type: std:function<void(uin8_t, bool)> - callback to response RcRequest uint8_t - response ID, bool - on/off */
    CBK_RESPONSE,
    /* TYpe: uint16_t - hash representing current runtime state including configuration and devices states */
    SIG_RUNTIME_NODE_HASH,
    /* Type: std::vector<DeviceDescription> - Internal tunel!! only to be used between RCServer <-> RCDevicesManager*/
    SIG_RC_DEVICES_INTERNAL_TUNNEL,
    /* Type: std:function<void(RcRequest&)> - callback add new generic RcRequest to RcServer for processing */
    CBK_CREATE_RC_REQUEST,
    /* Type: DeviceServicesAPI - set of services functions provided by Device Manager to Device Provider */
    SIG_LOCAL_DEVICE_SERVICES,
    /* Type: DeviceServicesAPI - set of services functions provided by RemooteDevicesManager to Device Provider */
    SIG_REMOTE_DEVICE_SERVICES,
    /* Type: DeviceServicesAPI - set of services functions provided by DeviceProvider to users */
    SIG_DEVICE_SERVICES,
    /* Type: SecurityAccessLevelType - security access to prevent unauthorized changes */
    SIG_SECURITY_ACCESS_LEVEL,
    /* Type: std:function<void(String)> - callback to try access level change in OS */
    CBK_SECURITY_ACCESS_LEVEL_CHANGE_VIA_STRING,
    /* Type: uint64_t - Device MAC address */
    SIG_MAC_ADDRESS,
    /* Type: UINotificationsControlAPI - set of functions to controle UI notifications */
    SIG_UI_NOTIFICATIONS_CONTROL,
    /* Type: std::Function<void(void)> - callback to calculate runtime node hash */
    CBK_CALCULATE_RUNTIME_NODE_HASH,
    /* Type: std::function<void(DeviceDescription&, uint16_t)> - callback update RC slave info when RC response is received */
    CBK_UPDATE_RC_SLAVE_INFORMATION,
    /* Type: ExtendedMemoryCtrlAPI - function set to use extended memory for devices functionality */
    SIG_EXT_MEM_CTRL_API,
    /* Type: std::function<void(String)> - new pin setup creation via JSON callback */
    SIG_SET_DEVICES_CONFIG_VIA_JSON,


    
    /* Type: std::function<RtcTime()> - TimeMaster: current local time */
    CBK_GET_CURRENT_TIME,


    /* Type: DeviceConfigManipulationAPI - new pin setup creation via JSON callback */
    CBK_GET_ROOMS_CFG_JSON,

    CBK_DISPLAY_RAM_USAGE,

    /* std::vector<NetworkNodeInfo> - info about other network nodes proviceded by master */
    SIG_NETWORK_NODES_INFO,

    /*  std::function<void(void)> */
    CBK_START_NVM_SAVE_TIMER,

    SIG_STARTUP_TIME,

    /* Type: std::function<void(uint64_t)> - backward-compatible event callback */
    CBK_FIRE_DIGITAL_EVENT,

    /* Type: std::function<void(uint64_t, const String&)> - source-aware event callback */
    CBK_FIRE_DIGITAL_EVENT_WITH_SOURCE,

    SIG_DIGITAL_EVNT_MAPPING,

    CBK_UPDATE_DIG_EVNT_TABLE,

    /* Type: RFButtonsControlAPI - RFManager: button registry and on-demand learning */
    SIG_RF_BUTTONS_CTRL_API,

    SIG_LAST_KNOWN_MASTER_IP_ADDR,

    CBK_RECONNECT_WIFI,

    /* Type: RoomNamesMapping - configured room ID-to-name mapping */
    SIG_ROOM_NAMES_MAPPING,
    /* Type: std::function<void(void)> - restore old WiFi credentials and reboot */
    CBK_RESTORE_OLD_WIFI_CREDENTIALS_AND_REBOOT,
    /* Type: std::function<bool(const DayTimeRanges&, int8_t)> - ConfigProvider: validate and persist day time ranges and time zone */
    CBK_SET_DAY_TIME_CONFIG,
    /* Type: std::function<void(const DayTimeRanges&, int8_t)> - TimeMaster: notified after day time config was persisted */
    CBK_DAY_TIME_CONFIG_CHANGED,
    /* Type: std::function<bool(uint8_t)> - TimeMaster: evaluates system enabling condition by ID (true when day time is not configured) */
    CBK_EVALUATE_SYSTEM_CONDITION,
    /* Type: std::vector<uint8_t> - IDs of system enabling conditions currently provided by TimeMaster */
    SIG_SYSTEM_ENABLING_CONDITIONS,
    /* Type: DigitalEventOccurrence - last processed digital event (mapped or not) with source and time; empty eventId/time until first event */
    SIG_LAST_DIGITAL_EVENT,
    /* Type: std::function<RestartReason()> - ConfigProvider: reason recorded for the last restart */
    CBK_GET_LAST_RESET_REASON,
    /* Type: std::function<std::vector<DisplayInfo>()> - DisplayServer: discovered display metadata */
    CBK_GET_KNOWN_DISPLAYS,
    /* Type: std::function<void()> - DigitalEventReceiver: stage event configuration in the NVM mirror */
    CBK_STAGE_DIGITAL_EVENT_CONFIG,
    /* Type: std::function<String()> - ConfigProvider: credentials rollout status as JSON */
    CBK_GET_CREDENTIALS_ROLLOUT_STATUS_JSON,
    /* Type: std::function<String()> - SoftwareUpdater: available firmware releases as JSON */
    CBK_GET_FIRMWARE_VERSIONS_JSON,
    /* Type: std::function<bool()> - ConfigProvider: commit the current NVM mirror */
    CBK_COMMIT_NVM_DATA,
    /* Type: std::function<size_t()> - RemoteDevicesManager: occupied remote-node mapping slots */
    CBK_GET_KNOWN_REMOTE_NODE_COUNT,
    /* Type: std::function<bool()> - RemoteDevicesManager: clear and commit the layout, then schedule a restart */
    CBK_RESET_REMOTE_NODE_LAYOUT,
    /* Type: std::function<void()> - ExtendedMemoryManager: queue an extended-memory save */
    CBK_REQUEST_EXTENDED_MEMORY_SAVE
};
static_assert(CBK_REQUEST_EXTENDED_MEMORY_SAVE < NUMBER_OF_SIGNALS, "NUMBER_OF_SIGNALS too small for Signal enum");
#endif
