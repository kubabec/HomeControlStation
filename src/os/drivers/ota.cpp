#include "os/drivers/ota.hpp"
#include "os/datacontainer/DataContainer.hpp"
#include "os/Logger.hpp"
#include "os/drivers/softwareupdater.hpp"
#include <Update.h>
#include <esp_ota_ops.h>

#ifdef SUPERMINI
#include <WiFi.h>
#endif

#include "esp_task_wdt.h"

/**
 * @file src/os/drivers/ota.cpp
 * @brief Driver implementations for the Home Control Station OS.
 */

void OTA::init(const String hostname, const String password)
{
    // Port defaults to 3232
    // ArduinoOTA.setPort(3232);

    ArduinoOTA.setHostname(hostname.c_str());

    // No authentication by default
    ArduinoOTA.setPassword(password.c_str());
    ArduinoOTA.setRebootOnSuccess(false);

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
    if (running)
        Serial.printf("ArduinoOTA running partition: %s (%u bytes)\n", running->label, static_cast<unsigned>(running->size));
    if (next)
        Serial.printf("ArduinoOTA next partition: %s (%u bytes)\n", next->label, static_cast<unsigned>(next->size));
    else
        Serial.println("ArduinoOTA: no inactive application partition");

    ArduinoOTA.onStart([]() {
        // Disable watchdog to avoid reset during OTA
        esp_task_wdt_delete(NULL); // disable watchdog during OTA update
        String type;
        if (ArduinoOTA.getCommand() == U_FLASH)
            type = "sketch";
        else // U_SPIFFS
            type = "filesystem";

        // NOTE: if updating SPIFFS this would be the place to unmount SPIFFS using SPIFFS.end()
        Logger::log("Start updating " + type);
    });
    ArduinoOTA.onEnd([]() {
        Logger::log("\nEnd");

        std::any_cast<ResetDeviceCallback>(DataContainer::getSignalValue(CBK_RESET_DEVICE))(
            1000, RestartReason::FirmwareUpdate);

    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        Serial.printf("Progress: %u%%\r", (progress / (total / 100)));
    });
    ArduinoOTA.onError([](ota_error_t error) {
        Serial.printf("ArduinoOTA error[%u]", error);
        if (error == OTA_BEGIN_ERROR || error == OTA_END_ERROR)
            Serial.printf(": %s", Update.errorString());
        Serial.println();
        if (error == OTA_AUTH_ERROR)
            Logger::log("Auth Failed");
        else if (error == OTA_BEGIN_ERROR)
            Logger::log("Begin Failed");
        else if (error == OTA_CONNECT_ERROR)
            Logger::log("Connect Failed");
        else if (error == OTA_RECEIVE_ERROR)
            Logger::log("Receive Failed");
        else if (error == OTA_END_ERROR)
            Logger::log("End Failed");
    });
    ArduinoOTA.setMdnsEnabled(false);
    ArduinoOTA.begin();
    Logger::log("OTA Ready");
    Logger::log(WiFi.localIP().toString());
}

void OTA::cyclic()
{
    if (SoftwareUpdater::isBusy())
        return;
    ArduinoOTA.handle();
}
