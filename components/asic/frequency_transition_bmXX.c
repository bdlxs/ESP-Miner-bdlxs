#include "frequency_transition_bmXX.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>

#define STEP_SIZE 6.25f
static float current_frequency = 50.0f;

float last_programmed_frequency(void)
{
    return current_frequency;
}

void reset_frequency_transition(void)
{
    // Hardware reset also resets the PLL, even if the requested MHz did not change.
    current_frequency = 50.0f;
}

bool do_frequency_transition(float target, set_hash_frequency_fn program)
{
    if (!program || !isfinite(target) || target < 100 || target > 800) return false;
    while (current_frequency != target) {
        float next = target;
        if (target - current_frequency > STEP_SIZE)
            next = (floorf(current_frequency / STEP_SIZE) + 1) * STEP_SIZE;
        else if (current_frequency - target > STEP_SIZE)
            next = (ceilf(current_frequency / STEP_SIZE) - 1) * STEP_SIZE;
        if (!program(next)) return false;
        current_frequency = next;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return true;
}
