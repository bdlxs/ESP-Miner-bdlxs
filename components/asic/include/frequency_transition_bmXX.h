#pragma once
#include <stdbool.h>

typedef bool (*set_hash_frequency_fn)(float frequency);
float last_programmed_frequency(void);
void reset_frequency_transition(void);
bool do_frequency_transition(float target_frequency, set_hash_frequency_fn set_frequency_fn);
