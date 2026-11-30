#include "telemetry.h"

#include <iostream>

int main()
{
    using namespace legion;
    const auto first = simulate(0, Scenario::Normal);
    const auto later = simulate(8, Scenario::Normal);
    const auto limited = simulate(0, Scenario::Limited);
    const auto timeout = simulate(0, Scenario::Timeout);

    if (first[CpuUsage].status != Status::Available || first[CpuUsage].value != 0
        || later[CpuUsage].value <= 0 || limited[GpuUsage].status != Status::Unsupported
        || limited[Battery].status != Status::Missing || timeout[CpuUsage].status != Status::Stale) {
        std::cerr << "Unexpected simulator readings or status\n";
        return 1;
    }
}
