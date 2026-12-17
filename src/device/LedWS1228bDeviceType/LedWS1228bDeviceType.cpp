#include "devices/LedWS1228bDeviceType/LedWS1228bDeviceType.hpp"
#include <vector>
#include "generated/GeneratedEnablingConditions.hpp"
#include "os/Logger.hpp"
#ifdef LED_STRIP_SUPPORTED
static_assert(sizeof(LedStripAnimationProperties) == 5, "LED advanced-controls overhead size is out of sync");
static_assert(sizeof(LedColor) == 3, "LED advanced-controls element size is out of sync");

#ifdef SUPERMINI
const uint8_t maxVirtualLeds = 50;
#else
const uint8_t maxVirtualLeds = 100;
#endif

/**
 * Maps the configured color-order index to the NeoPixel wire order of the strip.
 * 0 keeps the historic behavior (GRB wire order) so devices configured before this field existed are unchanged.
 * Stored content, advanced controls and average colors always stay true RGB; the NeoPixel driver does the remap.
 */
static neoPixelType stripColorOrder(uint8_t configured)
{
    switch (configured)
    {
    case 1:
        return NEO_RGB;
    case 2:
        return NEO_BRG;
    case 3:
        return NEO_RBG;
    case 4:
        return NEO_GBR;
    case 5:
        return NEO_BGR;
    default:
        return NEO_GRB;
    }
}

LedWS1228bDeviceType::LedWS1228bDeviceType(DeviceConfigSlotType nvmData, std::function<void(void)> reportNvmDataChangedCbk)
{
    m_reportNvmDataChangedCbk = reportNvmDataChangedCbk;
    memcpy(&diodesCount, &(nvmData.customBytes[0]), sizeof(uint16_t));

    /* calculate number of virtual diodes based on real count */
    if (diodesCount > maxVirtualLeds)
    {
        // virtualDiodesCount = 100;

        while ((diodesCount / physicalLedsPerVirtualLed) > maxVirtualLeds)
        {
            physicalLedsPerVirtualLed++;
        }

        virtualDiodesCount = (diodesCount / physicalLedsPerVirtualLed);
        Logger::log("VirtualDiodesCount : " + String((int)virtualDiodesCount));
    }
    else
    {
        virtualDiodesCount = diodesCount;
    }

    isOn = false;
    pinNumber = nvmData.pinNumber;
    deviceId = nvmData.deviceId;
    deviceName = String(nvmData.deviceName);
    roomId = nvmData.roomId;
    isInversedOrder = nvmData.customBytes[2];

    adafruit_ws2812b = new Adafruit_NeoPixel(
        // nvmData.customBytes[0], /* leds count */
        // nvmData.pinNumber,
        diodesCount,
        pinNumber,
        stripColorOrder(nvmData.customBytes[4]) + NEO_KHZ800);

    adafruit_ws2812b->begin();

    Logger::log("LedWS1228bDeviceType:// Applying current limit to : " + String((int)nvmData.customBytes[3]) + " for device id : " + String((int)deviceId));

    /* safety check of doubled the same value of current limitation */
    uint8_t currentLimit = (nvmData.customBytes[3] == nvmData.customBytes[19]) ? nvmData.customBytes[3] : 0; /* if current limit is set to 0, use 100% */

    adafruit_ws2812b->setBrightness(currentLimit); /* current limiter usage */
}

ServiceRequestErrorCode LedWS1228bDeviceType::updateExtendedMemoryPtr(uint8_t *ptr, uint16_t size)
{
    ServiceRequestErrorCode retVal = SERV_EXECUTION_FAILURE;
    if (ptr != nullptr && size == getExtendedMemoryLength())
    {
        /* Data with valid length is allocated, pointer can be used */
        extendedMemoryPointer = ptr;

        stripContent[eACTIVE_CURRENT_CONTENT] = (LedColor *)extendedMemoryPointer;
        stripContent[eSAVED_CONTENT_SLOT1] = (LedColor *)((uint8_t *)stripContent[eACTIVE_CURRENT_CONTENT] + (virtualDiodesCount * sizeof(LedColor)));
        stripContent[eSAVED_CONTENT_SLOT2] = (LedColor *)((uint8_t *)stripContent[eSAVED_CONTENT_SLOT1] + (virtualDiodesCount * sizeof(LedColor)));
        stripContent[eSAVED_CONTENT_SLOT3] = (LedColor *)((uint8_t *)stripContent[eSAVED_CONTENT_SLOT2] + (virtualDiodesCount * sizeof(LedColor)));

        /* animation properties are persisted right after the color slots */
        memcpy(&animationProperties, getAnimationPropertiesStorage(), sizeof(LedStripAnimationProperties));

        // We will be using runtime buffer for runtime operations
        // like animations, so we allocate it here
        // and copy the initial content from the active current content.
        runtimeBuffer = (LedColor *)malloc(virtualDiodesCount * sizeof(LedColor));
        memcpy(runtimeBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (virtualDiodesCount * sizeof(LedColor)));

        updateAveragedColor(eACTIVE_CURRENT_CONTENT);
        updateAveragedColor(eSAVED_CONTENT_SLOT1);
        updateAveragedColor(eSAVED_CONTENT_SLOT2);
        updateAveragedColor(eSAVED_CONTENT_SLOT3);

        isContentInitialized = true;

        retVal = SERV_SUCCESS;
    }

    return retVal;
}

void LedWS1228bDeviceType::init()
{
}

void LedWS1228bDeviceType::cyclic()
{

    if (switchOffAnimation != nullptr)
    {
        if (ticksToAnimate == 0)
        {
            if (switchOffAnimation->isInProgress())
            {
                switchOffAnimation->process();
                applyVirtualToRealDiodes();
            }
            else
            {
                switchOffAnimation->restoreColors();
                delete switchOffAnimation;
                switchOffAnimation = nullptr;
            }

            ticksToAnimate = animationWaitTicks; // reset ticks to animate
        }
        else
        {
            ticksToAnimate--;
        }
    }
    else if (ongoingAnimation != nullptr)
    {
        if (ticksToAnimate == 0)
        {
            if (ongoingAnimation->isInProgress())
            {
                ongoingAnimation->process();
                applyVirtualToRealDiodes();
            }
            else
            {
                Logger::log("ON animation completed");
                delete ongoingAnimation;
                ongoingAnimation = nullptr;
            }

            ticksToAnimate = animationWaitTicks; // reset ticks to animate
        }
        else
        {
            ticksToAnimate--;
        }
    }
    else if (liveAnimation != nullptr)
    {
        if (liveAnimationTicksToAnimate == 0)
        {
            if (liveAnimation->isRunning())
            {
                liveAnimation->process();
                applyVirtualToRealDiodes();
            }
            else
            {
                delete liveAnimation;
                liveAnimation = nullptr;
            }
            liveAnimationTicksToAnimate = waitTicksLive; // reset ticks to animate
        }
        else
        {
            liveAnimationTicksToAnimate--;
        }
    }

    /* execute this code whenever there was multiple actions queued */
    if (m_queuedAction != nullptr)
    {
        /* conditions to start the function must be fulfilled */
        if (ongoingAnimation == nullptr && switchOffAnimation == nullptr && liveAnimation == nullptr)
        {
            m_queuedAction();         // execute queued action if exists
            m_queuedAction = nullptr; // reset queued action
        }
    }
}

void LedWS1228bDeviceType::createLiveAnimation()
{
    /* this function shall be forbiden when enabling animation is ongoing */
    if (ongoingAnimation != nullptr)
    {
        return;
    }

    if (liveAnimation != nullptr)
    {
        delete liveAnimation; // delete previous animation if it exists
    }

    // switch (animationProperties.liveAnimationSpeed)
    // {
    // case 0: // slow
    //     waitTicksLive = 12;
    //     break;
    // case 1: // medium
    //     waitTicksLive = 7;
    //     break;
    // case 2: // fast
    //     waitTicksLive = 4;
    //     break;
    // default:
    //     waitTicksLive = 7; // default value
    // }

    waitTicksLive = 7;

    liveAnimation = new ComplexSequenceAnimation();

    liveAnimation->initialize(runtimeBuffer, virtualDiodesCount);
    liveAnimation->start(); // start from beginning
}

void LedWS1228bDeviceType::stopLiveAnimation()
{
    if (liveAnimation != nullptr)
    {
        liveAnimation->stop(); // stop live animation if it is running
        delete liveAnimation;
        liveAnimation = nullptr;

        memcpy(runtimeBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (virtualDiodesCount * sizeof(LedColor)));
        stripOn();
    }
}

bool LedWS1228bDeviceType::isSwitchAnimationInProgress()
{
    return ongoingAnimation != nullptr || switchOffAnimation != nullptr || m_queuedAction != nullptr;
}

bool LedWS1228bDeviceType::isStripInitialized()
{
    return (adafruit_ws2812b != nullptr);
}

void LedWS1228bDeviceType::applyColors()
{
    if (isContentInitialized)
    {
        if (liveAnimation != nullptr)
        {
            liveAnimation->stop(); // stop live animation if it is running
            delete liveAnimation;
            liveAnimation = nullptr;
        }

        updateAveragedColor(eACTIVE_CURRENT_CONTENT);

        if (ongoingAnimation != nullptr)
        {
            delete ongoingAnimation;
        }

        createEnablingAnimation();

        if (!isOn)
        {
            ongoingAnimation->start(true); // start from beginning
        }
        else
        {
            ongoingAnimation->start(false); // start from beginning
        }

        isOn = true;
    }
}

void LedWS1228bDeviceType::setColors(LedColor *ledsArray, uint16_t count)
{
    if (isContentInitialized)
    {
        if (count == virtualDiodesCount)
        {
            memcpy(stripContent[eACTIVE_CURRENT_CONTENT], ledsArray, (count * sizeof(LedColor)));
            memcpy(runtimeBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (count * sizeof(LedColor)));
            applyColors();
        }
    }
}

void LedWS1228bDeviceType::getDetailedColors(LedColor *memoryBuffer, uint16_t count)
{
    if (isContentInitialized)
    {
        if (count == virtualDiodesCount)
        {
            memcpy(memoryBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (count * sizeof(LedColor)));
        }
    }
}

ServiceRequestErrorCode LedWS1228bDeviceType::applyContent(LedStripContentIndex contentIndex)
{
    ServiceRequestErrorCode retVal = SERV_EXECUTION_FAILURE;

    if (isContentInitialized && contentIndex > eACTIVE_CURRENT_CONTENT && contentIndex < eDIFFERENT_CONTENTS_COUNT)
    {
        Logger::log("LedWS1228bDeviceType:// requested load content " + String((int)contentIndex));
        memcpy(/* copy data from requested content to active content */
               stripContent[eACTIVE_CURRENT_CONTENT],
               stripContent[contentIndex],
               (virtualDiodesCount * sizeof(LedColor)));

        memcpy(runtimeBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (virtualDiodesCount * sizeof(LedColor)));

        applyColors();
        retVal = SERV_SUCCESS;
    }

    return retVal;
}

ServiceRequestErrorCode LedWS1228bDeviceType::saveContentAs(LedStripContentIndex contentIndex)
{
    ServiceRequestErrorCode retVal = SERV_EXECUTION_FAILURE;

    if (isContentInitialized && contentIndex > eACTIVE_CURRENT_CONTENT && contentIndex < eDIFFERENT_CONTENTS_COUNT)
    {
        Logger::log("LedWS1228bDeviceType:// requested overwrite content " + String((int)contentIndex));
        Logger::log("contentIndex : " + String((int)contentIndex));
        memcpy(/* copy data from active content to choosen content slot */
               stripContent[contentIndex],
               stripContent[eACTIVE_CURRENT_CONTENT],
               (virtualDiodesCount * sizeof(LedColor)));

        Logger::log("Slot saved");

        averagedColors[contentIndex] = averagedColors[eACTIVE_CURRENT_CONTENT];

        Logger::log("memoryAveragedColors saved");

        retVal = SERV_SUCCESS;

        /* this action will affect NVM data */
        if (m_reportNvmDataChangedCbk)
        {
            m_reportNvmDataChangedCbk();
        }
    }

    return retVal;
}

void LedWS1228bDeviceType::stripOn()
{
    applyColors();
}

void LedWS1228bDeviceType::stripOff()
{
    /* this function shall be forbiden when  live animation is ongoing */
    if (liveAnimation != nullptr)
    {
        return;
        // liveAnimation->stop(); // stop live animation if it is running
        // delete liveAnimation;
        // liveAnimation = nullptr;

        // memcpy(runtimeBuffer, stripContent[eACTIVE_CURRENT_CONTENT], (virtualDiodesCount * sizeof(LedColor)));
    }

    if (switchOffAnimation != nullptr)
    {
        delete switchOffAnimation;
    }
    createDisablingAnimation();
    switchOffAnimation->start(false);
}

bool isNotBlack(LedColor color)
{
    return !(color.r == 0 && color.g == 0 && color.b == 0);
}

void LedWS1228bDeviceType::updateAveragedColor(LedStripContentIndex content)
{
    int avgRed = 0;
    int avgGreen = 0;
    int avgBlue = 0;

    int skipped = 0;

    for (uint16_t i = 0; i < virtualDiodesCount; i++)
    {
        if (isNotBlack(stripContent[content][i]))
        {
            avgRed += stripContent[content][i].r;
            avgGreen += stripContent[content][i].g;
            avgBlue += stripContent[content][i].b;
        }
        else
        {
            skipped++;
        }
    }

    const uint16_t activeColorCount = virtualDiodesCount - skipped;
    if (activeColorCount == 0)
    {
        averagedColors[content] = {0, 0, 0};
        return;
    }

    avgRed = (int)((float)avgRed / (float)activeColorCount);
    avgGreen = (int)((float)avgGreen / (float)activeColorCount);
    avgBlue = (int)((float)avgBlue / (float)activeColorCount);

    averagedColors[content].r = (uint8_t)avgRed;
    averagedColors[content].g = (uint8_t)avgGreen;
    averagedColors[content].b = (uint8_t)avgBlue;
}

uint8_t *LedWS1228bDeviceType::getAnimationPropertiesStorage()
{
    return extendedMemoryPointer + (virtualDiodesCount * eDIFFERENT_CONTENTS_COUNT * sizeof(LedColor));
}

void LedWS1228bDeviceType::saveAnimationProperties()
{
    if (extendedMemoryPointer != nullptr)
    {
        memcpy(getAnimationPropertiesStorage(), &animationProperties, sizeof(LedStripAnimationProperties));
    }
}

uint16_t LedWS1228bDeviceType::getExtendedMemoryLength()
{
    return ((virtualDiodesCount * eDIFFERENT_CONTENTS_COUNT) * sizeof(LedColor)) + sizeof(LedStripAnimationProperties);
}

uint8_t LedWS1228bDeviceType::getDeviceIdentifier()
{
    return deviceId;
}
uint8_t LedWS1228bDeviceType::getDeviceType()
{
    return type_LED_STRIP;
}

ServiceRequestErrorCode LedWS1228bDeviceType::service(DeviceServicesType serviceType)
{
    switch (serviceType)
    {
    default:
        return SERV_NOT_SUPPORTED;
    };
}
ServiceRequestErrorCode LedWS1228bDeviceType::service(DeviceServicesType serviceType, ServiceParameters_set1 param)
{
    if (serviceType == DEVSERVICE_STATE_SWITCH && !isContentInitialized)
    {
        return SERV_EXECUTION_FAILURE;
    }

    /* ON/OFF animation must always finish, so state/content changes are rejected meanwhile */
    if ((serviceType == DEVSERVICE_STATE_SWITCH || serviceType == DEVSERVICE_LED_STRIP_SWITCH_CONTENT) &&
        isSwitchAnimationInProgress())
    {
        Logger::log("Ongoing animation in progress, service request cannot be processed");
        return SERV_BUSY;
    }

    switch (serviceType)
    {
    case DEVSERVICE_STATE_SWITCH:
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_STATE_SWITCH, param.a: " + String((int)param.a));
        if (param.a == 2)
        {
            param.a = isOn ? 0 : 1;
        }

        if (param.a == 1)
        {
            if (!isOn)
            {
                stripOn();
                isOn = true;
            }
        }
        else
        {
            if (isOn)
            {
                if (liveAnimation != nullptr)
                {
                    m_queuedAction = [this]()
                    { this->stripOff(); };
                    stopLiveAnimation();
                }
                else
                {
                    stripOff();
                }
                isOn = false;
            }
        }
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_STATE_SWITCH completed");
        return SERV_SUCCESS;

    case DEVSERVICE_LED_STRIP_SAVE_CONTENT:
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_LED_STRIP_SAVE_CONTENT, param.a: " + String((int)param.a));
        return saveContentAs((LedStripContentIndex)param.a);

    case DEVSERVICE_LED_STRIP_SWITCH_CONTENT:
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_LED_STRIP_SWITCH_CONTENT, param.a: " + String((int)param.a));
        return applyContent((LedStripContentIndex)param.a);
    case DEVSERVICE_LIVE_ANIMATION:
        if (isSwitchAnimationInProgress())
        {
            Logger::log("Ongoing animation in progress, service request cannot be processed");
            return SERV_BUSY;
        }

        Logger::log("<" + deviceName + "> Service: DEVSERVICE_LIVE_ANIMATION, param.a: " + String((int)param.a));
        if (param.a == 1 && liveAnimation == nullptr) // start animation
        {
            /* Strip is off, we must start switch on animation and queue live for later */
            if (!isOn)
            {
                m_queuedAction = [this]()
                { this->createLiveAnimation(); };
                stripOn();
            }
            else /* otherwise just run the animation */
            {
                createLiveAnimation();
            }
        }
        else if (param.a == 0 && liveAnimation != nullptr) // stop animation
        {
            stopLiveAnimation();
        }
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_LIVE_ANIMATION completed");
        return SERV_SUCCESS;
    default:
        return SERV_NOT_SUPPORTED;
    };
}
ServiceRequestErrorCode LedWS1228bDeviceType::service(DeviceServicesType serviceType, ServiceParameters_set2 param)
{
    switch (serviceType)
    {
    default:
        return SERV_NOT_SUPPORTED;
    };
}
ServiceRequestErrorCode LedWS1228bDeviceType::service(DeviceServicesType serviceType, ServiceParameters_set3 param)
{
    if (serviceType == DEVSERVICE_CHECK_ENABLING_CONDITION)
    {
        return GeneratedEnablingConditions::evaluateService(getDeviceDescription(), param);
    }

    switch (serviceType)
    {
    case DEVSERVICE_ESP_RESET_ALLOWED:
        return writeResetAllowed(param, !isOn && !isSwitchAnimationInProgress());

    case DEVSERVICE_GET_ADVANCED_CONTROLS:
    case DEVSERVICE_GET_DETAILED_COLORS:
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_GET_ADVANCED_CONTROLS/DETAILED_COLORS, size: " + String((int)param.size));

        if (isStripInitialized() && param.size == (virtualDiodesCount * sizeof(LedColor) + sizeof(LedStripAnimationProperties)))
        {
            // Copy properties
            memcpy(param.buff, &animationProperties, sizeof(LedStripAnimationProperties));
            param.buff += sizeof(LedStripAnimationProperties); // skip animation properties
            getDetailedColors((LedColor *)param.buff, ((param.size - sizeof(LedStripAnimationProperties)) / sizeof(LedColor)));

            Logger::log("<" + deviceName + "> Service: DEVSERVICE_GET_ADVANCED_CONTROLS/DETAILED_COLORS completed");
            return SERV_SUCCESS;
        }
        else
        {
            Logger::log("<" + deviceName + "> Service: DEVSERVICE_GET_ADVANCED_CONTROLS/DETAILED_COLORS failed");
            return SERV_EXECUTION_FAILURE;
        }
    case DEVSERVICE_SET_ADVANCED_CONTROLS:
        if (param.additionalParam >= 1 && param.additionalParam <= 3)
        {
            return saveContentAs((LedStripContentIndex)param.additionalParam);
        }
        [[fallthrough]];
    case DEVSERVICE_SET_DETAILED_COLORS:
        if (isSwitchAnimationInProgress())
        {
            Logger::log("Ongoing animation in progress, service request cannot be processed");
            return SERV_BUSY;
        }
        if (serviceType == DEVSERVICE_SET_ADVANCED_CONTROLS &&
            param.additionalParam >= 4 && param.additionalParam <= 6)
        {
            return applyContent((LedStripContentIndex)(param.additionalParam - 3));
        }
        Logger::log("<" + deviceName + "> Service: SET_ADVANCED_CONTROLS/SET_DETAILED_COLORS, size: " + String((int)param.size));
        if (isStripInitialized() && param.size == (virtualDiodesCount * sizeof(LedColor) + sizeof(LedStripAnimationProperties)))
        {
            // Colors cannot be updated during ongoin LIVE show
            if (liveAnimation != nullptr)
            {
                /* param.buff is only valid during this call, keep a copy for the deferred action */
                std::vector<uint8_t> payload(param.buff, param.buff + param.size);
                m_queuedAction = [this, payload]()
                {
                    memcpy(&animationProperties, payload.data(), sizeof(LedStripAnimationProperties));
                    saveAnimationProperties();
                    setColors((LedColor *)(payload.data() + sizeof(LedStripAnimationProperties)),
                              ((payload.size() - sizeof(LedStripAnimationProperties)) / sizeof(LedColor)));

                    /* this action will affect NVM data */
                    if (m_reportNvmDataChangedCbk)
                    {
                        m_reportNvmDataChangedCbk();
                    }
                };
                stopLiveAnimation();
            }
            else
            {
                // Logger::log("Color change requested");
                memcpy(&animationProperties, param.buff, sizeof(LedStripAnimationProperties));
                saveAnimationProperties();
                param.buff += sizeof(LedStripAnimationProperties); // skip animation properties
                setColors((LedColor *)param.buff, ((param.size - sizeof(LedStripAnimationProperties)) / sizeof(LedColor)));

                /* this action will affect NVM data */
                if (m_reportNvmDataChangedCbk)
                {
                    m_reportNvmDataChangedCbk();
                }
            }
            Logger::log("<" + deviceName + "> Service: DEVSERVICE_SET_DETAILED_COLORS completed");
            return SERV_SUCCESS;
        }
        else
        {
            Logger::log("<" + deviceName + "> Service: DEVSERVICE_SET_DETAILED_COLORS failed");
            return SERV_EXECUTION_FAILURE;
        }

    case DEVSERVICE_SET_EXT_MEMORY_PTR:
        Logger::log("<" + deviceName + "> Service: DEVSERVICE_SET_EXT_MEMORY_PTR, size: " + String((int)param.size));
        return updateExtendedMemoryPtr(param.buff, param.size);
    default:
        return SERV_NOT_SUPPORTED;
    };
}

void LedWS1228bDeviceType::applyVirtualToRealDiodes()
{
    for (uint8_t i = 0; i < virtualDiodesCount; i++)
    {
        uint8_t adjustedIdx = isInversedOrder ? (virtualDiodesCount - (i + 1)) : i;
        setHwLedStripColor(
            i,
            runtimeBuffer[adjustedIdx].r,
            runtimeBuffer[adjustedIdx].g,
            runtimeBuffer[adjustedIdx].b);
    }

    adafruit_ws2812b->show();
}

void LedWS1228bDeviceType::createEnablingAnimation()
{

    switch (animationProperties.enableAnimation)
    {
    case 0:
        ongoingAnimation = new RollInAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            Direction::LeftToRight);
        break;
    case 1:
        ongoingAnimation = new RollInAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            Direction::RightToLeft);
        break;
    case 2:
        ongoingAnimation = new FadeInAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    case 3:
        ongoingAnimation = new BounceInAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            (virtualDiodesCount / 2));
        break;
    case 4:
        ongoingAnimation = new FallingStarsAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    case 5:
        ongoingAnimation = new ColorShuffleAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    default: /* unknown selection, fall back to the first animation */
        ongoingAnimation = new RollInAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            Direction::LeftToRight);
        break;
    }

    updateAnimationSpeed();
}
void LedWS1228bDeviceType::createDisablingAnimation()
{
    switch (animationProperties.disableAnimation)
    {
    case 0:
        switchOffAnimation = new FadeOutAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    case 1:
        switchOffAnimation = new RollOutAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            Direction::LeftToRight);
        break;
    case 2:
        switchOffAnimation = new RollOutAnimation(
            runtimeBuffer,
            virtualDiodesCount,
            Direction::RightToLeft);
        break;
    case 3:
        switchOffAnimation = new BlinkingSkyAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    case 4:
        switchOffAnimation = new SupernovaAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    default: /* unknown selection, fall back to the first animation */
        switchOffAnimation = new FadeOutAnimation(
            runtimeBuffer,
            virtualDiodesCount);
        break;
    }

    updateAnimationSpeed();
}

void LedWS1228bDeviceType::updateAnimationSpeed()
{
    switch (animationProperties.animationSpeed)
    {
    case 0:
        animationWaitTicks = 3;
        break;
    case 1:
        animationWaitTicks = 1;
        break;
    case 2:
        animationWaitTicks = 6;
        break;
    }
    ticksToAnimate = animationWaitTicks; // reset ticks to animate
}

void LedWS1228bDeviceType::setHwLedStripColor(
    uint8_t virtualLedIndex,
    uint8_t r,
    uint8_t g,
    uint8_t b)
{
    if (virtualDiodesCount == diodesCount)
    {
        adafruit_ws2812b->setPixelColor(
            virtualLedIndex,
            adafruit_ws2812b->Color(
                r,
                g,
                b));
    }
    else
    {
        uint8_t reminderAdjustment = 0;
        if (virtualLedIndex > (virtualDiodesCount / 2))
        {
            reminderAdjustment = diodesCount % physicalLedsPerVirtualLed;
        }
        else if (virtualLedIndex == (virtualDiodesCount / 2))
        {
            reminderAdjustment = diodesCount % physicalLedsPerVirtualLed;
            for (uint8_t j = 0; j < reminderAdjustment; j++)
            {
                adafruit_ws2812b->setPixelColor(
                    (virtualLedIndex * physicalLedsPerVirtualLed + j),
                    adafruit_ws2812b->Color(
                        r,
                        g,
                        b));
            }
        }

        for (uint8_t j = 0; j < physicalLedsPerVirtualLed; j++)
        {
            adafruit_ws2812b->setPixelColor(
                (virtualLedIndex * physicalLedsPerVirtualLed + reminderAdjustment + j),
                adafruit_ws2812b->Color(
                    r,
                    g,
                    b));
        }
    }
}

DeviceDescription LedWS1228bDeviceType::getDeviceDescription()
{
    DeviceDescription desc;
    desc.deviceType = getDeviceType();
    desc.deviceId = getDeviceIdentifier();
    desc.roomId = roomId;
    desc.isEnabled = isOn;
    desc.deviceName = deviceName;
    memset(desc.customBytes, 0x00, NUMBER_OF_CUSTOM_BYTES_IN_DESCRIPTION);

    desc.customBytes[0] = virtualDiodesCount;

    desc.customBytes[2] = averagedColors[eACTIVE_CURRENT_CONTENT].r; // average color R
    desc.customBytes[3] = averagedColors[eACTIVE_CURRENT_CONTENT].g; // average color G
    desc.customBytes[4] = averagedColors[eACTIVE_CURRENT_CONTENT].b; // average color B

    desc.customBytes[5] = averagedColors[eSAVED_CONTENT_SLOT1].r; // average color R
    desc.customBytes[6] = averagedColors[eSAVED_CONTENT_SLOT1].g; // average color G
    desc.customBytes[7] = averagedColors[eSAVED_CONTENT_SLOT1].b; // average color B

    desc.customBytes[8] = averagedColors[eSAVED_CONTENT_SLOT2].r;  // average color R
    desc.customBytes[9] = averagedColors[eSAVED_CONTENT_SLOT2].g;  // average color G
    desc.customBytes[10] = averagedColors[eSAVED_CONTENT_SLOT2].b; // average color B

    desc.customBytes[11] = averagedColors[eSAVED_CONTENT_SLOT3].r; // average color R
    desc.customBytes[12] = averagedColors[eSAVED_CONTENT_SLOT3].g; // average color G
    desc.customBytes[13] = averagedColors[eSAVED_CONTENT_SLOT3].b; // average color B

    desc.customBytes[15] = (liveAnimation != nullptr) ? 1 : 0; // live animation running flag

    return desc;
}

#endif
