#include "TestHarness.hpp"
#include "os/app/RemoteDevicesManager.hpp"

#include <cstring>

TEST_CASE("Remote event service completion belongs to its initiating action")
{
    DataContainer::setSignalValue(CBK_GET_NVM_DATABLOCK,
        std::function<bool(PersistentDatablockID, uint8_t*)>([](PersistentDatablockID, uint8_t* data) {
            std::memset(data, 0, PERSISTENT_DATABLOCK_SIZE);
            return true;
        }));
    DataContainer::setSignalValue(CBK_REGISTER_RESPONSE_RECEIVER,
        std::function<bool(RequestType, std::function<bool(RcResponse&)>)>(
            [](RequestType, std::function<bool(RcResponse&)>) { return true; }));
    DataContainer::setSignalValue(CBK_START_NVM_SAVE_TIMER, std::function<void()>([] {}));
    DataContainer::setSignalValue(CBK_CREATE_RC_REQUEST,
        std::function<uint8_t(RcRequest&)>([](RcRequest&) { return 7; }));
    DataContainer::setSignalValue(CBK_UPDATE_RC_SLAVE_INFORMATION,
        std::function<void(DeviceDescription&, uint16_t)>([](DeviceDescription&, uint16_t) {}));
    RemoteDevicesManager::init();
    DeviceDescription device;
    device.deviceId = 1;
    device.macAddress = 123;
    RemoteDevicesManager::tunnelDataUpdate(std::vector<DeviceDescription>{device});
    ServiceParameters_set1 params{};
    params.a = 1;
    int ownerA = 0, ownerB = 0;
    EXPECT_EQ(RemoteDevicesManager::serviceOwned(11, DEVSERVICE_STATE_SWITCH, params, &ownerA), SERV_PENDING);
    EXPECT_EQ(RemoteDevicesManager::serviceOwned(11, DEVSERVICE_STATE_SWITCH, params, &ownerB), SERV_BUSY);
    EXPECT_EQ(RemoteDevicesManager::service(11, DEVSERVICE_STATE_SWITCH, params), SERV_BUSY);
    auto otherParams = params;
    otherParams.a = 0;
    EXPECT_EQ(RemoteDevicesManager::serviceOwned(11, DEVSERVICE_STATE_SWITCH, otherParams, &ownerA), SERV_BUSY);

    RcResponse response(7, 123, SERVICE_CALL_REQ, POSITIVE_RESP);
    std::vector<uint8_t> data(device.getSize() + sizeof(uint16_t), 0);
    device.toByteArray(data.data(), device.getSize());
    response.pushData(data.data(), data.size());
    RemoteDevicesManager::receiveResponse(response);
    EXPECT_EQ(RemoteDevicesManager::serviceOwned(11, DEVSERVICE_STATE_SWITCH, params, &ownerB), SERV_BUSY);
    EXPECT_EQ(RemoteDevicesManager::serviceOwned(11, DEVSERVICE_STATE_SWITCH, params, &ownerA), SERV_SUCCESS);

    uint8_t resultA = 0, resultB = 0;
    ServiceParameters_set3 condition;
    condition.buff = &resultA;
    condition.size = 1;
    condition.direction = e_OUT_from_DEVICE;
    EXPECT_EQ(RemoteDevicesManager::service(11, DEVSERVICE_CHECK_ENABLING_CONDITION, condition), SERV_PENDING);
    auto otherCondition = condition;
    otherCondition.buff = &resultB;
    EXPECT_EQ(RemoteDevicesManager::service(11, DEVSERVICE_CHECK_ENABLING_CONDITION, otherCondition), SERV_BUSY);
    RcResponse conditionResponse(7, 123, SERVICE_CALL_REQ, POSITIVE_RESP);
    conditionResponse.pushData(data.data(), data.size());
    conditionResponse.pushData(1);
    RemoteDevicesManager::receiveResponse(conditionResponse);
    EXPECT_EQ(RemoteDevicesManager::service(11, DEVSERVICE_CHECK_ENABLING_CONDITION, otherCondition), SERV_BUSY);
    EXPECT_EQ(RemoteDevicesManager::service(11, DEVSERVICE_CHECK_ENABLING_CONDITION, condition), SERV_SUCCESS);
    EXPECT_EQ(resultA, 1);
}

TEST_CASE("Remote layout reset clears occupied slots durably before requesting a restart")
{
    constexpr size_t blockCount = e_BLOCK_RDM_5 - e_BLOCK_RDM_1 + 1;
    std::array<uint8_t, blockCount * PERSISTENT_DATABLOCK_SIZE> stored{0xC4};
    const ExternalNodeMapping offline{.mac = 123, .isUsed = 1};
    std::memcpy(stored.data() + 1, &offline, sizeof(offline));
    auto staged = stored;
    bool commitAllowed = false;
    unsigned resetRequests = 0;
    auto recordedReason = RestartReason::Unknown;
    DataContainer::setSignalValue(CBK_GET_NVM_DATABLOCK,
        std::function<bool(PersistentDatablockID, uint8_t*)>{[&](auto block, auto *data) {
            std::memcpy(data, stored.data() + (block - e_BLOCK_RDM_1) * PERSISTENT_DATABLOCK_SIZE,
                        PERSISTENT_DATABLOCK_SIZE);
            return true;
        }});
    DataContainer::setSignalValue(CBK_SET_NVM_DATABLOCK,
        std::function<bool(PersistentDatablockID, uint8_t*)>{[&](auto block, auto *data) {
            std::memcpy(staged.data() + (block - e_BLOCK_RDM_1) * PERSISTENT_DATABLOCK_SIZE, data,
                        PERSISTENT_DATABLOCK_SIZE);
            return true;
        }});
    DataContainer::setSignalValue(CBK_COMMIT_NVM_DATA, std::function<bool()>{[&] {
        if (!commitAllowed) return false;
        stored = staged;
        return true;
    }});
    DataContainer::setSignalValue(CBK_RESET_DEVICE, ResetDeviceCallback{[&](uint16_t, RestartReason reason) {
        ++resetRequests;
        recordedReason = reason;
    }});
    DataContainer::setSignalValue(CBK_REGISTER_RESPONSE_RECEIVER,
        std::function<bool(RequestType, std::function<bool(RcResponse&)>)>{
            [](RequestType, std::function<bool(RcResponse&)>) { return true; }});
    DataContainer::setSignalValue(CBK_START_NVM_SAVE_TIMER, std::function<void()>{[] {}});

    RemoteDevicesManager::init();
    const auto getCount = std::any_cast<std::function<size_t()>>(DataContainer::getSignalValue(CBK_GET_KNOWN_REMOTE_NODE_COUNT));
    const auto resetLayout = std::any_cast<std::function<bool()>>(DataContainer::getSignalValue(CBK_RESET_REMOTE_NODE_LAYOUT));
    EXPECT_EQ(getCount(), size_t(1));

    DeviceDescription first;
    first.deviceId = 1;
    first.macAddress = 456;
    auto second = first;
    second.deviceId = 2;
    const std::vector<DeviceDescription> discovered{first, second};
    RemoteDevicesManager::tunnelDataUpdate(discovered);
    EXPECT_EQ(getCount(), size_t(2));
    EXPECT_FALSE(resetLayout());
    EXPECT_EQ(getCount(), size_t(2));
    EXPECT_EQ(resetRequests, 0u);

    commitAllowed = true;
    EXPECT_TRUE(resetLayout());
    EXPECT_EQ(getCount(), size_t(0));
    EXPECT_EQ(resetRequests, 1u);
    EXPECT_EQ(recordedReason, RestartReason::RemoteNodeLayoutReset);
    EXPECT_TRUE(std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_REMOTE_COLLECTION)).empty());
    RemoteDevicesManager::tunnelDataUpdate(discovered);
    EXPECT_EQ(getCount(), size_t(0));
    EXPECT_TRUE(resetLayout());
    EXPECT_EQ(resetRequests, 1u);

    RemoteDevicesManager::deinit();
    RemoteDevicesManager::init();
    EXPECT_EQ(getCount(), size_t(0));

    DataContainer::setSignalValue(CBK_GET_NVM_DATABLOCK, std::any{});
    DataContainer::setSignalValue(CBK_SET_NVM_DATABLOCK, std::any{});
    DataContainer::setSignalValue(CBK_COMMIT_NVM_DATA, std::any{});
    DataContainer::setSignalValue(CBK_RESET_DEVICE, std::any{});
}
