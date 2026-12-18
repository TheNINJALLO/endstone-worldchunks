#include "worldchunks/native.h"
#include "worldchunks/abi.h"
#include "worldchunks/optimizer_policy.h"
#include "worldchunks/prefetch_policy.h"
#include "worldchunks/protection.h"
#include "worldchunks/ticking_retention.h"
#include "worldchunks/tickets.h"
#include <endstone/command/command_sender_wrapper.h>
#include <endstone/command/console_command_sender.h>
#include <endstone/plugin/plugin.h>
#include <endstone/level/chunk.h>
#include <endstone/level/dimension.h>
#include <endstone/level/level.h>
#include <endstone/player.h>
#ifdef _WIN32
#include <Windows.h>
#include <wincrypt.h>
#else
#include <dlfcn.h>
#include <link.h>
#include <openssl/evp.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <deque>
#include <fstream>
#include <funchook.h>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace worldchunks {
namespace {
using Json = nlohmann::json;
struct Pos {
    int x, z;
};
using Shared = std::shared_ptr<void>;
static_assert(sizeof(Shared) == 16 && sizeof(Pos) == 8 && sizeof(std::vector<Pos>) == 24);
#ifdef _WIN32
using Get = Shared* (*)(void*, Shared*, const Pos&);
using Load = Shared* (*)(void*, Shared*, const Pos&, int, bool);
using ViewUpdate = void (*)(void*, const void*);
#else
using Get = Shared (*)(void*, const Pos&);
using Load = Shared (*)(void*, const Pos&, int, bool);
#endif
Shared callGet(Get fn, void* self, const Pos& pos)
{
#ifdef _WIN32
    Shared result;
    fn(self, &result, pos);
    return result;
#else
    return fn(self, pos);
#endif
}
Shared callLoad(Load fn, void* self, const Pos& pos, int mode, bool read_only)
{
#ifdef _WIN32
    Shared result;
    fn(self, &result, pos, mode, read_only);
    return result;
#else
    return fn(self, pos, mode, read_only);
#endif
}
void setChunk(void* view, Shared chunk)
{
    auto method = (*reinterpret_cast<void***>(view))[abi::set_slot];
#ifdef _WIN32
    // MSVC passes non-trivial value parameters indirectly. The callee destroys it.
    alignas(Shared) unsigned char storage[sizeof(Shared)];
    auto* argument = new (storage) Shared(std::move(chunk));
    reinterpret_cast<void (*)(void*, Shared*)>(method)(view, argument);
#else
    reinterpret_cast<void (*)(void*, Shared)>(method)(view, std::move(chunk));
#endif
}
using Ctor = void (*)(void*, void*, int);
#ifdef _WIN32
using Copy = void* (*)(void*, const void*);
#else
using Copy = void (*)(void*, const void*);
#endif
using Dtor = void (*)(void*);
using Lock = void (*)(void*);
struct NativeLock {
    void* mutex;
    Lock unlock;
    NativeLock(void* value, Lock lock, Lock release) : mutex(value), unlock(release)
    {
        lock(mutex);
    }
    ~NativeLock()
    {
        unlock(mutex);
    }
    NativeLock(const NativeLock&) = delete;
};
using Key = std::tuple<void*, int, int>;
using TickOffsets = const std::vector<Pos>& (*)(void*);
template <class T> T& field(void* p, size_t offset)
{
    return *reinterpret_cast<T*>(static_cast<char*>(p) + offset);
}
template <class F> F slot(void* p, size_t i)
{
    return reinterpret_cast<F>((*reinterpret_cast<void***>(p))[i]);
}
std::string sha256(const std::string& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot read binary: " + path);
    }
#ifdef _WIN32
    HCRYPTPROV provider{};
    HCRYPTHASH hash{};
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        throw std::runtime_error("Cannot open SHA256 provider");
    }
    auto cleanup = [&] {
        if (hash) {
            CryptDestroyHash(hash);
        }
        CryptReleaseContext(provider, 0);
    };
    std::array<unsigned char, 32> out{};
    try {
        if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) {
            throw std::runtime_error("SHA256 init failed");
        }
        std::array<char, 65536> buffer{};
        while (input.read(buffer.data(), buffer.size()) || input.gcount()) {
            if (!CryptHashData(hash, reinterpret_cast<const BYTE*>(buffer.data()), static_cast<DWORD>(input.gcount()),
                               0)) {
                throw std::runtime_error("SHA256 update failed");
            }
        }
        if (!input.eof()) {
            throw std::runtime_error("Binary read failed");
        }
        DWORD count = static_cast<DWORD>(out.size());
        if (!CryptGetHashParam(hash, HP_HASHVAL, out.data(), &count, 0) || count != out.size()) {
            throw std::runtime_error("SHA256 failed");
        }
    }
    catch (...) {
        cleanup();
        throw;
    }
    cleanup();
#else
    auto ctx = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("SHA256 init failed");
    }
    std::array<char, 65536> buffer{};
    while (input.read(buffer.data(), buffer.size()) || input.gcount()) {
        if (EVP_DigestUpdate(ctx.get(), buffer.data(), input.gcount()) != 1) {
            throw std::runtime_error("SHA256 update failed");
        }
    }
    if (!input.eof()) {
        throw std::runtime_error("Binary read failed");
    }
    std::array<unsigned char, 32> out{};
    unsigned count{};
    if (EVP_DigestFinal_ex(ctx.get(), out.data(), &count) != 1 || count != 32) {
        throw std::runtime_error("SHA256 failed");
    }
#endif
    std::ostringstream text;
    for (auto b : out) {
        text << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
    }
    return text.str();
}
struct State {
    uintptr_t bds{}, runtime{};
    std::string runtime_path;
    funchook_t* hooks{};
    std::recursive_mutex views_mutex;
    std::set<void*> views;
    std::mutex policy_mutex;
    std::set<Key> denied;
    std::set<Key> optimizer_denied;
    ChunkProtections protections;
    uint64_t ticks{};
    bool optimizer_enabled{}, player_recovery{}, optimizer_loading{};
    bool compatibility_mode{true};
    bool retain_ticking_areas{true}, retain_ticking_mobs{true};
    std::vector<TickingRegion> ticking_regions;
    int keep_radius{2}, optimizer_radius{2}, batch_size{32};
    std::set<Key> player_centers;
    std::vector<PlayerRetentionWindow> player_windows;
    std::deque<Key> cleanup_queue, restore_queue;
    bool cleanup_requested{};
    uint64_t cleanup_runs{}, cleanup_marked{}, cleanup_skipped{};
    std::string cleanup_reason;
    std::map<Key, Shared> pins;
    ChunkTickets tickets;
    std::map<Key, Shared> ticket_pins;
    bool prefetch_enabled{};
    double prefetch_lookahead{2.0}, prefetch_hold{1.0};
    int prefetch_distance{4}, prefetch_budget{4};
    struct Motion { void* dimension; double x, z, time; };
    std::map<void*, Motion> motion;
    struct InputMotion { void* dimension; double vx, vz, time; };
    std::map<void*, InputMotion> input_motion;
    std::map<Key, double> prefetch_expiry;
    std::map<Key, Shared> prefetch_pins;
    uint64_t prefetch_started{}, prefetch_capacity_skips{};
    std::map<Key, std::map<Key, Shared>> generation_neighbors;
    std::atomic<uint64_t> blocked{}, released{}, constructors{};
#ifdef _WIN32
    ViewUpdate view_update{};
#endif
    Ctor ctor{};
    Copy copy{};
    Dtor dtor{}, deleting_dtor{}, view_dtor{};
    Get main_get{};
    Load main_create{}, get_or_load{};
    TickOffsets tick_offsets{};
    int radius{};
    int effective_radius{}, grace_ticks{};
    bool spawn_pending{};
    std::set<void*> joined_players;
    std::vector<Pos>* native_offsets{};
    std::vector<Pos> vanilla_offsets;
    Lock lock{}, unlock{};
    bool installed{};
    bool tickingRetained(const Key& key) const
    {
        const auto& [dim, x, z] = key;
        return retainedByTicking(ticking_regions, reinterpret_cast<uintptr_t>(dim), x, z,
                                retain_ticking_areas, retain_ticking_mobs);
    }
    bool blockedAt(void* source, const Pos& pos)
    {
        auto dim = field<void*>(source, 0x28);
        std::lock_guard guard(policy_mutex);
        const Key key{dim, pos.x, pos.z};
        return denied.contains(key) ||
               (optimizer_enabled && !compatibility_mode && optimizer_denied.contains(key) &&
                !tickingRetained(key));
    }
};
State* active{};
#ifndef _WIN32
void ctorHook(void* self, void* parent, int mode)
{
    active->ctor(self, parent, mode);
    std::lock_guard guard(active->views_mutex);
    active->views.insert(self);
    ++active->constructors;
}
#endif
#ifdef _WIN32
void* copyHook(void* self, const void* other)
{
#else
void copyHook(void* self, const void* other)
{
#endif
    active->copy(self, other);
    std::lock_guard guard(active->views_mutex);
    active->views.insert(self);
    ++active->constructors;
#ifdef _WIN32
    return self;
#endif
}
#ifndef _WIN32
void dtorHook(void* self)
{
    {
        std::lock_guard guard(active->views_mutex);
        active->views.erase(self);
    }
    active->dtor(self);
}
void deletingDtorHook(void* self)
{
    {
        std::lock_guard guard(active->views_mutex);
        active->views.erase(self);
    }
    active->deleting_dtor(self);
}
void viewDtorHook(void* self)
{
    // BDS inlines some ChunkViewSource destructors, including stack snapshots.
    // Every path still destroys the embedded ChunkView at +0x80.
    {
        std::lock_guard guard(active->views_mutex);
        active->views.erase(static_cast<char*>(self) - 0x80);
    }
    active->view_dtor(self);
}
#endif
#ifdef _WIN32
Shared* getHook(void* self, Shared* out, const Pos& pos)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return new (out) Shared{};
    }
    return active->main_get(self, out, pos);
}
Shared* createHook(void* self, Shared* out, const Pos& pos, int mode, bool read_only)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return new (out) Shared{};
    }
    return active->main_create(self, out, pos, mode, read_only);
}
Shared* loadHook(void* self, Shared* out, const Pos& pos, int mode, bool read_only)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return new (out) Shared{};
    }
    return active->get_or_load(self, out, pos, mode, read_only);
}
void viewUpdateHook(void* self, const void* bounds)
{
    active->view_update(self, bounds);
    // Windows inlines view construction. Register populated ChunkViews instead.
    auto* view = static_cast<char*>(self) - 0x78;
    uintptr_t vtable{};
    SIZE_T count{};
    if (ReadProcessMemory(GetCurrentProcess(), view, &vtable, sizeof(vtable), &count) && count == sizeof(vtable) &&
        vtable == active->bds + abi::view_vtable) {
        std::lock_guard guard(active->views_mutex);
        if (active->views.insert(view).second) {
            ++active->constructors;
        }
    }
}
void gridDtorHook(void* self)
{
    {
        std::lock_guard guard(active->views_mutex);
        active->views.erase(static_cast<char*>(self) - 0x140);
    }
    active->view_dtor(self);
}
#else
Shared getHook(void* self, const Pos& pos)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return {};
    }
    return active->main_get(self, pos);
}
Shared createHook(void* self, const Pos& pos, int mode, bool read_only)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return {};
    }
    return active->main_create(self, pos, mode, read_only);
}
Shared loadHook(void* self, const Pos& pos, int mode, bool read_only)
{
    if (active->blockedAt(self, pos)) {
        ++active->blocked;
        return {};
    }
    return active->get_or_load(self, pos, mode, read_only);
}
int modules(dl_phdr_info* info, size_t, void* p)
{
    auto& state = *static_cast<State*>(p);
    std::string name = info->dlpi_name;
    if (name.empty()) {
        state.bds = info->dlpi_addr;
    }
    if (name.ends_with("libendstone_runtime.so")) {
        state.runtime = info->dlpi_addr;
        state.runtime_path = name;
    }
    return 0;
}
#endif

template <class F> void hook(State& s, F& original, uintptr_t address, F replacement)
{
    original = reinterpret_cast<F>(s.bds + address);
    if (funchook_prepare(s.hooks, reinterpret_cast<void**>(&original), reinterpret_cast<void*>(replacement)) != 0) {
        throw std::runtime_error(funchook_error_message(s.hooks));
    }
}
} // namespace

struct Native::Impl {
    endstone::Server& server;
    State state;
    explicit Impl(endstone::Server& s) : server(s) {}
    void requireMain()
    {
        if (!server.isPrimaryThread()) {
            throw std::runtime_error("Native operations require the server thread");
        }
        if (!state.installed) {
            throw std::runtime_error("Native adapter is unavailable");
        }
        if (!server.getLevel()) {
            throw std::runtime_error("World is unavailable");
        }
    }
    void* dimension(const std::string& name)
    {
        auto* level = server.getLevel();
        if (!level) {
            throw std::runtime_error("World is unavailable");
        }
        for (auto* dimension : level->getDimensions()) {
            if (dimension->getName() == name) {
                return reinterpret_cast<void* (*)(const void*)>(state.runtime + abi::dimension_handle)(dimension);
            }
        }
        throw std::runtime_error("Unknown dimension: " + name);
    }
    void* source(void* dim)
    {
        return field<void*>(dim, abi::dimension_source);
    }
    Shared existing(void* dim, Pos pos)
    {
        auto* src = source(dim);
        // Call the original MainChunkSource getter to observe real residency.
        if (field<uintptr_t>(src, 0) == state.bds + abi::main_vtable) {
            return callGet(state.main_get, src, pos);
        }
        return callGet(slot<Get>(src, abi::get_slot), src, pos);
    }
    void* player(endstone::Player* p)
    {
#ifdef _WIN32
        return p;
#else
        if (!p || !p->isValid()) {
            throw std::runtime_error("Native player is unavailable");
        }
        alignas(std::max_align_t) std::array<std::byte, 32> storage{};
        const auto construct = reinterpret_cast<void (*)(void*, const void*)>(state.runtime + 0x002b1580);
        const auto has_value = reinterpret_cast<bool (*)(const void*)>(state.runtime + 0x002b1740);
        const auto get_ref = reinterpret_cast<void* (*)(const void*)>(state.runtime + 0x002b1750);
        const auto from_entity = reinterpret_cast<void* (*)(void*, bool)>(state.runtime + 0x002ca3e0);
        construct(storage.data(), reinterpret_cast<const char*>(p) + 0x18);
        auto* native = has_value(storage.data()) ? from_entity(get_ref(storage.data()), true) : nullptr;
        if (!native) {
            throw std::runtime_error("Native player is unavailable");
        }
        return native;
#endif
    }
    void captureOffsets()
    {
        if (state.native_offsets) {
            return;
        }
        auto* level = server.getLevel();
        if (!level) {
            throw std::runtime_error("World is unavailable");
        }
        auto* handle = reinterpret_cast<void* (*)(const void*)>(state.runtime + abi::level_handle)(level);
        auto& offsets =
            const_cast<std::vector<Pos>&>(reinterpret_cast<TickOffsets>(state.bds + abi::level_offsets)(handle));
        if (offsets.empty() || offsets.size() > 5000) {
            throw std::runtime_error("Ticking offset layout check failed");
        }
        for (auto pos : offsets) {
            if (std::abs(pos.x) > 32 || std::abs(pos.z) > 32) {
                throw std::runtime_error("Invalid native ticking offset");
            }
        }
        state.vanilla_offsets = offsets;
        state.native_offsets = &offsets;
    }
    void applyRadius()
    {
        if (!state.native_offsets) {
            return;
        }
        state.spawn_pending = false;
        for (auto* p : server.getOnlinePlayers()) {
            if (!state.joined_players.contains(player(p))) {
                state.spawn_pending = true;
            }
        }
        const int requested =
            state.optimizer_enabled ? (state.compatibility_mode ? 0 : state.optimizer_radius) : state.radius;
        const int effective =
            (state.spawn_pending || state.grace_ticks > 0 || (state.optimizer_enabled && state.optimizer_loading))
                ? 0
                : requested;
        if (effective == state.effective_radius) {
            return;
        }
        std::vector<Pos> filtered;
        for (auto pos : state.vanilla_offsets) {
            if (effective == 0 || insideRetention(pos.x, pos.z, 0, 0, effective)) {
                filtered.push_back(pos);
            }
        }
        // The filtered range never exceeds the original capacity. Retain BDS storage.
        state.native_offsets->assign(filtered.begin(), filtered.end());
        state.effective_radius = effective;
    }
    void restoreViews(void* dim, Pos pos)
    {
        void* src = source(dim);
        auto chunk = callLoad(slot<Load>(src, abi::load_slot), src, pos, 1, false);
        if (!chunk) {
            return;
        }
        std::lock_guard guard(state.views_mutex);
        for (void* view : state.views) {
            if (field<void*>(view, 0x28) != dim) {
                continue;
            }
            if (pos.x < field<int>(view, abi::x1) || pos.z < field<int>(view, abi::z1) ||
                pos.x > field<int>(view, abi::x2) || pos.z > field<int>(view, abi::z2)) {
                continue;
            }
            setChunk(view, chunk);
        }
    }
    bool retainedForPlayer(const Key& key)
    {
        const auto& [dim, x, z] = key;
        return std::any_of(state.player_windows.begin(), state.player_windows.end(), [&](const auto& window) {
            return window.contains(reinterpret_cast<uintptr_t>(dim), x, z, state.keep_radius);
        });
    }
    bool pinned(const Key& key)
    {
        if (state.pins.contains(key) || state.ticket_pins.contains(key) || state.prefetch_pins.contains(key)) {
            return true;
        }
        for (const auto& [center, neighbors] : state.generation_neighbors) {
            const auto& [d, cx, cz] = center;
            const auto& [dim, x, z] = key;
            if (d == dim && insideRadius(x, z, cx, cz, 6)) {
                return true;
            }
        }
        return false;
    }
    bool protectedChunk(const Key& key)
    {
        const auto& [dim, x, z] = key;
        return state.protections.contains(reinterpret_cast<uintptr_t>(dim), x, z);
    }
    void liftAutomatic(void* dim, int x1, int z1, int x2, int z2, int margin = 6)
    {
        std::lock_guard guard(state.policy_mutex);
        for (auto it = state.optimizer_denied.begin(); it != state.optimizer_denied.end();) {
            const auto& [d, x, z] = *it;
            if (d == dim && x >= x1 - margin && x <= x2 + margin && z >= z1 - margin && z <= z2 + margin) {
                state.restore_queue.push_back(*it);
                it = state.optimizer_denied.erase(it);
            }
            else {
                ++it;
            }
        }
    }
    void releaseTicketReferences(const ChunkTickets::Ticket& ticket)
    {
        if (state.tickets.count(ticket.dimension, ticket.x, ticket.z) != 0) {
            return;
        }
        const Key key{reinterpret_cast<void*>(ticket.dimension), ticket.x, ticket.z};
        state.ticket_pins.erase(key);
        if (!state.pins.contains(key) && !state.prefetch_pins.contains(key)) {
            state.generation_neighbors.erase(key);
        }
    }
    void releasePrefetch(const Key& key)
    {
        state.prefetch_pins.erase(key);
        if (!state.pins.contains(key) && !state.ticket_pins.contains(key)) state.generation_neighbors.erase(key);
        if (state.optimizer_enabled && !state.compatibility_mode) state.cleanup_requested = true;
    }
    void clearPrefetch()
    {
        for (const auto& [key, expires] : state.prefetch_expiry) releasePrefetch(key);
        state.prefetch_expiry.clear();
        state.motion.clear();
        state.input_motion.clear();
    }
    void updatePrefetch()
    {
        auto& s = state;
        if (!s.optimizer_enabled || s.compatibility_mode || !s.prefetch_enabled || server.getOnlinePlayers().empty()) {
            clearPrefetch();
            return;
        }
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        std::set<void*> online;
        std::vector<std::vector<Key>> plans;
        for (auto* p : server.getOnlinePlayers()) {
            auto* id = player(p);
            online.insert(id);
            const auto location = p->getLocation();
            auto* dim = dimension(p->getDimension().getName());
            const double x = location.getX(), z = location.getZ();
            double vx = 0, vz = 0;
            const auto previous = s.motion.find(id);
            if (previous != s.motion.end() && previous->second.dimension == dim) {
                const double dt = now - previous->second.time;
                const double dx = x - previous->second.x, dz = z - previous->second.z;
                // Teleports are not flight. Never generate a corridor across a
                // dimension transfer, long scheduler stall, or position jump.
                if (dt >= 0.005 && dt <= 0.5 && std::hypot(dx, dz) <= 16.0) {
                    vx = dx / dt;
                    vz = dz / dt;
                }
            }
            const auto intent = s.input_motion.find(id);
            if (std::hypot(vx, vz) < 0.05 && intent != s.input_motion.end() &&
                intent->second.dimension == dim && now - intent->second.time <= 0.25) {
                vx = intent->second.vx;
                vz = intent->second.vz;
            }
            std::vector<Key> plan;
            for (auto [cx, cz] : prefetchPath(x, z, vx, vz, s.keep_radius, s.prefetch_lookahead, s.prefetch_distance)) {
                std::lock_guard guard(s.policy_mutex);
                if (!s.denied.contains({dim, cx, cz})) plan.emplace_back(dim, cx, cz);
            }
            plans.push_back(std::move(plan));
            s.motion.insert_or_assign(id, State::Motion{dim, x, z, now});
        }
        std::erase_if(s.motion, [&](const auto& entry) { return !online.contains(entry.first); });
        std::erase_if(s.input_motion, [&](const auto& entry) { return !online.contains(entry.first); });
        for (auto it = s.prefetch_expiry.begin(); it != s.prefetch_expiry.end();) {
            if (it->second <= now) {
                releasePrefetch(it->first);
                it = s.prefetch_expiry.erase(it);
            }
            else ++it;
        }
        std::vector<Key> order;
        std::set<Key> seen;
        // Round robin between players so a fast flier cannot take every slot.
        for (size_t depth = 0; depth < 64; ++depth) for (const auto& plan : plans) {
            if (depth >= plan.size() || !seen.insert(plan[depth]).second) continue;
            const auto& key = plan[depth];
            if (s.prefetch_expiry.contains(key) || s.prefetch_expiry.size() < 512) {
                s.prefetch_expiry[key] = now + s.prefetch_hold;
                order.push_back(key);
            }
            else ++s.prefetch_capacity_skips;
        }
        // Keep recently requested columns alive across short stops and turns.
        for (const auto& [key, expires] : s.prefetch_expiry) if (seen.insert(key).second) order.push_back(key);
        int pending = 0;
        for (const auto& [key, chunk] : s.prefetch_pins) pending += field<uint8_t>(chunk.get(), abi::chunk_state) != 11;
        int budget = s.prefetch_budget;
        const int pending_limit = std::min(32, s.prefetch_budget * 2);
        for (const auto& key : order) {
            if (budget == 0) break;
            if (s.prefetch_pins.contains(key)) continue;
            const auto& [dim, x, z] = key;
            auto chunk = existing(dim, {x, z});
            const bool ready = chunk && field<uint8_t>(chunk.get(), abi::chunk_state) == 11;
            if (!ready && pending >= pending_limit) continue;
            const bool had_generation = s.generation_neighbors.contains(key);
            if (ready) {
                liftAutomatic(dim, x, z, x, z, 0);
            }
            else {
                s.generation_neighbors.try_emplace(key);
                liftAutomatic(dim, x, z, x, z);
                auto* src = source(dim);
                chunk = callLoad(slot<Load>(src, abi::load_slot), src, {x, z}, 1, false);
            }
            --budget;
            if (!chunk) {
                if (!had_generation) s.generation_neighbors.erase(key);
                continue;
            }
            s.prefetch_pins[key] = std::move(chunk);
            ++s.prefetch_started;
            if (field<uint8_t>(s.prefetch_pins.at(key).get(), abi::chunk_state) != 11) {
                ++pending;
            }
            else if (!had_generation) s.generation_neighbors.erase(key);
            s.restore_queue.push_front(key);
        }
    }
    Json ticketState(const std::string& owner, const std::string& id)
    {
        const auto* ticket = state.tickets.find(owner, id);
        if (!ticket) {
            throw sdk::Error("not_found", "Ticket expired, was released, or was cancelled by an operator");
        }
        auto chunk = existing(reinterpret_cast<void*>(ticket->dimension), {ticket->x, ticket->z});
        return {{"owner", owner}, {"id", id}, {"dimension", ticket->dimension_name},
                {"x", ticket->x}, {"z", ticket->z}, {"remaining_ticks", ticket->expires - state.ticks},
                {"resident", bool(chunk)}, {"ready", chunk && field<uint8_t>(chunk.get(), abi::chunk_state) == 11}};
    }
    void refreshTickingRetention()
    {
        auto& s = state;
        std::vector<TickingRegion> regions;
        if (s.optimizer_enabled && !s.compatibility_mode && (s.retain_ticking_areas || s.retain_ticking_mobs)) {
            auto* level = reinterpret_cast<void* (*)(const void*)>(s.runtime + abi::level_handle)(server.getLevel());
            auto* manager = reinterpret_cast<void* (*)(void*)>(s.bds + abi::ticking_manager)(level);
            if (!manager) {
                throw std::runtime_error("Native ticking-area manager is unavailable");
            }
            // The manager's active map contains command, script, scoped and entity
            // areas. Pending/removed areas do not keep a retired region alive.
            const auto& dimensions = field<std::map<int, Shared>>(manager, 0);
            if (dimensions.size() > 4096) {
                throw std::runtime_error("Ticking-area dimension layout check failed");
            }
            for (const auto& [id, list] : dimensions) {
                if (!list) {
                    continue;
                }
                const auto& areas = field<std::vector<Shared>>(list.get(), sizeof(void*));
                if (areas.size() > 65536) {
                    throw std::runtime_error("Ticking-area list layout check failed");
                }
                for (const auto& area : areas) {
                    if (!area) {
                        continue;
                    }
                    if (field<uintptr_t>(area.get(), 0) != s.bds + abi::ticking_area_vtable) {
                        throw std::runtime_error("Ticking-area vtable check failed");
                    }
                    if (slot<bool (*)(void*)>(area.get(), abi::area_removed)(area.get())) {
                        continue;
                    }
                    const bool entity = slot<bool (*)(void*)>(area.get(), abi::area_entity_owned)(area.get());
                    if (entity ? !s.retain_ticking_mobs : !s.retain_ticking_areas) {
                        continue;
                    }
                    auto* view = slot<void* (*)(void*)>(area.get(), abi::area_view)(area.get());
                    if (!view || field<uintptr_t>(view, 0) != s.bds + abi::ticking_view_vtable) {
                        throw std::runtime_error("Ticking-area view vtable check failed");
                    }
                    // TickingAreaView owns its active ChunkViewSource at +8.
                    // Copy bounds only: plugin ownership must not outlive the area.
                    // Keep the area's parent source too: its native generation
                    // neighborhood can be larger while a new area is loading.
                    const std::array sources{static_cast<char*>(area.get()) + abi::area_source,
                                             static_cast<char*>(field<void*>(view, sizeof(void*)))};
                    for (auto* source : sources) {
                        if (!source) {
                            continue;
                        }
                        if (field<uintptr_t>(source, 0) != s.bds + abi::view_vtable) {
                            throw std::runtime_error("Ticking-area chunk source vtable check failed");
                        }
                        NativeLock lock(source + abi::view_mutex, s.lock, s.unlock);
                        const int slots = field<int>(source, abi::view_slots);
                        if (slots == 0) {
                            continue; // An unused parent source can still have zero-valued bounds.
                        }
                        if (slots < 0 || slots > 100000) {
                            throw std::runtime_error("Ticking-area slot layout check failed");
                        }
                        TickingRegion region{reinterpret_cast<uintptr_t>(field<void*>(source, 0x28)),
                                             field<int>(source, abi::x1), field<int>(source, abi::z1),
                                             field<int>(source, abi::x2), field<int>(source, abi::z2), entity};
                        if (region.x1 > region.x2 || region.z1 > region.z2) {
                            continue; // The native view is empty/inactive.
                        }
                        const int64_t width = static_cast<int64_t>(region.x2) - region.x1 + 1;
                        const int64_t depth = static_cast<int64_t>(region.z2) - region.z1 + 1;
                        if (width > 100000 || depth > 100000 || width * depth > 100000) {
                            throw std::runtime_error("Ticking-area bounds layout check failed");
                        }
                        regions.push_back(region);
                    }
                }
            }
        }
        std::lock_guard guard(s.policy_mutex);
        s.ticking_regions = std::move(regions);
        // A newly enabled/moved area may overlap last pass's unload rules.
        // Release them before processing candidates or detaching any views.
        for (auto it = s.optimizer_denied.begin(); it != s.optimizer_denied.end();) {
            if (s.tickingRetained(*it)) {
                s.restore_queue.push_back(*it);
                it = s.optimizer_denied.erase(it);
            }
            else {
                ++it;
            }
        }
    }
    void clearOptimizerRules()
    {
        std::lock_guard guard(state.policy_mutex);
        for (auto key : state.optimizer_denied) {
            state.restore_queue.push_back(key);
        }
        state.optimizer_denied.clear();
        state.cleanup_queue.clear();
        state.cleanup_requested = false;
    }
    void restoreVisible(const Key& key)
    {
        const auto& [dim, x, z] = key;
        {
            std::lock_guard guard(state.policy_mutex);
            if (state.denied.contains(key) || state.optimizer_denied.contains(key)) {
                return;
            }
        }
        // A queued restore from an old center/config must not refill the full
        // render view after the player's retention window has moved.
        if (state.optimizer_enabled && !state.compatibility_mode && !state.player_centers.empty() &&
            !retainedForPlayer(key) && !pinned(key) && !protectedChunk(key) && !state.tickingRetained(key)) {
            return;
        }
        bool visible = false;
        {
            std::lock_guard guard(state.views_mutex);
            for (auto* view : state.views) {
                if (field<void*>(view, 0x28) == dim && x >= field<int>(view, abi::x1) &&
                    z >= field<int>(view, abi::z1) && x <= field<int>(view, abi::x2) &&
                    z <= field<int>(view, abi::z2)) {
                    visible = true;
                    break;
                }
            }
        }
        if (visible) {
            restoreViews(dim, {x, z});
        }
    }
    void updateOptimizer()
    {
        auto& s = state;
        if (s.optimizer_enabled && !s.compatibility_mode) {
            std::set<Key> centers;
            for (auto* p : server.getOnlinePlayers()) {
                auto location = p->getLocation();
                centers.emplace(dimension(p->getDimension().getName()),
                                static_cast<int>(std::floor(location.getX() / 16.0)),
                                static_cast<int>(std::floor(location.getZ() / 16.0)));
            }
            const bool moved = centers != s.player_centers;
            s.player_centers = std::move(centers);
            std::vector<PlayerRetentionWindow> windows;
            s.optimizer_loading = false;
            for (const auto& key : s.player_centers) {
                // Recovery belongs to this destination, never the whole view.
                bool manually_denied;
                {
                    std::lock_guard guard(s.policy_mutex);
                    manually_denied = s.denied.contains(key);
                }
                if (manually_denied) {
                    continue;
                }
                const auto& [dim, x, z] = key;
                bool footprint_ready = true;
                for (int dz = 1 - s.keep_radius; dz < s.keep_radius && footprint_ready; ++dz) {
                    for (int dx = 1 - s.keep_radius; dx < s.keep_radius; ++dx) {
                        {
                            std::lock_guard guard(s.policy_mutex);
                            if (s.denied.contains({dim, x + dx, z + dz})) {
                                continue;
                            }
                        }
                        auto chunk = existing(dim, {x + dx, z + dz});
                        // Retention does not force unrequested chunks beyond a
                        // client's view to load. Always recover the occupied
                        // chunk, and finish any already requested neighbors.
                        if ((!chunk && dx == 0 && dz == 0) ||
                            (chunk && field<uint8_t>(chunk.get(), abi::chunk_state) != 11)) {
                            footprint_ready = false;
                            break;
                        }
                    }
                }
                s.optimizer_loading |= !footprint_ready;
                windows.push_back({reinterpret_cast<uintptr_t>(dim), x, z,
                                   s.spawn_pending || s.grace_ticks > 0 || !footprint_ready});
            }
            const bool window_changed = windows != s.player_windows;
            s.player_windows = std::move(windows);
            if (moved || window_changed || (!s.player_windows.empty() && s.ticks % 10 == 0)) {
                s.cleanup_requested = true;
                s.cleanup_reason = moved ? "player_movement" : "player_retention";
            }
            // Keep load blocks active throughout movement. Lift only the new
            // footprint (plus a bounded generation halo for unfinished chunks).
            {
                std::lock_guard guard(s.policy_mutex);
                s.player_recovery = std::any_of(s.player_windows.begin(), s.player_windows.end(),
                                                   [](const auto& window) { return window.recovering; });
                for (auto it = s.optimizer_denied.begin(); (moved || window_changed) && it != s.optimizer_denied.end();) {
                    if (retainedForPlayer(*it) || pinned(*it)) {
                        s.restore_queue.push_front(*it);
                        it = s.optimizer_denied.erase(it);
                    }
                    else {
                        ++it;
                    }
                }
            }
            if (moved || window_changed) {
                for (const auto& [dim, x, z] : s.player_centers) s.restore_queue.push_front({dim, x, z});
            }
            if (s.cleanup_requested && s.cleanup_queue.empty()) {
                s.cleanup_requested = false;
                ++s.cleanup_runs;
                // Once no view covers a coordinate, retaining an unload rule
                // there buys nothing. Prune history so exploration stays bounded.
                struct Bounds {
                    void* dim;
                    int x1, z1, x2, z2;
                };
                std::vector<Bounds> bounds;
                {
                    std::lock_guard guard(s.views_mutex);
                    for (auto* view : s.views) {
                        NativeLock lock(static_cast<char*>(view) + abi::view_mutex, s.lock, s.unlock);
                        bounds.push_back({field<void*>(view, 0x28), field<int>(view, abi::x1),
                                          field<int>(view, abi::z1), field<int>(view, abi::x2),
                                          field<int>(view, abi::z2)});
                    }
                }
                {
                    std::lock_guard guard(s.policy_mutex);
                    for (auto it = s.optimizer_denied.begin(); it != s.optimizer_denied.end();) {
                        const auto& [dim, x, z] = *it;
                        const bool covered = std::any_of(bounds.begin(), bounds.end(), [&](const Bounds& b) {
                            return dim == b.dim && x >= b.x1 && x <= b.x2 && z >= b.z1 && z <= b.z2;
                        });
                        if (!covered) {
                            it = s.optimizer_denied.erase(it);
                        }
                        else {
                            ++it;
                        }
                    }
                }
                for (auto* d : server.getLevel()->getDimensions()) {
                    auto* dim = dimension(d->getName());
                    for (auto& chunk : d->getLoadedChunks()) {
                        Key key{dim, chunk->getX(), chunk->getZ()};
                        if (!retainedForPlayer(key) && !pinned(key) && !protectedChunk(key) && !s.tickingRetained(key)) {
                            s.cleanup_queue.push_back(key);
                        }
                    }
                }
            }
            {
                for (int n = 0; n < s.batch_size && !s.cleanup_queue.empty(); ++n) {
                    auto key = s.cleanup_queue.front();
                    s.cleanup_queue.pop_front();
                    if (retainedForPlayer(key) || pinned(key) || protectedChunk(key) || s.tickingRetained(key)) {
                        ++s.cleanup_skipped;
                        continue;
                    }
                    const auto& [dim, x, z] = key;
                    auto chunk = existing(dim, {x, z});
                    if (!chunk || field<uint8_t>(chunk.get(), abi::chunk_state) != 11) {
                        ++s.cleanup_skipped;
                        continue;
                    }
                    std::lock_guard guard(s.policy_mutex);
                    if (s.denied.contains(key)) {
                        continue;
                    }
                    // Bound temporary rules even on a server with a very long uptime.
                    if (s.optimizer_denied.size() >= 65536) {
                        ++s.cleanup_skipped;
                        continue;
                    }
                    if (s.optimizer_denied.insert(key).second) {
                        ++s.cleanup_marked;
                    }
                }
            }
        }
        for (int n = 0; n < s.batch_size && !s.restore_queue.empty(); ++n) {
            auto key = s.restore_queue.front();
            s.restore_queue.pop_front();
            restoreVisible(key);
        }
    }
    void advancePins()
    {
        std::set<void*> pending_sources;
        for (auto it = state.generation_neighbors.begin(); it != state.generation_neighbors.end();) {
            const auto& key = it->first;
            auto manual = state.pins.find(key);
            auto ticket = state.ticket_pins.find(key);
            auto prefetch = state.prefetch_pins.find(key);
            auto* pin = manual != state.pins.end() ? &manual->second
                       : ticket != state.ticket_pins.end() ? &ticket->second
                       : prefetch != state.prefetch_pins.end() ? &prefetch->second : nullptr;
            if (!pin || field<uint8_t>(pin->get(), abi::chunk_state) == 11) {
                it = state.generation_neighbors.erase(it);
                continue;
            }
            const auto& [dim, x, z] = key;
            auto* src = source(dim);
            pending_sources.insert(src);
            // BDS generation stages need surrounding terrain, decorations and light.
            // Keep a bounded neighborhood only until the requested center is loaded.
            for (int dx = -6; dx <= 6; ++dx) {
                for (int dz = -6; dz <= 6; ++dz) {
                    if (!dx && !dz) {
                        continue;
                    }
                    Pos pos{x + dx, z + dz};
                    auto chunk = callLoad(slot<Load>(src, abi::load_slot), src, pos, 1, false);
                    if (chunk) {
                        it->second[{dim, pos.x, pos.z}] = std::move(chunk);
                    }
                    else {
                        it->second.erase({dim, pos.x, pos.z});
                    }
                }
            }
            auto chunk = callLoad(slot<Load>(src, abi::load_slot), src, {x, z}, 1, false);
            if (chunk) {
                if (manual != state.pins.end()) manual->second = chunk;
                if (ticket != state.ticket_pins.end()) ticket->second = chunk;
                if (prefetch != state.prefetch_pins.end()) prefetch->second = std::move(chunk);
            }
            ++it;
        }
        // The native ChunkView fetch callback also dispatches queued chunk tasks.
        // Merely requesting chunks leaves distant chunks waiting for lighting.
        for (void* src : pending_sources) {
            reinterpret_cast<void (*)(void*, bool)>(state.bds + abi::dispatch)(src, false);
        }
    }
    void sweep()
    {
        std::set<Key> policy;
        {
            std::lock_guard guard(state.policy_mutex);
            policy = state.denied;
            if (state.optimizer_enabled && !state.compatibility_mode) {
                policy.insert(state.optimizer_denied.begin(), state.optimizer_denied.end());
            }
        }
        if (policy.empty()) {
            return;
        }
        std::vector<Shared> release;
        std::lock_guard guard(state.views_mutex);
        for (void* view : state.views) {
            auto* dim = field<void*>(view, 0x28);
            auto* mutex = static_cast<char*>(view) + abi::view_mutex;
            NativeLock native_lock(mutex, state.lock, state.unlock);
            // Both buffers retain shared ownership during a view move.
            for (size_t offset : {abi::buffer1, abi::buffer2}) {
                auto* begin = field<Shared*>(view, offset);
                auto* end = field<Shared*>(view, offset + 8);
                if ((!begin && end) || (begin && (end < begin || end - begin > 100000))) {
                    throw std::runtime_error("ChunkViewSource buffer layout check failed");
                }
                for (auto* entry = begin; entry != end; ++entry) {
                    if (!*entry) {
                        continue;
                    }
                    const auto pos = field<Pos>(entry->get(), abi::chunk_position);
                    if (!policy.contains({dim, pos.x, pos.z})) {
                        continue;
                    }
                    release.push_back(std::move(*entry));
                    ++state.released;
                }
            }
        }
        // Shared ownership is released normally; BDS performs its discard/save path.
    }
};
Native::Native(endstone::Server& server) : impl_(std::make_unique<Impl>(server)) {}
Native::~Native()
{
    stop();
}
void Native::install()
{
    auto& s = impl_->state;
    if (active) {
        throw std::runtime_error("Only one WorldChunks native adapter is allowed");
    }
#ifdef _WIN32
    s.bds = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto runtime = GetModuleHandleW(L"endstone_runtime.dll");
    if (!runtime) {
        throw std::runtime_error("Endstone runtime module is missing");
    }
    s.runtime = reinterpret_cast<uintptr_t>(runtime);
    std::array<char, 32768> path{};
    if (!GetModuleFileNameA(runtime, path.data(), static_cast<DWORD>(path.size()))) {
        throw std::runtime_error("Cannot locate Endstone runtime");
    }
    s.runtime_path = path.data();
    if (!GetModuleFileNameA(nullptr, path.data(), static_cast<DWORD>(path.size()))) {
        throw std::runtime_error("Cannot locate BDS");
    }
    if (sha256(path.data()) != "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0") {
        throw std::runtime_error("Unsupported BDS binary; expected Windows 1.26.71.1");
    }
    if (sha256(s.runtime_path) != "21712564b887a9f52de5c27519a3b2291d286ca76f8fc5a555072b0d7f5d7d1c") {
        throw std::runtime_error("Unsupported Endstone runtime; expected 0.11.18 CPython 3.14 Windows wheel");
    }
    s.lock = [](void* p) { AcquireSRWLockExclusive(static_cast<PSRWLOCK>(p)); };
    s.unlock = [](void* p) { ReleaseSRWLockExclusive(static_cast<PSRWLOCK>(p)); };
    s.hooks = funchook_create();
    if (!s.hooks) {
        throw std::runtime_error("Cannot allocate native hooks");
    }
    hook(s, s.view_update, 0x01c5d110, viewUpdateHook);
    hook(s, s.copy, 0x01c5e790, copyHook);
    hook(s, s.view_dtor, 0x01ca0240, gridDtorHook);
    hook(s, s.main_get, 0x037df630, getHook);
    hook(s, s.main_create, 0x037df980, createHook);
    hook(s, s.get_or_load, 0x01c5a400, loadHook);
#else
    dl_iterate_phdr(modules, &s);
    if (!s.runtime) {
        throw std::runtime_error("Endstone runtime module is missing");
    }
    if (sha256("/proc/self/exe") != "e8acca93e468e523677c2958c9c93c1aab8e26e85c38a7cced9aa1c85514c765") {
        throw std::runtime_error("Unsupported BDS binary; expected the supplied Linux 1.26.71.1 archive");
    }
    if (sha256(s.runtime_path) != "a692f0fd9d605695390842ccfe4c704cebb22783a94b79bfbe3656814edbabf8") {
        throw std::runtime_error("Unsupported Endstone runtime; expected 0.11.18 CPython 3.14 Linux wheel");
    }
    s.lock = reinterpret_cast<Lock>(s.bds + 0x0379e390);
    s.unlock = reinterpret_cast<Lock>(s.bds + 0x0379e460);
    s.hooks = funchook_create();
    if (!s.hooks) {
        throw std::runtime_error("Cannot allocate native hooks");
    }
    hook(s, s.ctor, 0x0cd3ab60, ctorHook);
    hook(s, s.copy, 0x0cd3bf60, copyHook);
    hook(s, s.dtor, 0x0cd3d950, dtorHook);
    hook(s, s.deleting_dtor, 0x0cd3d980, deletingDtorHook);
    hook(s, s.view_dtor, 0x042b8080, viewDtorHook);
    hook(s, s.main_get, 0x0ccab0c0, getHook);
    hook(s, s.main_create, 0x0ccab2c0, createHook);
    hook(s, s.get_or_load, 0x0cd381b0, loadHook);
    s.tick_offsets = reinterpret_cast<TickOffsets>(s.bds + 0x0c14dfa0);
#endif
    active = &s;
    if (funchook_install(s.hooks, 0) != 0) {
        active = nullptr;
        throw std::runtime_error(funchook_error_message(s.hooks));
    }
    s.installed = true;
}
void Native::stop()
{
    if (!impl_) {
        return;
    }
    auto& s = impl_->state;
    if (s.installed) {
        if (s.native_offsets && s.effective_radius) {
            *s.native_offsets = s.vanilla_offsets;
        }
        {
            std::lock_guard guard(s.policy_mutex);
            s.denied.clear();
            s.optimizer_denied.clear();
            s.optimizer_enabled = false;
        }
        s.pins.clear();
        s.tickets.clear();
        s.ticket_pins.clear();
        s.prefetch_pins.clear();
        s.prefetch_expiry.clear();
        s.motion.clear();
        s.input_motion.clear();
        s.protections = ChunkProtections{};
        s.generation_neighbors.clear();
        // Releasing the final owner queues disposal on the Dimension collector.
        // Drain it while Endstone still exists: its unload-event callback uses
        // the server singleton, which is already gone in the Level destructor.
        if (auto* level = impl_->server.getLevel()) {
            for (auto* dimension : level->getDimensions()) {
                auto* dim = impl_->dimension(dimension->getName());
                slot<void (*)(void*)>(dim, abi::flush_dimension)(dim); // flushLevelChunkGarbageCollector
                auto* src = impl_->source(dim);
                slot<void (*)(void*)>(src, abi::flush_batch)(src);   // flushThreadBatch
                slot<void (*)(void*)>(src, abi::flush_discard)(src); // flushPendingDiscardedChunkWrites
            }
        }
        funchook_uninstall(s.hooks, 0);
        s.installed = false;
        active = nullptr;
    }
    if (s.hooks) {
        funchook_destroy(s.hooks);
        s.hooks = nullptr;
    }
}
void Native::tick()
{
    impl_->requireMain();
    auto& state = impl_->state;
    for (const auto& expired : state.tickets.expire(++state.ticks)) {
        impl_->releaseTicketReferences(expired);
    }
    state.protections.expire(state.ticks);
    try {
        impl_->refreshTickingRetention();
    }
    catch (...) {
        // An unreadable native owner list must not leave forced unload rules
        // active against owners that we could not inspect.
        {
            std::lock_guard guard(impl_->state.policy_mutex);
            impl_->state.optimizer_enabled = false;
            impl_->state.ticking_regions.clear();
        }
        impl_->clearOptimizerRules();
        impl_->updateOptimizer();
        impl_->applyRadius();
        throw;
    }
    if (impl_->state.grace_ticks > 0) {
        --impl_->state.grace_ticks;
    }
    impl_->applyRadius();
    impl_->updatePrefetch();
    impl_->updateOptimizer();
    impl_->applyRadius();
    impl_->advancePins();
    impl_->sweep();
}
Json Native::status()
{
    impl_->requireMain();
    auto& s = impl_->state;
    Json dims = Json::array();
    for (auto* d : impl_->server.getLevel()->getDimensions()) {
        dims.push_back({{"name", d->getName()}, {"loaded", d->getLoadedChunks().size()}});
    }
    std::scoped_lock guard(s.views_mutex, s.policy_mutex);
    return {{"native", s.installed},
            {"tracked_views", s.views.size()},
            {"constructed_views", s.constructors.load()},
            {"denied", s.denied.size()},
            {"optimizer_denied", s.optimizer_denied.size()},
            {"optimizer_enabled", s.optimizer_enabled},
            {"compatibility_mode", s.compatibility_mode},
            {"retention_policy", 2},
            {"radius_counts_center", true},
            {"pins", s.pins.size()},
            {"public_api", 1},
            {"movement_policy", 1},
            {"prefetch_policy", 1},
            {"prefetch_loaded", s.prefetch_pins.size()},
            {"api_tickets", s.tickets.entries().size()},
            {"api_protections", s.protections.ownedRegions().size()},
            {"pending_generation", s.generation_neighbors.size()},
            {"blocked_requests", s.blocked.load()},
            {"released_view_references", s.released.load()},
            {"simulation_radius_cap", s.radius},
            {"effective_radius_cap", s.effective_radius},
            {"spawn_pending", s.spawn_pending},
            {"spawn_grace_ticks", s.grace_ticks},
            {"effective_tick_offsets", s.native_offsets ? s.native_offsets->size() : 0},
            {"dimensions", dims}};
}
Json Native::inspect(const std::string& name, int x, int z)
{
    impl_->requireMain();
    void* dim = impl_->dimension(name);
    auto chunk = impl_->existing(dim, {x, z});
    bool denied, optimized;
    {
        std::lock_guard guard(impl_->state.policy_mutex);
        denied = impl_->state.denied.contains({dim, x, z});
        optimized = impl_->state.optimizer_denied.contains({dim, x, z});
    }
    Json result = {{"dimension", name},
                   {"x", x},
                   {"z", z},
                   {"denied", denied},
                   {"resident", bool(chunk)},
                   {"retained_by_prefetch", impl_->state.prefetch_pins.contains({dim, x, z})},
                   {"api_tickets", impl_->state.tickets.count(reinterpret_cast<uintptr_t>(dim), x, z)},
                   {"ready", chunk && field<uint8_t>(chunk.get(), abi::chunk_state) == 11},
                   {"optimizer_denied", optimized},
                   {"retained_by_ticking", impl_->state.tickingRetained({dim, x, z})},
                   {"protected", impl_->protectedChunk({dim, x, z})},
                   {"references", chunk ? chunk.use_count() - 1 : 0}};
    if (chunk) {
        result["state"] = field<uint8_t>(chunk.get(), abi::chunk_state);
        result["last_tick"] = field<uint64_t>(chunk.get(), abi::chunk_last_tick);
    }
    return result;
}
Json Native::deny(const std::string& name, int x, int z)
{
    impl_->requireMain();
    auto* dim = impl_->dimension(name);
    const Key key{dim, x, z};
    impl_->state.pins.erase(key);
    impl_->state.tickets.releaseChunk(reinterpret_cast<uintptr_t>(dim), x, z);
    impl_->state.ticket_pins.erase(key);
    impl_->state.prefetch_expiry.erase(key);
    impl_->state.prefetch_pins.erase(key);
    impl_->state.generation_neighbors.erase(key);
    for (auto& [center, neighbors] : impl_->state.generation_neighbors) {
        neighbors.erase(key);
    }
    {
        std::lock_guard guard(impl_->state.policy_mutex);
        impl_->state.denied.insert(key);
    }
    impl_->sweep();
    return inspect(name, x, z);
}
Json Native::allow(const std::string& name, int x, int z)
{
    impl_->requireMain();
    auto* dim = impl_->dimension(name);
    {
        std::lock_guard guard(impl_->state.policy_mutex);
        impl_->state.denied.erase({dim, x, z});
    }
    impl_->restoreViews(dim, {x, z});
    return inspect(name, x, z);
}
Json Native::pin(const std::string& name, int x, int z)
{
    impl_->requireMain();
    auto* dim = impl_->dimension(name);
    {
        std::lock_guard guard(impl_->state.policy_mutex);
        if (impl_->state.denied.contains({dim, x, z})) {
            throw std::runtime_error("Allow this chunk before loading it");
        }
    }
    {
        std::lock_guard guard(impl_->state.policy_mutex);
        for (auto it = impl_->state.optimizer_denied.begin(); it != impl_->state.optimizer_denied.end();) {
            const auto& [d, cx, cz] = *it;
            if (d == dim && insideRadius(x, z, cx, cz, 6)) {
                it = impl_->state.optimizer_denied.erase(it);
            }
            else {
                ++it;
            }
        }
    }
    auto* src = impl_->source(dim);
    auto chunk = callLoad(slot<Load>(src, abi::load_slot), src, {x, z}, 1, false);
    if (!chunk) {
        throw std::runtime_error("BDS refused the chunk request");
    }
    impl_->state.pins[{dim, x, z}] = std::move(chunk);
    if (field<uint8_t>(impl_->state.pins.at({dim, x, z}).get(), abi::chunk_state) != 11) {
        impl_->state.generation_neighbors.try_emplace(Key{dim, x, z});
    }
    return inspect(name, x, z);
}
Json Native::unpin(const std::string& name, int x, int z)
{
    impl_->requireMain();
    auto* dim = impl_->dimension(name);
    impl_->state.pins.erase({dim, x, z});
    if (!impl_->state.ticket_pins.contains({dim, x, z}) && !impl_->state.prefetch_pins.contains({dim, x, z})) {
        impl_->state.generation_neighbors.erase({dim, x, z});
    }
    return inspect(name, x, z);
}
Json Native::views()
{
    impl_->requireMain();
    Json result = Json::array();
    auto& s = impl_->state;
    std::lock_guard guard(s.views_mutex);
    for (auto* view : s.views) {
        auto* mutex = static_cast<char*>(view) + abi::view_mutex;
        NativeLock native_lock(mutex, s.lock, s.unlock);
        Json entry = {{"address", reinterpret_cast<uintptr_t>(view)},
                      {"dimension", reinterpret_cast<uintptr_t>(field<void*>(view, 0x28))}};
        entry["bounds"] = {field<int>(view, abi::x1), field<int>(view, abi::z1), field<int>(view, abi::x2),
                           field<int>(view, abi::z2)};
        entry["slots"] = field<int>(view, abi::view_slots);
        size_t count = 0;
        for (auto p = field<Shared*>(view, abi::buffer1); p != field<Shared*>(view, abi::buffer1 + 8); ++p) {
            if (*p) {
                ++count;
            }
        }
        entry["retained"] = count;
        result.push_back(std::move(entry));
    }
    return result;
}
Json Native::players()
{
    impl_->requireMain();
    Json result = Json::array();
    for (auto* p : impl_->server.getOnlinePlayers()) {
        auto location = p->getLocation();
#ifdef _WIN32
        Json entry = {
            {"name", p->getName()},
            {"dimension", p->getDimension().getName()},
            {"x", location.getX()},
            {"y", location.getY()},
            {"z", location.getZ()},
            {"vanilla_tick_offsets", impl_->state.vanilla_offsets.size()},
            {"effective_tick_offsets", impl_->state.native_offsets ? impl_->state.native_offsets->size() : 0}};
#else
        auto* handle = impl_->player(p);
        const auto& offsets = impl_->state.tick_offsets(handle);
        auto* view = field<void*>(handle, 0x520);
        Json entry = {{"name", p->getName()},
                      {"dimension", p->getDimension().getName()},
                      {"x", location.getX()},
                      {"y", location.getY()},
                      {"z", location.getZ()},
                      {"native_view_radius", field<unsigned>(handle, 0xadc)},
                      {"vanilla_tick_offsets",
                       impl_->state.native_offsets ? impl_->state.vanilla_offsets.size() : offsets.size()},
                      {"effective_tick_offsets", offsets.size()}};
        if (view) {
            entry["view_bounds"] = {field<int>(view, abi::x1), field<int>(view, abi::z1), field<int>(view, abi::x2),
                                    field<int>(view, abi::z2)};
        }
#endif
        entry["flying"] = p->isFlying();
        result.push_back(std::move(entry));
    }
    return result;
}
Json Native::radius(int value)
{
    impl_->requireMain();
    if (value < 0 || value > 33) {
        throw std::runtime_error("Radius must be 0 (vanilla) or 1..33 (1=one chunk, 2=3x3)");
    }
    impl_->captureOffsets();
    auto& s = impl_->state;
    s.radius = value;
    impl_->applyRadius();
    return {{"simulation_radius_cap", value}, {"players", players()}};
}
Json Native::policy()
{
    impl_->requireMain();
    auto& s = impl_->state;
    Json result = {
        {"schema", 2}, {"simulation_radius_cap", s.radius}, {"denied", Json::array()}, {"pins", Json::array()}};
    std::lock_guard guard(s.policy_mutex);
    for (auto* dim : impl_->server.getLevel()->getDimensions()) {
        auto* handle = impl_->dimension(dim->getName());
        for (const auto& [d, x, z] : s.denied) {
            if (d == handle) {
                result["denied"].push_back({{"dimension", dim->getName()}, {"x", x}, {"z", z}});
            }
        }
        for (const auto& [key, chunk] : s.pins) {
            const auto& [d, x, z] = key;
            if (d == handle) {
                result["pins"].push_back({{"dimension", dim->getName()}, {"x", x}, {"z", z}});
            }
        }
    }
    return result;
}
Json Native::reset()
{
    impl_->requireMain();
    auto& s = impl_->state;
    std::set<Key> previous;
    {
        std::lock_guard guard(s.policy_mutex);
        previous.swap(s.denied);
    }
    radius(0);
    for (const auto& [dim, x, z] : previous) {
        impl_->restoreViews(dim, {x, z});
    }
    s.pins.clear();
    std::erase_if(s.generation_neighbors, [&](const auto& entry) {
        return !s.ticket_pins.contains(entry.first) && !s.prefetch_pins.contains(entry.first);
    });
    return policy();
}
void Native::joined(endstone::Player& player)
{
    impl_->requireMain();
    impl_->state.joined_players.insert(impl_->player(&player));
    spawnGrace();
}
void Native::left(endstone::Player& player)
{
    impl_->requireMain();
    impl_->state.joined_players.erase(impl_->player(&player));
    impl_->state.motion.erase(impl_->player(&player));
    impl_->state.input_motion.erase(impl_->player(&player));
}
void Native::observeInput(endstone::Player& player, std::string_view payload)
{
    impl_->requireMain();
    auto& s = impl_->state;
    if (!s.optimizer_enabled || s.compatibility_mode || !s.prefetch_enabled || !player.isValid()) return;
    const auto direction = movementDirection(payload);
    if (!direction) return;
    auto* id = impl_->player(&player);
    if (!s.joined_players.contains(id)) return;
    if (std::hypot(direction->first, direction->second) < 0.01) {
        s.input_motion.erase(id);
        return;
    }
    const double speed = player.isFlying() ? std::abs(player.getFlySpeed()) * 200.0 : std::abs(player.getWalkSpeed()) * 40.0;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    s.input_motion.insert_or_assign(id, State::InputMotion{impl_->dimension(player.getDimension().getName()),
                                                        direction->first * speed, direction->second * speed, now});
}
void Native::spawnGrace()
{
    impl_->requireMain();
    impl_->state.grace_ticks = 100;
    impl_->clearPrefetch();
    impl_->applyRadius();
}
Json Native::optimizer(const Json& request)
{
    impl_->requireMain();
    auto& s = impl_->state;
    const auto op = request.at("op").get<std::string>();
    if (op == "configure") {
        const bool enabled = request.at("enabled").get<bool>();
        // Older callers omit the new field; preserve native loading by default.
        const bool compatible = request.value("compatibility_mode", true);
        const auto policy_value = request.value("retention_policy", Json(1));
        if (!policy_value.is_number_integer() || (policy_value != 1 && policy_value != 2)) {
            throw std::runtime_error("Unsupported retention policy");
        }
        const int policy = policy_value.get<int>();
        const int legacy_offset = policy == 1 ? 1 : 0;
        const auto& keep_value = request.at("keep_radius");
        const auto& radius_value = request.at("simulation_radius");
        const int maximum = policy == 1 ? 32 : 33;
        if (!keep_value.is_number_integer() || !radius_value.is_number_integer() ||
            keep_value < 1 || keep_value > maximum || radius_value < 1 || radius_value > keep_value) {
            throw std::runtime_error("Optimizer requires radius 1..33, simulation 1..radius");
        }
        const int keep = keep_value.get<int>() + legacy_offset;
        const int radius = radius_value.get<int>() + legacy_offset;
        const auto& batch_value = request.at("batch_size");
        if (!batch_value.is_number_integer() || batch_value < 1 || batch_value > 512) {
            throw std::runtime_error("Optimizer requires batch 1..512");
        }
        const int batch = batch_value.get<int>();
        const bool retain_areas = request.value("retain_ticking_areas", true);
        const bool retain_mobs = request.value("retain_ticking_mobs", true);
        const bool prefetch_enabled = request.value("prefetch_enabled", false);
        const double lookahead = request.value("prefetch_lookahead_seconds", 2.0);
        const double hold = request.value("prefetch_hold_seconds", 1.0);
        const auto distance_value = request.value("prefetch_max_distance", Json(4));
        const auto budget_value = request.value("prefetch_load_budget", Json(4));
        if (!std::isfinite(lookahead) || lookahead < 0.25 || lookahead > 5 ||
            !std::isfinite(hold) || hold < 0.1 || hold > 5 ||
            !distance_value.is_number_integer() || distance_value < 1 || distance_value > 8 ||
            !budget_value.is_number_integer() || budget_value < 1 || budget_value > 16) {
            throw std::runtime_error("Invalid predictive prefetch settings");
        }
        impl_->captureOffsets();
        const bool was_active = s.optimizer_enabled && !s.compatibility_mode;
        const bool stays_active = enabled && !compatible;
        if (!was_active || !stays_active) {
            impl_->clearOptimizerRules();
        }
        else {
            // Configuration edits must not forget the existing blocked view.
            // The next player-window update releases only newly retained keys.
            s.cleanup_queue.clear();
        }
        {
            std::lock_guard guard(s.policy_mutex);
            s.optimizer_enabled = enabled;
            s.compatibility_mode = compatible;
            s.retain_ticking_areas = retain_areas;
            s.retain_ticking_mobs = retain_mobs;
            s.ticking_regions.clear();
            s.player_recovery = false;
            s.player_windows.clear();
        }
        s.optimizer_loading = false;
        s.keep_radius = keep;
        s.optimizer_radius = radius;
        s.batch_size = batch;
        s.prefetch_enabled = prefetch_enabled;
        s.prefetch_lookahead = lookahead;
        s.prefetch_hold = hold;
        s.prefetch_distance = distance_value.get<int>();
        s.prefetch_budget = budget_value.get<int>();
        impl_->clearPrefetch();
        if (enabled && !compatible) {
            s.cleanup_requested = true;
            s.cleanup_reason = "policy_changed";
        }
        if (enabled && !was_active) {
            s.grace_ticks = 100;
        }
        impl_->applyRadius();
    }
    else if (op == "disable") {
        {
            std::lock_guard guard(s.policy_mutex);
            s.optimizer_enabled = false;
            s.ticking_regions.clear();
        }
        impl_->clearOptimizerRules();
        impl_->clearPrefetch();
        impl_->applyRadius();
    }
    else if (op == "cleanup") {
        if (!s.optimizer_enabled) {
            throw std::runtime_error("Optimizer is disabled");
        }
        if (s.compatibility_mode) {
            // Also protect against older companions that still request cleanup.
            s.cleanup_requested = false;
            s.cleanup_reason = "compatibility_mode";
        }
        else {
            s.cleanup_requested = true;
            s.cleanup_reason = request.value("reason", "manual");
        }
    }
    else if (op == "protect") {
        const auto id = request.at("id").get<std::string>();
        const auto name = request.at("dimension").get<std::string>();
        auto integer = [&](const char* key) {
            const auto& value = request.at(key);
            if (!value.is_number_integer() || value < -1874999 || value > 1874999) {
                throw std::runtime_error(std::string(key) + " must be an integer within range");
            }
            return value.get<int>();
        };
        const int x1 = integer("x1"), z1 = integer("z1"), x2 = integer("x2"), z2 = integer("z2");
        const int ticks = integer("ticks");
        ChunkProtections::validate(id, x1, z1, x2, z2, ticks);
        auto* dim = impl_->dimension(name);
        const auto dimension = reinterpret_cast<uintptr_t>(dim);
        const ChunkProtections::Region region{dimension, name, x1, z1, x2, z2, 0};
        std::lock_guard guard(s.policy_mutex);
        for (const auto& [d, x, z] : s.denied) {
            if (region.contains(reinterpret_cast<uintptr_t>(d), x, z)) {
                throw std::runtime_error(
                    "Protection overlaps a manual unload rule; use wc allow before starting the job");
            }
        }
        const auto previous = s.protections.regions().find(id);
        const bool changed = previous == s.protections.regions().end() || previous->second.dimension != dimension ||
                             previous->second.x1 != x1 || previous->second.z1 != z1 || previous->second.x2 != x2 ||
                             previous->second.z2 != z2;
        s.protections.protect(id, dimension, name, x1, z1, x2, z2, ticks, s.ticks);
        // Lift previous restrictions before the caller requests its ticking area.
        // Queued candidates are rechecked at eviction; view restoration stays batched.
        for (auto it = s.optimizer_denied.begin(); changed && it != s.optimizer_denied.end();) {
            const auto& [d, x, z] = *it;
            if (region.contains(reinterpret_cast<uintptr_t>(d), x, z)) {
                s.restore_queue.push_back(*it);
                it = s.optimizer_denied.erase(it);
            }
            else {
                ++it;
            }
        }
    }
    else if (op == "unprotect") {
        s.protections.release(request.at("id").get<std::string>());
    }
    else if (op != "status") {
        throw std::runtime_error("Unknown optimizer API operation");
    }
    Json protections = Json::array();
    for (const auto& [id, region] : s.protections.regions()) {
        protections.push_back({{"id", id},
                               {"dimension", region.dimension_name},
                               {"x1", region.x1},
                               {"z1", region.z1},
                               {"x2", region.x2},
                               {"z2", region.z2},
                               {"remaining_ticks", region.expires - s.ticks}});
    }
    std::lock_guard guard(s.policy_mutex);
    return {{"api", 1},
            {"public_api", 1},
            {"retention_policy", 2},
            {"radius_counts_center", true},
            {"protection_api", 1},
            {"protections", protections},
            {"protection_limit", ChunkProtections::limit},
            {"enabled", s.optimizer_enabled},
            {"compatibility_mode", s.compatibility_mode},
            {"automatic_cleanup_active", s.optimizer_enabled && !s.compatibility_mode},
            {"keep_radius", s.keep_radius},
            {"simulation_radius", s.optimizer_radius},
            {"retain_ticking_areas", s.retain_ticking_areas},
            {"retain_ticking_mobs", s.retain_ticking_mobs},
            {"retained_ticking_regions", s.ticking_regions.size()},
            {"retained_ticking_mob_regions", std::count_if(s.ticking_regions.begin(), s.ticking_regions.end(),
                                                         [](const auto& region) { return region.entity_owned; })},
            {"player_keep_width", s.keep_radius * 2 - 1},
            {"player_keep_chunk_limit", (s.keep_radius * 2 - 1) * (s.keep_radius * 2 - 1)},
            {"batch_size", s.batch_size},
            {"temporary_denies", s.optimizer_denied.size()},
            {"rule_limit", 65536},
            {"pending_chunks", s.cleanup_queue.size()},
            {"pending_restore", s.restore_queue.size()},
            {"cleanup_requested", s.cleanup_requested},
            {"cleanup_runs", s.cleanup_runs},
            {"chunks_marked", s.cleanup_marked},
            {"chunks_skipped", s.cleanup_skipped},
            {"last_reason", s.cleanup_reason},
            {"paused_for_players", false},
            {"recovering_players", s.optimizer_enabled && !s.compatibility_mode && s.player_recovery},
            {"movement_policy", 1},
            {"prefetch_policy", 1},
            {"prefetch_enabled", s.prefetch_enabled},
            {"prefetch_active", s.optimizer_enabled && !s.compatibility_mode && s.prefetch_enabled},
            {"prefetch_targets", s.prefetch_expiry.size()},
            {"prefetch_input_players", s.input_motion.size()},
            {"prefetch_loaded", s.prefetch_pins.size()},
            {"prefetch_pending", std::count_if(s.prefetch_pins.begin(), s.prefetch_pins.end(), [](const auto& entry) {
                return field<uint8_t>(entry.second.get(), abi::chunk_state) != 11;
            })},
            {"prefetch_queued", s.prefetch_expiry.size() - s.prefetch_pins.size()},
            {"prefetch_limit", 512},
            {"prefetch_started", s.prefetch_started},
            {"prefetch_capacity_skips", s.prefetch_capacity_skips},
            {"waiting_for_player_chunks", s.optimizer_enabled && !s.compatibility_mode && s.optimizer_loading},
            {"grace_ticks", s.grace_ticks},
            {"player_centers", s.player_centers.size()},
            {"effective_simulation_radius", s.effective_radius}};
}
Json Native::releaseOwner(const std::string& owner)
{
    impl_->requireMain();
    sdk::identifier(owner, "owner");
    const auto removed = impl_->state.tickets.releaseOwner(owner);
    for (const auto& ticket : removed) {
        impl_->releaseTicketReferences(ticket);
    }
    const auto protections = impl_->state.protections.releaseOwner(owner);
    return {{"tickets_released", removed.size()}, {"protections_released", protections}};
}

Json Native::api(const Json& request)
{
    if (!impl_->server.isPrimaryThread()) {
        throw sdk::Error("wrong_thread", "Schedule WorldChunks API calls on the primary server thread");
    }
    impl_->requireMain();
    sdk::validateRequest(request);
    auto& s = impl_->state;
    const auto op = sdk::stringField(request, "op");
    if (op == "capabilities") {
        return {{"public_api", 1}, {"version", "0.5.4"}, {"retention_policy", 2}, {"movement_policy", 1}, {"prefetch_policy", 1},
                {"bds", "1.26.71.1"}, {"endstone", "0.11.18"}, {"network_protocol", 2259},
                {"radius_counts_center", true}, {"ticket_limit", ChunkTickets::limit},
                {"max_duration_ticks", 72000}, {"generation_margin", 6},
                {"operations", {"status", "chunk.inspect", "ticket.acquire", "ticket.get", "ticket.renew",
                                "ticket.release", "ticket.list", "protection.acquire", "protection.release",
                                "protection.list", "owner.release", "retention.get", "retention.configure", "cleanup.run"}}};
    }
    if (op == "status") return status();
    auto coordinates = [&] {
        return Pos{sdk::integerField(request, "x", -1874999, 1874999),
                   sdk::integerField(request, "z", -1874999, 1874999)};
    };
    auto dimension = [&](const std::string& name) {
        try { return impl_->dimension(name); }
        catch (const std::exception&) { throw sdk::Error("invalid_request", "Unknown dimension: " + name); }
    };
    if (op == "chunk.inspect") {
        const auto pos = coordinates();
        const auto name = sdk::stringField(request, "dimension");
        dimension(name);
        return inspect(name, pos.x, pos.z);
    }
    const auto owner = sdk::stringField(request, "owner");
    sdk::identifier(owner, "owner");
    auto requireOwner = [&] {
        auto* plugin = impl_->server.getPluginManager().getPlugin(owner);
        if (owner != "console" && (!plugin || !plugin->isEnabled())) {
            throw sdk::Error("not_available", "Owner plugin is not enabled: " + owner);
        }
    };
    if (op == "owner.release") return releaseOwner(owner);
    if (op == "ticket.list") {
        Json tickets = Json::array();
        for (const auto& [key, ticket] : s.tickets.entries()) {
            if (ticket.owner == owner) tickets.push_back(impl_->ticketState(owner, ticket.id));
        }
        return tickets;
    }
    if (op == "protection.list") {
        Json regions = Json::array();
        for (const auto& [key, region] : s.protections.ownedRegions()) {
            if (key.first == owner) {
                regions.push_back({{"owner", owner}, {"id", key.second}, {"dimension", region.dimension_name},
                                   {"x1", region.x1}, {"z1", region.z1}, {"x2", region.x2}, {"z2", region.z2},
                                   {"remaining_ticks", region.expires - s.ticks}});
            }
        }
        return regions;
    }
    if (op == "retention.get" || op == "retention.configure") {
        requireOwner();
        auto* optimizer = impl_->server.getPluginManager().getPlugin("worldchunks_optimizer");
        if (!optimizer || !optimizer->isEnabled()) {
            throw sdk::Error("not_available", "The WorldChunks optimizer is not enabled");
        }
        Json forwarded = {{"api", 1}, {"op", op == "retention.get" ? "status" : "configure"}};
        if (op == "retention.configure") {
            if (!request.contains("settings")) throw sdk::Error("invalid_request", "settings must be an object");
            forwarded["settings"] = request.at("settings");
        }
        Json response;
        std::string failure;
        endstone::CommandSenderWrapper sender(impl_->server.getCommandSender(),
            [&](const endstone::Message& message) {
                if (const auto* text = std::get_if<std::string>(&message); text && text->starts_with("WORLDCHUNKS_OPTIMIZER_API ")) {
                    response = Json::parse(text->substr(std::string_view("WORLDCHUNKS_OPTIMIZER_API ").size()));
                }
            },
            [&](const endstone::Message& message) {
                if (const auto* text = std::get_if<std::string>(&message)) failure = *text;
                else failure = "Optimizer command failed";
            });
        const bool dispatched = impl_->server.dispatchCommand(sender, "wco api " + sdk::hexEncode(forwarded.dump()));
        if (!dispatched || !failure.empty() || response.is_null()) {
            throw sdk::Error("not_available", failure.empty() ? "Optimizer API did not respond" : failure);
        }
        return sdk::result(response);
    }
    if (op == "cleanup.run") {
        requireOwner();
        if (!s.optimizer_enabled || s.compatibility_mode) {
            throw sdk::Error("conflict", "Enable optimizer cleanup and disable compatibility mode first");
        }
        return optimizer({{"op", "cleanup"}, {"reason", "api:" + owner}});
    }
    const auto id = sdk::stringField(request, "id");
    sdk::identifier(id, "id");
    if (op == "ticket.get") return impl_->ticketState(owner, id);
    if (op == "ticket.release") {
        const auto* found = s.tickets.find(owner, id);
        if (!found) return {{"released", false}};
        const auto ticket = *found;
        s.tickets.release(owner, id);
        impl_->releaseTicketReferences(ticket);
        return {{"released", true}};
    }
    if (op == "protection.release") return {{"released", s.protections.releaseOwned(owner, id)}};
    requireOwner();
    const int ticks = request.contains("ticks") ? sdk::integerField(request, "ticks", 1, 72000) : 1200;
    if (op == "ticket.renew") {
        const auto* found = s.tickets.find(owner, id);
        if (!found) throw sdk::Error("not_found", "Ticket expired or was released");
        const auto ticket = *found;
        s.tickets.acquire(owner, id, ticket.dimension, ticket.dimension_name, ticket.x, ticket.z, ticks, s.ticks);
        return impl_->ticketState(owner, id);
    }
    const auto name = sdk::stringField(request, "dimension");
    auto* dim = dimension(name);
    const auto address = reinterpret_cast<uintptr_t>(dim);
    auto rejectManual = [&](int x1, int z1, int x2, int z2) {
        std::lock_guard lock(s.policy_mutex);
        for (const auto& [d, x, z] : s.denied) {
            if (d == dim && x >= x1 - 6 && x <= x2 + 6 && z >= z1 - 6 && z <= z2 + 6) {
                throw sdk::Error("conflict", "A manual unload rule overlaps the region or its generation margin");
            }
        }
    };
    if (op == "ticket.acquire") {
        const auto pos = coordinates();
        s.tickets.checkAcquire(owner, id, address, pos.x, pos.z, ticks);
        rejectManual(pos.x, pos.z, pos.x, pos.z);
        impl_->liftAutomatic(dim, pos.x, pos.z, pos.x, pos.z);
        auto* source = impl_->source(dim);
        auto chunk = callLoad(slot<Load>(source, abi::load_slot), source, pos, 1, false);
        if (!chunk) throw sdk::Error("native_error", "Bedrock refused the chunk loading request");
        s.tickets.acquire(owner, id, address, name, pos.x, pos.z, ticks, s.ticks);
        s.ticket_pins[{dim, pos.x, pos.z}] = std::move(chunk);
        if (field<uint8_t>(s.ticket_pins.at({dim, pos.x, pos.z}).get(), abi::chunk_state) != 11) {
            s.generation_neighbors.try_emplace(Key{dim, pos.x, pos.z});
        }
        return impl_->ticketState(owner, id);
    }
    if (op == "protection.acquire") {
        const int x1 = sdk::integerField(request, "x1", -1874999, 1874999);
        const int z1 = sdk::integerField(request, "z1", -1874999, 1874999);
        const int x2 = sdk::integerField(request, "x2", -1874999, 1874999);
        const int z2 = sdk::integerField(request, "z2", -1874999, 1874999);
        try { ChunkProtections::validate(id, x1, z1, x2, z2, ticks); }
        catch (const std::exception& e) { throw sdk::Error("invalid_request", e.what()); }
        if (!s.protections.ownedRegions().contains({owner, id}) &&
            s.protections.regions().size() + s.protections.ownedRegions().size() >= ChunkProtections::limit) {
            throw sdk::Error("limit_reached", "Protection limit reached (256 active jobs)");
        }
        rejectManual(x1, z1, x2, z2);
        s.protections.protectOwned(owner, id, address, name, x1, z1, x2, z2, ticks, s.ticks);
        impl_->liftAutomatic(dim, x1, z1, x2, z2);
        return {{"owner", owner}, {"id", id}, {"dimension", name}, {"x1", x1}, {"z1", z1},
                {"x2", x2}, {"z2", z2}, {"remaining_ticks", ticks}};
    }
    throw sdk::Error("invalid_request", "Unknown public API operation: " + op);
}
} // namespace worldchunks
