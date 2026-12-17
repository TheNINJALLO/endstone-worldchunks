#pragma once
#include "worldchunks/api.h"
#include "worldchunks/api_protocol.h"
#include <cmath>
#include <functional>
#include <utility>

namespace worldchunks::sdk {
struct TicketInfo {
    std::string owner, id, dimension;
    int x, z;
    uint64_t remaining_ticks;
    bool resident, ready;
    static TicketInfo parse(const Json& value)
    {
        try {
            if (!value.at("resident").is_boolean() || !value.at("ready").is_boolean() ||
                !value.at("remaining_ticks").is_number_integer() || value.at("remaining_ticks") < 0) {
                throw Error("protocol_error", "Malformed WorldChunks ticket response");
            }
            return {stringField(value, "owner"), stringField(value, "id"), stringField(value, "dimension"),
                    integerField(value, "x", -1874999, 1874999), integerField(value, "z", -1874999, 1874999),
                    value.at("remaining_ticks").get<uint64_t>(), value.at("resident"), value.at("ready")};
        }
        catch (const Json::exception&) { throw Error("protocol_error", "Malformed WorldChunks ticket response"); }
        catch (const Error&) { throw Error("protocol_error", "Malformed WorldChunks ticket response"); }
    }
};

inline int blockToChunk(double coordinate)
{
    const auto chunk = std::floor(coordinate / 16.0);
    if (!std::isfinite(coordinate) || chunk < -1874999 || chunk > 1874999) {
        throw Error("invalid_request", "Block coordinate is outside the supported world border");
    }
    return static_cast<int>(chunk);
}

class Ticket;
class Client {
  public:
    using Transport = std::function<std::string(const std::string&)>;
    Client(std::string owner, Transport transport) : owner_(std::move(owner)), transport_(std::move(transport))
    {
        identifier(owner_, "owner");
        if (!transport_) throw Error("not_available", "WorldChunks transport is unavailable");
    }
    Client(std::string owner, WorldChunksApiV1 function)
        : Client(std::move(owner), Transport([function](const std::string& request) {
              if (!function) throw Error("not_available", "WorldChunks public API is unavailable");
              const auto* response = function(request.c_str());
              if (!response) throw Error("protocol_error", "WorldChunks returned a null response");
              return std::string(response);
          })) {}

    Json request(const std::string& operation, Json fields = Json::object()) const
    {
        if (!fields.is_object()) throw Error("invalid_request", "Request fields must be an object");
        fields["api"] = api_version;
        fields["op"] = operation;
        fields["owner"] = owner_;
        validateRequest(fields);
        const auto encoded = fields.dump();
        if (encoded.size() > max_request_bytes) throw Error("invalid_request", "Request exceeds 8192 bytes");
        try { return result(Json::parse(transport_(encoded))); }
        catch (const Json::exception& e) { throw Error("protocol_error", e.what()); }
    }
    Json capabilities() const { return request("capabilities"); }
    Json status() const { return request("status"); }
    Json inspect(const std::string& dimension, int x, int z) const
    {
        return request("chunk.inspect", {{"dimension", dimension}, {"x", x}, {"z", z}});
    }
    TicketInfo acquireTicket(const std::string& id, const std::string& dimension, int x, int z, int ticks = 1200) const
    {
        return TicketInfo::parse(request("ticket.acquire", {{"id", id}, {"dimension", dimension}, {"x", x},
                                                           {"z", z}, {"ticks", ticks}}));
    }
    TicketInfo ticketInfo(const std::string& id) const { return TicketInfo::parse(request("ticket.get", {{"id", id}})); }
    TicketInfo renewTicket(const std::string& id, int ticks = 1200) const
    {
        return TicketInfo::parse(request("ticket.renew", {{"id", id}, {"ticks", ticks}}));
    }
    bool releaseTicket(const std::string& id) const { return released(request("ticket.release", {{"id", id}})); }
    Json tickets() const { return request("ticket.list"); }
    Ticket loadChunk(const std::string& id, const std::string& dimension, int x, int z, int ticks = 1200) const;
    Json protect(const std::string& id, const std::string& dimension, int x1, int z1, int x2, int z2, int ticks = 1200) const
    {
        return request("protection.acquire", {{"id", id}, {"dimension", dimension}, {"x1", x1}, {"z1", z1},
                                               {"x2", x2}, {"z2", z2}, {"ticks", ticks}});
    }
    bool releaseProtection(const std::string& id) const { return released(request("protection.release", {{"id", id}})); }
    Json protections() const { return request("protection.list"); }
    Json releaseAll() const { return request("owner.release"); }
    Json retention() const { return request("retention.get"); }
    Json configureRetention(const Json& settings) const { return request("retention.configure", {{"settings", settings}}); }
    Json cleanup() const { return request("cleanup.run"); }
    const std::string& owner() const { return owner_; }

  private:
    static bool released(const Json& value)
    {
        if (!value.is_object() || !value.contains("released") || !value.at("released").is_boolean()) {
            throw Error("protocol_error", "Malformed WorldChunks release response");
        }
        return value.at("released");
    }
    std::string owner_;
    Transport transport_;
};

// Move-only RAII handle. The Client must outlive its Tickets. Failed destructor
// cleanup never throws; native TTL/plugin-disable cleanup remains the fallback.
class Ticket {
  public:
    Ticket(const Client& client, std::string id) : client_(&client), id_(std::move(id)) {}
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;
    Ticket(Ticket&& other) noexcept : client_(std::exchange(other.client_, nullptr)), id_(std::move(other.id_)) {}
    Ticket& operator=(Ticket&&) = delete;
    ~Ticket() { if (client_) { try { close(); } catch (...) {} } }
    TicketInfo info() const
    {
        if (!client_) throw Error("not_found", "Ticket handle is closed");
        return client_->ticketInfo(id_);
    }
    bool ready() const { return info().ready; }
    TicketInfo renew(int ticks = 1200) const
    {
        if (!client_) throw Error("not_found", "Ticket handle is closed");
        return client_->renewTicket(id_, ticks);
    }
    bool close()
    {
        if (!client_) return false;
        const bool released = client_->releaseTicket(id_);
        client_ = nullptr;
        return released;
    }
    const std::string& id() const { return id_; }

  private:
    const Client* client_;
    std::string id_;
};

inline Ticket Client::loadChunk(const std::string& id, const std::string& dimension, int x, int z, int ticks) const
{
    acquireTicket(id, dimension, x, z, ticks);
    return Ticket(*this, id);
}
} // namespace worldchunks::sdk
