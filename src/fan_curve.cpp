#include "fan_curve.h"

#include <algorithm>
#include <set>
#include <functional>
#include <fstream>
#include <string>
#include <fcntl.h>
#include <unistd.h>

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

namespace {

using Path = std::filesystem::path;
constexpr int verifiedRpmScale = 10000;

Path fanDevice(const Path &directory)
{
    std::error_code error;
    for (std::filesystem::directory_iterator entry(directory, error), end;
         !error && entry != end; entry.increment(error)) {
        if (word(entry->path() / "name") == "legion_hwmon")
            return entry->path();
    }
    return {};
}

bool verifiedModel(const Path &root)
{
    return word(root / "sys/class/dmi/id/product_name") == "83JC"
        && word(root / "sys/class/dmi/id/bios_version") == "PQCN26WW";
}

Path fanPlatform(const Path &root)
{
    const auto direct = root / "sys/devices/platform/legion";
    std::error_code error;
    if (std::filesystem::exists(direct, error))
        return direct;
    auto platform = root / "sys/module/legion_laptop/drivers/platform:legion/legion";
    if (!std::filesystem::exists(platform, error) && !error)
        platform = platform.parent_path() / "PNP0C09:00";
    return platform;
}

Path verifiedFanDevice(const Path &root)
{
    const auto directory = root / "sys/devices/platform/legion/hwmon";
    const auto device = fanDevice(directory);
    std::error_code error;
    if (device.empty() || std::filesystem::canonical(device, error).parent_path() != directory || error)
        return {};
    return device;
}

std::string pointPrefix(int sensor, int point)
{
    return "pwm" + std::to_string(sensor + 1) + "_auto_point" + std::to_string(point + 1);
}

std::vector<FanCurvePoint> readCurveAt(const Path &device, const Path &root)
{
    if (device.empty())
        return {};
    std::error_code error;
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
        return {};

    const auto platform = fanPlatform(root);
    const auto unit = word(platform / "fancurve_speed_unit");
    const bool verifiedLoqRpm = unit.empty() && verifiedModel(root);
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
            return pointPrefix(int(sensor), i - 1);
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

bool isOnMains(const Path &root)
{
    std::error_code error;
    for (std::filesystem::directory_iterator entry(root / "sys/class/power_supply", error), end;
         !error && entry != end; entry.increment(error)) {
        if (word(entry->path() / "type") == "Mains" && readBounded(entry->path() / "online", 0, 1) == 1)
            return true;
    }
    return false;
}

}

std::vector<FanCurvePoint> readFanCurve(const Path &root)
{
    return readCurveAt(fanDevice(root / "sys/class/hwmon"), root);
}

std::optional<std::pair<int, int>> fanTargetRange(const std::vector<FanCurvePoint> &points, int point, int fan)
{
    // Keep the existing idle and maximum cooling targets. Interior points must remain ordered.
    if (point <= 0 || std::size_t(point) + 1 >= points.size() || fan < 0 || fan >= 2)
        return std::nullopt;
    int previous = 0;
    for (const auto &step : points) {
        if (!step.rpm[fan] || *step.rpm[fan] < previous || *step.rpm[fan] > verifiedRpmScale
            || *step.rpm[fan] % 100 != 0)
            return std::nullopt;
        previous = *step.rpm[fan];
    }
    return std::pair{*points[point - 1].rpm[fan], *points[point + 1].rpm[fan]};
}

std::string_view fanCurveCapability(const Path &root)
{
    if (!verifiedModel(root))
        return "unverified-device";
    const auto platform = root / "sys/devices/platform/legion";
    const auto device = verifiedFanDevice(root);
    const auto unit = word(platform / "fancurve_speed_unit");
    if (device.empty() || (!unit.empty() && unit != "rpm")
        || readBounded(device / "fan1_max", 1, verifiedRpmScale) != verifiedRpmScale
        || readBounded(device / "fan2_max", 1, verifiedRpmScale) != verifiedRpmScale
        || !readBounded(device / "auto_points_size", 3, 10))
        return "control-unavailable";
    const auto mode = readBounded(platform / "powermode", 0, 255);
    if (!mode)
        return "control-unavailable";
    if (*mode != 255)
        return "custom-required";
    if (!isOnMains(root))
        return "ac-required";
    if (readBounded(platform / "fan_fullspeed", 0, 1) != 0
        || readBounded(platform / "lockfancontroller", 0, 1) != 0)
        return "fan-override";
    return "available";
}

std::string_view setFanTargets(const std::vector<FanTarget> &targets, const Path &root)
{
    if (targets.empty() || targets.size() > 16)
        return "invalid-target";
    const auto capability = fanCurveCapability(root);
    if (capability != "available")
        return capability;
    auto finalCurve = readCurveAt(verifiedFanDevice(root), root);
    std::vector<FanTarget> decreasing, increasing;
    std::set<std::pair<int,int>> seen;
    for (const auto &target : targets) {
        if (target.point <= 0 ||
            std::size_t(target.point) + 1 >= finalCurve.size() || target.fan < 0 || target.fan >= 2)
            return "invalid-target";
        auto &step = finalCurve[target.point];
        if (!seen.emplace(target.point, target.fan).second || !step.rpm[target.fan] ||
            target.rpm < 0 || target.rpm > verifiedRpmScale || target.rpm % 100 != 0)
            return "invalid-target";
        if (step.pwm[target.fan] != target.expectedPwm || step.upper[0] != target.expectedTemperature)
            return "curve-changed";
        (target.rpm < *step.rpm[target.fan] ? decreasing : increasing).push_back(target);
        step.rpm[target.fan] = target.rpm;
    }
    for (const auto &target : targets)
        if (!fanTargetRange(finalCurve, target.point, target.fan))
            return "invalid-target";
    // Lower cooler steps first and raise hotter steps first to preserve monotonicity during writes.
    std::ranges::sort(decreasing, {}, &FanTarget::point);
    std::ranges::sort(increasing, std::greater{}, &FanTarget::point);
    decreasing.insert(decreasing.end(), increasing.begin(), increasing.end());
    for (std::size_t i = 0; i < decreasing.size(); ++i) {
        const auto result = setFanTarget(decreasing[i], root);
        if (result != "confirmed")
            return i == 0 ? result : "partial-application";
    }
    return "confirmed";
}

std::string_view setFanTarget(const FanTarget &target, const Path &root)
{
    const auto capability = fanCurveCapability(root);
    if (capability != "available")
        return capability;
    const auto device = verifiedFanDevice(root);
    const auto points = readCurveAt(device, root);
    const auto range = fanTargetRange(points, target.point, target.fan);
    if (!range || target.rpm < range->first || target.rpm > range->second || target.rpm % 100 != 0)
        return "invalid-target";

    const auto &point = points[target.point];
    if (point.pwm[target.fan] != target.expectedPwm || point.upper[0] != target.expectedTemperature)
        return "curve-changed";

    const auto attribute = device / (pointPrefix(target.fan, target.point) + "_pwm");
    const int pwm = target.rpm * 255 / verifiedRpmScale;
    if (pwm == target.expectedPwm)
        return "confirmed";
    const auto currentCapability = fanCurveCapability(root);
    if (currentCapability != "available")
        return currentCapability;
    if (verifiedFanDevice(root) != device || readBounded(attribute, 0, 255) != target.expectedPwm)
        return "curve-changed";

    const int descriptor = open(attribute.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_TRUNC);
    if (descriptor < 0)
        return "write-rejected";
    const auto value = std::to_string(pwm) + '\n';
    const auto written = write(descriptor, value.data(), value.size());
    close(descriptor);

    const auto actual = readBounded(attribute, 0, 255);
    if (written == static_cast<ssize_t>(value.size()) && actual == pwm)
        return "confirmed";
    return actual == target.expectedPwm ? "write-rejected" : "unknown-outcome";
}

}
