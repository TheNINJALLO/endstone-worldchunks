#include "worldchunks/api.h"
#include "worldchunks/optimizer_config.h"
#include "worldchunks/optimizer_policy.h"
#include "worldchunks/presentation.h"
#include "worldchunks/storage.h"
#include <endstone/plugin/plugin.h>
#include <endstone/scheduler/scheduler.h>
#include <endstone/scheduler/task.h>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <Windows.h>
#else
#include <dlfcn.h>
#endif
#include <chrono>
#include <fstream>
#include <sstream>

namespace {
using Json = nlohmann::json;
double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
Json defaults()
{
    return worldchunks::optimizerDefaults();
}
void validate(const Json& c)
{
    worldchunks::validateOptimizerConfig(c);
}
} // namespace

class WorldChunksOptimizer : public endstone::Plugin {
    WorldChunksRequestV1 request_{};
    std::shared_ptr<endstone::Task> task_;
    Json config_ = defaults();
    worldchunks::CleanupTrigger trigger_;
    bool ready_{};
    uint64_t interval_triggers_{}, tps_triggers_{};
    double sampled_tps_{20}, next_sample_{};
    Json call(const Json& request)
    {
        auto* provider = getServer().getPluginManager().getPlugin("worldchunks");
        if (!request_ || !provider || !provider->isEnabled()) {
            throw std::runtime_error("WorldChunks dependency is unavailable");
        }
        const auto response = Json::parse(request_(request.dump().c_str()));
        if (!response.at("ok").get<bool>()) {
            throw std::runtime_error(response.at("error").get<std::string>());
        }
        return response.at("result");
    }
    void connect()
    {
        auto* provider = getServer().getPluginManager().getPlugin("worldchunks");
        if (!provider || !provider->isEnabled()) {
            throw std::runtime_error("Install WorldChunks 0.5.4 alongside the optimizer");
        }
        // Endstone loads a shadow copy with RTLD_LOCAL. Resolve the API in that
        // already loaded module, without loading a second native adapter.
#ifdef _WIN32
        HMODULE module{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR>(*reinterpret_cast<void**>(provider)), &module)) {
            throw std::runtime_error("Cannot locate WorldChunks module");
        }
        request_ = reinterpret_cast<WorldChunksRequestV1>(GetProcAddress(module, WORLDCHUNKS_API_SYMBOL));
#else
        Dl_info info{};
        if (!dladdr(*reinterpret_cast<void**>(provider), &info)) {
            throw std::runtime_error("Cannot locate WorldChunks module");
        }
        void* module = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        if (!module) {
            throw std::runtime_error("WorldChunks module is not loaded");
        }
        request_ = reinterpret_cast<WorldChunksRequestV1>(dlsym(module, WORLDCHUNKS_API_SYMBOL));
        dlclose(module);
#endif
        if (!request_) {
            throw std::runtime_error("WorldChunks is too old: install the bundled 0.5.4 native plugin");
        }
        const auto provider_status = call({{"op", "status"}});
        if (!provider_status.contains("compatibility_mode")) {
            // An older provider cannot honor compatibility mode. Release its
            // automatic rules before refusing a mismatched plugin pair.
            call({{"op", "disable"}});
            throw std::runtime_error("Update both WorldChunks native plugins: the core lacks compatibility mode");
        }
        if (provider_status.value("retention_policy", 1) != 2) {
            call({{"op", "disable"}});
            throw std::runtime_error("Update both WorldChunks native plugins: the core lacks retention policy 2");
        }
        if (provider_status.value("public_api", 0) != 1) {
            call({{"op", "disable"}});
            throw std::runtime_error("Update both WorldChunks native plugins: the core lacks public API 1");
        }
        if (provider_status.value("movement_policy", 0) != 1) {
            call({{"op", "disable"}});
            throw std::runtime_error("Update both WorldChunks native plugins: the core lacks bounded movement recovery");
        }
        if (provider_status.value("prefetch_policy", 0) != 1) {
            throw std::runtime_error("WorldChunks native provider lacks predictive prefetch; install the matching core");
        }
    }
    Json readConfig()
    {
        auto path = worldchunks::dataFolder(*this) / "config.json";
        if (!std::filesystem::exists(path)) {
            return defaults();
        }
        std::ifstream input(path);
        return worldchunks::migrateOptimizerConfig(Json::parse(input));
    }
    void saveConfig(const Json& config)
    {
        std::filesystem::create_directories(worldchunks::dataFolder(*this));
        auto path = worldchunks::dataFolder(*this) / "config.json.tmp";
        {
            std::ofstream out(path);
            out << config.dump(2) << '\n';
            out.flush();
            if (!out) {
                throw std::runtime_error("Could not save optimizer config");
            }
        }
        worldchunks::replaceFile(path, worldchunks::dataFolder(*this) / "config.json");
    }
    void apply(const Json& candidate, bool save)
    {
        validate(candidate);
        auto configure = [&](const Json& config) {
            call({{"op", "configure"},
                  {"enabled", config.at("enabled")},
                  {"compatibility_mode", config.at("compatibility_mode")},
                  {"retention_policy", 2},
                  {"keep_radius", config.at("keep_radius")},
                  {"simulation_radius", config.at("simulation_radius")},
                  {"retain_ticking_areas", config.at("retain_ticking_areas")},
                  {"retain_ticking_mobs", config.at("retain_ticking_mobs")},
                  {"prefetch_enabled", config.at("prefetch_enabled")},
                  {"prefetch_lookahead_seconds", config.at("prefetch_lookahead_seconds")},
                  {"prefetch_max_distance", config.at("prefetch_max_distance")},
                  {"prefetch_hold_seconds", config.at("prefetch_hold_seconds")},
                  {"prefetch_load_budget", config.at("prefetch_load_budget")},
                  {"batch_size", config.at("batch_size")}});
        };
        // A rejected native layout or failed save must not persist half a change.
        try {
            configure(candidate);
            if (save) {
                saveConfig(candidate);
            }
        }
        catch (...) {
            try {
                configure(config_);
            }
            catch (...) {
                try {
                    call({{"op", "disable"}});
                }
                catch (...) {
                }
            }
            throw;
        }
        config_ = candidate;
        trigger_.reset(now(), config_.at("cleanup_interval_seconds"));
        next_sample_ = now();
    }
    Json status()
    {
        return {{"config", config_},
                {"native", call({{"op", "status"}})},
                {"sampled_tps", sampled_tps_},
                {"tps_source", "Endstone current TPS, sampled once per second"},
                {"interval_triggers", interval_triggers_},
                {"tps_triggers", tps_triggers_}};
    }
    void tick()
    {
        if (!ready_ || !getServer().getLevel() || !config_.at("enabled").get<bool>()) {
            return;
        }
        const auto time = now();
        if (time < next_sample_) {
            return;
        }
        next_sample_ = time + 1;
        sampled_tps_ = getServer().getCurrentTicksPerSecond();
        if (config_.at("compatibility_mode").get<bool>()) {
            return;
        }
        const auto reason =
            trigger_.poll(time, sampled_tps_, config_.at("cleanup_interval_seconds"), config_.at("tps_threshold"),
                          config_.at("low_tps_seconds"), config_.at("tps_cooldown_seconds"));
        if (reason.empty()) {
            return;
        }
        auto result = call({{"op", "cleanup"}, {"reason", reason}});
        if (reason == "low_tps") {
            ++tps_triggers_;
        }
        else {
            ++interval_triggers_;
        }
        getLogger().info("Cleanup requested: {}, TPS {:.2f}, radius {}, batch {}{}", reason, sampled_tps_,
                         config_.at("keep_radius").get<int>(), config_.at("batch_size").get<int>(),
                         result.at("paused_for_players").get<bool>() ? " (waiting for player grace)" : "");
    }

  public:
    void onEnable() override
    {
        // Both plugins activate after world initialization. Use the scheduler
        // so the core's first policy-restoration tick runs before configuration.
        task_ = getServer().getScheduler().runTaskTimer(
            *this,
            [this] {
                if (!getServer().getLevel()) {
                    return;
                }
                try {
                    if (!ready_) {
                        connect();
                        apply(readConfig(), true);
                        ready_ = true;
                        getLogger().info("Optimizer ready. Compatibility mode: {}. Use /wco status and /wco help.",
                                         config_.at("compatibility_mode").get<bool>() ? "on (native chunk loading)"
                                                                                      : "off (forced cleanup)");
                    }
                    tick();
                }
                catch (const std::exception& e) {
                    getLogger().error("Optimizer stopped: {}. Fix config/dependency, then use /wco reload.", e.what());
                    try {
                        if (request_) {
                            call({{"op", "disable"}});
                        }
                    }
                    catch (...) {
                    }
                    ready_ = false;
                    if (task_) {
                        task_->cancel();
                    }
                }
            },
            1, 1);
    }
    void onDisable() override
    {
        if (task_) {
            task_->cancel();
        }
        try {
            if (request_) {
                call({{"op", "disable"}});
            }
        }
        catch (const std::exception& e) {
            getLogger().warning("Optimizer release: {}", e.what());
        }
        ready_ = false;
        request_ = nullptr;
    }
    bool onCommand(endstone::CommandSender& sender, const endstone::Command&,
                   const std::vector<std::string>& raw) override
    {
        try {
            if (!sender.hasPermission("worldchunks.optimizer.admin")) {
                throw std::runtime_error("Missing worldchunks.optimizer.admin permission");
            }
            std::vector<std::string> args;
            for (const auto& part : raw) {
                std::istringstream input(part);
                for (std::string word; input >> word;) {
                    args.push_back(word);
                }
            }
            const bool json = worldchunks::takeJsonFlag(args);
            if (args.size() == 1 && args[0] == "help") {
                sender.sendMessage(
                    "wco status | config | on | off | run | reload\nwco set <setting> <value>\n"
                    "wco protect <id> <dimension> <x1> <z1> <x2> <z2> <ticks>\nwco unprotect <id>\nSettings: "
                    "compatibility_mode (true=Bedrock loading and simulation), keep_radius, "
                    "simulation_radius, retain_ticking_areas, retain_ticking_mobs, "
                    "cleanup_interval_seconds (0=off), tps_threshold (0=off), low_tps_seconds, "
                    "tps_cooldown_seconds, batch_size, prefetch_enabled, prefetch_lookahead_seconds, "
                    "prefetch_max_distance, prefetch_hold_seconds, prefetch_load_budget.\n"
                    "Radii count the center: 1=one chunk, 2=3x3, 3=5x5 (max 33). "
                    "Lowering keep_radius also lowers simulation when needed. Active ticking areas/mobs and pins "
                    "are retained by default. Walking keeps load blocks active; spawn recovery is bounded.");
                return true;
            }
            if (args.size() == 2 && args[0] == "api") {
                const auto response = worldchunks::sdk::respondHex(args[1], [&](const auto& request) {
                    if (!ready_) throw worldchunks::sdk::Error("not_available", "Optimizer is not ready");
                    if (!getServer().isPrimaryThread()) {
                        throw worldchunks::sdk::Error("wrong_thread", "Use the primary server thread");
                    }
                    const auto op = worldchunks::sdk::stringField(request, "op");
                    if (op == "configure") {
                        if (!request.contains("settings")) throw worldchunks::sdk::Error("invalid_request", "Missing settings");
                        apply(worldchunks::optimizerPatch(config_, request.at("settings")), true);
                    }
                    else if (op != "status") {
                        throw worldchunks::sdk::Error("invalid_request", "Unknown optimizer API operation");
                    }
                    return status();
                });
                sender.sendMessage("WORLDCHUNKS_OPTIMIZER_API " + response.dump());
                return true;
            }
            if (args.size() == 1 && args[0] == "reload") {
                auto candidate = readConfig();
                connect();
                apply(candidate, false);
                if (!ready_) {
                    if (task_) {
                        task_->cancel();
                    }
                    ready_ = true;
                    onEnable();
                }
            }
            else {
                if (!ready_) {
                    throw std::runtime_error("Optimizer is not ready; check startup log or use wco reload");
                }
                if (args.empty() || (args.size() == 1 && args[0] == "status")) {
                }
                else if (args.size() == 1 && args[0] == "config") {
                    worldchunks::sendOptimizerResult(sender, config_, json);
                    return true;
                }
                else if (args.size() == 1 && (args[0] == "on" || args[0] == "off")) {
                    auto candidate = config_;
                    candidate["enabled"] = args[0] == "on";
                    apply(candidate, true);
                }
                else if (args.size() == 1 && args[0] == "run") {
                    if (config_.at("compatibility_mode").get<bool>()) {
                        throw std::runtime_error(
                            "Compatibility mode leaves chunk retention to Bedrock; forced cleanup is inactive");
                    }
                    call({{"op", "cleanup"}, {"reason", "manual"}});
                }
                else if (args.size() == 8 && args[0] == "protect") {
                    call({{"op", "protect"},
                          {"id", args[1]},
                          {"dimension", args[2]},
                          {"x1", Json::parse(args[3])},
                          {"z1", Json::parse(args[4])},
                          {"x2", Json::parse(args[5])},
                          {"z2", Json::parse(args[6])},
                          {"ticks", Json::parse(args[7])}});
                }
                else if (args.size() == 2 && args[0] == "unprotect") {
                    call({{"op", "unprotect"}, {"id", args[1]}});
                }
                else if (args.size() == 3 && args[0] == "set") {
                    apply(worldchunks::optimizerSetting(config_, args[1], Json::parse(args[2])), true);
                }
                else {
                    throw std::runtime_error("Use wco help for syntax");
                }
            }
            worldchunks::sendOptimizerResult(sender, status(), json);
        }
        catch (const std::exception& e) {
            sender.sendErrorMessage(std::string("WorldChunksOptimizer: ") + e.what());
        }
        return true;
    }
};
ENDSTONE_PLUGIN("worldchunks_optimizer", "0.5.4", WorldChunksOptimizer)
{
    description = "Automatic player chunk radius and TPS-triggered cleanup for WorldChunks";
    depend = {"worldchunks"};
    permission("worldchunks.optimizer.admin")
        .description("Configure the chunk optimizer")
        .default_(endstone::PermissionDefault::Operator);
    command("wco")
        .description("Configure automatic chunk cleanup")
        .usages("/wco [args: message]")
        .permissions("worldchunks.optimizer.admin");
}
