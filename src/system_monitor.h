#pragma once

#include "telemetry.h"

#include <array>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace legion {

using Value = std::optional<double>;
using Counter = std::optional<std::uint64_t>;

Value counterRate(Counter previous, Counter current, double seconds);

struct ProcessId {
    int pid = 0;
    std::uint64_t startTicks = 0;
    auto operator<=>(const ProcessId &) const = default;
};

struct ProcessStat {
    ProcessId id;
    int parent;
    std::string name;
    std::uint64_t cpuTicks;
    std::int64_t residentPages;
};

std::optional<ProcessStat> parseProcessStat(std::string_view line);
std::optional<ProcessId> readProcessId(int pid);

enum class ProcessSignal { Terminate, Force };
enum class SignalResult { Sent, Gone, Denied, Unsupported, Failed };
SignalResult signalProcess(ProcessId id, ProcessSignal action);

struct ProcessSample {
    ProcessId id;
    int parent;
    std::string name;
    std::string user;
    Value cpuPercent, memoryBytes, diskBytes, gpuPercent;
};

struct NetworkSample {
    std::string key, name, state;
    bool wireless = false;
    Value download, upload, linkMbps, signalDbm, signalPercent;
    std::string connection;
};

struct DriveSample {
    std::string key, name, model;
    Value readBytes, writeBytes, reads, writes, activePercent;
};

struct VolumeSample {
    std::string path, source;
    Value used, available, total;
};

struct SystemSample {
    Value availableMemory, cachedMemory;
    std::map<unsigned, double> coreClockMHz;
    std::vector<ProcessSample> processes;
    std::vector<NetworkSample> networks;
    std::vector<DriveSample> drives;
    std::vector<VolumeSample> volumes;
    bool processesAvailable = false;
};

enum class ProcessSampling { Paused, Deferred, Active };

class SystemMonitor {
public:
    explicit SystemMonitor(std::filesystem::path root = "/");
    SystemSample sample(ProcessSampling processes = ProcessSampling::Active);

private:
    using Counters = std::array<Counter, 5>;
    std::filesystem::path root_;
    std::string bootId_;
    double lastSeconds_ = 0;
    double lastProcessSeconds_ = 0;
    std::map<std::string, Counters> previous_;
    std::map<std::string, Counters> previousProcesses_;
    std::map<unsigned, std::string> usernames_;
};

SystemSample simulateSystem(unsigned tick, Scenario scenario);

}
