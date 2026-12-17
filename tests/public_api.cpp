#include "worldchunks/client.h"
#include "worldchunks/optimizer_config.h"
#include "worldchunks/protection.h"
#include "worldchunks/tickets.h"
#include <iostream>
#include <limits>

int main()
{
    using namespace worldchunks;
    using namespace worldchunks::sdk;
    int count = 0;
    auto check = [&](bool ok) { if (!ok) throw std::runtime_error("API check " + std::to_string(count + 1)); ++count; };
    auto rejects = [&](const std::string& code, auto action) {
        try { action(); } catch (const Error& e) { check(e.code == code); return; }
        throw std::runtime_error("Expected " + code);
    };
    ChunkTickets tickets;
    tickets.acquire("a", "same", 1, "Overworld", -1, 0, 10, 100);
    tickets.acquire("b", "same", 1, "Overworld", -1, 0, 20, 100);
    check(tickets.count(1, -1, 0) == 2);
    tickets.acquire("a", "same", 1, "Overworld", -1, 0, 30, 105);
    check(tickets.entries().size() == 2 && tickets.find("a", "same")->expires == 135);
    rejects("conflict", [&] { tickets.acquire("a", "same", 2, "Nether", -1, 0, 30, 105); });
    check(tickets.find("a", "same")->dimension == 1);
    rejects("conflict", [&] { tickets.acquire("a", "same", 1, "Overworld", 0, 0, 30, 105); });
    check(!tickets.release("c", "same") && tickets.count(1, -1, 0) == 2);
    check(tickets.expire(119).empty());
    check(tickets.expire(120).size() == 1 && tickets.count(1, -1, 0) == 1);
    check(tickets.releaseOwner("b").empty());
    check(tickets.releaseOwner("a").size() == 1 && tickets.entries().empty());
    for (int ttl : {0, 72001}) rejects("invalid_request", [&] { tickets.acquire("a", "id", 1, "Overworld", 0, 0, ttl, 0); });
    rejects("invalid_request", [&] { tickets.acquire("bad owner", "id", 1, "Overworld", 0, 0, 1, 0); });
    rejects("invalid_request", [&] { tickets.acquire("a", "id", 1, "Overworld", 1875000, 0, 1, 0); });
    for (size_t i = 0; i < tickets.limit; ++i) tickets.acquire("a", std::to_string(i), 1, "Overworld", 0, 0, 1, 0);
    rejects("limit_reached", [&] { tickets.acquire("b", "id", 1, "Overworld", 0, 0, 1, 0); });
    tickets.acquire("a", "0", 1, "Overworld", 0, 0, 2, 0);
    check(tickets.expire(1).size() == tickets.limit - 1);
    check(tickets.releaseChunk(1, 0, 0).size() == 1 && tickets.entries().empty());

    ChunkProtections protections;
    protections.protect("same", 1, "Overworld", 0, 0, 0, 0, 30, 0);
    protections.protectOwned("a", "same", 1, "Overworld", 0, 0, 0, 0, 20, 0);
    protections.protectOwned("b", "same", 1, "Overworld", 0, 0, 0, 0, 10, 0);
    check(protections.releaseOwner("a") == 1 && protections.contains(1, 6, 6));
    protections.release("same");
    check(protections.contains(1, 0, 0));
    check(!protections.releaseOwned("a", "same"));
    protections.expire(10);
    check(!protections.contains(1, 0, 0));

    auto handler = [](const Json&) { return Json{{"value", 7}}; };
    auto response = respond(R"({"api":1,"op":"status","request_id":"one"})", handler);
    check(result(response).at("value") == 7 && response.at("request_id") == "one");
    rejects("unsupported_api", [&] { result(respond(R"({"api":2,"op":"status"})", handler)); });
    rejects("unsupported_api", [&] { result(respond(R"({"api":true,"op":"status"})", handler)); });
    rejects("invalid_request", [&] { result(respond("{", handler)); });
    rejects("invalid_request", [&] { result(respond(std::string(8193, ' '), handler)); });
    rejects("invalid_request", [&] { hexDecode("0"); });
    rejects("invalid_request", [&] { hexDecode("zz"); });
    check(hexDecode(hexEncode("\"hello\"")) == "\"hello\"");
    rejects("protocol_error", [&] { result(Json{{"api", 1}, {"ok", true}}); });
    rejects("protocol_error", [&] { result(Json{{"api", true}, {"ok", true}, {"result", 1}}); });
    rejects("protocol_error", [&] { result(Json{{"api", 1}, {"ok", false}, {"error", "bad"}}); });
    rejects("invalid_request", [&] { integerField(Json{{"x", 4294967297ULL}}, "x", -1874999, 1874999); });
    rejects("invalid_request", [&] { integerField(Json{{"x", true}}, "x", -1874999, 1874999); });

    auto config = optimizerDefaults();
    auto one = optimizerPatch(config, {{"keep_radius", 1}, {"compatibility_mode", false}});
    check(one.at("keep_radius") == 1 && one.at("simulation_radius") == 1 && !one.at("compatibility_mode"));
    rejects("invalid_request", [&] { optimizerPatch(config, {{"keep_radius", 1}, {"simulation_radius", 2}}); });
    check(config == optimizerDefaults());
    rejects("invalid_request", [&] { optimizerPatch(config, {{"keep_radius", 1}, {"unknown", 3}}); });
    rejects("invalid_request", [&] { optimizerPatch(config, {{"keep_radius", true}}); });
    rejects("invalid_request", [&] { optimizerPatch(config, Json::object()); });

    int acquired = 0, released = 0;
    Client client("a", Client::Transport([&](const std::string& input) {
        return respond(input, [&](const Json& request) -> Json {
            check(request.at("owner") == "a");
            if (request.at("op") == "ticket.release") { ++released; return {{"released", true}}; }
            ++acquired;
            return {{"owner", "a"}, {"id", request.at("id")}, {"dimension", "Overworld"}, {"x", 0}, {"z", 0},
                    {"remaining_ticks", 20}, {"resident", true}, {"ready", false}};
        }).dump();
    }));
    { auto ticket = client.loadChunk("scope", "Overworld", 0, 0); auto moved = std::move(ticket); check(!moved.ready()); }
    check(acquired == 2 && released == 1);
    { auto ticket = client.loadChunk("explicit", "Overworld", 0, 0); check(ticket.close()); check(!ticket.close()); }
    check(released == 2);
    Client broken("a", Client::Transport([](const std::string&) { return "{"; }));
    rejects("protocol_error", [&] { broken.status(); });
    Client badRelease("a", Client::Transport([](const std::string&) { return R"({"api":1,"ok":true,"result":{"released":1}})"; }));
    rejects("protocol_error", [&] { badRelease.releaseTicket("job"); });
    rejects("protocol_error", [&] { badRelease.releaseProtection("job"); });
    rejects("protocol_error", [&] { TicketInfo::parse(Json{{"resident", 1}}); });
    check(blockToChunk(-0.01) == -1 && blockToChunk(-16) == -1 && blockToChunk(-16.01) == -2 && blockToChunk(16) == 1);
    rejects("invalid_request", [&] { blockToChunk(std::numeric_limits<double>::infinity()); });
    rejects("invalid_request", [&] { blockToChunk(std::numeric_limits<double>::quiet_NaN()); });
    std::cout << "PASS " << count << " public API checks\n";
}
