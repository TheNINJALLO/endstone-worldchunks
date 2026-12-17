#pragma once
#include "worldchunks/api_protocol.h"
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace worldchunks {
class ChunkTickets {
  public:
    struct Ticket {
        std::string owner, id, dimension_name;
        uintptr_t dimension;
        int x, z;
        uint64_t expires;
    };
    using Id = std::pair<std::string, std::string>;
    static constexpr size_t limit = 1024;

    static void validate(const std::string& owner, const std::string& id, int x, int z, int ticks)
    {
        sdk::identifier(owner, "owner");
        sdk::identifier(id, "id");
        if (x < -1874999 || x > 1874999 || z < -1874999 || z > 1874999 || ticks < 1 || ticks > 72000) {
            throw sdk::Error("invalid_request", "Ticket coordinates or duration are out of range");
        }
    }
    void checkAcquire(const std::string& owner, const std::string& id, uintptr_t dimension, int x, int z, int ticks) const
    {
        validate(owner, id, x, z, ticks);
        const auto* previous = find(owner, id);
        if (previous && (previous->dimension != dimension || previous->x != x || previous->z != z)) {
            throw sdk::Error("conflict", "Release a ticket before moving its ID to another chunk");
        }
        if (!previous && tickets_.size() >= limit) {
            throw sdk::Error("limit_reached", "Chunk ticket limit reached (1024)");
        }
    }
    void acquire(const std::string& owner, const std::string& id, uintptr_t dimension, const std::string& name,
                 int x, int z, int ticks, uint64_t now)
    {
        checkAcquire(owner, id, dimension, x, z, ticks);
        tickets_.insert_or_assign({owner, id}, Ticket{owner, id, name, dimension, x, z, now + ticks});
    }
    const Ticket* find(const std::string& owner, const std::string& id) const
    {
        const auto it = tickets_.find({owner, id});
        return it == tickets_.end() ? nullptr : &it->second;
    }
    bool release(const std::string& owner, const std::string& id) { return tickets_.erase({owner, id}) != 0; }
    std::vector<Ticket> expire(uint64_t now)
    {
        return removeIf([&](const Ticket& value) { return value.expires <= now; });
    }
    std::vector<Ticket> releaseOwner(const std::string& owner)
    {
        return removeIf([&](const Ticket& value) { return value.owner == owner; });
    }
    std::vector<Ticket> releaseChunk(uintptr_t dimension, int x, int z)
    {
        return removeIf([&](const Ticket& value) { return value.dimension == dimension && value.x == x && value.z == z; });
    }
    size_t count(uintptr_t dimension, int x, int z) const
    {
        size_t result = 0;
        for (const auto& [id, ticket] : tickets_) {
            result += ticket.dimension == dimension && ticket.x == x && ticket.z == z;
        }
        return result;
    }
    const std::map<Id, Ticket>& entries() const { return tickets_; }
    void clear() { tickets_.clear(); }

  private:
    std::map<Id, Ticket> tickets_;
    template <class Predicate> std::vector<Ticket> removeIf(Predicate predicate)
    {
        std::vector<Ticket> removed;
        for (auto it = tickets_.begin(); it != tickets_.end();) {
            if (predicate(it->second)) {
                removed.push_back(it->second);
                it = tickets_.erase(it);
            }
            else {
                ++it;
            }
        }
        return removed;
    }
};
} // namespace worldchunks
