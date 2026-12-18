#pragma once
#include "worldchunks/api_protocol.h"
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace worldchunks {
inline nlohmann::json optimizerDefaults()
{
    return {{"schema", 3}, {"enabled", true}, {"compatibility_mode", true},
            {"keep_radius", 2}, {"simulation_radius", 2},
            {"retain_ticking_areas", true}, {"retain_ticking_mobs", true},
            {"cleanup_interval_seconds", 30}, {"tps_threshold", 18.0},
            {"low_tps_seconds", 5}, {"tps_cooldown_seconds", 30}, {"batch_size", 32},
            {"prefetch_enabled", true}, {"prefetch_lookahead_seconds", 2.0},
            {"prefetch_max_distance", 4}, {"prefetch_hold_seconds", 1.0}, {"prefetch_load_budget", 4}};
}

inline void validateOptimizerConfig(const nlohmann::json& config)
{
    const auto expected = optimizerDefaults();
    if (!config.is_object() || config.size() != expected.size()) {
        throw std::runtime_error("Config must contain exactly the documented settings");
    }
    for (const auto& [key, value] : expected.items()) {
        const auto& actual = config.at(key);
        if (value.is_boolean() ? !actual.is_boolean() : !actual.is_number()) {
            throw std::runtime_error("Invalid type for " + key);
        }
        if (value.is_number_integer() && !actual.is_number_integer()) {
            throw std::runtime_error(key + " must be an integer");
        }
    }
    auto range = [&](const char* key, double low, double high) {
        const double value = config.at(key).get<double>();
        if (!std::isfinite(value) || value < low || value > high) {
            throw std::runtime_error(std::string(key) + " must be " + std::to_string(low) + ".." +
                                     std::to_string(high));
        }
    };
    range("schema", 3, 3);
    // 33 preserves the footprint of a legacy maximum-radius (32) setting.
    range("keep_radius", 1, 33);
    range("simulation_radius", 1, config.at("keep_radius").get<int>());
    range("cleanup_interval_seconds", 0, 86400);
    range("tps_threshold", 0, 20);
    range("low_tps_seconds", 1, 300);
    range("tps_cooldown_seconds", 1, 3600);
    range("batch_size", 1, 512);
    range("prefetch_lookahead_seconds", 0.25, 5);
    range("prefetch_max_distance", 1, 8);
    range("prefetch_hold_seconds", 0.1, 5);
    range("prefetch_load_budget", 1, 16);
}

inline nlohmann::json migrateOptimizerConfig(nlohmann::json config)
{
    if (config.is_object() && config.contains("schema") && config.at("schema").is_number_integer() &&
        config.at("schema") == 1) {
        // Validate the old bounds before converting, including integer types.
        for (const auto* key : {"keep_radius", "simulation_radius"}) {
            const auto& radius = config.at(key);
            if (!radius.is_number_integer() || radius < 1 || radius > 32) {
                throw std::runtime_error(std::string("Invalid legacy ") + key);
            }
            config[key] = radius.get<int>() + 1;
        }
        if (!config.contains("compatibility_mode")) {
            config["compatibility_mode"] = true;
        }
        config["retain_ticking_areas"] = config.value("retain_ticking_areas", true);
        config["retain_ticking_mobs"] = config.value("retain_ticking_mobs", true);
        config["schema"] = 2;
    }
    if (config.is_object() && config.contains("schema") && config.at("schema").is_number_integer() &&
        config.at("schema") == 2) {
        // Schema 2 had no predictive loading settings. Reject malformed old
        // files before applying defaults, preserving operator settings exactly.
        auto expected = optimizerDefaults();
        expected["schema"] = 2;
        for (const auto* key : {"prefetch_enabled", "prefetch_lookahead_seconds", "prefetch_max_distance",
                                "prefetch_hold_seconds", "prefetch_load_budget"}) expected.erase(key);
        if (config.size() != expected.size()) throw std::runtime_error("Invalid schema-2 configuration");
        for (const auto& [key, value] : expected.items()) {
            if (!config.contains(key)) throw std::runtime_error("Missing schema-2 setting: " + key);
        }
        for (const auto* key : {"prefetch_enabled", "prefetch_lookahead_seconds", "prefetch_max_distance",
                                "prefetch_hold_seconds", "prefetch_load_budget"}) config[key] = optimizerDefaults().at(key);
        config["schema"] = 3;
    }
    validateOptimizerConfig(config);
    return config;
}

inline nlohmann::json optimizerSetting(nlohmann::json config, const std::string& key, nlohmann::json value)
{
    if (!config.contains(key) || key == "schema" || key == "enabled") {
        throw std::runtime_error("Unknown setting; use wco help");
    }
    config[key] = std::move(value);
    // A single keep_radius edit can always shrink to the occupied chunk.
    if (key == "keep_radius" && config[key].is_number_integer() && config[key] >= 1 && config[key] <= 33 &&
        config.at("simulation_radius") > config[key]) {
        config["simulation_radius"] = config[key];
    }
    validateOptimizerConfig(config);
    return config;
}

inline nlohmann::json optimizerPatch(nlohmann::json config, const nlohmann::json& changes)
{
    if (!changes.is_object() || changes.empty()) {
        throw sdk::Error("invalid_request", "settings must be a non-empty object");
    }
    for (const auto& [key, value] : changes.items()) {
        if (key != "enabled" && key != "compatibility_mode" && key != "keep_radius" &&
            key != "simulation_radius" && key != "retain_ticking_areas" && key != "retain_ticking_mobs" &&
            key != "prefetch_enabled" && key != "prefetch_lookahead_seconds" && key != "prefetch_max_distance" &&
            key != "prefetch_hold_seconds" && key != "prefetch_load_budget") {
            throw sdk::Error("invalid_request", "Unsupported retention setting: " + key);
        }
        config[key] = value;
    }
    if (changes.contains("keep_radius") && !changes.contains("simulation_radius") &&
        config.at("keep_radius").is_number_integer() && config.at("keep_radius") >= 1 &&
        config.at("keep_radius") <= 33 && config.at("simulation_radius") > config.at("keep_radius")) {
        config["simulation_radius"] = config.at("keep_radius");
    }
    try { validateOptimizerConfig(config); }
    catch (const std::exception& error) { throw sdk::Error("invalid_request", error.what()); }
    return config;
}

inline int savedSimulationRadius(const nlohmann::json& policy)
{
    const auto& schema = policy.at("schema");
    const auto& value = policy.at("simulation_radius_cap");
    if (!schema.is_number_integer() || (schema != 1 && schema != 2)) {
        throw std::runtime_error("Unsupported policy schema");
    }
    if (!value.is_number_integer() || value < 0 || value > (schema == 1 ? 32 : 33)) {
        throw std::runtime_error("Invalid saved radius");
    }
    const int radius = value.get<int>();
    return schema == 1 && radius > 0 ? radius + 1 : radius;
}
} // namespace worldchunks
