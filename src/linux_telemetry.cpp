#include "linux_telemetry.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numeric>
#include <sstream>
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

std::string readLine(const fs::path &path)
{
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    return line;
}

std::vector<std::string> readWords(const fs::path &path)
{
    std::ifstream file(path);
    return {std::istream_iterator<std::string>(file), std::istream_iterator<std::string>()};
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

Reading batteryTemperature(const fs::path &battery)
{
    Reading result{Status::Unsupported};
    const auto sample = [&](const fs::path &input, double divisor) {
        if (const auto value = read<double>(input); value && std::isfinite(*value)) {
            result = {Status::Available, *value / divisor};
        } else {
            std::error_code error;
            if (fs::exists(input, error) || error)
                result = {Status::Missing};
        }
    };
    sample(battery / "temp", 10);
    visitEntries(battery, [&](const fs::path &entry) {
        if (result.status != Status::Available && entry.filename().string().starts_with("hwmon"))
            sample(entry / "temp1_input", 1000);
    });
    return result;
}

}

LinuxTelemetry::LinuxTelemetry(fs::path root) : root_(std::move(root))
{
}

Snapshot LinuxTelemetry::sample(Indicators *indicators)
{
    Snapshot readings;
    readings.fill({Status::Missing});
    readings[IntegratedGpuUsage] = {Status::Unsupported};
    readings[GpuUsage] = {Status::Unsupported};

    if (indicators)
        *indicators = {};

    std::map<std::string, CpuCounters> currentCpu;
    std::ifstream cpu(root_ / "proc/stat");
    std::string line;
    while (std::getline(cpu, line) && line.starts_with("cpu")) {
        std::istringstream fields(line);
        std::string label;
        std::array<std::uint64_t, 8> times{};
        if (!(fields >> label >> times[0] >> times[1] >> times[2] >> times[3]
                     >> times[4] >> times[5] >> times[6] >> times[7]))
            continue;
        const CpuCounters current{std::accumulate(times.begin(), times.end(), std::uint64_t{0}),
                                  times[3] + times[4]};
        currentCpu.emplace(label, current);
        Reading usage{Status::Missing};
        const auto previous = previousCpu_.find(label);
        if (previous != previousCpu_.end() && current.total > previous->second.total
            && current.idle >= previous->second.idle) {
            const auto total = current.total - previous->second.total;
            const auto idle = current.idle - previous->second.idle;
            if (idle <= total)
                usage = {Status::Available, 100.0 * (total - idle) / total};
        }
        if (label == "cpu") {
            readings[CpuUsage] = usage;
        } else if (indicators) {
            unsigned index = 0;
            const auto end = label.data() + label.size();
            const auto [position, error] = std::from_chars(label.data() + 3, end, index);
            if (position == end && error == std::errc{})
                indicators->cores.emplace_back(index, usage);
        }
    }
    previousCpu_ = std::move(currentCpu);

    visitEntries(root_ / "sys/class/hwmon", [&](const fs::path &device) {
        const auto name = read<std::string>(device / "name");
        if (name == "k10temp" || name == "coretemp") {
            if (const auto temperature = read<double>(device / "temp1_input");
                temperature && std::isfinite(*temperature))
                readings[CpuTemperature] = {Status::Available, *temperature / 1000};
        }
        if (name == "legion_hwmon") {
            constexpr std::array fans{FanSpeed, SecondFanSpeed, ThirdFanSpeed};
            const auto dmi = root_ / "sys/class/dmi/id";
            const bool verifiedLoq = indicators && read<std::string>(dmi / "product_name") == "83JC"
                && read<std::string>(dmi / "bios_version") == "PQCN26WW";
            constexpr std::array loqStockCeilings{4200, 4500};
            for (std::size_t i = 0; i < fans.size(); ++i) {
                const auto input = device / ("fan" + std::to_string(i + 1) + "_input");
                std::error_code error;
                if (const auto speed = read<int>(input); speed && *speed >= 0)
                    readings[fans[i]] = {Status::Available, static_cast<double>(*speed)};
                else if (!fs::exists(input, error) && !error)
                    readings[fans[i]] = {Status::Unsupported};
                if (indicators) {
                    const auto max = read<int>(device / ("fan" + std::to_string(i + 1) + "_max"));
                    // 10,000 is the Legion driver's PWM conversion scale on older firmware backends.
                    if (max && *max > 0 && *max != 10000)
                        indicators->fanMax[i] = *max;
                    else if (verifiedLoq && i < loqStockCeilings.size() && max == 10000)
                        // Use the measured stock curve ceilings even when Custom mirrors the RPM targets.
                        indicators->fanMax[i] = loqStockCeilings[i];
                }
            }
            if (indicators) {
                for (int i = 1; i <= 3; ++i) {
                    const auto sensor = "temp" + std::to_string(i);
                    std::ifstream labelFile(device / (sensor + "_label"));
                    std::string sensorLabel;
                    std::getline(labelFile, sensorLabel);
                    if (sensorLabel == "GPU Temperature") {
                        if (const auto temperature = read<double>(device / (sensor + "_input"));
                            temperature && std::isfinite(*temperature))
                            indicators->gpuTemperature = {Status::Available, *temperature / 1000};
                    }
                }
            }
        }
    });

    fs::path battery;
    visitEntries(root_ / "sys/class/power_supply", [&](const fs::path &device) {
        const auto type = read<std::string>(device / "type");
        if (type == "Battery" && read<int>(device / "present") != 0
            && (battery.empty() || device < battery))
            battery = device;
        if (indicators && (type == "Mains" || (type && type->starts_with("USB")
                && read<std::string>(device / "scope") == "System"))) {
            const auto online = read<int>(device / "online");
            if (online == 0 || online == 1)
                indicators->battery.externalPower = indicators->battery.externalPower.value_or(false) || *online == 1;
        }
    });
    if (!battery.empty()) {
        if (const auto charge = read<int>(battery / "capacity"); charge && *charge >= 0 && *charge <= 100)
            readings[Battery] = {Status::Available, static_cast<double>(*charge)};
        if (const auto power = read<double>(battery / "power_now"); power && std::isfinite(*power)) {
            readings[BatteryPower] = {Status::Available, std::abs(*power) / 1e6};
        } else {
            const auto voltage = read<double>(battery / "voltage_now");
            const auto current = read<double>(battery / "current_now");
            if (voltage && current && *voltage > 0 && std::isfinite(*voltage * *current))
                readings[BatteryPower] = {Status::Available, std::abs(*voltage * *current) / 1e12};
        }
        readings[BatteryTemperature] = batteryTemperature(battery);

        if (indicators) {
            auto &details = indicators->battery;
            std::ifstream status(battery / "status");
            std::getline(status, details.status);
            if (const auto cycles = read<int>(battery / "cycle_count"); cycles && *cycles >= 0)
                details.cycles = static_cast<unsigned>(*cycles);
            if (const auto energy = read<double>(battery / "energy_now"); energy && *energy >= 0)
                details.energyWh = *energy / 1e6;
            if (const auto energy = read<double>(battery / "energy_full"); energy && *energy > 0)
                details.fullEnergyWh = *energy / 1e6;
            const auto health = [&](const char *full, const char *design) -> std::optional<double> {
                const auto current = read<double>(battery / full);
                const auto original = read<double>(battery / design);
                if (current && original && *current > 0 && *original > 0)
                    return 100 * *current / *original;
                return std::nullopt;
            };
            details.healthPercent = health("energy_full", "energy_full_design");
            if (!details.healthPercent)
                details.healthPercent = health("charge_full", "charge_full_design");
        }
    }

    if (indicators) {
        std::ifstream memory(root_ / "proc/meminfo");
        std::map<std::string, double> fields;
        while (std::getline(memory, line)) {
            std::istringstream row(line);
            std::string key;
            double value;
            if (row >> key >> value && value >= 0)
                fields.emplace(std::move(key), value);
        }
        const auto memoryUsed = [&](const char *totalKey, const char *availableKey) -> std::optional<Capacity> {
            const auto total = fields.find(totalKey);
            const auto available = fields.find(availableKey);
            if (total == fields.end() || available == fields.end() || available->second > total->second)
                return std::nullopt;
            constexpr double kibPerGib = 1024.0 * 1024;
            return Capacity{(total->second - available->second) / kibPerGib, total->second / kibPerGib};
        };
        indicators->ramGiB = memoryUsed("MemTotal:", "MemAvailable:");
        indicators->swapGiB = memoryUsed("SwapTotal:", "SwapFree:");

        visitEntries(root_ / "sys/class/platform-profile", [&](const fs::path &device) {
            auto active = read<std::string>(device / "profile");
            if (active) {
                indicators->profiles.push_back({readLine(device / "name"), std::move(*active),
                                                readWords(device / "choices")});
            }
        });
        if (indicators->profiles.empty()) {
            const auto base = root_ / "sys/firmware/acpi";
            if (auto active = read<std::string>(base / "platform_profile")) {
                indicators->profiles.push_back({"ACPI", std::move(*active),
                                                readWords(base / "platform_profile_choices")});
            }
        }
        std::ranges::sort(indicators->profiles, {}, &PlatformProfile::driver);

        const auto cpufreq = root_ / "sys/devices/system/cpu/cpufreq";
        if (const auto boost = read<int>(cpufreq / "boost"); boost == 0 || boost == 1)
            indicators->cpuBoost = *boost == 1;
        double clock = 0;
        double limit = 0;
        unsigned policies = 0;
        visitEntries(cpufreq, [&](const fs::path &policy) {
            const auto name = policy.filename().string();
            if (!name.starts_with("policy"))
                return;
            const auto frequency = [&](const char *attribute) -> std::optional<double> {
                const auto khz = read<double>(policy / attribute);
                if (khz && *khz >= 0 && std::isfinite(*khz))
                    return *khz / 1000;
                return std::nullopt;
            };
            CpuPolicy details{name, readLine(policy / "affected_cpus"), readLine(policy / "scaling_driver"),
                              readLine(policy / "scaling_governor"),
                              readLine(policy / "energy_performance_preference"),
                              frequency("scaling_cur_freq"), frequency("scaling_min_freq"),
                              frequency("scaling_max_freq")};
            if (details.clockMHz && details.maximumMHz && *details.maximumMHz > 0) {
                clock += *details.clockMHz;
                limit += *details.maximumMHz;
                ++policies;
            }
            indicators->cpuPolicies.push_back(std::move(details));
        });
        std::ranges::sort(indicators->cpuPolicies, {}, &CpuPolicy::name);
        if (policies)
            indicators->cpuClockMHz = Capacity{clock / policies, limit / policies};

        visitEntries(root_ / "sys/class/drm", [&](const fs::path &card) {
            const auto name = card.filename().string();
            if (!name.starts_with("card") || name.size() <= 4 || name.find_first_not_of("0123456789", 4) != std::string::npos)
                return;
            std::error_code error;
            const auto device = fs::canonical(card / "device", error);
            const auto vendor = read<std::string>(device / "vendor");
            if (error || !vendor)
                return;

            GpuIndicators gpu;
            gpu.address = device.filename().string();
            gpu.vendor = *vendor;
            gpu.runtime = readLine(device / "power/runtime_status");
            // Runtime status is metadata. Skip driver metric files unless the device is active.
            const bool readable = gpu.runtime == "active" || (gpu.runtime == "unsupported" && *vendor != "0x10de");
            if (readable) {
                gpu.name = readLine(device / "product_name");
                if (const auto usage = read<double>(device / "gpu_busy_percent"); usage && *usage >= 0 && *usage <= 100)
                    gpu.usage = {Status::Available, *usage};
                visitEntries(device / "hwmon", [&](const fs::path &sensor) {
                    if (read<std::string>(sensor / "name") != "amdgpu")
                        return;
                    if (const auto temperature = read<double>(sensor / "temp1_input");
                        temperature && std::isfinite(*temperature))
                        gpu.temperature = {Status::Available, *temperature / 1000};
                    if (const auto hz = read<double>(sensor / "freq1_input"); hz && std::isfinite(*hz) && *hz >= 0)
                        gpu.currentClockMHz = *hz / 1e6;
                    auto power = read<double>(sensor / "power1_average");
                    if (!power)
                        power = read<double>(sensor / "power1_input");
                    if (power && std::isfinite(*power) && *power >= 0) {
                        gpu.watts = {Status::Available, *power / 1e6};
                        // AMD reports combined SoC power on APUs.
                        gpu.packagePower = true;
                    }
                });
                const auto memory = [&](const char *usedPath, const char *totalPath) -> std::optional<Capacity> {
                    const auto used = read<double>(device / usedPath);
                    const auto total = read<double>(device / totalPath);
                    constexpr double bytesPerGib = 1024.0 * 1024 * 1024;
                    if (!used || !total || !std::isfinite(*used) || !std::isfinite(*total) ||
                        *used < 0 || *total <= 0)
                        return {};
                    return Capacity{*used / bytesPerGib, *total / bytesPerGib};
                };
                gpu.vram = memory("mem_info_vram_used", "mem_info_vram_total");
                gpu.sharedMemory = memory("mem_info_gtt_used", "mem_info_gtt_total");
                if (*vendor == "0x8086") {
                    auto current = read<double>(card / "gt_cur_freq_mhz");
                    if (!current)
                        current = read<double>(card / "gt/gt0/rps_cur_freq_mhz");
                    if (!current)
                        current = read<double>(device / "tile0/gt0/freq0/cur_freq");
                    if (current && std::isfinite(*current) && *current >= 0)
                        gpu.currentClockMHz = *current;
                }
            } else {
                gpu.usage = {Status::Missing};
            }
            indicators->gpus.push_back(std::move(gpu));
        });
        visitEntries(root_ / "sys/bus/pci/devices", [&](const fs::path &device) {
            const auto type = read<std::string>(device / "class");
            if (!type || !type->starts_with("0x03"))
                return;
            const auto address = device.filename().string();
            const auto existing = std::ranges::find(indicators->gpus, address, &GpuIndicators::address);
            if (existing == indicators->gpus.end()) {
                GpuIndicators gpu;
                gpu.address = address;
                gpu.vendor = readLine(device / "vendor");
                gpu.runtime = readLine(device / "power/runtime_status");
                indicators->gpus.push_back(std::move(gpu));
            }
        });
        for (auto &gpu : indicators->gpus) {
            if (gpu.vendor == "0x1002" && gpu.name.empty())
                gpu.name = "AMD Radeon Graphics";
            if (gpu.vendor == "0x8086" && gpu.name.empty())
                gpu.name = "Intel Graphics";
            if (gpu.vendor == "0x10de") {
                const auto info = root_ / "proc/driver/nvidia/gpus" / gpu.address / "information";
                const auto model = readLine(info);
                if (model.starts_with("Model:")) {
                    const auto start = model.find_first_not_of(" \t", 6);
                    if (start != std::string::npos)
                        gpu.name = model.substr(start);
                }
                if (gpu.name.empty())
                    gpu.name = "NVIDIA GPU";
            }
        }
        std::ranges::sort(indicators->gpus, {}, &GpuIndicators::address);
    }
    return readings;
}

}
