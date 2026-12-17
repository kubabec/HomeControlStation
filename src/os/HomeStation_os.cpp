#include <os/HomeStation_os.hpp>
#include <DHT.h>
#include <os/Logger.hpp>
#include "esp_adc_cal.h"
#include "build_info.h"
#include "os/tools/RuntimeNodeHash.hpp"

#include <HTTPClient.h>
#include <ArduinoJson.h>

/**
 * @file src/os/HomeStation_os.cpp
 * @brief Main OS loop, scheduler and lifecycle management for the Home Control Station.
 */

/* GPIO0 is the Guition LCD red MSB and GPIO21 is the LCD pixel clock. */
#if defined(HCS_TARGET_DISPLAY_S3_4INCH)
#define HCS_BOOT_BUTTON_PIN (-1)
#define HCS_ONBOARD_TEMP_SENSOR_PIN (-1)
#else
#define HCS_BOOT_BUTTON_PIN 0
#define HCS_ONBOARD_TEMP_SENSOR_PIN 21
#endif

#if HCS_ONBOARD_TEMP_SENSOR_PIN >= 0
DHT tempSensor(HCS_ONBOARD_TEMP_SENSOR_PIN, DHT11);
#endif

bool OperatingSystem::isHttpServerRunning = false;
bool OperatingSystem::isRCServerRunning = false;
std::optional<RestartReason> OperatingSystem::pendingReset;
int OperatingSystem::resetCountdown = 50;
uint16_t OperatingSystem::runtimeNodeHash = 0;
uint16_t OperatingSystem::uniqueLifecycleId = 0;

bool OperatingSystem::isNvmSaveTimerActive = false;
long long OperatingSystem::nvmSaveTimerValue = 0;

bool serverDailyStatisticsUploaded = false;
const unsigned long statisticsUploadDelay = 45000;       // after startup delay
const unsigned long statisticsUploadInterval = 86400000; // 24h
unsigned long lastStatisticsUploadTime = 0;

long long OperatingSystem::accessLevelGrantedTimeSnapshot = 0;
SecurityAccessLevelType OperatingSystem::currentAccessLevel = e_ACCESS_LEVEL_NONE;

long long uiBlockTime = 0;

ServiceInformation OperatingSystem::displayRamUsage()
{
    /* prevent session expiration in inspection view */
    accessLevelGrantedTimeSnapshot = millis();

    float T = 0.f;
#if HCS_ONBOARD_TEMP_SENSOR_PIN >= 0
    float t = tempSensor.readTemperature();
    if (!isnan(t))
    {
        T = t;
    }
#endif

    ServiceInformation info;
    info.ramTotal = esp_get_free_heap_size();
    info.ramFree = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    info.ramUsed = info.ramTotal - info.ramFree;

    info.coreTemperature = T;

    return info;
}

void OperatingSystem::init()
{
#if HCS_BOOT_BUTTON_PIN >= 0
    pinMode(HCS_BOOT_BUTTON_PIN, INPUT_PULLUP);
#endif

    uniqueLifecycleId = (uint16_t)random(10, 10000);
    DataContainer::setSignalValue(CBK_DISPLAY_RAM_USAGE, static_cast<std::function<ServiceInformation()>>(OperatingSystem::displayRamUsage));

    DataContainer::setSignalValue(CBK_RESET_DEVICE, ResetDeviceCallback{OperatingSystem::reset});
    DataContainer::setSignalValue(CBK_CALCULATE_RUNTIME_NODE_HASH, static_cast<std::function<uint16_t()>>(OperatingSystem::calculateRuntimeNodeHash));
    DataContainer::setSignalValue(CBK_START_NVM_SAVE_TIMER, static_cast<std::function<void()>>(OperatingSystem::activateNvmSaveTimer));

    DataContainer::setSignalValue(
        CBK_SECURITY_ACCESS_LEVEL_CHANGE_VIA_STRING,
        static_cast<std::function<void(String)>>(OperatingSystem::requestSecurityAccessLevelChangeViaString));

    DataContainer::subscribe(SIG_IS_HTTP_SERVER, [](std::any signal)
                             { isHttpServerRunning = (std::any_cast<bool>(signal)); });

    DataContainer::subscribe(SIG_IS_RC_SERVER, [](std::any signal)
                             { isRCServerRunning = (std::any_cast<bool>(signal)); });

    NotificationHandler::init();

    changeSecurityAccessLevel(e_ACCESS_LEVEL_NONE);
    // changeSecurityAccessLevel(e_ACCESS_LEVEL_SERVICE_MODE);
    ConfigProvider::init();
    ExtendedMemoryManager::init();

    calculateRuntimeNodeHash();
    DataContainer::setSignalValue(SIG_RUNTIME_NODE_HASH, static_cast<uint16_t>(runtimeNodeHash));

    // Inicialize device manager, devices settings etc.
    DeviceManager::init();

    // Initialize network settings such as
    // WiFi network connection etc.
    NetworkDriver::init();
    

    if (isHttpServerRunning)
    {
        HomeLightHttpServer::init();
    }

    if (isRCServerRunning)
    {
        RemoteControlServer::init();
        RemoteDevicesManager::init();
        DigitalEventReceiver::init();
#if !defined(HCS_TARGET_DISPLAY_S3_4INCH)
        DisplayServer::init();
#endif
    }
    else
    {
        RemoteControlClient::init();
        DigitalEventTransmitter::init();
    }

    DeviceProvider::init();
    TimeMaster::init();
    RFManager::init();
    SafeResetManager::init();

    /* handle security access level grant to SERVICE MODE if there is no valid config loaded */
    NodeConfiguration currentConfig =
        std::any_cast<NodeConfiguration>(DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION));
    if (!currentConfig.configurationInitialized ||
        !currentConfig.networkCredentialsAvailable /* no network credentials */
    )
    {
        changeSecurityAccessLevel(e_ACCESS_LEVEL_SERVICE_MODE);

        UserInterfaceNotification notif{
            .title = "Service access granted",
            .body = "Device received service mode access due to one of the following reasons: Invalid configuration / No WiFi configured / No local devices configured",
            .type = UserInterfaceNotification::INFO};
        std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
    }

    Logger::log("HomeStationOS:// Init completed.");
}

void OperatingSystem::task2ms()
{
    CyclicProfiler::call("NetworkDriver", NetworkDriver::cyclic);
}

void OperatingSystem::task10ms()
{

    CyclicProfiler::call("DeviceProvider", DeviceProvider::cyclic);

    if (isRCServerRunning)
    {
        CyclicProfiler::call("RemoteControlServer", RemoteControlServer::cyclic);
        CyclicProfiler::call("RemoteDevicesManager", RemoteDevicesManager::cyclic);
    }
    else
    {
        CyclicProfiler::call("RemoteControlClient", RemoteControlClient::cyclic);
    }
    CyclicProfiler::call("DeviceManager", DeviceManager::cyclic);
}

void OperatingSystem::task20ms()
{
#if defined(HCS_TARGET_DISPLAY_S3_4INCH)
    CyclicProfiler::call("DisplayClient", DisplayClient::cyclic);
#else
    if (isRCServerRunning)
    {
        CyclicProfiler::call("DisplayServer", DisplayServer::cyclic);
    }
#endif
}

void OperatingSystem::task50ms()
{
    CyclicProfiler::call("NotificationHandler", NotificationHandler::cyclic);
    CyclicProfiler::call("ExtendedMemoryManager", ExtendedMemoryManager::cyclic);
    CyclicProfiler::call("RFManager", RFManager::cyclic);

    if (pendingReset)
    {
        resetCountdown -= 50;

        if (resetCountdown <= 0)
        {
            if (*pendingReset != RestartReason::ScheduledMaintenance || SafeResetManager::confirmScheduledReset())
            {
                performReset(*pendingReset);
            }
            else
            {
                pendingReset.reset();
            }
        }
    }

    calculateRuntimeNodeHash();
}

void OperatingSystem::task100ms()
{
    if (!pendingReset && SafeResetManager::cyclic())
    {
        reset(500, RestartReason::ScheduledMaintenance);
    }
    if (isHttpServerRunning)
    {
        CyclicProfiler::call("HomeLightHttpServer", HomeLightHttpServer::cyclic);
    }

    if (isRCServerRunning)
    {
        CyclicProfiler::call("DigitalEventReceiver", DigitalEventReceiver::cyclic);
    }
    else
    {
        CyclicProfiler::call("DigitalEventTransmitter", DigitalEventTransmitter::cyclic);
    }
}

void OperatingSystem::activateNvmSaveTimer()
{
    Logger::log("NVM save timer activated.");
    isNvmSaveTimerActive = true;
    nvmSaveTimerValue = millis();
}

void OperatingSystem::handleNvmSaveMech()
{
    if (isNvmSaveTimerActive)
    {
        if (abs(millis() - nvmSaveTimerValue) > (1000 * 60 * 30))
        { /* 30 minutes */
            isNvmSaveTimerActive = false;
            nvmSaveTimerValue = 0;
            Logger::log("NVM save timer expired, saving NVM data.");
            saveNvmData();
        }
        else
        {
            nvmSaveTimerValue -= 1; // - 1 sec
        }
    }
}

void OperatingSystem::task1s()
{
    Serial.print(".");

    static int heartbeatCounter = 0;
    heartbeatCounter++;
    if (heartbeatCounter >= 30)
    {
        Logger::log("< SYSTEM HEARTBEAT > {RAM free: " + String((int)heap_caps_get_free_size(MALLOC_CAP_DEFAULT)) + " bytes}");
        heartbeatCounter = 0;
    }

    handleSecurityAccessLevelExpiration();
    CyclicProfiler::call("TimeMaster", TimeMaster::cyclic);

    detectHwMassEraseRequest();
    handleNvmSaveMech();

    // Upload statistics right after startup, or every 24 hours
    if (isRCServerRunning)
    {
        // First upload after startup
        if (!serverDailyStatisticsUploaded && (millis() > statisticsUploadDelay))
        {
            sendStartupReport();
        }
        // Every 24h upload
        else if (millis() - lastStatisticsUploadTime > statisticsUploadInterval)
        {
            sendStartupReport();
            lastStatisticsUploadTime = millis();
        }
    }
}

void OperatingSystem::reset(uint16_t delay, RestartReason reason)
{
    if (!pendingReset ||
        (*pendingReset == RestartReason::ScheduledMaintenance && reason != RestartReason::ScheduledMaintenance) ||
        (reason == RestartReason::RemoteNodeLayoutReset && *pendingReset != RestartReason::RemoteNodeLayoutReset &&
         *pendingReset != RestartReason::FactoryReset) ||
        (*pendingReset != RestartReason::FactoryReset && reason == RestartReason::FactoryReset))
    {
        pendingReset = reason;
        resetCountdown = delay;
    }
}

void OperatingSystem::saveNvmData()
{
    DeviceManager::flushNvmData();
    if (isHttpServerRunning)
    {
        HomeLightHttpServer::flushNvmData();
    }
    ExtendedMemoryManager::flushNvmData();
    if (isRCServerRunning)
    {
        RemoteDevicesManager::deinit();
    }
    ConfigProvider::flushNvmData();

    DigitalEventReceiver::deinit();
    RFManager::flushNvmData();
}

void OperatingSystem::performReset(RestartReason reason)
{
    // Record that this reset is intentional before any component teardown can fail.
    if (reason != RestartReason::FactoryReset)
    {
        ConfigProvider::deinit(reason);
    }

    DeviceProvider::deinit();

    if (isRCServerRunning)
    {
        RemoteDevicesManager::deinit();
        RemoteControlServer::deinit();
        DigitalEventReceiver::deinit();
#if !defined(HCS_TARGET_DISPLAY_S3_4INCH)
        DisplayServer::deinit();
#endif
    }
    else
    {
        RemoteControlClient::deinit();
        DigitalEventTransmitter::deinit();
    }

#if defined(HCS_TARGET_DISPLAY_S3_4INCH)
    DisplayClient::deinit();
#endif

    DeviceManager::deinit();

    if (isHttpServerRunning)
    {
        HomeLightHttpServer::deinit();
    }

    NetworkDriver::deinit();
    RFManager::deinit();

    NotificationHandler::deinit();
    TimeMaster::deinit();

    ExtendedMemoryManager::deinit();
    /* This app must be last, as it saves NVM data */
    ConfigProvider::deinit(reason);

    ESP.restart();
}

void OperatingSystem::handleSecurityAccessLevelExpiration()
{
    const unsigned timeToExpireAccessLevel = (1000 * 60) * 5; /* 5 minutes */
    /* access level is granted? */
    if (currentAccessLevel > e_ACCESS_LEVEL_NONE)
    {
        if (abs(millis() - accessLevelGrantedTimeSnapshot) > timeToExpireAccessLevel)
        {
            accessLevelGrantedTimeSnapshot = 0;
            currentAccessLevel = e_ACCESS_LEVEL_NONE;
            DataContainer::setSignalValue(SIG_SECURITY_ACCESS_LEVEL, currentAccessLevel);
            Logger::log("Access level unlock expired.");

            /* notification */
            UserInterfaceNotification notif{
                .title = "Device lock/unlock",
                .body = "Unlock time expired, device is locked again.",
                .type = UserInterfaceNotification::INFO};
            std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
        }
    }
}

/* Funkcja do obliczenia unikalnego identyfikatora (hasha) dla bieżącego stanu systemu.*/
uint16_t OperatingSystem::calculateRuntimeNodeHash()
{
    RuntimeNodeHash hash;

    // hash += uniqueLifecycleId;

    /* Get configuration */
    {
        std::any localAny{DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION)};
        if (auto p = std::any_cast<NodeConfiguration>(&localAny))
        {
            NodeConfiguration configuration = *p;
            hash.addByte(configuration.isHttpServer);
            hash.addByte(configuration.isRcServer);
            hash.addByte(configuration.networkCredentialsAvailable);
            hash.addByte(configuration.nodeType);
            hash.addString(configuration.networkSSID);
            hash.addString(configuration.networkPassword);
        }
        else
        {
        }
    }

    /* Get devices data */
    {
        std::any localAny{DataContainer::getSignalValue(SIG_DEVICE_COLLECTION)};
        if (auto p = std::any_cast<std::vector<DeviceDescription>>(&localAny))
        {
            std::vector<DeviceDescription> devicesVector = *p;
            for (auto &device : devicesVector)
            {
                hash.addDevice(device);
            }
        }
        else
        {
        }
    }

    runtimeNodeHash = hash.get();
    DataContainer::setSignalValue(SIG_RUNTIME_NODE_HASH, static_cast<uint16_t>(runtimeNodeHash));
    // Logger::log("New hash : " + String((int)hash));

    return runtimeNodeHash;
}

void OperatingSystem::requestSecurityAccessLevelChangeViaString(String password)
{
    NodeConfiguration currentConfig = std::any_cast<NodeConfiguration>(DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION));
    if (password == currentConfig.panelPassword)
    { /* check is password for the user matches */
        changeSecurityAccessLevel(e_ACCESS_LEVEL_SERVICE_MODE);
    }
    else
    {
        /* notification */
        UserInterfaceNotification notif{
            .title = "Wrong password",
            .body = "Device unlock try failed due to invalid password.",
            .type = UserInterfaceNotification::WARNING};
        std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
    }
}

void OperatingSystem::changeSecurityAccessLevel(SecurityAccessLevelType newAccessLevel)
{

    currentAccessLevel = newAccessLevel;
    accessLevelGrantedTimeSnapshot = millis();
    DataContainer::setSignalValue(SIG_SECURITY_ACCESS_LEVEL, currentAccessLevel);

    /* notification */
    UserInterfaceNotification notif{
        .title = "Device lock/unlock",
        .body = "",
        .type = UserInterfaceNotification::WARNING};

    Logger::log("Access level granted: ");
    switch (currentAccessLevel)
    {
    case e_ACCESS_LEVEL_NONE:
        Logger::log("e_ACCESS_LEVEL_NONE");
        break;

    case e_ACCESS_LEVEL_SERVICE_MODE:

        Logger::log("e_ACCESS_LEVEL_SERVICE_MODE");
        break;

    default:
        Logger::log("INVALID");
        break;
    }
}

void OperatingSystem::sendStartupReport()
{
    if (WiFi.status() != WL_CONNECTED)
        return;

    constexpr const char *SERVER_URL = "https://www.homecontrolstation.pl/hcsOnlineStatistics.php";
    constexpr const char *API_KEY = "H0M3C0N7R0IIS7A7IoN0nLinEStat";

    HTTPClient http;
    http.begin(SERVER_URL);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("X-API-Key", API_KEY);

    // // Prepare statistics content from DataContainer
    int localDevices = 0;
    int remoteDevices = 0;
    int nodesCount = 0;
    std::any localAny{DataContainer::getSignalValue(SIG_LOCAL_COLLECTION)};
    if (auto p = std::any_cast<std::vector<DeviceDescription>>(&localAny))
    {
        localDevices = p->size();
    }

    std::any localAnyRemote{DataContainer::getSignalValue(SIG_REMOTE_COLLECTION)};
    if (auto p = std::any_cast<std::vector<DeviceDescription>>(&localAnyRemote))
    {
        remoteDevices = p->size();
    }

    std::any localAnyNodesCnt = DataContainer::getSignalValue(SIG_NETWORK_NODES_INFO);
    if (auto p = std::any_cast<std::vector<NetworkNodeInfo>>(&localAnyNodesCnt))
    {
        std::vector<NetworkNodeInfo> networkNodes = *p;
        nodesCount = networkNodes.size();
    }

    JsonDocument doc;
    doc["mac"] = WiFi.macAddress();
    doc["devices"] = localDevices + remoteDevices;
    doc["network_nodes"] = nodesCount;
    doc["build_timestamp"] = BUILD_TIMESTAMP;

    String jsonPayload;
    serializeJson(doc, jsonPayload);

    int httpCode = http.POST(jsonPayload);

    if (httpCode > 0)
    {
        Logger::log("Server daily statistics uploaded successfully.");
        lastStatisticsUploadTime = millis();
    }
    else
    {
        Logger::log("Failed to upload server daily statistics.");
    }
    serverDailyStatisticsUploaded = true;

    http.end();
}

void OperatingSystem::detectHwMassEraseRequest()
{
    static uint8_t activationTimeCounter = 0;
    static bool isMassEraseRequestActivated = false;

    if (isMassEraseRequestActivated)
    { /* keep it first, to execute reset in the next execution to avoid reset when bootloader btn is pressed */
        if (digitalRead(0) == 1)
        { /* button was released, reset can be performed */
            isMassEraseRequestActivated = false;
            reset(1000, RestartReason::FactoryReset);
        }
    }

    if (digitalRead(0) == 0)
    { /* Button is pressed */
        activationTimeCounter++;
        // // trigger event TESTCODE
        // std::any_cast<std::function<void(uint64_t)>>(DataContainer::getSignalValue(CBK_FIRE_DIGITAL_EVENT))(5432);
    }
    else
    {
        activationTimeCounter = 0; /* reset activation timer */
    }

    if (activationTimeCounter > 3)
    { /* 5 sec to activate reset */
        isMassEraseRequestActivated = true;
        Logger::log("OS://HW MASS ERASE ACTIVATED.");
    }
}
