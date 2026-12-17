#include <os/app/SafeResetManager.hpp>
#include <esp_timer.h>
#include <os/datacontainer/DataContainer.hpp>
#include "os/Logger.hpp"

namespace
{
constexpr int64_t RESET_DELAY_US = 30LL * 60 * 60 * 1000000;
constexpr int64_t RETRY_DELAY_US = 20LL * 60 * 1000000;
int64_t nextResetCheckUs = RESET_DELAY_US;
}

void SafeResetManager::init()
{
    nextResetCheckUs = RESET_DELAY_US;
}

bool SafeResetManager::cyclic()
{
    return esp_timer_get_time() >= nextResetCheckUs && confirmScheduledReset();
}

bool SafeResetManager::confirmScheduledReset()
{
    if (localDevicesConditionFilled())
    {
        return true;
    }

    nextResetCheckUs = esp_timer_get_time() + RETRY_DELAY_US;
    return false;
}

void SafeResetManager::deinit()
{
}

bool SafeResetManager::localDevicesConditionFilled()
{
    const auto collectionValue = DataContainer::getSignalValue(SIG_LOCAL_COLLECTION);
    const auto *devices = std::any_cast<std::vector<DeviceDescription>>(&collectionValue);
    const auto apiValue = DataContainer::getSignalValue(SIG_LOCAL_DEVICE_SERVICES);
    const auto *api = std::any_cast<DeviceServicesAPI>(&apiValue);
    if (devices == nullptr || api == nullptr || !api->serviceCall_set3)
    {
        Logger::log("SafeResetManager: Local device collection or service API unavailable. Retrying in 20 minutes.");
        return false;
    }

    for (const auto &device : *devices)
    {
        uint8_t allowed = 0;
        const ServiceParameters_set3 params = {
            .buff = &allowed,
            .size = sizeof(allowed),
            .direction = e_OUT_from_DEVICE};
        const auto result = api->serviceCall_set3(device.deviceId, DEVSERVICE_ESP_RESET_ALLOWED, params);
        if (result == SERV_NOT_SUPPORTED)
        {
            continue;
        }
        if (result != SERV_SUCCESS || allowed != 1)
        {
            Logger::log("SafeResetManager: Device " + String(device.deviceId) +
                        " did not permit a scheduled reset (service result " + String(static_cast<int>(result)) +
                        "). Retrying in 20 minutes.");
            return false;
        }
    }
    return true;
}
