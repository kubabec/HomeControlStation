/**
 * @file WarmColdLedStrip.hpp
 * @brief Driver for dual-channel warm/cold LED strip with color temperature control.
 */
#ifndef WARMCOLD_LED_STRIP_H
#define WARMCOLD_LED_STRIP_H

#include "Arduino.h"
#include "devices/device.hpp"

/**
 * @class WarmColdLedStrip
 * @brief Represents a dual-channel LED strip with independent warm and cold PWM outputs.
 * 
 * Supports:
 * - Independent brightness control (0-100%)
 * - Color temperature adjustment (0=cold, 100=warm)
 * - 1.5-second on/off fades and 3-second brightness adjustment fades
 * - Persistent storage via ExtendedMemory with 20-minute NVM timer
 * - activeLow/activeHigh configuration per channel
 * - Independent GPIO pin configuration for warm and cold channels
 * 
 * Configuration layout (Custom Bytes):
 *   [0] - Brightness support (always 1)
 *   [1] - Warm activation state (0=activeLow, 1=activeHigh)
 *   [2] - Cold activation state (0=activeLow, 1=activeHigh)
 *   [3] - Warm min PWM (0-255)
 *   [4] - Warm max PWM (0-255)
 *   [5] - Cold min PWM (0-255)
 *   [6] - Cold max PWM (0-255)
 *   [7] - Cold channel GPIO pin number
 * Runtime description bytes [8] and [9] publish brightness and color temperature.
 */
class WarmColdLedStrip : public Device
{
private:
    // Device metadata
    bool isOn = false;
    uint8_t deviceId;
    String deviceName;
    uint8_t roomId;
    int warmPinNumber;
    int coldPinNumber;

    // Brightness control
    int currentBrightness = 0;
    int targetBrightness = 0;
    int lastBrightnessBeforeOff = 100;
    int animationStartBrightness = 0;
    static constexpr unsigned long powerAnimationTimeMS = 1500;
    static constexpr unsigned long brightnessAnimationTimeMS = 3000;
    unsigned long animationDurationMS = powerAnimationTimeMS;
    unsigned long brightnessAnimationStartTime = 0;

    // Color temperature control
    int currentColorTemp = 50; // 0=cold, 100=warm
    int lastColorTempBeforeOff = 50;

    // PWM configuration
    bool warmActiveLow = true;
    bool coldActiveLow = true;
    uint8_t warmMinPwm = 0;
    uint8_t warmMaxPwm = 255;
    uint8_t coldMinPwm = 0;
    uint8_t coldMaxPwm = 255;
    int lastWarmPwm = -1;
    int lastColdPwm = -1;

    // NVM persistence
    uint8_t* extendedMemoryPtr = nullptr;
    std::function<void(void)> m_reportNvmDataChangedCbk;
    bool nvmUpdatePending = false;
    bool persistenceErrorReported = false;
    unsigned long lastChangeTime = 0;
    const unsigned long nvmUpdateDelayMS = 20 * 60 * 1000; // 20 minutes

    // Internal state tracking
    // Helper methods
    int mapBrightness(int brightness, bool isWarmChannel);
    void startAnimation(int brightness, unsigned long durationMS);
    void applyPwm();
    void brightnessAnimationHandler();
    void updateNvmIfPending();

public:
    /**
     * @brief Creates a WarmColdLedStrip from configuration.
     * @param warmPin GPIO pin for warm channel control.
     * @param coldPin GPIO pin for cold channel control (independent).
     * @param devName Display name.
     * @param a_deviceId Unique runtime identifier.
     * @param a_roomId Zone association.
     */
    WarmColdLedStrip(int warmPin, int coldPin, String devName, uint8_t a_deviceId, uint8_t a_roomId);

    /**
     * @brief Restores device from persisted device description.
     * @param description Persistent metadata snapshot.
     * @param warmPin GPIO pin for warm channel.
     * @param coldPin GPIO pin for cold channel.
     */
    WarmColdLedStrip(DeviceDescription& description, uint8_t warmPin, uint8_t coldPin);

    /**
     * @brief Restores device from NVM configuration slot.
     * @param nvmData Configuration payload saved in non-volatile memory.
     */
    WarmColdLedStrip(DeviceConfigSlotType nvmData, std::function<void(void)> callback);

    static bool isConfigurationValid(const DeviceConfigSlotType& config);

    // State control
    void turnOn();
    void turnOff();
    bool getState();

    // Brightness control
    void changeBrightness(int requestedBrightness);
    int getBrightness();
    int getTargetBrightness();

    // Color temperature control
    void changeColorTemp(int requestedColorTemp);
    int getColorTemp();
    int turnCold();  // changeColorTemp(0)
    int turnWarm();  // changeColorTemp(100)

    // Quick presets
    int brightness25();
    int brightness50();
    int brightness75();

    // Metadata accessors
    String getName();
    uint8_t getDeviceId();
    uint8_t getRoomId();

    // Device interface
    virtual void init();
    virtual void cyclic();
    virtual uint8_t getDeviceIdentifier();
    virtual uint8_t getDeviceType();
    virtual DeviceDescription getDeviceDescription();
    virtual uint16_t getExtendedMemoryLength();

    // Service dispatching
    virtual ServiceRequestErrorCode service(DeviceServicesType serviceType);
    virtual ServiceRequestErrorCode service(DeviceServicesType serviceType, ServiceParameters_set1 param);
    virtual ServiceRequestErrorCode service(DeviceServicesType serviceType, ServiceParameters_set2 param);
    virtual ServiceRequestErrorCode service(DeviceServicesType serviceType, ServiceParameters_set3 param);

    // Extended memory callback
    void setNvmDataChangedCallback(std::function<void(void)> callback);
};

#endif
