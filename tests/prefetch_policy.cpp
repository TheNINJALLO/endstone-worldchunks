#include "worldchunks/prefetch_policy.h"
#include <iostream>
#include <array>
#include <limits>
#include <stdexcept>

int main()
{
    int count = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) throw std::runtime_error(message);
        ++count;
    };
    using worldchunks::prefetchPath;
    worldchunks::MotionFilter hover;
    bool quiet = true;
    for (int i = 0; i < 200; ++i) {
        const auto motion = hover.update(8 + ((i % 3) - 1) * .015, 8 + ((i % 5) - 2) * .004, i * .05);
        quiet &= motion == std::pair{0.0, 0.0};
    }
    check(quiet, "small hover corrections do not renew preloading");
    worldchunks::MotionFilter travel;
    travel.update(0, 0, 1);
    std::pair<double, double> speed;
    for (int i = 1; i <= 40; ++i) speed = travel.update(i * .5, 0, 1 + i * .05);
    check(speed.first > 9 && std::abs(speed.second) < .001, "sustained movement remains detectable");
    for (int i = 1; i <= 100; ++i) speed = travel.update(20 + ((i % 3) - 1) * .015, 0, 3 + i * .05);
    check(speed == std::pair{0.0, 0.0}, "stopped motion decays despite correction jitter");
    check(travel.update(2000, 0, 8.05) == std::pair{0.0, 0.0}, "teleport jumps do not predict a travel corridor");
    std::array<float, 7> input{0, -90, 8, 100, 8, 0, 1};
    auto packet = [&] { return std::string(reinterpret_cast<const char*>(input.data()), sizeof(input)); };
    auto direction = worldchunks::movementDirection(packet());
    check(direction && std::abs(direction->first - 1) < 1e-6 && std::abs(direction->second) < 1e-6,
          "forward flight input points east at yaw minus ninety");
    input[1] = 0;
    direction = worldchunks::movementDirection(packet());
    check(direction && std::abs(direction->first) < 1e-6 && std::abs(direction->second - 1) < 1e-6,
          "intent is rotated from player heading");
    input[5] = input[6] = 1;
    direction = worldchunks::movementDirection(packet());
    check(direction && std::abs(std::hypot(direction->first, direction->second) - 1) < 1e-6,
          "diagonal intent is normalized");
    input[5] = input[6] = 0;
    direction = worldchunks::movementDirection(packet());
    check(direction && direction->first == 0 && direction->second == 0, "idle input clears movement intent");
    check(!worldchunks::movementDirection(std::string(27, '\0')), "truncated input is ignored");
    input[5] = 2;
    check(!worldchunks::movementDirection(packet()), "invalid input magnitude is ignored");
    input[5] = std::numeric_limits<float>::quiet_NaN();
    check(!worldchunks::movementDirection(packet()), "nonfinite input is ignored");
    input[5] = 0;
    input[1] = std::numeric_limits<float>::infinity();
    check(!worldchunks::movementDirection(packet()), "nonfinite heading is ignored");
    check(prefetchPath(8, 8, 0, 0, 1, 2, 4).empty(), "standing still requests no columns");
    auto walk = prefetchPath(8, 8, 4, 0, 1, 2, 4);
    auto flight = prefetchPath(8, 8, 48, 0, 1, 2, 4);
    check(walk.size() < flight.size(), "fast flight gets more lead than walking");
    check(std::find(walk.begin(), walk.end(), std::pair{1, 0}) != walk.end(), "next walking chunk is prepared");
    check(flight.front() == std::pair{1, 0}, "forward neighbor wins equal-distance priority");
    check(std::find(flight.begin(), flight.end(), std::pair{4, 0}) != flight.end(), "flight preloads before crossing several chunks");
    const auto extreme = prefetchPath(8, 8, 1e8, 0, 1, 5, 8);
    check(extreme.size() <= 64, "extreme speed remains bounded");
    check(std::all_of(extreme.begin(), extreme.end(), [](auto key) { return key.first <= 9; }), "lookahead distance is capped");
    for (double x : {-16.1, -0.1, 0.1, 15.9}) for (double z : {-16.1, -0.1, 0.1, 15.9}) {
        const auto path = prefetchPath(x, z, -32, -32, 2, 2, 4);
        const int cx = static_cast<int>(std::floor(x / 16)), cz = static_cast<int>(std::floor(z / 16));
        check(!path.empty(), "negative diagonal flight produces a path");
        check(std::none_of(path.begin(), path.end(), [&](auto key) {
            return worldchunks::insideRetention(key.first, key.second, cx, cz, 2);
        }), "existing retained square is not duplicated");
    }
    const auto changed = prefetchPath(8, 8, -48, 0, 1, 2, 4);
    check(std::find(changed.begin(), changed.end(), std::pair{4, 0}) == changed.end(), "turning does not keep predicting the old direction");
    check(prefetchPath(8, 8, 48, 0, 33, 2, 4).empty(), "large existing retention needs no extra buffer");
    check(prefetchPath(8, 8, std::numeric_limits<double>::quiet_NaN(), 0, 1, 2, 4).empty(), "nonfinite motion rejected");
    check(prefetchPath(std::numeric_limits<double>::infinity(), 8, 48, 0, 1, 2, 4).empty(), "nonfinite positions rejected");
    auto border = prefetchPath(29999970, -29999970, 48, -48, 1, 2, 4);
    check(std::all_of(border.begin(), border.end(), [](auto key) {
        return std::abs(key.first) <= 1874999 && std::abs(key.second) <= 1874999;
    }), "preload requests stay within the world border");
    std::cout << "PASS " << count << " prefetch policy checks\n";
}
