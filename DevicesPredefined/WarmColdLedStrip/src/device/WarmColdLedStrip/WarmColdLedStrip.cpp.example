#include <devices/WarmColdLedStrip/WarmColdLedStrip.hpp>
#include "generated/GeneratedEnablingConditions.hpp"
#include "os/Logger.hpp"

// Constructor from pin configuration
WarmColdLedStrip::WarmColdLedStrip(int warmPin, int coldPin, String devName, uint8_t a_deviceId, uint8_t a_roomId)
    : deviceId(a_deviceId), deviceName(devName), roomId(a_roomId), warmPinNumber(warmPin), coldPinNumber(coldPin)
{
}

// Constructor from DeviceDescription
WarmColdLedStrip::WarmColdLedStrip(DeviceDescription& description, uint8_t warmPin, uint8_t coldPin)
    : deviceId(description.deviceId), deviceName(description.deviceName), roomId(description.roomId),
      warmPinNumber(warmPin), coldPinNumber(coldPin)
{
}

// Constructor from NVM configuration
WarmColdLedStrip::WarmColdLedStrip(DeviceConfigSlotType nvmData, std::function<void(void)> callback)
    : deviceId(nvmData.deviceId), deviceName(String(nvmData.deviceName)), roomId(nvmData.roomId),
      warmPinNumber(nvmData.pinNumber), coldPinNumber(nvmData.customBytes[7]),
      m_reportNvmDataChangedCbk(callback)
{
    // Load configuration from custom bytes
    // [0]: brightness support (always 1 for this device)
    // [1]: warm activation state (0=activeLow, 1=activeHigh)
    // [2]: cold activation state (0=activeLow, 1=activeHigh)
    // [3-4]: warm min/max PWM
    // [5-6]: cold min/max PWM
    // [7]: cold channel GPIO pin number

    warmActiveLow = (nvmData.customBytes[1] == 0);
    coldActiveLow = (nvmData.customBytes[2] == 0);
    warmMinPwm = nvmData.customBytes[3];
    warmMaxPwm = nvmData.customBytes[4];
    coldMinPwm = nvmData.customBytes[5];
    coldMaxPwm = nvmData.customBytes[6];

}

bool WarmColdLedStrip::isConfigurationValid(const DeviceConfigSlotType& config)
{
    return config.customBytes[0] == 1 &&
           config.customBytes[3] <= config.customBytes[4] &&
           config.customBytes[5] <= config.customBytes[6];
}

void WarmColdLedStrip::init()
{
    Logger::log("WarmColdLedStrip::init() - Device: " + deviceName + " (ID: " + String(deviceId) + ")");

    pinMode(warmPinNumber, OUTPUT);
    pinMode(coldPinNumber, OUTPUT);

    // Set inactive levels on both channels
    digitalWrite(warmPinNumber, warmActiveLow ? HIGH : LOW);
    digitalWrite(coldPinNumber, coldActiveLow ? HIGH : LOW);

    // Initialize PWM outputs
    lastWarmPwm = warmActiveLow ? 255 : 0;
    lastColdPwm = coldActiveLow ? 255 : 0;
    analogWrite(warmPinNumber, lastWarmPwm);
    analogWrite(coldPinNumber, lastColdPwm);
}

void WarmColdLedStrip::cyclic()
{
    brightnessAnimationHandler();
    updateNvmIfPending();
    applyPwm();
}

void WarmColdLedStrip::turnOn()
{
    Logger::log("WarmColdLedStrip::turnOn() - " + deviceName);

    if (isOn) return;
    brightnessAnimationHandler();
    isOn = true;
    startAnimation(lastBrightnessBeforeOff, powerAnimationTimeMS);
}

void WarmColdLedStrip::turnOff()
{
    Logger::log("WarmColdLedStrip::turnOff() - " + deviceName);

    if (!isOn) return;
    brightnessAnimationHandler();
    isOn = false;
    startAnimation(0, powerAnimationTimeMS);
}

bool WarmColdLedStrip::getState()
{
    return isOn;
}

void WarmColdLedStrip::changeBrightness(int requestedBrightness)
{
    Logger::log("WarmColdLedStrip::changeBrightness() - Value: " + String(requestedBrightness) + "%");

    if (requestedBrightness < 0) requestedBrightness = 0;
    if (requestedBrightness > 100) requestedBrightness = 100;

    brightnessAnimationHandler();
    const bool wasOn = isOn;
    if (requestedBrightness > 0) lastBrightnessBeforeOff = requestedBrightness;
    isOn = requestedBrightness > 0;
    startAnimation(requestedBrightness, (!wasOn || !isOn) ? powerAnimationTimeMS : brightnessAnimationTimeMS);

    nvmUpdatePending = true;
    lastChangeTime = millis();
}

int WarmColdLedStrip::getBrightness()
{
    return currentBrightness;
}

int WarmColdLedStrip::getTargetBrightness()
{
    return targetBrightness;
}

void WarmColdLedStrip::changeColorTemp(int requestedColorTemp)
{
    Logger::log("WarmColdLedStrip::changeColorTemp() - Value: " + String(requestedColorTemp) + "%");

    if (requestedColorTemp < 0) requestedColorTemp = 0;
    if (requestedColorTemp > 100) requestedColorTemp = 100;

    currentColorTemp = requestedColorTemp;
    lastColorTempBeforeOff = requestedColorTemp;

    nvmUpdatePending = true;
    lastChangeTime = millis();
}

int WarmColdLedStrip::getColorTemp()
{
    return currentColorTemp;
}

int WarmColdLedStrip::turnCold()
{
    changeColorTemp(0);
    return SERV_SUCCESS;
}

int WarmColdLedStrip::turnWarm()
{
    changeColorTemp(100);
    return SERV_SUCCESS;
}

int WarmColdLedStrip::brightness25()
{
    changeBrightness(25);
    return SERV_SUCCESS;
}

int WarmColdLedStrip::brightness50()
{
    changeBrightness(50);
    return SERV_SUCCESS;
}

int WarmColdLedStrip::brightness75()
{
    changeBrightness(75);
    return SERV_SUCCESS;
}

String WarmColdLedStrip::getName()
{
    return deviceName;
}

uint8_t WarmColdLedStrip::getDeviceId()
{
    return deviceId;
}

uint8_t WarmColdLedStrip::getRoomId()
{
    return roomId;
}

int WarmColdLedStrip::mapBrightness(int brightness, bool isWarmChannel)
{
    if (brightness <= 0) return 0;
    // Map brightness value to PWM range based on channel configuration
    uint8_t minPwm = isWarmChannel ? warmMinPwm : coldMinPwm;
    uint8_t maxPwm = isWarmChannel ? warmMaxPwm : coldMaxPwm;

    // Linear mapping from 0-100 to minPwm-maxPwm
    int pwmValue = minPwm + (brightness * (maxPwm - minPwm)) / 100;

    // Clamp to valid range
    if (pwmValue < minPwm) pwmValue = minPwm;
    if (pwmValue > maxPwm) pwmValue = maxPwm;

    return pwmValue;
}

void WarmColdLedStrip::startAnimation(int brightness, unsigned long durationMS)
{
    animationStartBrightness = currentBrightness;
    targetBrightness = brightness;
    animationDurationMS = durationMS;
    brightnessAnimationStartTime = millis();
}

void WarmColdLedStrip::brightnessAnimationHandler()
{
    if (currentBrightness == targetBrightness)
    {
        return; // Animation complete
    }

    unsigned long elapsedMS = millis() - brightnessAnimationStartTime;

    if (elapsedMS >= animationDurationMS)
    {
        // Animation finished
        currentBrightness = targetBrightness;
    }
    else
    {
        const int brightnessDelta = targetBrightness - animationStartBrightness;
        currentBrightness = animationStartBrightness + (brightnessDelta * static_cast<long>(elapsedMS)) / static_cast<long>(animationDurationMS);
    }
}

void WarmColdLedStrip::applyPwm()
{
    // Calculate warm/cold ratio based on color temperature
    // colorTemp = 0 => 100% cold, colorTemp = 100 => 100% warm
    int coldRatio = 100 - currentColorTemp;
    int warmRatio = currentColorTemp;

    // Calculate effective PWM values (brightness × ratio)
    int effectiveWarmBrightness = (currentBrightness * warmRatio) / 100;
    int effectiveColdBrightness = (currentBrightness * coldRatio) / 100;

    // Map to hardware PWM range
    int warmPwm = mapBrightness(effectiveWarmBrightness, true);
    int coldPwm = mapBrightness(effectiveColdBrightness, false);

    // Apply activeLow inversion if needed
    warmPwm = warmActiveLow ? (255 - warmPwm) : warmPwm;
    coldPwm = coldActiveLow ? (255 - coldPwm) : coldPwm;

    // analogWrite reconfigures the ESP32 PWM timer, so only call it when duty changes.
    if (warmPwm != lastWarmPwm)
    {
        analogWrite(warmPinNumber, warmPwm);
        lastWarmPwm = warmPwm;
    }
    if (coldPwm != lastColdPwm)
    {
        analogWrite(coldPinNumber, coldPwm);
        lastColdPwm = coldPwm;
    }
}

void WarmColdLedStrip::updateNvmIfPending()
{
    if (!nvmUpdatePending)
    {
        return;
    }

    unsigned long elapsedSinceChange = millis() - lastChangeTime;

    if (elapsedSinceChange >= nvmUpdateDelayMS)
    {
        // 20 minutes elapsed - save to NVM
        if (extendedMemoryPtr != nullptr && m_reportNvmDataChangedCbk)
        {
            extendedMemoryPtr[0] = lastBrightnessBeforeOff;
            extendedMemoryPtr[1] = lastColorTempBeforeOff;

            m_reportNvmDataChangedCbk();

            Logger::log("WarmColdLedStrip::updateNvmIfPending() - Saved to NVM");
            nvmUpdatePending = false;
        }
        else if (!persistenceErrorReported)
        {
            Logger::log("WarmColdLedStrip: cannot persist state without extended memory and NVM callback");
            persistenceErrorReported = true;
        }
    }
}

uint8_t WarmColdLedStrip::getDeviceIdentifier()
{
    return deviceId;
}

uint8_t WarmColdLedStrip::getDeviceType()
{
    return type_WARMCOLDLEDSTRIP;
}

DeviceDescription WarmColdLedStrip::getDeviceDescription()
{
    DeviceDescription desc;
    desc.deviceName = deviceName;
    desc.deviceId = deviceId;
    desc.roomId = roomId;
    desc.deviceType = type_WARMCOLDLEDSTRIP;
    desc.isEnabled = isOn ? 1 : 0;

    // Custom bytes layout:
    // [0]: brightness support (always 1)
    // [1]: warm activation state
    // [2]: cold activation state
    // [3-4]: warm min/max PWM
    // [5-6]: cold min/max PWM
    // [7]: cold channel GPIO pin number
    // [8]: current brightness
    // [9]: current color temp
    // [10+]: reserved

    desc.customBytes[0] = 1; // brightness always supported
    desc.customBytes[1] = warmActiveLow ? 0 : 1;
    desc.customBytes[2] = coldActiveLow ? 0 : 1;
    desc.customBytes[3] = warmMinPwm;
    desc.customBytes[4] = warmMaxPwm;
    desc.customBytes[5] = coldMinPwm;
    desc.customBytes[6] = coldMaxPwm;
    desc.customBytes[7] = coldPinNumber;
    desc.customBytes[8] = isOn ? targetBrightness : lastBrightnessBeforeOff;
    desc.customBytes[9] = currentColorTemp;

    return desc;
}

uint16_t WarmColdLedStrip::getExtendedMemoryLength()
{
    return 2; // 2 bytes: lastBrightness, lastColorTemp
}

void WarmColdLedStrip::setNvmDataChangedCallback(std::function<void(void)> callback)
{
    m_reportNvmDataChangedCbk = callback;
    persistenceErrorReported = false;
}

ServiceRequestErrorCode WarmColdLedStrip::service(DeviceServicesType serviceType)
{
    switch (serviceType)
    {
    case DEVSERVICE_STATE_SWITCH:
        if (isOn)
            turnOff();
        else
            turnOn();
        return SERV_SUCCESS;

    default:
        Logger::log("WarmColdLedStrip::" + String(deviceId) + ": Service {" + String((int)serviceType) + "} not supported (noParam)");
        return SERV_NOT_SUPPORTED;
    }
}

ServiceRequestErrorCode WarmColdLedStrip::service(DeviceServicesType serviceType, ServiceParameters_set1 param)
{
    switch (serviceType)
    {
    case DEVSERVICE_STATE_SWITCH:
        if (param.a > 1) return SERV_EXECUTION_FAILURE;
        if (param.a == 0)
            turnOff();
        else
            turnOn();
        return SERV_SUCCESS;

    case DEVSERVICE_BRIGHTNESS_CHANGE:
        if (param.a > 100) return SERV_EXECUTION_FAILURE;
        changeBrightness(param.a);
        return SERV_SUCCESS;

    case DEVSERVICE_WARMCOLD_TEMP_CHANGE:
        if (param.a > 100) return SERV_EXECUTION_FAILURE;
        changeColorTemp(param.a);
        return SERV_SUCCESS;

    case DEVSERVICE_TURN_COLD:
        turnCold();
        return SERV_SUCCESS;

    case DEVSERVICE_TURN_WARM:
        turnWarm();
        return SERV_SUCCESS;

    case DEVSERVICE_BRIGHTNESS_25:
        brightness25();
        return SERV_SUCCESS;

    case DEVSERVICE_BRIGHTNESS_50:
        brightness50();
        return SERV_SUCCESS;

    case DEVSERVICE_BRIGHTNESS_75:
        brightness75();
        return SERV_SUCCESS;

    default:
        Logger::log("WarmColdLedStrip::" + String(deviceId) + ": Service {" + String((int)serviceType) + "} not supported (param1)");
        return SERV_NOT_SUPPORTED;
    }
}

ServiceRequestErrorCode WarmColdLedStrip::service(DeviceServicesType serviceType, ServiceParameters_set2 param)
{
    Logger::log("WarmColdLedStrip::" + String(deviceId) + ": Service {" + String((int)serviceType) + "} not supported (param2)");
    return SERV_NOT_SUPPORTED;
}

ServiceRequestErrorCode WarmColdLedStrip::service(DeviceServicesType serviceType, ServiceParameters_set3 param)
{
    switch (serviceType)
    {
    case DEVSERVICE_ESP_RESET_ALLOWED:
        return writeResetAllowed(param, !isOn && currentBrightness == targetBrightness);

    case DEVSERVICE_SET_EXT_MEMORY_PTR:
        if (param.size == 2 && param.buff != nullptr)
        {
            extendedMemoryPtr = param.buff;
            persistenceErrorReported = false;
            
            // Restore last brightness and color temp from ExtendedMemory
            if (extendedMemoryPtr[0] <= 100 && extendedMemoryPtr[1] <= 100)
            {
                if (extendedMemoryPtr[0] > 0) lastBrightnessBeforeOff = extendedMemoryPtr[0];
                lastColorTempBeforeOff = extendedMemoryPtr[1];
                currentColorTemp = lastColorTempBeforeOff;
            }
            else Logger::log("WarmColdLedStrip: invalid persisted state, using defaults");
            
            Logger::log("WarmColdLedStrip::" + String(deviceId) + ": ExtendedMemory set, size=" + String(param.size));
            return SERV_SUCCESS;
        }
        Logger::log("WarmColdLedStrip: invalid extended memory buffer");
        return SERV_EXECUTION_FAILURE;

    case DEVSERVICE_CHECK_ENABLING_CONDITION:
        return GeneratedEnablingConditions::evaluateService(getDeviceDescription(), param);

    default:
        Logger::log("WarmColdLedStrip::" + String(deviceId) + ": Service {" + String((int)serviceType) + "} not supported (param3)");
        return SERV_NOT_SUPPORTED;
    }
}
