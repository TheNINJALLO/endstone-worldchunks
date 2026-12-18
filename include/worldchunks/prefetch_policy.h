#pragma once
#include "worldchunks/optimizer_policy.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace worldchunks {
// Ordered columns along actual horizontal motion. A one-column safety margin
// covers turns/corners; no prediction is made from the player's camera alone.
inline std::vector<std::pair<int, int>> prefetchPath(double x, double z, double vx, double vz,
                                                   int keep, double seconds, int max_distance)
{
    if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(vx) || !std::isfinite(vz) ||
        !std::isfinite(seconds) || seconds <= 0 || max_distance <= 0 || max_distance > 8 || keep < 1 || keep > 33 ||
        std::abs(x) >= 29999984 || std::abs(z) >= 29999984) {
        return {};
    }
    const double speed = std::hypot(vx, vz);
    if (!std::isfinite(speed) || speed < 0.05) return {};
    const double distance = std::min(max_distance * 16.0, std::max(4.0, speed * seconds));
    const double ux = vx / speed, uz = vz / speed;
    const int cx = static_cast<int>(std::floor(x / 16.0));
    const int cz = static_cast<int>(std::floor(z / 16.0));
    std::set<std::pair<int, int>> unique;
    const int steps = static_cast<int>(std::ceil(distance / 4.0));
    for (int i = 0; i <= steps; ++i) {
        const double ahead = distance * i / steps;
        const int px = static_cast<int>(std::floor((x + ux * ahead) / 16.0));
        const int pz = static_cast<int>(std::floor((z + uz * ahead) / 16.0));
        for (int dx = -1; dx <= 1; ++dx) for (int dz = -1; dz <= 1; ++dz) {
            const int tx = px + dx, tz = pz + dz;
            if (std::abs(tx) <= 1874999 && std::abs(tz) <= 1874999 &&
                !insideRetention(tx, tz, cx, cz, keep)) unique.emplace(tx, tz);
        }
    }
    std::vector<std::pair<int, int>> result(unique.begin(), unique.end());
    std::stable_sort(result.begin(), result.end(), [&](auto a, auto b) {
        const auto rank = [&](auto p) {
            const double dx = p.first * 16.0 + 8.0 - x;
            const double dz = p.second * 16.0 + 8.0 - z;
            return std::pair{dx * dx + dz * dz, -(dx * ux + dz * uz)};
        };
        return rank(a) < rank(b);
    });
    if (result.size() > 64) result.resize(64);
    return result;
}
} // namespace worldchunks
