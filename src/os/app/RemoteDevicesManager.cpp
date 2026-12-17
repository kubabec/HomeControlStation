#include <os/app/RemoteDevicesManager.hpp>
#include <algorithm>
#include "os/Logger.hpp"

/**
 * @file src/os/app/RemoteDevicesManager.cpp
 * @brief Manages discovery, mapping and communication with external remote devices.
 */


std::vector<DeviceDescription> RemoteDevicesManager::remoteDevicesCollection;
std::map<uint8_t, RCTranslation> RemoteDevicesManager::currentIdMapping;
std::array<ExternalNodeMapping, MAX_EXTERNAL_NODES> RemoteDevicesManager::mappingSlotsForExternalNodes;
bool RemoteDevicesManager::layoutResetPending = false;
RemoteDevicesManager::RDM_RequestProcessingState RemoteDevicesManager::requestProcessingState = RDM_NO_REQUEST;
RemoteDevicesManager::ServiceCallFingerprint RemoteDevicesManager::currentRequestFingerprint;
ServiceRequestErrorCode RemoteDevicesManager::currentRequestRespErrorCode;
uint8_t RemoteDevicesManager::awaitingResponseId = 255;

ServiceParameters_set3 localCopyOfLastActiveRequestParamSet3;
ServiceParameters_set1 localCopyOfLastActiveRequestParamSet1;
const void *lastSet1RequestOwner = nullptr;
ServiceOverloadingFunction localCopyOfLastOverloading = serviceCall_INVALID;

const uint8_t NVM_VALID_FLAG = 0xC4;
constexpr size_t NODE_LAYOUT_STORAGE_BYTES = (e_BLOCK_RDM_5 - e_BLOCK_RDM_1 + 1) * PERSISTENT_DATABLOCK_SIZE;
static_assert(1 + MAX_EXTERNAL_NODES * sizeof(ExternalNodeMapping) <= NODE_LAYOUT_STORAGE_BYTES,
              "The remote node layout must fit its existing NVM blocks");

void RemoteDevicesManager::init()
{
    Logger::log("RemoteDevicesManager init ...");
    layoutResetPending = false;
    mappingSlotsForExternalNodes = {};

    /* Read NVM data for RemoteDevicesManager application */
    const uint16_t sizeOfNvm = NODE_LAYOUT_STORAGE_BYTES;
    /* Allocate memory for NVM data */
    uint8_t *nvmData = static_cast<uint8_t *>(calloc(sizeOfNvm, sizeof(uint8_t)));
    uint8_t offset = 0;
    if (nvmData != nullptr)
    {
        for (uint8_t blockID = e_BLOCK_RDM_1; blockID <= e_BLOCK_RDM_5; blockID++)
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
        if (nvmData[0] == NVM_VALID_FLAG)
        {
            size_t arr_bytes = mappingSlotsForExternalNodes.size() * sizeof(ExternalNodeMapping);
            if (sizeOfNvm < arr_bytes + 1)
            {
                Logger::log("RemoteDevicesManager:// NVM restoration error, invalid size");
            }
            else
            {
                memcpy(mappingSlotsForExternalNodes.data(), &(nvmData[1]), arr_bytes);
                Logger::log("RemoteDevicesManager:// NVM restored succesfully");

                for (int i = 0; i < mappingSlotsForExternalNodes.size(); i++)
                {
                    auto slot = mappingSlotsForExternalNodes.at(i);
                    if (slot.isUsed)
                    {
                        char macStr[18];
                        snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
                                 (uint8_t)(slot.mac >> 56), (uint8_t)(slot.mac >> 48),
                                 (uint8_t)(slot.mac >> 40), (uint8_t)(slot.mac >> 32),
                                 (uint8_t)(slot.mac >> 24), (uint8_t)(slot.mac >> 16),
                                 (uint8_t)(slot.mac >> 8), (uint8_t)(slot.mac));
                        Logger::log("Restored mapping for node with MAC: " + String(macStr) + ", at slot: " + String((int)i));
                    }
                }
            }
        }

        free(nvmData);
    }

    DataContainer::subscribe(SIG_RC_DEVICES_INTERNAL_TUNNEL, RemoteDevicesManager::tunnelDataUpdate);
    DataContainer::setSignalValue(CBK_GET_KNOWN_REMOTE_NODE_COUNT, std::function<size_t()>{getKnownRemoteNodeCount});
    DataContainer::setSignalValue(CBK_RESET_REMOTE_NODE_LAYOUT, std::function<bool()>{resetNodeLayout});

    std::any_cast<std::function<bool(RequestType, std::function<bool(RcResponse &)>)>>(DataContainer::getSignalValue(CBK_REGISTER_RESPONSE_RECEIVER))(SERVICE_CALL_REQ, RemoteDevicesManager::receiveResponse);

    // std::any_cast<std::function<bool(RequestType, std::function<bool(RcResponse&)>)>>

    /*TESTCODE*/
    /* Link service API functions to RemoteDevicesManager function calls */
    DeviceServicesAPI servicesFunctionSet = {
        /* Funkcja lambda przekazuje wszystkie parametry do funkcji RemoteDevicesManager::service, która zajmuje się konkretną realizacją żądania.*/
        .serviceCall_NoParams =
            [](uint8_t deviceId, DeviceServicesType request)
        {
            return RemoteDevicesManager::service(deviceId, request);
        },
        .serviceCall_set1 =
            [](uint8_t deviceId, DeviceServicesType request, ServiceParameters_set1 params)
        {
            return RemoteDevicesManager::service(deviceId, request, params);
        },
        .serviceCall_set2 =
            [](uint8_t deviceId, DeviceServicesType request, ServiceParameters_set2 params)
        {
            return RemoteDevicesManager::service(deviceId, request, params);
        },
        .serviceCall_set3 =
            [](uint8_t deviceId, DeviceServicesType request, ServiceParameters_set3 params)
        {
            return RemoteDevicesManager::service(deviceId, request, params);
        },
        .serviceCall_set1_owned =
            [](uint8_t deviceId, DeviceServicesType request, ServiceParameters_set1 params, const void *owner)
        {
            return RemoteDevicesManager::serviceOwned(deviceId, request, params, owner);
        }};

    /* Push prepared service API to DataContainer */
    DataContainer::setSignalValue(
        SIG_REMOTE_DEVICE_SERVICES,
        static_cast<DeviceServicesAPI>(servicesFunctionSet));
    /*TESTCODE*/

    Logger::log("... done");
}

uint8_t RemoteDevicesManager::getMappingOffsetForNode(uint64_t &nodeMAC)
{
    uint8_t offset = 255;

    /* We must do:
    1. Check if this nodeMAC already exists in current mapping
    2. If not, assign first empty mapping to it */
    char macStr[18];
    snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
             (uint8_t)(nodeMAC >> 56), (uint8_t)(nodeMAC >> 48),
             (uint8_t)(nodeMAC >> 40), (uint8_t)(nodeMAC >> 32),
             (uint8_t)(nodeMAC >> 24), (uint8_t)(nodeMAC >> 16),
             (uint8_t)(nodeMAC >> 8), (uint8_t)(nodeMAC));

    for (uint8_t i = 0; i < mappingSlotsForExternalNodes.size(); i++)
    {
        if (mappingSlotsForExternalNodes.at(i).isUsed &&
            mappingSlotsForExternalNodes.at(i).mac == nodeMAC)
        {
            // Logger::log("RemoteDevicesManager:// Existing mapping found for node with MAC: " + String(macStr) + ", at slot: " + String((int)i));
            /* mapping found at offset 'i' */
            return i;
        }
    }

    /* nodeMAC does not exist yet, new mapping must be found for it */
    for (uint8_t i = 0; i < mappingSlotsForExternalNodes.size(); i++)
    {
        /* if unused mapping found */
        if (!mappingSlotsForExternalNodes.at(i).isUsed)
        {
            /* set this mapping index as used */
            mappingSlotsForExternalNodes.at(i).isUsed = true;
            /* save node */
            mappingSlotsForExternalNodes.at(i).mac = nodeMAC;

            std::any_cast<std::function<void()>>(
                DataContainer::getSignalValue(CBK_START_NVM_SAVE_TIMER))();

            /* new slot found at offset 'i' */
            // Logger::log("RemoteDevicesManager:// New mapping created for node with MAC: " + String(macStr) + ", at slot: " + String((int)i));
            return i;
        }
    }

    Logger::log("RemoteDevicesManager:// No mapping slot available for node with MAC: " + String(macStr));
    return offset;
}

void RemoteDevicesManager::tunnelDataUpdate(std::any remoteDevices)
{
    if (layoutResetPending)
        return;

    if (auto p = std::any_cast<std::vector<DeviceDescription>>(&remoteDevices))
    {
        remoteDevicesCollection = *p;

        currentIdMapping.clear();

        std::vector<DeviceDescription> vecRemoteDevicesDescription;

        const uint8_t numberOfLocalDevicesReserved = 10;
        const uint8_t rangeForEachNode = numberOfLocalDevicesReserved;

        for (auto device : remoteDevicesCollection)
        {
            /* find offset for the device */
            /* UniqueID presented to upper layers is calculated based on formula :
            (local devices count) + ((node identifiers range) * (offset for particular unique MAC)) + (local Device ID on it's node)
            e.g. :
            10 + (10 * 1) + 4 => 20 + 4 => 24 */
            uint8_t mappingOffset = getMappingOffsetForNode(device.macAddress);
            char macStr[18];
            snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
                     (uint8_t)(device.macAddress >> 56), (uint8_t)(device.macAddress >> 48),
                     (uint8_t)(device.macAddress >> 40), (uint8_t)(device.macAddress >> 32),
                     (uint8_t)(device.macAddress >> 24), (uint8_t)(device.macAddress >> 16),
                     (uint8_t)(device.macAddress >> 8), (uint8_t)(device.macAddress));
            if (mappingOffset == 255)
            {
                UserInterfaceNotification notif;
                notif.title = "Error occured";
                notif.body = "No free mapping slot for new node with MAC: " + String(macStr) + ". Device with local ID: " + String((int)device.deviceId) + " skipped.";
                notif.type = UserInterfaceNotification::ERROR;
                std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
                Logger::log("RemoteDevicesManager:// No mapping offset available for device with local ID: " + String((int)device.deviceId) + ", MAC: " + String(macStr) + ", device skipped");
                continue; /* skip this device, no mapping available */
            }
            uint8_t uniqueRcId = numberOfLocalDevicesReserved + (rangeForEachNode * mappingOffset) + device.deviceId;

            // Create new translation {node, device}
            RCTranslation translation = {
                .mac = device.macAddress,
                .onSourceNodeLocalId = device.deviceId};

            /* Replace original ID with our new Unique */
            device.deviceId = uniqueRcId;
            /* Add modified record to public signal SIG_REMOTE_COLLECTION */
            vecRemoteDevicesDescription.push_back(device);

            /* Save translation {uniqueID, {node, device}} to internal map*/

            Logger::log("RemoteDevicesManager:// New device with local ID" + String((int)translation.onSourceNodeLocalId) + ", MAC: " + String(macStr) + ",  saved with ID" + String((int)uniqueRcId));
            currentIdMapping.insert({uniqueRcId, translation});
            uniqueRcId++;
        }

        DataContainer::setSignalValue(SIG_REMOTE_COLLECTION, vecRemoteDevicesDescription);

        // Logger::log("->RCS - Ustawienie sygnalu w Data Container");
        // printTranslationMap();
    }
    else
    {
    }
}

RCTranslation RemoteDevicesManager::getTranslationFromUnique(uint8_t uniqueId)
{
    RCTranslation retVal; // oryginalId ma default-owo 255

    if (currentIdMapping.find(uniqueId) == currentIdMapping.end())
    {
        // not found
        Logger::log("RCDevManager-Translation for invalid ID received: " + String(uniqueId));
        Logger::log("---------------------------------------");
    }
    else
    {
        // found
        retVal = currentIdMapping.find(uniqueId)->second;
    }

    return retVal;
}

void RemoteDevicesManager::deinit()
{
    stageNodeLayout();
}

size_t RemoteDevicesManager::getKnownRemoteNodeCount()
{
    return std::count_if(mappingSlotsForExternalNodes.begin(), mappingSlotsForExternalNodes.end(),
                         [](const auto &slot) { return slot.isUsed != 0; });
}

bool RemoteDevicesManager::stageNodeLayout()
{
    const auto callback = DataContainer::getSignalValue(CBK_SET_NVM_DATABLOCK);
    const auto *writeBlock = std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(&callback);
    if (!writeBlock || !*writeBlock)
        return false;

    uint8_t nvmData[NODE_LAYOUT_STORAGE_BYTES]{NVM_VALID_FLAG};
    memcpy(nvmData + 1, mappingSlotsForExternalNodes.data(), mappingSlotsForExternalNodes.size() * sizeof(ExternalNodeMapping));
    for (uint8_t blockId = e_BLOCK_RDM_1; blockId <= e_BLOCK_RDM_5; ++blockId)
    {
        const auto offset = (blockId - e_BLOCK_RDM_1) * PERSISTENT_DATABLOCK_SIZE;
        if (!(*writeBlock)(static_cast<PersistentDatablockID>(blockId), nvmData + offset))
            return false;
    }
    return true;
}

bool RemoteDevicesManager::resetNodeLayout()
{
    if (layoutResetPending)
        return true;

    const auto commitCallback = DataContainer::getSignalValue(CBK_COMMIT_NVM_DATA);
    const auto *commit = std::any_cast<std::function<bool()>>(&commitCallback);
    const auto resetCallback = DataContainer::getSignalValue(CBK_RESET_DEVICE);
    const auto *reset = std::any_cast<ResetDeviceCallback>(&resetCallback);
    if (!commit || !*commit || !reset || !*reset)
        return false;

    const auto previousLayout = mappingSlotsForExternalNodes;
    layoutResetPending = true;
    mappingSlotsForExternalNodes = {};
    if (!stageNodeLayout() || !(*commit)())
    {
        mappingSlotsForExternalNodes = previousLayout;
        stageNodeLayout();
        layoutResetPending = false;
        return false;
    }

    currentIdMapping.clear();
    remoteDevicesCollection.clear();
    DataContainer::setSignalValue(SIG_REMOTE_COLLECTION, std::vector<DeviceDescription>{});
    (*reset)(1000, RestartReason::RemoteNodeLayoutReset);
    return true;
}

void RemoteDevicesManager::cyclic()
{
}

void RemoteDevicesManager::printTranslationMap()
{
    for (auto &mapping : currentIdMapping)
    {
        Logger::log(String((int)mapping.first) + ": ");
        mapping.second.print();
    }
}

void RemoteDevicesManager::handleService3Response(RcResponse &response, DeviceDescription &responseDeviceDescription)
{
    /* we are expecting some data from the device */
    if (localCopyOfLastActiveRequestParamSet3.direction == e_OUT_from_DEVICE)
    {
        /* Ensure that we received enough information from the slave in response ,
        which means there are bytes expected in request.size */
        if (response.getData().size() >=
            (responseDeviceDescription.getSize() +
             sizeof(uint16_t) +
             localCopyOfLastActiveRequestParamSet3.size))
        {

            auto pointerToDynamicMemory = &(response.getData().at(responseDeviceDescription.getSize() + sizeof(uint16_t)));

            memcpy(
                localCopyOfLastActiveRequestParamSet3.buff,
                pointerToDynamicMemory,
                localCopyOfLastActiveRequestParamSet3.size);

            localCopyOfLastActiveRequestParamSet3.size = 0;
            localCopyOfLastActiveRequestParamSet3.direction = e_UNKNOWN_PARAM_DIRECTION;
            localCopyOfLastOverloading = serviceCall_INVALID;
        }
        else
        {
            Logger::log("RDM : //// Received serviceCall_3 response, OUT from device, not enough data");
            Logger::log("received data size: " + String(response.getData().size()));
            Logger::log("expected data size: " + String(responseDeviceDescription.getSize() + sizeof(uint16_t) + localCopyOfLastActiveRequestParamSet3.size));
        }
    }
}

bool RemoteDevicesManager::receiveResponse(RcResponse &response)
{
    // Logger::log("->Device Provider received response Id: " + String((int)response.getResponseId()));
    // response.print();

    /* TODO :
    - unpack the response success code ,
    - Update Devices description based on received data
    - Update node hash
    */
    /* did we receive response for which we are waiting? */
    if (awaitingResponseId == response.getResponseId() && (response.getResponseType() != INVALID_REQ_RESP))
    {

        DeviceDescription responseDeviceDescription;
        if (response.getData().size() >= (responseDeviceDescription.getSize() + sizeof(uint16_t)))
        {

            uint16_t responseNodeHash;

            /* extract device description and node hash from the response */
            // memcpy(&responseDeviceDescription, response.getData().data(), sizeof(DeviceDescription));
            responseDeviceDescription.fromByteArray(response.getData().data(), responseDeviceDescription.getSize());
            memcpy(&responseNodeHash, (response.getData().data() + responseDeviceDescription.getSize()), sizeof(uint16_t));
            responseDeviceDescription.macAddress = response.getResponseNodeMAC();

            /* We need explicit handling for serviceCall_3 where memory is exchanged */
            if (localCopyOfLastOverloading == serviceCall_3 && localCopyOfLastActiveRequestParamSet3.direction == e_OUT_from_DEVICE)
            {
                handleService3Response(response, responseDeviceDescription);
            }

            std::any_cast<std::function<void(DeviceDescription &, uint16_t)>>(
                DataContainer::getSignalValue(CBK_UPDATE_RC_SLAVE_INFORMATION))(
                responseDeviceDescription,
                responseNodeHash);

            currentRequestRespErrorCode = (response.getResponseType() == POSITIVE_RESP) ? SERV_SUCCESS : SERV_GENERAL_FAILURE;
            const char *errorText = "UNKNOWN";
            switch (currentRequestRespErrorCode)
            {
            case SERV_SUCCESS:
                errorText = "SUCCESS";
                break;
            case SERV_GENERAL_FAILURE:
                errorText = "GENERAL_FAILURE";
                break;
            default:
                break;
            }
            if (currentRequestRespErrorCode != SERV_SUCCESS)
            {
                UserInterfaceNotification notif;
                notif.title = "Problem occured";
                notif.body = "Request to " + responseDeviceDescription.deviceName + " failed. Please try again.";
                notif.type = UserInterfaceNotification::WARNING;
                std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
            }
            Logger::log("RDM : //// Received response with error code: " + String(errorText));
        }
        else
        {
            Logger::log("Invalid data lenght received from remote slave, returning GENERAL_FAILURE");
            /* invalid response payload length received */
            currentRequestRespErrorCode = SERV_GENERAL_FAILURE;
        }

        requestProcessingState = RDM_REQUEST_COMPLETED;
    }
    else if (response.getResponseType() == INVALID_REQ_RESP)
    {
        Logger::log("Invalid request received, returning GENERAL_FAILURE");

        if (currentRequestFingerprint.serviceName == DEVSERVICE_CHECK_ENABLING_CONDITION)
        {
            currentRequestRespErrorCode = SERV_NOT_SUPPORTED;
            requestProcessingState = RDM_REQUEST_COMPLETED;
            Logger::log("RDM : //// Remote node does not support live enabling conditions");
        }
        else
        {
            UserInterfaceNotification notif;
            notif.title = "Problem occured";
            notif.body = "No response from remote device. Please try again.";
            notif.type = UserInterfaceNotification::WARNING;
            std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
            requestProcessingState = RDM_REQUEST_FAILED;
        }
    }

    return true;
}

ServiceRequestErrorCode RemoteDevicesManager::service(
    uint8_t deviceId,
    DeviceServicesType serviceType)
{

    /* Check if RDM is capable to receive new request */
    if (requestProcessingState == RDM_NO_REQUEST)
    {

        RCTranslation val = getTranslationFromUnique(deviceId);
        if (val.isValid())
        {
            RcRequest request(val.onSourceNodeLocalId, val.mac, SERVICE_CALL_REQ);

            request.pushData(serviceType);

            /* TODO */
            request.pushData(serviceCall_NoParams); // 0 - no params, 1 - set1 ...

            {
                std::any localAny{DataContainer::getSignalValue(CBK_CREATE_RC_REQUEST)};
                if (auto p = std::any_cast<std::function<uint8_t(RcRequest &)>>(&localAny))
                {
                    /* Pass request for processing to RCServer */
                    awaitingResponseId = (*p)(request);

                    /* Update current new request fingerprint */
                    currentRequestFingerprint = {
                        .deviceId = deviceId,
                        .serviceName = serviceType,
                        .overloading = serviceCall_NoParams};

                    /* Change request processing state to IN PROGRESS, this state will be
                    set back to RDM_REQUEST_COMPLETED in response reception callback, when it will arrive */
                    requestProcessingState = RDM_REQUEST_IN_PROGRESS;

                    /* RDM starts to wait for the response */
                    return SERV_PENDING;
                }
                else
                {
                }
            }
        }
    }
    else
    {

        /* check if we really received the same request for which response we are waiting for */
        ServiceCallFingerprint receivedRequestFingerprint = {
            .deviceId = deviceId,
            .serviceName = serviceType,
            .overloading = serviceCall_NoParams};
        if (!(receivedRequestFingerprint == currentRequestFingerprint))
        {
            /* When we received another request, when currently something else
            is waiting for the response, we must reject the new caller by returning BUSY */
            return SERV_BUSY;
        }

        /* Here we are sure that we are working on this request ... */
        if (requestProcessingState > RDM_REQUEST_IN_PROGRESS)
        {
            requestProcessingState = RDM_NO_REQUEST;
            /* We already took care for the buffer copying inside of receiveResponse function */
            ServiceRequestErrorCode retVal =
                requestProcessingState == RDM_REQUEST_COMPLETED ? SERV_SUCCESS : SERV_GENERAL_FAILURE;
            return retVal;
        }

        /* RDM is waiting for the response to this request */
        return SERV_PENDING;
    }

    return SERV_GENERAL_FAILURE;
}

ServiceRequestErrorCode RemoteDevicesManager::service(
    uint8_t deviceId,
    DeviceServicesType serviceType,
    ServiceParameters_set1 param)
{
    return serviceOwned(deviceId, serviceType, param, nullptr);
}

ServiceRequestErrorCode RemoteDevicesManager::serviceOwned(
    uint8_t deviceId, DeviceServicesType serviceType, ServiceParameters_set1 param, const void *owner)
{
    /* Check if RDM is capable to receive new request */
    if (requestProcessingState == RDM_NO_REQUEST)
    {

        RCTranslation val = getTranslationFromUnique(deviceId);
        if (val.isValid())
        {
            RcRequest request(val.onSourceNodeLocalId, val.mac, SERVICE_CALL_REQ);

            request.pushData(serviceType);
            /* TODO */

            request.pushData(serviceCall_1); // 0 - no params, 1 - set1 ...
            request.pushData((uint8_t *)&param, sizeof(param));
            /* TODO */

            std::any localAny = DataContainer::getSignalValue(CBK_CREATE_RC_REQUEST);
            if (auto p = std::any_cast<std::function<uint8_t(RcRequest &)>>(&localAny))
            {
                /* Pass request for processing to RCServer */
                awaitingResponseId = (*p)(request);

                /* Update current new request fingerprint */
                currentRequestFingerprint = {
                    .deviceId = deviceId,
                    .serviceName = serviceType,
                    .overloading = serviceCall_1};
                localCopyOfLastActiveRequestParamSet1 = param;
                lastSet1RequestOwner = owner;

                /* Change request processing state to IN PROGRESS, this state will be
                set back to RDM_REQUEST_COMPLETED in response reception callback, when it will arrive */
                requestProcessingState = RDM_REQUEST_IN_PROGRESS;

                /* RDM starts to wait for the response */
                return SERV_PENDING;
            }
            else
            {
            }
        }
    }
    else
    {
        /* check if we really received the same request for which response we are waiting for */
        ServiceCallFingerprint receivedRequestFingerprint = {
            .deviceId = deviceId,
            .serviceName = serviceType,
            .overloading = serviceCall_1};
        if (!(receivedRequestFingerprint == currentRequestFingerprint) ||
            owner != lastSet1RequestOwner ||
           param.a != localCopyOfLastActiveRequestParamSet1.a ||
           param.b != localCopyOfLastActiveRequestParamSet1.b ||
           param.c != localCopyOfLastActiveRequestParamSet1.c ||
           param.d != localCopyOfLastActiveRequestParamSet1.d ||
           param.e != localCopyOfLastActiveRequestParamSet1.e)
        {
            /* When we received another request, when currently something else
            is waiting for the response, we must reject the new caller by returning BUSY */
            return SERV_BUSY;
        }

        /* Here we are sure that we are working on this request ... */
        if (requestProcessingState > RDM_REQUEST_IN_PROGRESS)
        {

            /* We already took care for the buffer copying inside of receiveResponse function */
            ServiceRequestErrorCode retVal =
                requestProcessingState == RDM_REQUEST_COMPLETED ? currentRequestRespErrorCode : SERV_GENERAL_FAILURE;

            requestProcessingState = RDM_NO_REQUEST;
            return retVal;
        }

        /* RDM is waiting for the response to this request */
        return SERV_PENDING;
    }

    return SERV_GENERAL_FAILURE;
}

ServiceRequestErrorCode RemoteDevicesManager::service(
    uint8_t deviceId,
    DeviceServicesType serviceType,
    ServiceParameters_set2 param)
{

    /* Check if RDM is capable to receive new request */
    if (requestProcessingState == RDM_NO_REQUEST)
    {
        RCTranslation val = getTranslationFromUnique(deviceId);
        if (val.isValid())
        {
            RcRequest request(val.onSourceNodeLocalId, val.mac, SERVICE_CALL_REQ);

            request.pushData(serviceType);
            /* TODO */

            request.pushData(2); // 0 - no params, 1 - set1 ...
            request.pushData((uint8_t *)&param, sizeof(param));
            /* TODO */

            std::any localAny = DataContainer::getSignalValue(CBK_CREATE_RC_REQUEST);
            if (auto p = std::any_cast<std::function<uint8_t(RcRequest &)>>(&localAny))
            {
                /* Pass request for processing to RCServer */
                awaitingResponseId = (*p)(request);

                /* Update current new request fingerprint */
                currentRequestFingerprint = {
                    .deviceId = deviceId,
                    .serviceName = serviceType,
                    .overloading = serviceCall_2};

                /* Change request processing state to IN PROGRESS, this state will be
                set back to RDM_REQUEST_COMPLETED in response reception callback, when it will arrive */
                requestProcessingState = RDM_REQUEST_IN_PROGRESS;

                /* RDM starts to wait for the response */
                return SERV_PENDING;
            }
            else
            {
            }
        }
    }
    else
    {
        /* check if we really received the same request for which response we are waiting for */
        ServiceCallFingerprint receivedRequestFingerprint = {
            .deviceId = deviceId,
            .serviceName = serviceType,
            .overloading = serviceCall_2};
        if (!(receivedRequestFingerprint == currentRequestFingerprint))
        {
            /* When we received another request, when currently something else
            is waiting for the response, we must reject the new caller by returning BUSY */
            return SERV_BUSY;
        }

        /* Here we are sure that we are working on this request ... */
        if (requestProcessingState > RDM_REQUEST_IN_PROGRESS)
        {

            /* We already took care for the buffer copying inside of receiveResponse function */
            ServiceRequestErrorCode retVal =
                requestProcessingState == RDM_REQUEST_COMPLETED ? currentRequestRespErrorCode : SERV_GENERAL_FAILURE;

            requestProcessingState = RDM_NO_REQUEST;
            return retVal;
        }

        /* RDM is waiting for the response to this request */
        return SERV_PENDING;
    }

    return SERV_GENERAL_FAILURE;
}

ServiceRequestErrorCode RemoteDevicesManager::service(
    uint8_t deviceId,
    DeviceServicesType serviceType,
    ServiceParameters_set3 param)
{

    /* Check if RDM is capable to receive new request */
    if (requestProcessingState == RDM_NO_REQUEST)
    {
        Logger::log("Starting new request with param3...");
        RCTranslation val = getTranslationFromUnique(deviceId);
        if (val.isValid())
        {
            RcRequest request(val.onSourceNodeLocalId, val.mac, SERVICE_CALL_REQ);

            request.pushData(serviceType);
            request.pushData(3); // 0 - no params, 1 - set1 ...
            request.pushData((uint8_t *)&param, sizeof(param));

            if (param.direction == e_IN_to_DEVICE)
            {
                /* Data provided under service memory must be sent to the device*/
                request.pushData((byte *)param.buff, param.size);
            }

            std::any localAny = DataContainer::getSignalValue(CBK_CREATE_RC_REQUEST);
            if (auto p = std::any_cast<std::function<uint8_t(RcRequest &)>>(&localAny))
            {
                /* Pass request for processing to RCServer */
                awaitingResponseId = (*p)(request);

                /* Update current new request fingerprint */
                currentRequestFingerprint = {
                    .deviceId = deviceId,
                    .serviceName = serviceType,
                    .overloading = serviceCall_3,
                    .memoryRequestDirection = param.direction};

                localCopyOfLastActiveRequestParamSet3 = param;
                localCopyOfLastOverloading = serviceCall_3;

                /* Change request processing state to IN PROGRESS, this state will be
                set back to RDM_REQUEST_COMPLETED in response reception callback, when it will arrive */
                requestProcessingState = RDM_REQUEST_IN_PROGRESS;

                Logger::log("RDM : //// Request with serviceCall_3 sent, waiting for the response");

                /* RDM starts to wait for the response */
                return SERV_PENDING;
            }
            else
            {
            }
        }
    }
    else
    {
        /* check if we really received the same request for which response we are waiting for */
        ServiceCallFingerprint receivedRequestFingerprint = {
            .deviceId = deviceId,
            .serviceName = serviceType,
            .overloading = serviceCall_3};
        if (!(receivedRequestFingerprint == currentRequestFingerprint) ||
           param.buff != localCopyOfLastActiveRequestParamSet3.buff)
        {
            /* When we received another request, when currently something else
            is waiting for the response, we must reject the new caller by returning BUSY */
            return SERV_BUSY;
        }

        /* Here we are sure that we are working on this request ... */
        if (requestProcessingState > RDM_REQUEST_IN_PROGRESS)
        {
            /* We already took care for the buffer copying inside of receiveResponse function */
            ServiceRequestErrorCode retVal =
                requestProcessingState == RDM_REQUEST_COMPLETED ? currentRequestRespErrorCode : SERV_GENERAL_FAILURE;

            requestProcessingState = RDM_NO_REQUEST;
            return retVal;
        }

        /* RDM is waiting for the response to this request */
        return SERV_PENDING;
    }

    return SERV_GENERAL_FAILURE;
}
