#include "linux_telemetry.h"

#include <array>
#include <cmath>
#include <fstream>
#include <numeric>
#include <string>
#include <utility>

namespace legion {
namespace {

namespace fs = std::filesystem;

template <typename T>
std::optional<T> read(const fs::path &path)
{
    std::ifstream file(path);
    T value{};
    if (file >> value)
        return value;
    return std::nullopt;
}

template <typename Visit>
void visitEntries(const fs::path &directory, Visit visit)
{
    std::error_code error;
    fs::directory_iterator entry(directory, error);
    const fs::directory_iterator end;
    while (!error && entry != end) {
        visit(entry->path());
        entry.increment(error);
    }
}

}

LinuxTelemetry::LinuxTelemetry(fs::path root) : root_(std::move(root))
{
}

Snapshot LinuxTelemetry::sample()
{
    Snapshot readings;
    readings.fill({Status::Missing});
    readings[IntegratedGpuUsage] = {Status::Unsupported};
    readings[GpuUsage] = {Status::Unsupported};

    std::ifstream cpu(root_ / "proc/stat");
    std::string label;
    std::array<std::uint64_t, 8> times{};
    if (cpu >> label >> times[0] >> times[1] >> times[2] >> times[3]
            >> times[4] >> times[5] >> times[6] >> times[7] && label == "cpu") {
        const CpuCounters current{std::accumulate(times.begin(), times.end(), std::uint64_t{0}),
                                  times[3] + times[4]};
        if (previousCpu_ && current.total > previousCpu_->total && current.idle >= previousCpu_->idle) {
            const auto total = current.total - previousCpu_->total;
            const auto idle = current.idle - previousCpu_->idle;
            if (idle <= total)
                readings[CpuUsage] = {Status::Available, 100.0 * (total - idle) / total};
        }
        previousCpu_ = current;
    } else {
        previousCpu_.reset();
    }

    visitEntries(root_ / "sys/class/hwmon", [&](const fs::path &device) {
        const auto name = read<std::string>(device / "name");
        if (name == "k10temp" || name == "coretemp") {
            if (const auto temperature = read<double>(device / "temp1_input");
                temperature && std::isfinite(*temperature))
                readings[CpuTemperature] = {Status::Available, *temperature / 1000};
        }
        if (name == "legion_hwmon") {
            constexpr std::array fans{FanSpeed, SecondFanSpeed, ThirdFanSpeed};
            for (std::size_t i = 0; i < fans.size(); ++i) {
                const auto input = device / ("fan" + std::to_string(i + 1) + "_input");
                std::error_code error;
                if (const auto speed = read<int>(input); speed && *speed >= 0)
                    readings[fans[i]] = {Status::Available, static_cast<double>(*speed)};
                else if (!fs::exists(input, error) && !error)
                    readings[fans[i]] = {Status::Unsupported};
            }
        }
    });

    fs::path battery;
    visitEntries(root_ / "sys/class/power_supply", [&](const fs::path &device) {
        if (read<std::string>(device / "type") == "Battery" && (battery.empty() || device < battery))
            battery = device;
    });
    if (!battery.empty()) {
        if (const auto charge = read<int>(battery / "capacity"); charge && *charge >= 0 && *charge <= 100)
            readings[Battery] = {Status::Available, static_cast<double>(*charge)};
    }
    return readings;
}

}
