#include "indicators.h"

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
        {Unsupported},
        {Available, 12.5 + tick % 14},
        {Available, 30.0 + (tick % 6) / 10.0},
    }};

    if (scenario == Scenario::DiscreteOnly)
        readings[IntegratedGpuUsage] = {Unsupported};
    if (scenario == Scenario::Limited) {
        readings[GpuUsage] = {Unsupported};
        readings[Battery] = {Missing};
        readings[BatteryPower] = {Missing};
        readings[BatteryTemperature] = {Missing};
        readings[SecondFanSpeed] = {Unsupported};
    }
    if (scenario == Scenario::Timeout) {
        for (auto &reading : readings)
            if (reading.status == Available)
                reading.status = Stale;
    }
    return readings;
}

Indicators simulateIndicators(unsigned tick, Scenario scenario)
{
    Indicators indicators;
    if (scenario == Scenario::Normal || scenario == Scenario::DiscreteOnly)
        indicators.battery = {true, "Charging", 97.0, 44.5, 58.2, 71};
    const auto status = scenario == Scenario::Timeout ? Status::Stale : Status::Available;
    for (unsigned i = 0; i < 8; ++i)
        indicators.cores.emplace_back(i, Reading{status, double((tick * 4 + i * 13) % 95)});
    indicators.fanMax[0] = 5200;
    if (scenario != Scenario::Limited)
        indicators.fanMax[1] = 5200;
    indicators.gpuTemperature = {status, double(43 + tick % 30)};
    if (status == Status::Available) {
        indicators.ramGiB = Capacity{7.2 + (tick % 8) / 10.0, 16};
        indicators.swapGiB = Capacity{0.7, 4};
        indicators.cpuClockMHz = Capacity{2200 + double(tick % 13) * 100, 4800};
        indicators.cpuBoost = true;
        indicators.profiles.push_back({"Simulator", "balanced", {"low-power", "balanced", "performance"}});
        indicators.cpuPolicies.push_back({"policy0", "0 1 2 3 4 5 6 7", "amd-pstate", "powersave",
                                          "balance_performance", indicators.cpuClockMHz->used, 800, 4800});
    }
    if (scenario != Scenario::DiscreteOnly)
        indicators.gpus.push_back({"iGPU", {status, double(10 + tick % 17)}, {}, {}});
    if (scenario == Scenario::Normal || scenario == Scenario::DiscreteOnly) {
        indicators.gpus.push_back({"dGPU", {status, double(20 + tick % 30 * 2)},
                                   Capacity{2.6 + (tick % 8) / 10.0, 8},
                                   Capacity{900 + double(tick % 15) * 65, 2300}});
    } else {
        indicators.gpus.push_back({"dGPU", {scenario == Scenario::Limited ? Status::Unsupported : status, 0}, {}, {}});
    }
    return indicators;
}

}
