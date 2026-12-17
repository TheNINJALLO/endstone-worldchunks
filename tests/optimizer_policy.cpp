#include "worldchunks/optimizer_policy.h"
#include "worldchunks/ticking_retention.h"
#include <iostream>
#include <limits>
#include <stdexcept>

int main()
{
    int count = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) {
            throw std::runtime_error(message);
        }
        ++count;
    };
    using worldchunks::insideRadius;
    check(insideRadius(-3, -1, -1, 1, 2), "negative boundary included");
    check(!insideRadius(-4, -1, -1, 1, 2), "one beyond boundary excluded");
    check(insideRadius(2, 2, 0, 0, 2), "square includes corners");
    check(!insideRadius(0, 0, 10, 10, 2), "distant player does not protect");
    for (int chunks : {1, 2, 3, 33}) {
        int retained = 0;
        for (int x = -34; x <= 34; ++x) {
            for (int z = -34; z <= 34; ++z) {
                retained += worldchunks::insideRetention(x, z, 0, 0, chunks);
            }
        }
        check(retained == (2 * chunks - 1) * (2 * chunks - 1), "center-inclusive square has the requested size");
    }
    check(worldchunks::insideRetention(-1, -1, -1, -1, 1), "occupied negative chunk retained");
    check(!worldchunks::insideRetention(0, -1, -1, -1, 1), "size one excludes adjacent chunk");
    check(worldchunks::insideRetention(0, 0, -1, -1, 2), "size two includes diagonal neighbor");
    check(!worldchunks::insideRetention(1, -1, -1, -1, 2), "size two excludes second neighbor");
    check(!worldchunks::insideRetention(0, 0, 0, 0, 0), "zero does not describe a retention square");
    // Replay a render view of 9,025 coordinates while its retained center moves.
    // Ready movement retains exactly the configured footprint. Recovery opens
    // only its destination's generation neighborhood, never the whole view.
    for (int keep : {1, 2, 3}) {
        worldchunks::PlayerRetentionWindow window{1, 1, -1, false};
        int retained = 0;
        for (int x = -47; x <= 47; ++x) for (int z = -47; z <= 47; ++z) retained += window.contains(1, x, z, keep);
        check(retained == (2 * keep - 1) * (2 * keep - 1), "movement does not restore the render-distance view");
        check(!window.contains(2, 1, -1, keep), "movement windows stay in their dimension");
        window.recovering = true;
        retained = 0;
        for (int x = -47; x <= 47; ++x) for (int z = -47; z <= 47; ++z) retained += window.contains(1, x, z, keep);
        check(retained == (2 * keep + 11) * (2 * keep + 11), "unfinished footprint gets a bounded six-chunk generation margin");
        check(window.contains(1, 1 + keep + 5, -1, keep), "outer retained chunks have generation neighbors");
        check(!window.contains(1, 1 + keep + 6, -1, keep), "recovery does not open unrelated distant chunks");
        window = {1, 30, 30, false};
        check(!window.contains(1, 1, -1, keep), "old destination loses its movement exemption");
    }
    check(!worldchunks::insideRetention(std::numeric_limits<int>::min(), 0,
                                     std::numeric_limits<int>::max(), 0, 33), "coordinate differences do not overflow");

    std::vector<worldchunks::TickingRegion> regions{{1, 100, -2, 102, 0, false}, {2, -5, -5, -3, -3, true}};
    auto kept = [&](uintptr_t dimension, int x, int z, bool areas = true, bool mobs = true) {
        return worldchunks::retainedByTicking(regions, dimension, x, z, areas, mobs);
    };
    check(kept(1, 102, 0), "remote ticking-area boundary retained without players");
    check(!kept(2, 102, 0), "ticking-area protection stays in its dimension");
    check(!kept(1, 103, 0), "ordinary remote chunk remains eligible");
    check(kept(2, -5, -5, false, true), "ticking mob retained independently of standalone areas");
    check(!kept(1, 100, -2, false, true), "standalone-area retention can be disabled");
    check(!kept(2, -5, -5, true, false), "mob retention can be disabled independently");
    regions[1] = {2, 20, 20, 22, 22, true};
    check(!kept(2, -5, -5) && kept(2, 20, 20), "moving mob releases its old footprint");
    regions.push_back({1, 100, -2, 100, -2, true});
    regions.erase(regions.begin());
    check(kept(1, 100, -2) && !kept(1, 102, 0), "overlapping owners retain only their remaining footprint");
    regions.clear();
    check(!kept(1, 100, -2) && !kept(2, 20, 20), "removed areas and mobs leave no retained footprint");
    worldchunks::CleanupTrigger trigger;
    trigger.reset(0, 30);
    auto poll = [&](double time, double tps, double interval = 30, double threshold = 18) {
        return trigger.poll(time, tps, interval, threshold, 5, 30);
    };
    check(poll(29, 20).empty(), "interval not early");
    check(poll(30, 20) == "interval", "interval at deadline");
    check(poll(31, 20).empty(), "interval does not repeat immediately");
    check(poll(32, 18).empty(), "low TPS requires sustained duration");
    check(poll(36, 18).empty(), "sustained timer not early");
    check(poll(37, 18) == "low_tps", "inclusive TPS threshold fires");
    check(poll(42, 10).empty(), "cooldown suppresses repeated low TPS");
    check(poll(67, 10) == "low_tps", "sustained low TPS can retry after cooldown");
    check(poll(68, 20).empty(), "recovery resets sustained timer");
    check(poll(98, 17, 0).empty(), "new low TPS starts new timer");
    check(poll(100, 20, 0).empty(), "brief dip recovered");
    trigger.reset(0, 0);
    check(poll(500, 20, 0, 0).empty(), "both automatic triggers disabled");
    check(poll(501, 0, 0).empty(), "uninitialized zero TPS ignored");
    check(poll(502, std::numeric_limits<double>::quiet_NaN(), 0).empty(), "NaN TPS ignored");
    check(poll(503, 17, 0).empty(), "TPS trigger works without interval");
    check(poll(508, 17, 0) == "low_tps", "TPS-only cleanup fires");
    std::cout << "PASS " << count << " optimizer policy checks\n";
}
