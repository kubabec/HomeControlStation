/**
 * @file include/os/app/config/configprovider.hpp
 * @brief Operating-system runtime and networking support for the Home Control Station.
 */

#ifndef CONFIG_PROVIDER_H
#define CONFIG_PROVIDER_H
#include <Arduino.h>
#include <cstddef>
#include <os/datacontainer/DataContainer.hpp>
#include "os/Logger.hpp"


#define SSID_LENGTH 30
#define PASSWORD_LENGTH 30
/**
 * @struct ConfigData
 * @brief Runtime image of the node configuration stored in NVM.
 */
typedef struct
{
    uint8_t safeShutdownFlag = 255;
    uint8_t isHttpServer = 0;
    uint8_t isRcServer = 0;
    uint8_t nodeType = compiledHardwareNodeType();
    char networkSSID[SSID_LENGTH] = {'\0'};
    char networkPassword[PASSWORD_LENGTH] = {'\0'};
    char panelPassword[PASSWORD_LENGTH] = {'\0'};
    uint8_t wifiCredentialsChanged = 0;
    char legacySSID[SSID_LENGTH] = {'\0'};
    char legacyPassword[PASSWORD_LENGTH] = {'\0'};
    uint8_t dayTimeRanges[8] = {255, 255, 255, 255, 255, 255, 255, 255};
    uint8_t timeZoneOffset = 130; // zone + DayTime::TIME_ZONE_NVM_BIAS, default +2
    RestartReason lastResetReason = RestartReason::Unknown;
    uint8_t reserved[78] = {};
    uint8_t configurationState = 0;

    uint16_t getSize()
    {
        return sizeof(uint8_t)  + //isHttpServer
            sizeof(uint8_t) + //isRcServer
            sizeof(uint8_t) + //safeShutdownFlag
            sizeof(uint8_t) + //nodeType
            SSID_LENGTH + // networkSSID
            PASSWORD_LENGTH + // Password
            PASSWORD_LENGTH + // user password
            sizeof(wifiCredentialsChanged) + // wifi credentials changed
            SSID_LENGTH + // legacySSID
            PASSWORD_LENGTH + // legacyPassword
            sizeof(dayTimeRanges) + // dayTimeRanges
            sizeof(timeZoneOffset) + // timeZoneOffset
            sizeof(lastResetReason) + // last reset reason
            sizeof(reserved) + // reserved
            sizeof(configurationState); // configuration state
    }
    /**
     * Prints the configuration to the logger for debugging.
     */    void serialPrint()
    {
        Logger::log(
            "<<<<< - - - - CONFIGURATION - - - - >>>>> "
            "isHttpServer: " + String(isHttpServer) + " "
            "isRcServer: " + String(isRcServer) + " "
            "Type: " + String((int)nodeType) + " "
            "network SSID: " + String(networkSSID) + " "
            "network Password: " + String(networkPassword) + " "
            "Panel Password: " + String(panelPassword) + " "
            "Wi-Fi Credentials Changed: " + String(wifiCredentialsChanged) + " "
            "Legacy SSID: " + String(legacySSID) + " "
            "Legacy Password: " + String(legacyPassword) + " "
            "<<<<< - - - - - - - - - - - - - - - >>>>>"
        );

    }

    /**
     * Stores a network SSID into the configuration block.
     * @param str SSID string to write.
     */
    void setSSID(String& str)
    {
        const char* c_str = str.c_str();
    
        if(str.length() < SSID_LENGTH){
            // Save backup to legacySSID    
            memcpy(legacySSID, networkSSID, SSID_LENGTH);

            memset(networkSSID, '\0', SSID_LENGTH);
            for(uint8_t i = 0; i < str.length(); i++)
            {
                networkSSID[i] = c_str[i];
            }
        }
        else
        {
            Logger::log("Invalid string length given for SSID!");
        }
    }

    /**
     * Stores a Wi-Fi password into the configuration block.
     * @param str Password string to write.
     */
    void setPassword(String& str)
    {
        const char* c_str = str.c_str();
        
        if(str.length() < PASSWORD_LENGTH){
            // Save backup to legacyPassword
            memcpy(legacyPassword, networkPassword, PASSWORD_LENGTH);
            
            memset(networkPassword, '\0', PASSWORD_LENGTH);
            for(uint8_t i = 0; i < str.length(); i++)
            {

                
                networkPassword[i] = c_str[i];
            }
        }
        else
        {
            Logger::log("Invalid string length given for Password!");
        }
    }

    /**
     * Stores the web-panel password into the configuration block.
     * @param str Panel password string to write.
     */
    void setPanelPassword(String& str)
    {
        const char* c_str = str.c_str();
        memset(panelPassword, '\0', PASSWORD_LENGTH);
        if(str.length() < PASSWORD_LENGTH){
            for(uint8_t i = 0; i < str.length(); i++)
            {
                panelPassword[i] = c_str[i];
            }
        }
        else
        {
            Logger::log("Invalid string length given for Password!");
        }
    }
}ConfigData;

static_assert(sizeof(ConfigData) == 244, "ConfigData NVM layout must remain backwards compatible");
static_assert(offsetof(ConfigData, lastResetReason) == 164 && offsetof(ConfigData, configurationState) == 243,
              "Reset reason must use the first reserved byte of the existing NVM layout");
/**
 * @class ConfigProvider
 * @brief Manages the persisted configuration mirror and exposes it to the rest of the OS.
 */

class ConfigProvider 
{

    static ConfigData configRamMirror;
    static PersistentDataBlock dataBlocksRamMirror[PersistentDatablockID::e_NUMBER_OF_PERSISTENT_BLOCKS];
    static uint16_t totalNvmSize;

    static bool nvmDataAvailable;
    static uint8_t restoredPersistentBlockCount;

    static bool isConfigurationInitialized();
    static void updateNodeConfigurationSignal();
    static bool saveRamMirrorToNvm(bool clearExtendedMemory = false);
    static bool readRamMirrorFromNvm();
    static bool setDayTimeConfig(const DayTimeRanges& ranges, int8_t timeZone);
    static RestartReason getLastResetReason();
public:
    static void init();
    static void deinit(RestartReason reason);
    static void cyclic();
    static bool flushNvmData();

    static bool loadConfigFromFile(JsonDocument& doc);
    static bool setConfigViaString(String& configString);
    /**
     * Updates only WiFi SSID, WiFi password and panel password in the RAM mirror (persisted on restart).
     * Requires an unlocked device. Role and node type are left untouched.
     */
    static bool setCredentialsOnly(const String& ssid, const String& wifiPassword, const String& panelPassword);
    static String getConfigJson();

    static bool setDatablock(PersistentDatablockID blockID, uint8_t* data);
    static bool getDatablock(PersistentDatablockID blockID, uint8_t* buffer);

    static void eraseDatablockMemory();
        
    static void restoreOldWiFiCredentialsAndReboot();
};


#endif
