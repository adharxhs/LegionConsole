#include "telemetry.h"

namespace legion {

Snapshot simulate(unsigned tick, Scenario scenario)
{
    using enum Status;
    Snapshot readings{{
        {Available, double(tick % 21 * 4)},
        {Available, double(10 + tick % 17)},
        {Available, double(20 + tick % 30 * 2)},
        {Available, double(48 + tick % 14)},
        {Available, double(1450 + tick % 19 * 90)},
        {Available, double(76 - tick / 60 % 8)},
        {Available, double(1570 + tick % 19 * 90)},
        {Available, double(1320 + tick % 19 * 80)},
    }};

    if (scenario == Scenario::Limited) {
        readings[GpuUsage] = {Unsupported};
        readings[Battery] = {Missing};
        readings[SecondFanSpeed] = {Unsupported};
        readings[ThirdFanSpeed] = {Unsupported};
    }
    if (scenario == Scenario::Timeout) {
        for (auto &reading : readings)
            reading.status = Stale;
    }
    return readings;
}

}
