#include "fan_curve.h"

#include <algorithm>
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

std::string word(const std::filesystem::path &path)
{
    std::ifstream file(path);
    std::string value;
    file >> value;
    return value;
}

std::vector<int> rpmLadder(const std::filesystem::path &path)
{
    std::ifstream file(path);
    std::vector<int> values;
    int rpm;
    while (file >> rpm) {
        if (rpm < 0 || rpm > 20000 || values.size() == 10 || (!values.empty() && rpm < values.back()))
            return {};
        values.push_back(rpm);
    }
    if (!file.eof() || values.empty() || values.back() <= 0)
        return {};
    return values;
}

}

std::array<std::optional<int>, 2> fanCurveCeilings(const std::vector<FanCurvePoint> &points)
{
    std::array<std::optional<int>, 2> ceilings{};
    for (std::size_t fan = 0; fan < ceilings.size(); ++fan) {
        int ceiling = 0;
        bool complete = !points.empty();
        for (const auto &point : points) {
            if (!point.rpm[fan]) {
                complete = false;
                break;
            }
            ceiling = std::max(ceiling, *point.rpm[fan]);
        }
        if (complete && ceiling > 0)
            ceilings[fan] = ceiling;
    }
    return ceilings;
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

        auto platform = root / "sys/module/legion_laptop/drivers/platform:legion/legion";
        if (!std::filesystem::exists(platform, error) && !error)
            platform = platform.parent_path() / "PNP0C09:00";
        const auto unit = word(platform / "fancurve_speed_unit");
        const bool verifiedLoqRpm = unit.empty() && word(root / "sys/class/dmi/id/product_name") == "83JC"
            && word(root / "sys/class/dmi/id/bios_version") == "PQCN26WW";
        const std::array ladders{rpmLadder(platform / "fan1_level_rpm_table"),
                                 rpmLadder(platform / "fan2_level_rpm_table")};
        std::array<std::optional<int>, 2> scales;
        if (unit == "rpm" || verifiedLoqRpm) {
            for (std::size_t fan = 0; fan < scales.size(); ++fan)
                scales[fan] = readBounded(device / ("fan" + std::to_string(fan + 1) + "_max"), 1, 20000);
        }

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
            for (std::size_t fan = 0; fan < point.pwm.size(); ++fan) {
                point.pwm[fan] = readBounded(device / (prefix(fan) + "_pwm"), 0, 255);
                if ((unit == "level" || unit.empty()) && !ladders[fan].empty()) {
                    const auto duty = point.pwm[fan] ? point.pwm[fan] : point.pwm[0];
                    if (duty) {
                        const auto level = (*duty * 10 + 127) / 255;
                        if (level == 0)
                            point.rpm[fan] = 0;
                        else if (std::size_t(level) <= ladders[fan].size())
                            point.rpm[fan] = ladders[fan][level - 1];
                    }
                } else if (point.pwm[fan] && scales[fan]) {
                    // Reverse the driver's truncated PWM encoding of 100 RPM steps.
                    point.rpm[fan] = ((*point.pwm[fan] * *scales[fan] + 25499) / 25500) * 100;
                }
            }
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
