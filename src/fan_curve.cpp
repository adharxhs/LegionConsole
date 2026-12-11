#include "fan_curve.h"

#include <algorithm>
#include <set>
#include <functional>
#include <fstream>
#include <string>
#include <chrono>
#include <thread>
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

void setSharedDraftRpm(std::vector<FanCurvePoint> &points, int point, int rpm)
{
    if (points.empty() || !points.front().rpm[0])
        return;
    const int maximum = loqStockFanCeilings[0];
    const auto hottest = points.back().upper[0];
    const auto last = std::ranges::find_if(points, [hottest](const auto &step) { return step.upper[0] == hottest; });
    const auto terminal = std::distance(points.begin(), last);
    if (point >= 0 && point < terminal && rpm >= 0 && rpm <= maximum && rpm % 100 == 0) {
        for (int i = 0; i < point; ++i)
            if (points[i].rpm[0] && *points[i].rpm[0] > rpm)
                points[i].rpm[0] = rpm;
        points[point].rpm[0] = rpm;
        for (auto i = point + 1; i < terminal; ++i)
            if (points[i].rpm[0] && *points[i].rpm[0] < rpm)
                points[i].rpm[0] = rpm;
    }
    for (auto it = last; it != points.end(); ++it)
        it->rpm[0] = maximum;
    for (std::size_t i = 0; i < points.size(); ++i)
        points[i].rpm[1] = points[i].rpm[0];
}

std::vector<int> sharedFanTemperatures(const std::vector<FanCurvePoint> &points, int first)
{
    if (points.size() < 3 || first < 45 || !points.back().upper[0] ||
        points.back().upper[0] != points.back().upper[1])
        return {};
    const int maximum = *points.back().upper[0];
    if (first >= maximum)
        return {};
    std::vector<int> temperatures(points.size(), maximum);
    temperatures[0] = first;
    int next = first == 45 ? 50 : (first / 10 + 1) * 10;
    for (std::size_t i = 1; i + 1 < temperatures.size(); ++i, next += 10)
        temperatures[i] = std::min(next, maximum);
    if (next < maximum)
        return {}; // The hardware table cannot fit all requested steps.
    return temperatures;
}

std::string_view setSharedFanCurve(int expectedTemperature, int temperature,
                                   const std::vector<FanTarget> &targets, const Path &root, bool spaced,
                                   std::optional<FanTarget> firstTarget, std::vector<FanCurvePoint> *original,
                                   const std::vector<FanCurvePoint> *expectedCurrent)
{
    const auto capability = fanCurveCapability(root);
    if (capability != "available")
        return capability;
    const auto device = verifiedFanDevice(root);
    const auto before = readCurveAt(device, root);
    if (expectedCurrent && before != *expectedCurrent)
        return "curve-changed";
    if (before.size() < 3 || targets.size() != before.size() - 2)
        return "curve-changed";
    if (before.front().upper[0] != expectedTemperature)
        return "curve-changed";

    const bool changeTemperature = expectedTemperature != temperature;
    if (changeTemperature && !spaced) {
        for (int sensor = 0; sensor < 2; ++sensor) {
            if (!before.front().lower[sensor] || !before[1].upper[sensor] ||
                temperature < 45 || temperature < *before.front().lower[sensor] ||
                temperature > *before[1].upper[sensor])
                return "invalid-target";
        }
    }

    auto expected = before;
    if (spaced) {
        const auto temperatures = sharedFanTemperatures(before, temperature);
        if (temperatures.empty())
            return "invalid-target";
        for (std::size_t i = 0; i + 1 < temperatures.size(); ++i) {
            for (int sensor = 0; sensor < 2; ++sensor) {
                if (!before[i].upper[sensor] || !before[i].lower[sensor])
                    return "invalid-target";
                expected[i].upper[sensor] = temperatures[i];
                expected[i].lower[sensor] = std::min(*before[i].lower[sensor], temperatures[i] - 5);
            }
        }
    }
    const int sharedMaximum = loqStockFanCeilings[0];
    const int sharedMaxPwm = sharedMaximum * 255 / verifiedRpmScale;
    if (spaced && (!fanTargetRange(before, 1, 0) || !before.back().pwm[0] ||
                   *before.back().pwm[0] > sharedMaxPwm))
        return "invalid-target";
    if (spaced)
        expected.back().pwm[0] = sharedMaxPwm;
    int previous = before.front().rpm[0].value_or(0);
    if (firstTarget) {
        if (!spaced || firstTarget->point != 0 || firstTarget->fan != 0 ||
            firstTarget->rpm < 0 || firstTarget->rpm > sharedMaximum || firstTarget->rpm % 100 != 0)
            return "invalid-target";
        if (before.front().pwm[0] != firstTarget->expectedPwm ||
            before.front().upper[0] != firstTarget->expectedTemperature)
            return "curve-changed";
        previous = firstTarget->rpm;
        expected.front().pwm[0] = previous * 255 / verifiedRpmScale;
    }
    std::vector<FanTarget> edits;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto &target = targets[i];
        const auto point = i + 1;
        if (target.point != int(point) || target.fan != 0 ||
            before[point].pwm[0] != target.expectedPwm ||
            before[point].upper[0] != target.expectedTemperature)
            return "curve-changed";
        if (target.rpm < 0 || target.rpm > verifiedRpmScale || target.rpm % 100 != 0)
            return "invalid-target";
        auto edit = target;
        if (spaced) {
            if (expected[point].upper[0] == expected.back().upper[0])
                edit.rpm = sharedMaximum;
            if (edit.rpm < previous || edit.rpm > sharedMaximum)
                return "invalid-target";
            previous = edit.rpm;
        }
        expected[point].pwm[0] = edit.rpm * 255 / verifiedRpmScale;
        if (expected[point].pwm[0] != before[point].pwm[0])
            edits.push_back(edit);
    }
    if (original)
        *original = before;
    bool wrote = false;
    const auto writeSetting = [&](const Path &attribute, int from, int to, int limit) -> bool {
        if (from == to)
            return true;
        if (fanCurveCapability(root) != "available" || verifiedFanDevice(root) != device)
            return false;
        // The controller may already have copied the CPU setting to the GPU field.
        const auto current = readBounded(attribute, 0, limit);
        if (current == to)
            return true;
        if (current != from)
            return false;
        const auto value = std::to_string(to) + '\n';
        const int descriptor = open(attribute.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_TRUNC);
        if (descriptor < 0)
            return false;
        const auto written = write(descriptor, value.data(), value.size());
        close(descriptor);
        if (written > 0)
            wrote = true;
        if (written != static_cast<ssize_t>(value.size()))
            return false;
        for (int attempt = 0; attempt < 8; ++attempt) {
            if (readBounded(attribute, 0, limit) == to)
                return true;
            if (root != "/")
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    };
    // Raise the hottest target to the verified shared maximum before editing cooler points.
    if (spaced && !writeSetting(device / (pointPrefix(0, int(before.size() - 1)) + "_pwm"),
                                *before.back().pwm[0], sharedMaxPwm, 255))
        return wrote ? "partial-application" : "write-rejected";
    const auto setFirstTarget = [&] {
        return writeSetting(device / (pointPrefix(0, 0) + "_pwm"),
                            firstTarget->expectedPwm, *expected.front().pwm[0], 255);
    };
    const bool lowerFirst = firstTarget && *expected.front().pwm[0] < firstTarget->expectedPwm;
    if (lowerFirst && !setFirstTarget())
        return wrote ? "partial-application" : "write-rejected";
    if (!edits.empty()) {
        const auto result = setFanTargets(edits, root);
        if (result != "confirmed")
            return wrote ? "partial-application" : result;
        wrote = true;
    }
    if (firstTarget && !lowerFirst && !setFirstTarget())
        return wrote ? "partial-application" : "write-rejected";
    if (changeTemperature && !spaced) {
        expected.front().upper[0] = temperature;
        expected.front().upper[1] = temperature;
    }
    const auto setTemperature = [&](std::size_t point, int sensor, bool lower) {
        const auto from = lower ? before[point].lower[sensor] : before[point].upper[sensor];
        const auto to = lower ? expected[point].lower[sensor] : expected[point].upper[sensor];
        if (from == to)
            return true;
        return from && to && writeSetting(device / (pointPrefix(sensor, int(point)) +
                                                       (lower ? "_temp_hyst" : "_temp")),
                                           *from, *to, 127);
    };
    if (spaced) {
        // Lower the falling limits first, then lower rising limits cool to hot.
        // Raise rising limits in reverse order to keep the live curve monotonic.
        for (std::size_t i = 0; i + 1 < expected.size(); ++i) {
            for (int sensor = 0; sensor < 2; ++sensor) {
                if (!setTemperature(i, sensor, true))
                    return wrote ? "partial-application" : "write-rejected";
                if (expected[i].upper[sensor] <= before[i].upper[sensor] &&
                    !setTemperature(i, sensor, false))
                    return wrote ? "partial-application" : "write-rejected";
            }
        }
        for (std::size_t i = expected.size() - 1; i-- > 0;) {
            for (int sensor = 0; sensor < 2; ++sensor) {
                if (expected[i].upper[sensor] > before[i].upper[sensor] &&
                    !setTemperature(i, sensor, false))
                    return wrote ? "partial-application" : "write-rejected";
            }
        }
    } else if (changeTemperature && !setTemperature(0, 0, false)) {
        return wrote ? "partial-application" : "write-rejected";
    }
    if (!wrote && !firstTarget)
        return "confirmed";

    const auto matches = [&] {
        const auto actual = readCurveAt(device, root);
        if (actual.size() != expected.size())
            return false;
        for (std::size_t i = 0; i < actual.size(); ++i) {
            if (actual[i].upper != expected[i].upper || actual[i].lower != expected[i].lower ||
                actual[i].pwm[0] != expected[i].pwm[0] ||
                actual[i].pwm[1] != expected[i].pwm[0])
                return false;
        }
        return true;
    };
    if (!wrote)
        return matches() ? "confirmed" : "curve-changed";
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (matches())
            return "confirmed";
        if (root != "/")
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    return "partial-application";
}

bool canRestoreSharedFanTargets(const std::vector<FanCurvePoint> &original,
                                const std::vector<FanCurvePoint> &current)
{
    if (original.size() < 3 || original.size() != current.size() || original == current ||
        !original.front().upper[0] || !fanTargetRange(original, 1, 0))
        return false;
    const auto temperatures = sharedFanTemperatures(original, *original.front().upper[0]);
    const int maximum = loqStockFanCeilings[0];
    if (temperatures.size() != original.size() || original.back().rpm[0] != maximum)
        return false;
    // Only recover RPM edits through the same shared write path. Asymmetric
    // tables and changed thresholds cannot be restored by that operation.
    for (std::size_t i = 0; i < original.size(); ++i) {
        const auto &before = original[i];
        const auto &after = current[i];
        if (before.pwm[0] != before.pwm[1] || before.rpm[0] != before.rpm[1] ||
            !after.pwm[0] || !before.rpm[0] ||
            *before.rpm[0] > maximum || before.upper != after.upper || before.lower != after.lower ||
            (temperatures[i] == temperatures.back() && before.rpm[0] != maximum))
            return false;
        for (int sensor = 0; sensor < 2; ++sensor) {
            if (i + 1 < original.size() && (before.upper[sensor] != temperatures[i] ||
                !before.lower[sensor] || *before.lower[sensor] > temperatures[i] - 5))
                return false;
        }
    }
    return true;
}

std::string_view restoreSharedFanTargets(const std::vector<FanCurvePoint> &original,
                                         const std::vector<FanCurvePoint> &current, const Path &root)
{
    if (!canRestoreSharedFanTargets(original, current))
        return "recovery-unavailable";
    const int temperature = *original.front().upper[0];
    const FanTarget first{0, 0, *current.front().pwm[0], temperature, *original.front().rpm[0]};
    std::vector<FanTarget> targets;
    for (std::size_t i = 1; i + 1 < original.size(); ++i)
        targets.push_back({int(i), 0, *current[i].pwm[0], *current[i].upper[0], *original[i].rpm[0]});
    const auto result = setSharedFanCurve(temperature, temperature, targets, root, true, first, nullptr, &current);
    if (result == "confirmed" && readCurveAt(verifiedFanDevice(root), root) != original)
        return "partial-application";
    return result;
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

    auto actual = readBounded(attribute, 0, 255);
    if (written == static_cast<ssize_t>(value.size())) {
        for (int attempt = 0; root == "/" && actual != pwm && attempt < 6; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            actual = readBounded(attribute, 0, 255);
        }
        if (actual == pwm)
            return "confirmed";
    }
    return actual == target.expectedPwm ? "write-rejected" : "unknown-outcome";
}

}
