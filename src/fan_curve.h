#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <vector>

namespace legion {

struct FanCurvePoint {
    std::array<std::optional<int>, 2> pwm;
    std::array<std::optional<int>, 3> upper;
    std::array<std::optional<int>, 3> lower;
    std::array<std::optional<int>, 2> rpm{};
};

std::array<std::optional<int>, 2> fanCurveCeilings(const std::vector<FanCurvePoint> &points);
std::vector<FanCurvePoint> readFanCurve(const std::filesystem::path &root = "/");

}
