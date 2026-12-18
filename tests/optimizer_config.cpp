#include "worldchunks/optimizer_config.h"
#include <iostream>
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
    auto rejected = [&](auto operation) {
        try {
            operation();
            return false;
        }
        catch (const std::exception&) {
            return true;
        }
    };
    auto config = worldchunks::optimizerDefaults();
    worldchunks::validateOptimizerConfig(config);
    check(config.at("retain_ticking_areas") && config.at("retain_ticking_mobs"), "native ticking owners retained by default");
    auto one = worldchunks::optimizerSetting(config, "keep_radius", 1);
    check(one.at("keep_radius") == 1 && one.at("simulation_radius") == 1, "one edit supports occupied-chunk retention");
    auto two = worldchunks::optimizerSetting(one, "keep_radius", 2);
    check(two.at("simulation_radius") == 1, "growing retention preserves smaller simulation");
    check(rejected([&] { worldchunks::optimizerSetting(one, "simulation_radius", 2); }), "simulation cannot exceed retention");
    check(rejected([&] { worldchunks::optimizerSetting(config, "keep_radius", 0); }), "zero retention rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "keep_radius", 1.5); }), "fractional retention rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "keep_radius", 4294967297ULL); }), "overflowing retention rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "retain_ticking_mobs", 1); }), "retention flags require booleans");
    check(rejected([&] { worldchunks::optimizerSetting(config, "schema", 1); }), "schema cannot be edited as a setting");
    check(rejected([&] { worldchunks::optimizerSetting(config, "unknown", 1); }), "unknown settings rejected");
    auto legacy = config;
    for (const auto* key : {"prefetch_enabled", "prefetch_lookahead_seconds", "prefetch_max_distance",
                            "prefetch_hold_seconds", "prefetch_load_budget"}) legacy.erase(key);
    legacy["schema"] = 1;
    legacy.erase("retain_ticking_areas");
    legacy.erase("retain_ticking_mobs");
    legacy.erase("compatibility_mode");
    auto migrated = worldchunks::migrateOptimizerConfig(legacy);
    check(migrated.at("schema") == 3 && migrated.at("keep_radius") == 3 && migrated.at("simulation_radius") == 3,
          "legacy radii preserve the old 5x5 footprint");
    check(migrated.at("compatibility_mode") && migrated.at("retain_ticking_areas") && migrated.at("retain_ticking_mobs"),
          "old configuration gains compatible owner retention defaults");
    check(worldchunks::migrateOptimizerConfig(migrated) == migrated, "migration is idempotent on restart/reload");
    legacy["keep_radius"] = 32;
    legacy["simulation_radius"] = 32;
    check(worldchunks::migrateOptimizerConfig(legacy).at("keep_radius") == 33, "maximum old footprint preserved");
    legacy["keep_radius"] = -1;
    check(rejected([&] { worldchunks::migrateOptimizerConfig(legacy); }), "invalid old radius cannot migrate into a valid new setting");
    auto previous = config;
    previous["schema"] = 2;
    for (const auto* key : {"prefetch_enabled", "prefetch_lookahead_seconds", "prefetch_max_distance",
                            "prefetch_hold_seconds", "prefetch_load_budget"}) previous.erase(key);
    previous["keep_radius"] = previous["simulation_radius"] = 1;
    const auto upgraded = worldchunks::migrateOptimizerConfig(previous);
    check(upgraded.at("schema") == 3 && upgraded.at("keep_radius") == 1, "schema two gains prefetch without changing occupied-chunk semantics");
    check(upgraded.at("prefetch_enabled") && upgraded.at("prefetch_max_distance") == 4, "preload defaults are migrated");
    check(rejected([&] { worldchunks::optimizerSetting(config, "prefetch_max_distance", 9); }), "unbounded preloading rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "prefetch_max_distance", 1.5); }), "fractional preload distances rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "prefetch_enabled", 1); }), "preload flag requires a boolean");
    check(rejected([&] { worldchunks::optimizerSetting(config, "prefetch_lookahead_seconds", 0); }), "zero prediction horizon rejected");
    check(rejected([&] { worldchunks::optimizerSetting(config, "prefetch_load_budget", 17); }), "load budget is bounded");
    check(worldchunks::optimizerPatch(config, {{"prefetch_enabled", false}}).at("prefetch_enabled") == false, "developer API edits preloading");
    config["schema"] = 4;
    check(rejected([&] { worldchunks::migrateOptimizerConfig(config); }), "future schemas rejected");
    config["schema"] = 1.0;
    check(rejected([&] { worldchunks::migrateOptimizerConfig(config); }), "fractional schema is not silently migrated");
    config["schema"] = 4294967297ULL;
    check(rejected([&] { worldchunks::migrateOptimizerConfig(config); }), "overflowing schema cannot masquerade as legacy version one");
    using nlohmann::json;
    check(worldchunks::savedSimulationRadius(json{{"schema", 1}, {"simulation_radius_cap", 0}}) == 0,
          "legacy vanilla simulation remains vanilla");
    check(worldchunks::savedSimulationRadius(json{{"schema", 1}, {"simulation_radius_cap", 1}}) == 2,
          "manual legacy radius preserves 3x3");
    check(worldchunks::savedSimulationRadius(json{{"schema", 2}, {"simulation_radius_cap", 1}}) == 1,
          "manual new radius one is not migrated twice");
    check(rejected([&] { worldchunks::savedSimulationRadius(json{{"schema", 1}, {"simulation_radius_cap", 1.5}}); }),
          "saved fractional radii rejected");
    std::cout << "PASS " << count << " optimizer configuration checks\n";
}
