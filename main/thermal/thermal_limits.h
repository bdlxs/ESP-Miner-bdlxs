#pragma once
#include <stdbool.h>

enum {
    ASIC_FAN_FULL_C = 70,
    ASIC_SHUTDOWN_C = 75,
    VR_FAN_FULL_C = 95,
    VR_SHUTDOWN_C = 105
};

static inline bool thermal_shutdown(float t1, float t2, float vr)
{
    return t1 >= ASIC_SHUTDOWN_C || t2 >= ASIC_SHUTDOWN_C || vr >= VR_SHUTDOWN_C;
}

// Hysteresis prevents rapid switching around the warning threshold.
static inline bool thermal_full_fan(bool active, float t1, float t2, float vr)
{
    if (t1 >= ASIC_FAN_FULL_C || t2 >= ASIC_FAN_FULL_C || vr >= VR_FAN_FULL_C) return true;
    return active && (t1 < 0 || vr < 0 || t1 > ASIC_FAN_FULL_C - 3 ||
                      t2 > ASIC_FAN_FULL_C - 3 || vr > VR_FAN_FULL_C - 5);
}
