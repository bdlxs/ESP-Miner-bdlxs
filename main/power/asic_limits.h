#pragma once
#include <math.h>
#include "device_config.h"

// Use the existing BAP control envelope, the regulator's minimum output
// per voltage domain, and the higher factory presets on BM1397.
static inline unsigned asic_min_mv(const DeviceConfig *device)
{
    if (!device->TPS546) return 700;
    const unsigned domains = device->family.voltage_domains;
    if (!domains) return UINT16_MAX;
    unsigned min_output = (device->family.id == HEX || device->family.id == SUPRA_HEX) ? 2500 : 1000;
    unsigned per_domain = (min_output + domains - 1) / domains;
    return per_domain < 700 ? 700 : per_domain;
}

static inline unsigned asic_max_mv(const DeviceConfig *device)
{
    return device->family.asic.id == BM1397 ? 1500 : 1400;
}

static inline bool asic_voltage_valid(const DeviceConfig *device, double mv)
{
    return isfinite(mv) && mv >= asic_min_mv(device) && mv <= asic_max_mv(device) && mv == trunc(mv);
}

static inline bool asic_frequency_valid(double mhz)
{
    return isfinite(mhz) && mhz >= 100 && mhz <= 800;
}
