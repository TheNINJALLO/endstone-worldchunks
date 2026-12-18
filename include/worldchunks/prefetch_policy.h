#pragma once
#include "worldchunks/optimizer_policy.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace worldchunks {
// Average position samples over several ticks and reject small correction
// noise, so hovering cannot continually renew a preload lease.
struct MotionFilter {
    bool initialized{};
    double x{}, z{}, time{}, vx{}, vz{};
    std::pair<double, double> update(double px, double pz, double now)
    {
        if (!std::isfinite(px) || !std::isfinite(pz) || !std::isfinite(now)) {
            initialized = false;
            return {0, 0};
        }
        const double dt = now - time;
        if (!initialized || dt <= 0 || dt > 0.5 || std::hypot(px - x, pz - z) > 320.0 * dt) {
            *this = {true, px, pz, now, 0, 0};
            return {0, 0};
        }
        if (dt >= 0.15) {
            vx = (vx + (px - x) / dt) * 0.5;
            vz = (vz + (pz - z) / dt) * 0.5;
            x = px;
            z = pz;
            time = now;
        }
        return std::hypot(vx, vz) < 0.25 ? std::pair{0.0, 0.0} : std::pair{vx, vz};
    }
};

// Protocol 2259 PlayerAuthInput: pitch/yaw, position, then the two movement
// floats. Endstone supplies the payload without its packet header.
inline std::optional<std::pair<double, double>> movementDirection(std::string_view payload)
{
    if (payload.size() < 28) return std::nullopt;
    float yaw, strafe, forward;
    std::memcpy(&yaw, payload.data() + 4, 4);
    std::memcpy(&strafe, payload.data() + 20, 4);
    std::memcpy(&forward, payload.data() + 24, 4);
    if (!std::isfinite(yaw) || !std::isfinite(strafe) || !std::isfinite(forward) ||
        std::abs(strafe) > 1.1F || std::abs(forward) > 1.1F) return std::nullopt;
    const double length = std::hypot(strafe, forward);
    if (length < 0.01) return std::pair{0.0, 0.0};
    const double angle = std::remainder(static_cast<double>(yaw), 360.0) * (3.14159265358979323846 / 180.0);
    const double scale = std::max(1.0, length);
    return std::pair{(strafe * std::cos(angle) - forward * std::sin(angle)) / scale,
                     (forward * std::cos(angle) + strafe * std::sin(angle)) / scale};
}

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
