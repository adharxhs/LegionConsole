#pragma once

#include "indicators.h"

#include <cstdint>
#include <filesystem>
#include <map>

namespace legion {

class LinuxTelemetry {
public:
    explicit LinuxTelemetry(std::filesystem::path root = "/");
    Snapshot sample(Indicators *indicators = nullptr);

private:
    struct CpuCounters {
        std::uint64_t total;
        std::uint64_t idle;
    };

    std::filesystem::path root_;
    std::map<std::string, CpuCounters> previousCpu_;
};

}
