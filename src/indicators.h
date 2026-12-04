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
    std::string name;
    std::string vendor;
    std::string runtime;
    Reading temperature{Status::Missing};
    Reading watts{Status::Missing};
    std::optional<Capacity> sharedMemory;
    std::optional<double> currentClockMHz;
    bool packagePower = false;
};

struct BatteryIndicators {
    std::optional<bool> externalPower;
    std::string status;
    std::optional<double> healthPercent;
    std::optional<double> energyWh;
    std::optional<double> fullEnergyWh;
    std::optional<unsigned> cycles;
};

struct PlatformProfile {
    std::string driver;
    std::string active;
    std::vector<std::string> choices;
};

struct CpuPolicy {
    std::string name;
    std::string cpus;
    std::string driver;
    std::string governor;
    std::string energyPreference;
    std::optional<double> clockMHz;
    std::optional<double> minimumMHz;
    std::optional<double> maximumMHz;
};

struct Indicators {
    BatteryIndicators battery;
    std::vector<std::pair<unsigned, Reading>> cores;
    std::array<std::optional<double>, 3> fanMax;
    std::optional<Capacity> ramGiB;
    std::optional<Capacity> swapGiB;
    std::optional<Capacity> cpuClockMHz;
    std::optional<bool> cpuBoost;
    std::vector<PlatformProfile> profiles;
    std::vector<CpuPolicy> cpuPolicies;
    Reading gpuTemperature{Status::Missing};
    std::vector<GpuIndicators> gpus;
};

Indicators simulateIndicators(unsigned tick, Scenario scenario);
void samplePrimaryGpu(Snapshot &snapshot, const Indicators &indicators);

}
