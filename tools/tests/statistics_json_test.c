#include "statistics_json.h"
#include "statistics_task.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int rows;
static int chunks;

bool getStatisticData(uint16_t index, StatisticsDataPtr row)
{
    if (index >= rows) return false;
    *row = (struct StatisticsData){
        .timestamp = 5000000000ULL + index, .hashrate = index, .hashrate_1m = 1,
        .hashrate_10m = 2, .hashrate_1h = 3, .errorPercentage = 0.125,
        .chipTemperature = 45, .vrTemperature = 50, .coreVoltageActual = 1100,
        .voltage = 5000, .power = 18, .current = 3600, .fanSpeed = 75,
        .fanRPM = 1200, .wifiRSSI = -66, .freeHeap = UINT32_MAX, .responseTime = NAN
    };
    return true;
}

static bool sink(void *ctx, const char *data, size_t length)
{
    ++chunks;
    assert(length && length < 2048);
    if (ctx) return false;
    return fwrite(data, 1, length, stdout) == length;
}

int main(int argc, char **argv)
{
    char buffer[2048];
    rows = atoi(argv[1]);
    const bool disconnect = argc > 3;
    uint32_t mask = statistics_columns(argv[2]);
    assert(!statistics_json(buffer, 100, mask, 0, sink, NULL));
    assert(statistics_json(buffer, sizeof(buffer), mask, 9876543210ULL, sink,
                           disconnect ? argv : NULL) == !disconnect);
    if (disconnect) assert(chunks == 1);
    else if (rows == 720) assert(chunks > 1);
}
