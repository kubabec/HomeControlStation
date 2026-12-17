#ifndef SAFE_RESET_MANAGER_H
#define SAFE_RESET_MANAGER_H
/**
 * @class SafeResetManager
 * @brief Checks whether the node can perform a scheduled restart.
 */

class SafeResetManager
{
    /**
     * Queries local device services for permission to perform a scheduled reset.
     * @return true when the local device collection is considered safe for reset; otherwise false.
     */
    static bool localDevicesConditionFilled();

public:
    /**
     * Initializes the reset manager and prepares its runtime state.
     */
    static void init();

    /**
     * Returns true when the OS can start the scheduled reset countdown.
     */
    static bool cyclic();

    /**
     * Checks current local device state and postpones the next attempt if permission is denied.
     */
    static bool confirmScheduledReset();

    /**
     * Releases any runtime state owned by the reset manager.
     */
    static void deinit();
};

#endif
