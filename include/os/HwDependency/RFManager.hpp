#include "SystemDefinition.hpp"
#include "os/datacontainer/datacontainertypes.hpp"
#include "os/datacontainer/DataContainer.hpp"

#ifndef RFManager_H
#define RFManager_H

#include <Arduino.h>
#include <set>
#include "os/HwDependency/RFPressTracker.hpp"
/**
 * @struct RFButtonInfo
 * @brief Describes a learned RF button code and its protocol parameters.
 */

struct RFButtonInfo
{
    /**
     * Unique value generated from the button transmission.
     */
    uint32_t buttonUniqueNumber{0};

    /**
     * Number of bits used by the telegram.
     */
    uint8_t bits{0};

    /**
     * RF protocol identifier associated with the button.
     */
    uint8_t protocol{0};

    /**
     * Orders button codes by their unique number.
     * @param other Other button descriptor.
     * @return true when this item should sort before the other item.
     */
    bool operator<(const RFButtonInfo& other) const {
        return buttonUniqueNumber < other.buttonUniqueNumber;
    }

    /**
     * Compares two RF button definitions for equality.
     * @param other Other button descriptor.
     * @return true when all signature fields match.
     */
    bool operator==(const RFButtonInfo& other) const {
        return (buttonUniqueNumber == other.buttonUniqueNumber) && (bits == other.bits) && (protocol == other.protocol);
    }
};

enum RFManagerState{
    e_RF_BUTTON_LEARNING,
    e_RF_IDLE
};
/**
 * @struct RFReceptionFrame
 * @brief Captures a decoded RF frame and its reception time.
 */

struct RFReceptionFrame {
    RFButtonInfo button;
    uint32_t receivedAt;
};

#define MAX_RF_BUTTONS_STORED 15
#define TIMEOUT_RF_BUTTON_LEARNING_MS 30000
/**
 * @class RFManager
 * @brief Learns and recognizes RF event codes used by the Home Control Station.
 *
 * The manager stores known buttons, captures incoming transmissions, and evaluates timing to decide
 * whether the sequence corresponds to a learned button press or a new learning event.
 */

class RFManager
{
    /**
     * Current internal learning state of the RF manager.
     */
    static RFManagerState internalState;

    /**
     * Timestamp indicating when the learning phase started.
     */
    static unsigned long learningStateStartTime;

    /**
     * Timestamp of the last completed RF event.
     */
    static RFPressTracker pressTracker;

    /** Set of RF button signatures learned and kept in the station memory. */
    static std::set<RFButtonInfo> connectedButtons;

    /**
     * Restores learned RF buttons from the persistent NVM payload.
     * @param nvmPtr Buffer containing the stored button data.
     * @param nvmSize Number of bytes in the buffer.
     */
    static void restoreConnectedButtons(uint8_t* nvmPtr, uint16_t nvmSize);

    /**
     * Saves the learned RF buttons into the persistent NVM payload.
     * @param nvmPtr Output buffer receiving the stored data.
     * @param nvmSize Maximum size available in the output buffer.
     */
    static void saveConnectedButtons(uint8_t* nvmPtr, uint16_t nvmSize);

    /**
     * Reads and decodes the next incoming RF signal into a button descriptor.
     * @return Learned button definition extracted from the incoming signal.
     */
    static RFButtonInfo receiveButtonSignal();
    static void receiverTask(void* unused);

    /**
     * Handles the RF learning state and waits for a complete button pattern.
     */
    static void handleLearningState(const RFReceptionFrame& frame);

    /**
     * Handles the active idle state while waiting for new RF transmissions.
     */
    static void handleIdleState(const RFReceptionFrame& frame);
    static void fireEvent(uint64_t eventId);

public:
    /**
     * Initializes the RF receiver and restores persisted button configuration.
     */
    static void init();

    /**
     * Runs the periodic RF event loop and evaluates incoming transmissions.
     */
    static void cyclic();

    /**
     * Releases runtime state and stops the RF manager.
     */
    static void deinit();

    /** Saves learned buttons without stopping reception. */
    static void flushNvmData();

    /**
     * Begins the learning sequence for a new RF button.
     */
    static void startLearning();

    /**
     * Clears all learned RF button definitions from the manager.
     */
    static void resetConnectedButtons();

    /**
     * Removes the learned descriptor for the supplied button identifier.
     * @param buttonUniqueNumber Unique number of the button to remove.
     */
    static void deleteConnectedButton(uint32_t buttonUniqueNumber);
};

#endif RFManager_H