#include "worldchunks/endstone_client.h"
#include <endstone/command/command_sender.h>
#include <thread>

class CppApiProbe : public endstone::Plugin {
  public:
    bool onCommand(endstone::CommandSender& sender, const endstone::Command&,
                   const std::vector<std::string>& args) override
    {
        using namespace worldchunks::sdk;
        try {
            if (!args.empty() && args[0] == "disable") {
                getServer().getPluginManager().disablePlugin(*this);
                sender.sendMessage("WC_CPP_API " + Json{{"disabled", true}}.dump());
                return true;
            }
            auto client = connect(*this);
            int count = 0;
            auto check = [&](bool ok) { if (!ok) throw std::runtime_error("C++ SDK check " + std::to_string(count + 1)); ++count; };
            auto rejects = [&](const std::string& code, auto action) {
                try { action(); } catch (const Error& e) { check(e.code == code); return; }
                throw std::runtime_error("Expected " + code);
            };
            check(client.capabilities().at("public_api") == 1);
            check(client.retention().at("native").at("movement_policy") == 1);
            check(client.capabilities().at("prefetch_policy") == 1);
            check(!client.retention().at("native").at("paused_for_players").get<bool>());
            client.releaseAll();
            auto first = client.acquireTicket("shared", "Overworld", 0, 0, 600);
            check(first.resident && first.ready);
            client.acquireTicket("second", "Overworld", 0, 0, 600);
            check(client.inspect("Overworld", 0, 0).at("api_tickets") == 2);
            client.renewTicket("shared", 700);
            check(client.tickets().size() == 2);
            rejects("conflict", [&] { client.acquireTicket("shared", "Overworld", 1, 0); });
            check(client.releaseTicket("shared"));
            check(client.inspect("Overworld", 0, 0).at("resident") && client.ticketInfo("second").ready);
            { auto ticket = client.loadChunk("scoped", "Overworld", 0, 0); check(ticket.ready()); }
            rejects("not_found", [&] { client.ticketInfo("scoped"); });
            check(!client.releaseTicket("scoped"));
            const auto config = client.retention().at("config");
            check(!client.configureRetention({{"prefetch_enabled", false}}).at("config").at("prefetch_enabled").get<bool>());
            rejects("invalid_request", [&] { client.configureRetention({{"prefetch_max_distance", 9}}); });
            client.configureRetention({{"prefetch_enabled", config.at("prefetch_enabled")}});
            auto result = client.configureRetention({{"keep_radius", 1}, {"simulation_radius", 1}});
            check(result.at("native").at("player_keep_chunk_limit") == 1);
            result = client.configureRetention({{"keep_radius", 2}, {"simulation_radius", 2}});
            check(result.at("native").at("player_keep_chunk_limit") == 9);
            rejects("invalid_request", [&] { client.configureRetention({{"keep_radius", 1}, {"simulation_radius", 2}}); });
            check(client.retention().at("config").at("keep_radius") == 2);
            client.configureRetention({{"keep_radius", config.at("keep_radius")}, {"simulation_radius", config.at("simulation_radius")}});
            std::string thread_error;
            std::thread worker([&] { try { client.status(); } catch (const Error& e) { thread_error = e.code; } });
            worker.join();
            check(thread_error == "wrong_thread");
            client.releaseAll();
            client.acquireTicket("peer", "Overworld", 0, 0, 1200);
            client.protect("peer", "Overworld", 0, 0, 0, 0, 1200);
            check(client.tickets().size() == 1 && client.protections().size() == 1);
            sender.sendMessage("WC_CPP_API " + Json{{"passed", count}, {"owner", client.owner()}, {"peer_id", "peer"}}.dump());
        }
        catch (const std::exception& e) { sender.sendErrorMessage(std::string("WC_CPP_API_FAIL ") + e.what()); }
        return true;
    }
};
ENDSTONE_PLUGIN("wc_cpp_api_probe", "0.0.1", CppApiProbe)
{
    description = "Disposable WorldChunks C++ SDK conformance probe";
    depend = {"worldchunks", "worldchunks_optimizer"};
    command("wccppapi").description("Run C++ API conformance").usages("/wccppapi [args: message]");
}
