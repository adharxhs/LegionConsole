#include "fan_curve.h"

#include <fstream>
#include <string>

namespace legion {
namespace {

std::optional<int> readBounded(const std::filesystem::path &path, int min, int max)
{
    std::ifstream file(path);
    int value;
    if (file >> value && value >= min && value <= max)
        return value;
    return std::nullopt;
}

}

std::vector<FanCurvePoint> readFanCurve(const std::filesystem::path &root)
{
    std::error_code error;
    for (std::filesystem::directory_iterator entry(root / "sys/class/hwmon", error), end;
         !error && entry != end; entry.increment(error)) {
        const auto device = entry->path();
        std::ifstream nameFile(device / "name");
        std::string name;
        if (!(nameFile >> name) || name != "legion_hwmon")
            continue;

        constexpr int maxPoints = 32;
        auto count = readBounded(device / "auto_points_size", 1, maxPoints);
        const bool countFromHardware = count.has_value();
        if (!count && !std::filesystem::exists(device / "auto_points_size", error) && !error) {
            int slots = 0;
            while (slots < maxPoints && std::filesystem::exists(
                       device / ("pwm1_auto_point" + std::to_string(slots + 1) + "_pwm"), error) && !error)
                ++slots;
            if (slots > 0)
                count = slots;
        }
        if (!count)
            continue;

        std::vector<FanCurvePoint> points;
        for (int i = 1; i <= *count; ++i) {
            FanCurvePoint point;
            const auto prefix = [&](std::size_t sensor) {
                return "pwm" + std::to_string(sensor + 1) + "_auto_point" + std::to_string(i);
            };
            for (std::size_t sensor = 0; sensor < point.upper.size(); ++sensor) {
                point.upper[sensor] = readBounded(device / (prefix(sensor) + "_temp"), 0, 127);
                point.lower[sensor] = readBounded(device / (prefix(sensor) + "_temp_hyst"), 0, 127);
            }
            for (std::size_t fan = 0; fan < point.pwm.size(); ++fan)
                point.pwm[fan] = readBounded(device / (prefix(fan) + "_pwm"), 0, 255);
            if (!point.pwm[0] || !point.upper[0])
                return {};
            points.push_back(point);
        }
        // Drop the read if the driver reports a different point count after polling.
        const auto finalCount = readBounded(device / "auto_points_size", 1, maxPoints);
        if (countFromHardware && finalCount != count)
            return {};
        return points;
    }
    return {};
}

}
