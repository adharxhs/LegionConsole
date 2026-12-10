#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace legion {

struct FanCurvePoint {
    std::array<std::optional<int>, 2> pwm;
    std::array<std::optional<int>, 3> upper;
    std::array<std::optional<int>, 3> lower;
    std::array<std::optional<int>, 2> rpm{};
};

inline constexpr std::array loqStockFanCeilings{4200, 4500};

struct FanTarget {
    int point;
    int fan;
    int expectedPwm;
    int expectedTemperature;
    int rpm;
};

std::optional<std::pair<int, int>> fanTargetRange(const std::vector<FanCurvePoint> &points, int point, int fan);
std::string_view fanCurveCapability(const std::filesystem::path &root = "/");
std::string_view setFanTargets(const std::vector<FanTarget> &targets, const std::filesystem::path &root = "/");
void setSharedDraftRpm(std::vector<FanCurvePoint> &points, int point, int rpm);
std::vector<int> sharedFanTemperatures(const std::vector<FanCurvePoint> &points, int first);
std::string_view setSharedFanCurve(int expectedTemperature, int temperature,
                                   const std::vector<FanTarget> &targets,
                                   const std::filesystem::path &root = "/", bool spaced = false,
                                   std::optional<FanTarget> firstTarget = {});
std::string_view setFanTarget(const FanTarget &target, const std::filesystem::path &root = "/");

std::array<std::optional<int>, 2> fanCurveCeilings(const std::vector<FanCurvePoint> &points);
std::vector<FanCurvePoint> readFanCurve(const std::filesystem::path &root = "/");

}
