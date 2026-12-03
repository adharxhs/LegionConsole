#pragma once

#include <array>
#include <cstddef>

namespace legion {

enum class Status { Available, Missing, Unsupported, Stale };
enum class Scenario { Normal, Limited, Timeout, DiscreteOnly };
enum Metric : std::size_t {
    CpuUsage, IntegratedGpuUsage, GpuUsage, CpuTemperature, FanSpeed, Battery, SecondFanSpeed,
    ThirdFanSpeed, BatteryPower, BatteryTemperature, PrimaryGpuUsage, GpuTemperature, MetricCount
};

struct Reading {
    Status status;
    double value = 0;
};

using Snapshot = std::array<Reading, MetricCount>;

Snapshot simulate(unsigned tick, Scenario scenario);

}
