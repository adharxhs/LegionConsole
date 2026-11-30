#pragma once

#include "telemetry.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace legion {

struct Capacity {
    double used;
    double total;
};

struct GpuIndicators {
    std::string address;
    Reading usage{Status::Unsupported};
    std::optional<Capacity> vram;
    std::optional<Capacity> clockMHz;
};

struct BatteryIndicators {
    std::optional<bool> externalPower;
    std::string status;
    std::optional<double> healthPercent;
    std::optional<double> energyWh;
    std::optional<double> fullEnergyWh;
    std::optional<unsigned> cycles;
};

struct Indicators {
    BatteryIndicators battery;
    std::vector<std::pair<unsigned, Reading>> cores;
    std::array<std::optional<double>, 3> fanMax;
    std::optional<Capacity> ramGiB;
    std::optional<Capacity> swapGiB;
    std::optional<Capacity> cpuClockMHz;
    Reading gpuTemperature{Status::Missing};
    std::vector<GpuIndicators> gpus;
};

Indicators simulateIndicators(unsigned tick, Scenario scenario);

}
