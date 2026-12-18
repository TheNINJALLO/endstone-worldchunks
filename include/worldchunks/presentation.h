#pragma once

#include <algorithm>
#include <endstone/command/command_sender.h>
#include <nlohmann/json.hpp>
#include <sstream>

namespace worldchunks {
inline bool takeJsonFlag(std::vector<std::string>& args)
{
    return std::erase(args, "--json") != 0;
}

inline std::string label(std::string key)
{
    std::replace(key.begin(), key.end(), '_', ' ');
    if (!key.empty()) {
        key.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(key.front())));
    }
    return key;
}

inline std::string valueText(const nlohmann::json& value)
{
    if (value.is_boolean()) {
        return value.get<bool>() ? "yes" : "no";
    }
    if (value.is_string()) {
        return value.get<std::string>();
    }
    return value.dump();
}

inline void sendFields(endstone::CommandSender& sender, const nlohmann::json& result)
{
    for (const auto& [key, value] : result.items()) {
        sender.sendMessage(label(key) + ": " + valueText(value));
    }
}

inline void sendCoreResult(endstone::CommandSender& sender, const nlohmann::json& result, bool json)
{
    if (json) {
        sender.sendMessage("WORLDCHUNKS " + result.dump());
        return;
    }
    sender.sendMessage("WorldChunks");
    if (result.contains("tracked_views")) {
        sender.sendMessage("Native hooks: active | Views: " + valueText(result.at("tracked_views")) +
                           " | Pinned: " + valueText(result.at("pins")));
        sender.sendMessage("Manual unload rules: " + valueText(result.at("denied")) +
                           " | Optimizer rules: " + valueText(result.at("optimizer_denied")));
        if (result.contains("compatibility_mode")) {
            sender.sendMessage("Optimizer compatibility mode: " + valueText(result.at("compatibility_mode")));
        }
        sender.sendMessage("Simulation size: " + valueText(result.at("effective_radius_cap")) +
                           " (0=vanilla, 1=one chunk, 2=3x3) | Tick offsets: " +
                           valueText(result.at("effective_tick_offsets")));
        for (const auto& dimension : result.at("dimensions")) {
            sender.sendMessage(dimension.at("name").get<std::string>() + ": " + valueText(dimension.at("loaded")) +
                               " loaded chunks");
        }
    }
    else if (result.is_array()) {
        if (result.empty()) {
            sender.sendMessage("No entries.");
        }
        for (size_t i = 0; i < result.size(); ++i) {
            sender.sendMessage("Entry " + std::to_string(i + 1));
            sendFields(sender, result[i]);
        }
    }
    else {
        sendFields(sender, result);
    }
}

inline void sendOptimizerResult(endstone::CommandSender& sender, const nlohmann::json& result, bool json)
{
    if (json) {
        sender.sendMessage("WORLDCHUNKS_OPTIMIZER " + result.dump());
        return;
    }
    sender.sendMessage("WorldChunks Optimizer");
    if (!result.contains("config")) {
        sendFields(sender, result);
        return;
    }
    const auto& config = result.at("config");
    const auto& native = result.at("native");
    if (native.value("compatibility_mode", false) && config.at("enabled").get<bool>()) {
        sender.sendMessage("Compatibility mode: on | Bedrock controls chunk retention and simulation");
        sender.sendMessage("Configured radii below are inactive; forced cleanup is inactive.");
    }
    else if (config.at("enabled").get<bool>()) {
        sender.sendMessage("Compatibility mode: off | Forced cleanup and simulation cap are active");
    }
    sender.sendMessage(std::string("Enabled: ") + valueText(config.at("enabled")) +
                       " | Keep size: " + valueText(config.at("keep_radius")) +
                       " | Simulation size: " + valueText(config.at("simulation_radius")) +
                       " (1=one chunk, 2=3x3, 3=5x5)");
    if (config.contains("retain_ticking_areas")) {
        sender.sendMessage("Retain ticking areas: " + valueText(config.at("retain_ticking_areas")) +
                           " | Retain ticking mobs: " + valueText(config.at("retain_ticking_mobs")) +
                           " | Active retained regions: " + valueText(native.at("retained_ticking_regions")));
    }
    sender.sendMessage("Cleanup interval: " + valueText(config.at("cleanup_interval_seconds")) +
                       "s | TPS threshold: " + valueText(config.at("tps_threshold")));
    if (config.contains("prefetch_enabled")) {
        sender.sendMessage("Movement prefetch active: " + valueText(native.value("prefetch_active", false)) +
                           " | Lookahead: " + valueText(config.at("prefetch_lookahead_seconds")) +
                           "s | Targets: " + valueText(native.value("prefetch_targets", 0)) +
                           " | Loading: " + valueText(native.value("prefetch_pending", 0)));
    }
    std::ostringstream tps;
    tps.setf(std::ios::fixed);
    tps.precision(2);
    tps << result.at("sampled_tps").get<double>();
    sender.sendMessage("Current TPS: " + tps.str() +
                        " | Player recovery: " + valueText(native.value("recovering_players", native.at("paused_for_players"))));
    sender.sendMessage("Cleanup runs: " + valueText(native.at("cleanup_runs")) +
                       " | Chunks queued: " + valueText(native.at("pending_chunks")) +
                       " | Temporary unload rules: " + valueText(native.at("temporary_denies")));
    if (native.contains("protections")) {
        sender.sendMessage("Protected jobs: " + std::to_string(native.at("protections").size()));
    }
}
} // namespace worldchunks
