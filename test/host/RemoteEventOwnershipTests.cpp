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
