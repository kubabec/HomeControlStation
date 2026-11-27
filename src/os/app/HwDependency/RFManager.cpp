#include "os/HwDependency/RFManager.hpp"
#include <functional>
#include <RCSwitch.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#define NVM_DATA_VALID_FLAG 179

/**
 * @file src/os/app/HwDependency/RFManager.cpp
 * @brief RF manager: learns RF buttons, handles receptions, and fires digital events.
 */


RFManagerState RFManager::internalState{e_RF_IDLE};
std::set<RFButtonInfo> RFManager::connectedButtons;
RFPressTracker RFManager::pressTracker;
unsigned long RFManager::learningStateStartTime{0};

RCSwitch mySwitch = RCSwitch();
const uint8_t RX_PIN = 4;
static QueueHandle_t receptionQueue = nullptr;
static TaskHandle_t receptionTask = nullptr;
static std::atomic<uint32_t> droppedFrames{0};
static bool receiverEnabled = false;

void RFManager::init()
{
    RFButtonsControlAPI api;
    api.startLearningMode = RFManager::startLearning;
    api.resetConnectedButtons = RFManager::resetConnectedButtons;
    api.deleteConnectedButton = RFManager::deleteConnectedButton;

    DataContainer::setSignalValue(
        SIG_RF_BUTTONS_CTRL_API,
        static_cast<RFButtonsControlAPI>(api));

#ifdef HAS_RF_RECEIVER

    /* Read NVM data for HttpServer application */
    uint16_t sizeOfNvm = (e_BLOCK_RFMANAGER_2 - e_BLOCK_RFMANAGER_1 + 1) * PERSISTENT_DATABLOCK_SIZE;
    /* Allocate memory for NVM data */
    uint8_t *nvmData = (uint8_t *)malloc(sizeOfNvm);
    if (nvmData == nullptr)
    {
        Logger::log("RFManager:// Unable to allocate memory for NVM data loading!");
        return;
    }
    uint8_t offset = 0;
    for (uint8_t blockID = e_BLOCK_RFMANAGER_1; blockID <= e_BLOCK_RFMANAGER_2; blockID++)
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

    restoreConnectedButtons(nvmData, sizeOfNvm);

    /* release heap buffer */
    free(nvmData);

    startLearning();
    receptionQueue = xQueueCreate(64, sizeof(RFReceptionFrame));
    mySwitch.enableReceive(digitalPinToInterrupt(RX_PIN));
    receiverEnabled = true;
    if (receptionQueue == nullptr ||
        xTaskCreatePinnedToCore(receiverTask, "rfReceiver", 2048, nullptr, 1, &receptionTask, xPortGetCoreID()) != pdPASS)
    {
        Logger::log("RFManager:// Receiver task or queue creation failed; using main-loop polling.");
        if (receptionQueue != nullptr) vQueueDelete(receptionQueue);
        receptionQueue = nullptr;
        receptionTask = nullptr;
    }
#endif
}

void RFManager::handleLearningState(const RFReceptionFrame& frame)
{
    UserInterfaceNotification notif;
    RFButtonInfo receivedButton = frame.button;
    if (receivedButton.buttonUniqueNumber != 0)
    {
        Logger::log("RFManager:// Received button signal during LEARNING: " + String((unsigned long)receivedButton.buttonUniqueNumber));

        if (connectedButtons.find(receivedButton) == connectedButtons.end())
        {
            if (connectedButtons.size() < MAX_RF_BUTTONS_STORED)
            {
                connectedButtons.insert(receivedButton);
                Logger::log("RFManager:// New RF button learned and stored. Total buttons stored: " + String((int)connectedButtons.size()));
                notif.title = "RF Button learned";
                notif.body = "New RF button (" + String((uint64_t)receivedButton.buttonUniqueNumber) + ") has been successfully learned and stored.";
                notif.type = UserInterfaceNotification::INFO;
                std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);

                internalState = e_RF_IDLE;
                pressTracker.suppressUntil(frame.receivedAt);
            }
            else
            {
                Logger::log("RFManager:// Cannot store new RF button, memory full.");
            }
        }
        else
        {
            Logger::log("RFManager:// Button already known, not storing, exiting learning mode.");
            notif.title = "RF Button already known";
            notif.body = "This button is already known to the system, exiting learning mode.";
            notif.type = UserInterfaceNotification::WARNING;
            std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);

            internalState = e_RF_IDLE;
            pressTracker.suppressUntil(frame.receivedAt);
        }
    }
}

void RFManager::fireEvent(uint64_t eventId)
{
    if (eventId == 0) return;
    std::any_cast<std::function<void(uint64_t, const String &)>>(
        DataContainer::getSignalValue(CBK_FIRE_DIGITAL_EVENT_WITH_SOURCE))(eventId, "RFManager");
}

void RFManager::handleIdleState(const RFReceptionFrame& frame)
{
    if (connectedButtons.find(frame.button) != connectedButtons.end())
        fireEvent(pressTracker.receive(frame.button.buttonUniqueNumber, frame.receivedAt));
    else
        fireEvent(pressTracker.advance(frame.receivedAt));
}

void RFManager::cyclic()
{
#ifdef HAS_RF_RECEIVER
    const uint32_t dropped = droppedFrames.exchange(0);
    if (dropped != 0)
    {
        Logger::log("RFManager:// Receiver queue overflow, dropped frames: " + String(dropped));
        pressTracker.reset();
        if (receptionQueue != nullptr) xQueueReset(receptionQueue);
    }
    RFReceptionFrame frame{};
    if (receptionQueue == nullptr)
    {
        frame.button = receiveButtonSignal();
        frame.receivedAt = millis();
        if (frame.button.buttonUniqueNumber != 0)
        {
            if (internalState == e_RF_BUTTON_LEARNING) handleLearningState(frame);
            else handleIdleState(frame);
        }
    }
    else
    {
        while (xQueueReceive(receptionQueue, &frame, 0) == pdTRUE)
        {
            if (internalState == e_RF_BUTTON_LEARNING)
            {
                if (static_cast<uint32_t>(frame.receivedAt - learningStateStartTime) <= TIMEOUT_RF_BUTTON_LEARNING_MS)
                    handleLearningState(frame);
            }
            else handleIdleState(frame);
        }
    }
    if (internalState == e_RF_BUTTON_LEARNING &&
        static_cast<uint32_t>(millis() - learningStateStartTime) > TIMEOUT_RF_BUTTON_LEARNING_MS)
    {
        internalState = e_RF_IDLE;
        pressTracker.suppressUntil(millis());
        Logger::log("RFManager:// Button learning expired.");
    }
    if (internalState == e_RF_IDLE) fireEvent(pressTracker.advance(millis()));
#endif
}

void RFManager::deinit()
{
#ifdef HAS_RF_RECEIVER
    if (receptionTask != nullptr)
    {
        vTaskDelete(receptionTask);
        receptionTask = nullptr;
    }
    if (receiverEnabled)
    {
        mySwitch.disableReceive();
        receiverEnabled = false;
    }
    if (receptionQueue != nullptr)
    {
        vQueueDelete(receptionQueue);
        receptionQueue = nullptr;
    }
    pressTracker.reset();
    flushNvmData();
#endif
}

void RFManager::flushNvmData()
{
#ifdef HAS_RF_RECEIVER
    uint16_t sizeOfNvm = (e_BLOCK_RFMANAGER_2 - e_BLOCK_RFMANAGER_1 + 1) * PERSISTENT_DATABLOCK_SIZE;
    /* Allocate memory for NVM data */
    uint8_t *nvmData = (uint8_t *)malloc(sizeOfNvm);

    if (nvmData == nullptr)
    {
        Logger::log("RFManager:// Unable to allocate memory for NVM data saving!");
        return;
    }

    saveConnectedButtons(nvmData, sizeOfNvm);

    uint8_t offset = 0;
    for (uint8_t blockID = e_BLOCK_RFMANAGER_1; blockID <= e_BLOCK_RFMANAGER_2; blockID++)
    {
        /* call GET_NVM_DATABLOCK for current datablock to read NVM data */
        std::any_cast<std::function<bool(PersistentDatablockID, uint8_t *)>>(
            DataContainer::getSignalValue(CBK_SET_NVM_DATABLOCK))(
            (PersistentDatablockID)blockID, // Datablock ID
            (uint8_t *)&nvmData[offset]     // local memory buffer for datablock data
        );

        /* Shift the offset, that next datablock will be written next to previous in 'nvmData' */
        offset += PERSISTENT_DATABLOCK_SIZE;
    }

    /* release heap buffer */
    free(nvmData);
#endif
}

void RFManager::restoreConnectedButtons(uint8_t *nvmPtr, uint16_t nvmSize)
{
    // Were NVM data saved with any content?
    if (nvmPtr[0] == NVM_DATA_VALID_FLAG)
    {
        uint8_t howManyButtonsSaved = nvmPtr[1];
        for (int i = 0; i < howManyButtonsSaved; i++)
        {
            RFButtonInfo button;
            memcpy(&button, &nvmPtr[2 + (i * sizeof(RFButtonInfo))], sizeof(RFButtonInfo));

            connectedButtons.insert(button);
        }
    }
}

void RFManager::saveConnectedButtons(uint8_t *nvmPtr, uint16_t nvmSize)
{
    if (connectedButtons.size() > 0)
    {
        uint8_t howManyButtonsSaved = connectedButtons.size();

        nvmPtr[0] = NVM_DATA_VALID_FLAG;
        nvmPtr[1] = howManyButtonsSaved;
        int i = 0;
        for (RFButtonInfo button : connectedButtons)
        {
            memcpy(&nvmPtr[2 + (i * sizeof(RFButtonInfo))], &button, sizeof(RFButtonInfo));
            i++;
        }
    }
}

void RFManager::startLearning()
{
    if (connectedButtons.size() >= MAX_RF_BUTTONS_STORED)
    {
        Logger::log("RFManager:// Cannot start learning mode, memory full.");
        UserInterfaceNotification notif;
        notif.title = "RF buttons memory full";
        notif.body = "You cannot connect any more RF buttons, memory is full.";
        notif.type = UserInterfaceNotification::ERROR;
        std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
        return;
    }

    UserInterfaceNotification notif;
    notif.title = "Listening for RF buttons";
    notif.body = "New buttons can now be learned, press a button on the remote.";
    notif.type = UserInterfaceNotification::INFO;
    std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notif);
    internalState = e_RF_BUTTON_LEARNING;
    learningStateStartTime = millis();
    pressTracker.reset();
    if (receptionQueue != nullptr) xQueueReset(receptionQueue);
}

RFButtonInfo RFManager::receiveButtonSignal()
{
    RFButtonInfo receivedButton;
    noInterrupts();
    if (mySwitch.available())
    {
        receivedButton.buttonUniqueNumber = mySwitch.getReceivedValue();
        receivedButton.bits = mySwitch.getReceivedBitlength();
        receivedButton.protocol = mySwitch.getReceivedProtocol();

        mySwitch.resetAvailable();
    }
    interrupts();

    return receivedButton;
}

void RFManager::receiverTask(void*)
{
    for (;;)
    {
        RFReceptionFrame frame{receiveButtonSignal(), static_cast<uint32_t>(millis())};
        if (frame.button.buttonUniqueNumber != 0 && xQueueSend(receptionQueue, &frame, 0) != pdTRUE)
            ++droppedFrames;
        vTaskDelay(pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1);
    }
}

void RFManager::resetConnectedButtons()
{
    connectedButtons.clear();
}

void RFManager::deleteConnectedButton(uint32_t buttonUniqueNumber)
{
    RFButtonInfo buttonToDelete;
    buttonToDelete.buttonUniqueNumber = buttonUniqueNumber;

    auto it = connectedButtons.find(buttonToDelete);
    if (it != connectedButtons.end())
    {
        connectedButtons.erase(it);
        Logger::log("RFManager:// Deleted RF button: " + String((unsigned long)buttonUniqueNumber));
    }
    else
    {
        Logger::log("RFManager:// RF button to delete not found: " + String((unsigned long)buttonUniqueNumber));
    }
}