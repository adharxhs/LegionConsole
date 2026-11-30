#pragma once

#include "telemetry.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace legion {

class LinuxTelemetry {
public:
    explicit LinuxTelemetry(std::filesystem::path root = "/");
    Snapshot sample();

private:
    struct CpuCounters {
        std::uint64_t total;
        std::uint64_t idle;
    };

    std::filesystem::path root_;
    std::optional<CpuCounters> previousCpu_;
};

}
