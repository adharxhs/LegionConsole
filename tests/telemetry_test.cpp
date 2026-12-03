#include "indicators.h"

#include <iostream>

int main()
{
    using namespace legion;
    const auto first = simulate(0, Scenario::Normal);
    const auto later = simulate(8, Scenario::Normal);
    const auto limited = simulate(0, Scenario::Limited);
    const auto timeout = simulate(0, Scenario::Timeout);
    const auto normalIndicators = simulateIndicators(0, Scenario::Normal);
    if (first[FanSpeed].status != Status::Available || first[SecondFanSpeed].status != Status::Available
        || first[ThirdFanSpeed].status != Status::Unsupported || timeout[ThirdFanSpeed].status != Status::Unsupported
        || normalIndicators.fanMax[2]) {
        std::cerr << "The LOQ simulator must expose two fans\n";
        return 1;
    }

    const auto discreteOnly = simulate(0, Scenario::DiscreteOnly);
    const auto discreteIndicators = simulateIndicators(0, Scenario::DiscreteOnly);
    if (discreteOnly[IntegratedGpuUsage].status != Status::Unsupported
        || discreteOnly[GpuUsage].status != Status::Available
        || discreteIndicators.gpus.size() != 1 || discreteIndicators.gpus.front().address != "dGPU") {
        std::cerr << "Discrete-only systems must omit integrated graphics\n";
        return 1;
    }

    if (first[CpuUsage].status != Status::Available || first[CpuUsage].value != 0
        || later[CpuUsage].value <= 0 || limited[GpuUsage].status != Status::Unsupported
        || limited[Battery].status != Status::Missing || timeout[CpuUsage].status != Status::Stale) {
        std::cerr << "Unexpected simulator readings or status\n";
        return 1;
    }
    auto history = first;
    samplePrimaryGpu(history, normalIndicators);
    if (history[PrimaryGpuUsage].value != first[GpuUsage].value || history[GpuTemperature].value != 43) {
        std::cerr << "History must record the simulator's discrete GPU and temperature\n";
        return 1;
    }
    auto sleeping = normalIndicators;
    sleeping.gpus.back().usage = {Status::Missing};
    samplePrimaryGpu(history, sleeping);
    if (history[PrimaryGpuUsage].status != Status::Missing) {
        std::cerr << "History must preserve a sleeping GPU gap without switching devices\n";
        return 1;
    }
}
