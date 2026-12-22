// Copyright (c) 2024, The Endstone Project. (https://endstone.dev) All Rights Reserved.
// Apache-2.0 in-memory API contract tests for the proposed endstone::IChunkLifecycleApi surface.
//
// IMPORTANT — 3-tier verification boundary:
// - Tier 1 (this file): 20 deterministic in-memory API contract tests.
// - Tier 2 (future upstream): Endstone integration tests running inside the plugin loader.
// - Tier 3 (future upstream): Real BDS storage and persistence acceptance tests across processes.
// These tests do NOT prove real BDS storage durability, terrain generation, or LevelDB behavior.

#include "endstone/core/level/chunk_lifecycle_host.h"
#include "endstone/level/chunk_lifecycle.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace endstone {
class Plugin {
public:
    explicit Plugin(std::string n) : name(std::move(n)) {}
    std::string name;
};

class Dimension {
public:
    explicit Dimension(std::string n) : name(std::move(n)) {}
    std::string name;
};
}  // namespace endstone

namespace {

using namespace endstone;

void check(bool cond, const char *msg)
{
    if (!cond) {
        throw std::runtime_error(msg);
    }
}

struct StoredChunk {
    bool has_terrain_payload = false;
    bool has_metadata_only = false;
    std::string digest;
};

struct ResidentChunk {
    ChunkLoadOrigin origin = ChunkLoadOrigin::Unknown;
};

class ReferenceLifecycle final : public IChunkLifecycleApi, public endstone::core::IChunkLifecycleHost {
public:
    struct PendingRequest {
        std::uint64_t id = 0;
        const Plugin *owner = nullptr;
        int x = 0;
        int z = 0;
        bool allow_generate = false;
        bool running = false;
        bool cancel_requested = false;
        bool terminal_sent = false;
        RequestCallback cb;
    };

    struct PendingFence {
        std::uint64_t id = 0;
        const Plugin *owner = nullptr;
        std::vector<std::pair<int, int>> unique_coords;
        bool running = false;
        bool cancel_requested = false;
        bool terminal_sent = false;
        SaveFenceCallback cb;
    };

    struct DeferredEvent {
        const Plugin *owner = nullptr;
        std::function<void()> run;
    };

    struct LeaseState {
        const Plugin *owner = nullptr;
        int x = 0;
        int z = 0;
        std::size_t exclusive_bytes = 0;
        bool valid = true;
    };

    class ReferenceLease final : public ChunkResidencyLease {
    public:
        ReferenceLease(ReferenceLifecycle *parent, std::string dim, std::uint64_t id)
            : parent_(parent), dimension_name_(std::move(dim)), id_(id)
        {
        }
        ReferenceLease(ReferenceLease &&other) noexcept
            : parent_(other.parent_), dimension_name_(std::move(other.dimension_name_)), id_(other.id_)
        {
            other.parent_ = nullptr;
            other.id_ = 0;
        }
        ReferenceLease &operator=(ReferenceLease &&other) noexcept
        {
            if (this != &other) {
                release();
                parent_ = other.parent_;
                dimension_name_ = std::move(other.dimension_name_);
                id_ = other.id_;
                other.parent_ = nullptr;
                other.id_ = 0;
            }
            return *this;
        }
        ~ReferenceLease() override { release(); }

        std::string getDimensionName() const override { return dimension_name_; }
        int getX() const override
        {
            const auto *s = parent_ ? parent_->find_lease(id_) : nullptr;
            return s ? s->x : 0;
        }
        int getZ() const override
        {
            const auto *s = parent_ ? parent_->find_lease(id_) : nullptr;
            return s ? s->z : 0;
        }
        bool isValid() const override
        {
            const auto *s = parent_ ? parent_->find_lease(id_) : nullptr;
            return s != nullptr && s->valid;
        }
        std::size_t estimatedExclusiveBytes() const override
        {
            const auto *s = parent_ ? parent_->find_lease(id_) : nullptr;
            return (s && s->valid) ? s->exclusive_bytes : 0;
        }
        void release() override
        {
            if (parent_ && id_ != 0) {
                parent_->release_lease(id_);
                parent_ = nullptr;
                id_ = 0;
            }
        }

    private:
        ReferenceLifecycle *parent_ = nullptr;
        std::string dimension_name_;
        std::uint64_t id_ = 0;
    };

    ReferenceLifecycle(std::string world, Dimension &dim)
        : world_name(std::move(world)), dimension_(dim), dimension_name(dim.name)
    {
    }

    std::string world_name;
    Dimension &dimension_;
    std::string dimension_name;
    std::thread::id server_thread = std::this_thread::get_id();
    bool dimension_available = true;
    bool world_closing = false;
    bool cap_origin = true;
    bool cap_fence = true;
    bool cap_lease = true;
    ChunkDurabilityLevel simulated_durability = ChunkDurabilityLevel::CleanShutdownVerified;
    std::size_t max_pending_per_plugin = 8;
    std::map<std::pair<int, int>, StoredChunk> storage;
    std::map<std::pair<int, int>, ResidentChunk> resident;
    std::set<const Plugin *> disabled_plugins;
    std::vector<PendingRequest> pending;
    std::vector<PendingFence> pending_fences;
    std::vector<DeferredEvent> deferred;
    std::map<std::uint64_t, LeaseState> leases;
    std::size_t shared_bytes = 65536;
    std::uint64_t pressure_evictions = 0;
    std::uint64_t completed_engine_writes = 0;
    std::uint64_t next_id = 1;

    Dimension &getDimension() const override { return dimension_; }
    std::string getWorldName() const override { return world_name; }
    std::string getDimensionName() const override { return dimension_name; }
    bool supportsOriginWitness() const override { return cap_origin; }
    bool supportsDurableSaveFence() const override { return cap_fence; }
    bool supportsNonTickingLease() const override { return cap_lease; }
    ChunkDurabilityLevel maxSupportedDurability() const override { return simulated_durability; }

    Result<std::uint64_t> requestChunk(Plugin &owner, int x, int z, bool allow_generate,
                                       RequestCallback on_complete) override
    {
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
        ENDSTONE_CHECK(!disabled_plugins.contains(&owner), "plugin_disabled");
        ENDSTONE_CHECK(!world_closing, "failed_world_closing");
        ENDSTONE_CHECK(dimension_available, "failed_dimension_unavailable");
        ENDSTONE_CHECK(cap_origin, "failed_unsupported");
        ENDSTONE_CHECK(on_complete != nullptr, "Callback required");
        std::size_t owned = 0;
        for (const auto &r : pending) {
            if (r.owner == &owner) {
                ++owned;
            }
        }
        ENDSTONE_CHECK(owned < max_pending_per_plugin, "failed_quota_exceeded");
        const auto id = next_id++;
        pending.push_back({id, &owner, x, z, allow_generate, false, false, false, std::move(on_complete)});
        return id;
    }

    bool cancelRequest(Plugin &owner, std::uint64_t request_id) override
    {
        if (std::this_thread::get_id() != server_thread) {
            return false;
        }
        for (auto it = pending.begin(); it != pending.end(); ++it) {
            if (it->id == request_id && it->owner == &owner && !it->terminal_sent) {
                if (it->running) {
                    it->cancel_requested = true;
                    return true;
                }
                ChunkRequestResult res{it->id, dimension_name, it->x, it->z, ChunkLifecycleStatus::Cancelled,
                                       ChunkLoadOrigin::Unknown, false, "cancelled"};
                it->terminal_sent = true;
                enqueue_deferred(it->owner, [cb = std::move(it->cb), res = std::move(res)] { cb(res); });
                pending.erase(it);
                return true;
            }
        }
        return false;
    }

    Result<std::uint64_t> flushChunkSaveFence(Plugin &owner, std::span<const std::pair<int, int>> coords,
                                              SaveFenceCallback on_durable) override
    {
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
        ENDSTONE_CHECK(!disabled_plugins.contains(&owner), "plugin_disabled");
        ENDSTONE_CHECK(!world_closing, "failed_world_closing");
        ENDSTONE_CHECK(cap_fence, "failed_unsupported");
        ENDSTONE_CHECK(!coords.empty(), "empty_coordinates");
        ENDSTONE_CHECK(on_durable != nullptr, "Callback required");

        std::set<std::pair<int, int>> seen;
        std::vector<std::pair<int, int>> unique;
        unique.reserve(coords.size());
        for (const auto &c : coords) {
            if (seen.insert(c).second) {
                unique.push_back(c);
            }
        }
        const auto fence_id = next_id++;
        pending_fences.push_back({fence_id, &owner, std::move(unique), false, false, false, std::move(on_durable)});
        return fence_id;
    }

    bool cancelSaveFence(Plugin &owner, std::uint64_t fence_id) override
    {
        if (std::this_thread::get_id() != server_thread) {
            return false;
        }
        for (auto it = pending_fences.begin(); it != pending_fences.end(); ++it) {
            if (it->id == fence_id && it->owner == &owner && !it->terminal_sent) {
                if (it->running) {
                    // Already-running storage writes are NEVER aborted mid-write.
                    it->cancel_requested = true;
                    return true;
                }
                ChunkSaveReceipt rec{};
                rec.fence_id = it->id;
                rec.dimension_name = dimension_name;
                rec.status = ChunkLifecycleStatus::Cancelled;
                rec.detail = "cancelled_before_storage_submit";
                it->terminal_sent = true;
                enqueue_deferred(it->owner, [cb = std::move(it->cb), rec = std::move(rec)] { cb(rec); });
                pending_fences.erase(it);
                return true;
            }
        }
        return false;
    }

    void cancelAll(Plugin &owner) override
    {
        if (std::this_thread::get_id() != server_thread) {
            return;
        }
        for (auto it = pending.begin(); it != pending.end();) {
            if (it->owner == &owner) {
                if (it->running) {
                    it->cancel_requested = true;
                    ++it;
                    continue;
                }
                ChunkRequestResult res{it->id, dimension_name, it->x, it->z, ChunkLifecycleStatus::Cancelled,
                                       ChunkLoadOrigin::Unknown, false, "cancel_all"};
                enqueue_deferred(it->owner, [cb = std::move(it->cb), res = std::move(res)] { cb(res); });
                it = pending.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = pending_fences.begin(); it != pending_fences.end();) {
            if (it->owner == &owner) {
                if (it->running) {
                    it->cancel_requested = true;
                    ++it;
                    continue;
                }
                ChunkSaveReceipt rec{};
                rec.fence_id = it->id;
                rec.dimension_name = dimension_name;
                rec.status = ChunkLifecycleStatus::Cancelled;
                rec.detail = "cancel_all";
                enqueue_deferred(it->owner, [cb = std::move(it->cb), rec = std::move(rec)] { cb(rec); });
                it = pending_fences.erase(it);
            } else {
                ++it;
            }
        }
        for (auto &[id, st] : leases) {
            (void)id;
            if (st.owner == &owner) {
                st.valid = false;
            }
        }
    }

    Result<std::unique_ptr<ChunkResidencyLease>> acquireResidencyLease(Plugin &owner, int x, int z) override
    {
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
        ENDSTONE_CHECK(!disabled_plugins.contains(&owner), "plugin_disabled");
        ENDSTONE_CHECK(!world_closing, "failed_world_closing");
        ENDSTONE_CHECK(cap_lease, "failed_unsupported");
        const auto it = storage.find({x, z});
        const bool in_mem = resident.contains({x, z});
        ENDSTONE_CHECK(in_mem || (it != storage.end() && it->second.has_terrain_payload), "chunk_not_generated");
        const auto id = next_id++;
        leases[id] = {&owner, x, z, 32768, true};
        return std::unique_ptr<ChunkResidencyLease>(std::make_unique<ReferenceLease>(this, dimension_name, id));
    }

    ChunkResidencyStats getResidencyStats() const override
    {
        ChunkResidencyStats stats{};
        stats.dimension_name = dimension_name;
        stats.shared_bytes = shared_bytes;
        stats.pressure_evictions = pressure_evictions;
        for (const auto &[id, st] : leases) {
            (void)id;
            if (st.valid) {
                ++stats.active_leases;
                stats.exclusive_bytes += st.exclusive_bytes;
            }
        }
        return stats;
    }

    // endstone::core::IChunkLifecycleHost (implementation-only)
    void onPluginDisabled(Plugin &owner) override
    {
        disabled_plugins.insert(&owner);
        pending.erase(std::remove_if(pending.begin(), pending.end(),
                                     [&](const PendingRequest &r) { return r.owner == &owner; }),
                      pending.end());
        // Queued fences are dropped; running fences stay alive to finish engine writes safely,
        // with their callback target cleared so ZERO callbacks can touch the disabled plugin.
        for (auto it = pending_fences.begin(); it != pending_fences.end();) {
            if (it->owner == &owner) {
                if (it->running) {
                    it->cb = nullptr;
                    ++it;
                    continue;
                }
                it = pending_fences.erase(it);
            } else {
                ++it;
            }
        }
        deferred.erase(std::remove_if(deferred.begin(), deferred.end(),
                                      [&](const DeferredEvent &e) { return e.owner == &owner; }),
                       deferred.end());
        for (auto &[id, st] : leases) {
            (void)id;
            if (st.owner == &owner) {
                st.valid = false;
            }
        }
    }

    void onWorldClosing() override
    {
        world_closing = true;
        auto closing = std::move(pending);
        pending.clear();
        for (auto &r : closing) {
            ChunkRequestResult res{r.id, dimension_name, r.x, r.z, ChunkLifecycleStatus::FailedWorldClosing,
                                   ChunkLoadOrigin::Unknown, false, "world_closing"};
            enqueue_deferred(r.owner, [cb = std::move(r.cb), res = std::move(res)] { cb(res); });
        }
        for (auto it = pending_fences.begin(); it != pending_fences.end();) {
            if (it->running) {
                ++it;
                continue;
            }
            ChunkSaveReceipt rec{};
            rec.fence_id = it->id;
            rec.dimension_name = dimension_name;
            rec.status = ChunkLifecycleStatus::FailedWorldClosing;
            rec.detail = "world_closing";
            for (const auto &c : it->unique_coords) {
                rec.entries.push_back({dimension_name, c.first, c.second, ChunkSaveOutcome::WorldClosing,
                                       ChunkDurabilityLevel::Unknown, false, std::nullopt});
            }
            enqueue_deferred(it->owner, [cb = std::move(it->cb), rec = std::move(rec)] { cb(rec); });
            it = pending_fences.erase(it);
        }
        for (auto &[id, st] : leases) {
            (void)id;
            st.valid = false;
        }
    }

    void mark_running(std::uint64_t request_id)
    {
        for (auto &r : pending) {
            if (r.id == request_id) {
                r.running = true;
                return;
            }
        }
    }

    void mark_fence_running(std::uint64_t fence_id)
    {
        for (auto &f : pending_fences) {
            if (f.id == fence_id) {
                f.running = true;
                return;
            }
        }
    }

    void complete_requests()
    {
        auto work = std::move(pending);
        pending.clear();
        for (auto &r : work) {
            if (r.terminal_sent) {
                continue;
            }
            const auto key = std::make_pair(r.x, r.z);
            ChunkRequestResult res{r.id, dimension_name, r.x, r.z, ChunkLifecycleStatus::Completed,
                                   ChunkLoadOrigin::Unknown, false, "ok"};
            if (r.cancel_requested) {
                res.status = ChunkLifecycleStatus::Completed;
                res.origin = ChunkLoadOrigin::GeneratedFresh;
                res.detail = "completed_before_cancel_took_effect";
                storage[key] = {true, false, "sha256:fresh"};
                resident[key] = {ChunkLoadOrigin::GeneratedFresh};
            } else if (const auto rit = resident.find(key); rit != resident.end()) {
                res.was_already_resident = true;
                res.origin = rit->second.origin;
            } else if (auto it = storage.find(key); it != storage.end() && it->second.has_terrain_payload) {
                res.origin = ChunkLoadOrigin::LoadedFromStorage;
                resident[key] = {ChunkLoadOrigin::LoadedFromStorage};
            } else if (it != storage.end() && it->second.has_metadata_only) {
                if (r.allow_generate) {
                    it->second.has_terrain_payload = true;
                    it->second.has_metadata_only = false;
                    it->second.digest = "sha256:regen";
                    res.origin = ChunkLoadOrigin::MetadataOnlyRegenerated;
                    resident[key] = {ChunkLoadOrigin::MetadataOnlyRegenerated};
                } else {
                    res.status = ChunkLifecycleStatus::FailedStorageError;
                    res.detail = "metadata_only_no_terrain";
                }
            } else if (r.allow_generate) {
                storage[key] = {true, false, "sha256:gen"};
                res.origin = ChunkLoadOrigin::GeneratedFresh;
                resident[key] = {ChunkLoadOrigin::GeneratedFresh};
            } else {
                res.status = ChunkLifecycleStatus::FailedStorageError;
                res.detail = "missing_and_generate_disabled";
            }
            r.terminal_sent = true;
            enqueue_deferred(r.owner, [cb = std::move(r.cb), res = std::move(res)] { cb(res); });
        }
    }

    void complete_fences()
    {
        auto fences = std::move(pending_fences);
        pending_fences.clear();
        for (auto &f : fences) {
            if (f.terminal_sent) {
                continue;
            }
            // In-flight engine writes always finish safely even if cancel/disable occurred.
            ++completed_engine_writes;
            ChunkSaveReceipt rec{};
            rec.fence_id = f.id;
            rec.dimension_name = dimension_name;
            rec.status = ChunkLifecycleStatus::Completed;
            rec.achieved_durability = simulated_durability;
            for (const auto &coord : f.unique_coords) {
                const auto it = storage.find(coord);
                if (it != storage.end() && it->second.has_terrain_payload) {
                    rec.entries.push_back({dimension_name, coord.first, coord.second,
                                           ChunkSaveOutcome::VerifiedTerrainStored, simulated_durability, true,
                                           it->second.digest});
                } else if (it != storage.end() && it->second.has_metadata_only) {
                    rec.entries.push_back({dimension_name, coord.first, coord.second,
                                           ChunkSaveOutcome::MetadataOnlyNoTerrain, simulated_durability, false,
                                           std::nullopt});
                    rec.status = ChunkLifecycleStatus::FailedStorageError;
                } else {
                    rec.entries.push_back({dimension_name, coord.first, coord.second,
                                           ChunkSaveOutcome::SkippedUnloaded, simulated_durability, false,
                                           std::nullopt});
                    rec.status = ChunkLifecycleStatus::FailedStorageError;
                }
            }
            rec.detail = f.cancel_requested ? "completed_despite_running_cancel"
                                            : (rec.allTerrainVerified() ? "ok" : "incomplete_or_insufficient_durability");
            f.terminal_sent = true;
            if (f.cb) {
                enqueue_deferred(f.owner, [cb = std::move(f.cb), rec = std::move(rec)] { cb(rec); });
            }
        }
    }

    void flush_callbacks()
    {
        while (!deferred.empty()) {
            auto batch = std::move(deferred);
            deferred.clear();
            for (auto &ev : batch) {
                if (!disabled_plugins.contains(ev.owner)) {
                    ev.run();
                }
            }
        }
    }

    void simulate_pressure_eviction()
    {
        for (auto &[id, st] : leases) {
            (void)id;
            if (st.valid) {
                st.valid = false;
                ++pressure_evictions;
            }
        }
    }

    const LeaseState *find_lease(std::uint64_t id) const
    {
        const auto it = leases.find(id);
        return it == leases.end() ? nullptr : &it->second;
    }

    void release_lease(std::uint64_t id)
    {
        if (const auto it = leases.find(id); it != leases.end()) {
            it->second.valid = false;
        }
    }

private:
    void enqueue_deferred(const Plugin *owner, std::function<void()> fn)
    {
        if (!disabled_plugins.contains(owner)) {
            deferred.push_back({owner, std::move(fn)});
        }
    }
};

}  // namespace

int main() try {
    Plugin p1("plugin_a");
    Plugin p2("plugin_b");
    Dimension ow_dim("Overworld");
    Dimension ne_dim("Nether");

    // 1. Server-thread affinity rejection
    {
        ReferenceLifecycle api("world", ow_dim);
        bool rejected = false;
        std::thread worker([&] { rejected = !api.requestChunk(p1, 0, 0, true, [](const ChunkRequestResult &) {}).has_value(); });
        worker.join();
        check(rejected, "Off-thread requestChunk must be rejected");
    }

    // 2. Multiple dimensions isolation (same coordinates, distinct dimension identities)
    {
        ReferenceLifecycle overworld("world", ow_dim);
        ReferenceLifecycle nether("world", ne_dim);
        ChunkRequestResult r_ow{}, r_ne{};
        check(overworld.requestChunk(p1, 0, 0, true, [&](const ChunkRequestResult &r) { r_ow = r; }).has_value(), "OW req");
        check(nether.requestChunk(p1, 0, 0, false, [&](const ChunkRequestResult &r) { r_ne = r; }).has_value(), "NE req");
        overworld.complete_requests();
        nether.complete_requests();
        overworld.flush_callbacks();
        nether.flush_callbacks();
        check(r_ow.dimension_name == "Overworld" && r_ow.status == ChunkLifecycleStatus::Completed, "OW generated");
        check(r_ne.dimension_name == "Nether" && r_ne.status == ChunkLifecycleStatus::FailedStorageError,
              "Nether isolated from Overworld");
    }

    // 3. Duplicate chunk coordinates deduplicated in save receipt
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{4, 4}] = {true, false, "sha256:44"};
        ChunkSaveReceipt rec{};
        const std::pair<int, int> coords[] = {{4, 4}, {4, 4}, {4, 4}};
        check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { rec = r; }).has_value(), "Fence ok");
        api.complete_fences();
        api.flush_callbacks();
        check(rec.entries.size() == 1 && rec.allTerrainVerified(), "Duplicate coordinates deduplicated to 1 entry");
    }

    // 4. Empty save requests rejected upfront and empty receipt fails allTerrainVerified()
    {
        ReferenceLifecycle api("world", ow_dim);
        std::span<const std::pair<int, int>> empty;
        auto err = api.flushChunkSaveFence(p1, empty, [](const ChunkSaveReceipt &) {});
        check(!err.has_value() && err.error() == "empty_coordinates", "Empty fence rejected upfront");
        ChunkSaveReceipt empty_rec{};
        empty_rec.status = ChunkLifecycleStatus::Completed;
        empty_rec.achieved_durability = ChunkDurabilityLevel::CleanShutdownVerified;
        check(!empty_rec.allTerrainVerified(), "Empty receipt must never return allTerrainVerified()");
    }

    // 5. Partial persistence (1 verified + 1 metadata-only fails allTerrainVerified())
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{1, 1}] = {true, false, "sha256:11"};
        api.storage[{2, 2}] = {false, true, ""};
        ChunkSaveReceipt rec{};
        const std::pair<int, int> coords[] = {{1, 1}, {2, 2}};
        check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { rec = r; }).has_value(), "Fence ok");
        api.complete_fences();
        api.flush_callbacks();
        check(!rec.allTerrainVerified() && rec.entries.size() == 2 &&
                  rec.entries[0].outcome == ChunkSaveOutcome::VerifiedTerrainStored &&
                  rec.entries[1].outcome == ChunkSaveOutcome::MetadataOnlyNoTerrain,
              "Partial persistence fails allTerrainVerified() with per-entry outcomes");
    }

    // 6. Durability level gating (Queued / StorageWriteAcknowledged fail default; CleanShutdownVerified passes)
    {
        for (const auto level : {ChunkDurabilityLevel::Queued, ChunkDurabilityLevel::StorageWriteAcknowledged}) {
            ReferenceLifecycle api("world", ow_dim);
            api.simulated_durability = level;
            api.storage[{0, 0}] = {true, false, "sha256:00"};
            ChunkSaveReceipt rec{};
            const std::pair<int, int> coords[] = {{0, 0}};
            check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { rec = r; }).has_value(), "Fence");
            api.complete_fences();
            api.flush_callbacks();
            check(!rec.allTerrainVerified(), "Insufficient durability fails default allTerrainVerified()");
        }
        ReferenceLifecycle api("world", ow_dim);
        api.simulated_durability = ChunkDurabilityLevel::CleanShutdownVerified;
        api.storage[{0, 0}] = {true, false, "sha256:00"};
        ChunkSaveReceipt rec{};
        const std::pair<int, int> coords[] = {{0, 0}};
        check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { rec = r; }).has_value(), "Fence");
        api.complete_fences();
        api.flush_callbacks();
        check(rec.allTerrainVerified(), "CleanShutdownVerified passes default allTerrainVerified()");
    }

    // 7. Already-resident chunks preserve provenance; Unknown NEVER upgrades to LoadedFromStorage
    {
        ReferenceLifecycle api("world", ow_dim);
        api.resident[{9, 9}] = {ChunkLoadOrigin::Unknown};
        api.resident[{10, 10}] = {ChunkLoadOrigin::GeneratedFresh};
        ChunkRequestResult r1{}, r2{};
        check(api.requestChunk(p1, 9, 9, false, [&](const ChunkRequestResult &r) { r1 = r; }).has_value(), "Req 9,9");
        check(api.requestChunk(p1, 10, 10, false, [&](const ChunkRequestResult &r) { r2 = r; }).has_value(), "Req 10,10");
        api.complete_requests();
        api.flush_callbacks();
        check(r1.was_already_resident && r1.origin == ChunkLoadOrigin::Unknown,
              "Already-resident Unknown origin must stay Unknown");
        check(r2.was_already_resident && r2.origin == ChunkLoadOrigin::GeneratedFresh,
              "Already-resident GeneratedFresh preserves provenance");
    }

    // 8. Deferred callback execution (never synchronous inside API calls)
    {
        ReferenceLifecycle api("world", ow_dim);
        int fired = 0;
        auto id = api.requestChunk(p1, 3, 3, true, [&](const ChunkRequestResult &) { ++fired; });
        check(id.has_value() && fired == 0, "requestChunk must defer callback");
        check(api.cancelRequest(p1, *id) && fired == 0, "cancelRequest must defer callback");
        api.flush_callbacks();
        check(fired == 1, "Deferred cancel callback fired after flush");
    }

    // 9. Exactly-once terminal callback delivery (queued cancel vs running cancel)
    {
        ReferenceLifecycle api("world", ow_dim);
        std::vector<ChunkLifecycleStatus> queued_outcomes, running_outcomes;
        auto q_id = api.requestChunk(p1, 1, 0, true, [&](const ChunkRequestResult &r) { queued_outcomes.push_back(r.status); });
        auto r_id = api.requestChunk(p1, 2, 0, true, [&](const ChunkRequestResult &r) { running_outcomes.push_back(r.status); });
        check(q_id.has_value() && r_id.has_value(), "Requests accepted");
        check(api.cancelRequest(p1, *q_id), "Queued cancel accepted");
        check(!api.cancelRequest(p1, *q_id), "Second cancel on same queued request rejected");
        api.mark_running(*r_id);
        check(api.cancelRequest(p1, *r_id), "Running cancel accepted best-effort");
        api.complete_requests();
        api.flush_callbacks();
        check(queued_outcomes.size() == 1 && queued_outcomes[0] == ChunkLifecycleStatus::Cancelled,
              "Queued cancel emits Cancelled exactly once");
        check(running_outcomes.size() == 1, "Running cancel emits exactly one terminal outcome");
    }

    // 10. Callback reentrancy (submitting & cancelling inside callback)
    {
        ReferenceLifecycle api("world", ow_dim);
        bool inner_done = false;
        check(api.requestChunk(p1, 7, 7, true, [&](const ChunkRequestResult &) {
                  auto inner = api.requestChunk(p1, 8, 8, true, [&](const ChunkRequestResult &ir) {
                      inner_done = (ir.status == ChunkLifecycleStatus::Cancelled);
                  });
                  check(inner.has_value() && api.cancelRequest(p1, *inner), "Reentrant submit+cancel succeeded");
              }).has_value(),
              "Outer request accepted");
        api.complete_requests();
        api.flush_callbacks();
        check(inner_done, "Reentrant deferred callback drained cleanly");
    }

    // 11. Plugin disable suppresses pending callbacks and invalidates leases
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{5, 5}] = {true, false, "sha256:55"};
        auto lease = api.acquireResidencyLease(p1, 5, 5);
        int p1_callbacks = 0;
        int p2_callbacks = 0;
        check(api.requestChunk(p1, 5, 6, true, [&](const ChunkRequestResult &) { ++p1_callbacks; }).has_value(), "p1 req");
        check(api.requestChunk(p2, 5, 7, true, [&](const ChunkRequestResult &) { ++p2_callbacks; }).has_value(), "p2 req");
        static_cast<endstone::core::IChunkLifecycleHost &>(api).onPluginDisabled(p1);
        api.complete_requests();
        api.flush_callbacks();
        check(p1_callbacks == 0 && !(*lease)->isValid(), "Disabled plugin receives zero callbacks and loses leases");
        check(p2_callbacks == 1, "Other plugin continues unaffected");
    }

    // 12. World closing delivers FailedWorldClosing and invalidates leases
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{6, 6}] = {true, false, "sha256:66"};
        auto lease = api.acquireResidencyLease(p1, 6, 6);
        ChunkLifecycleStatus st = ChunkLifecycleStatus::Queued;
        check(api.requestChunk(p1, 6, 7, true, [&](const ChunkRequestResult &r) { st = r.status; }).has_value(), "req");
        static_cast<endstone::core::IChunkLifecycleHost &>(api).onWorldClosing();
        api.flush_callbacks();
        check(st == ChunkLifecycleStatus::FailedWorldClosing && !(*lease)->isValid(),
              "World close fails pending work and invalidates leases");
    }

    // 13. Invalidated lease access & pressure eviction accounting
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{11, 11}] = {true, false, "sha256:11"};
        auto lease = api.acquireResidencyLease(p1, 11, 11);
        check(lease.has_value() && api.getResidencyStats().active_leases == 1, "Lease active");
        api.simulate_pressure_eviction();
        check(!(*lease)->isValid() && (*lease)->estimatedExclusiveBytes() == 0 &&
                  api.getResidencyStats().pressure_evictions == 1,
              "Evicted lease reports invalid and zero exclusive bytes");
        (*lease)->release();
        (*lease)->release();
    }

    // 14. Move construction & move assignment of ChunkResidencyLease
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{12, 12}] = {true, false, "sha256:12"};
        auto l1 = api.acquireResidencyLease(p1, 12, 12);
        auto l2 = std::move(*l1);
        check(l2->isValid() && l2->getDimensionName() == "Overworld" && api.getResidencyStats().active_leases == 1,
              "Move construction preserves single active lease");
        auto l3 = api.acquireResidencyLease(p1, 12, 12);
        *l3 = std::move(l2);
        check(api.getResidencyStats().active_leases == 1 && (*l3)->isValid(),
              "Move assignment releases replaced lease cleanly");
        l3->reset();
        check(api.getResidencyStats().active_leases == 0, "Destruction releases lease");
    }

    // 15. Unsupported capability combinations fail closed independently
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{0, 0}] = {true, false, "sha256:00"};
        api.cap_origin = false;
        api.cap_fence = true;
        api.cap_lease = false;
        check(!api.requestChunk(p1, 0, 0, true, [](const ChunkRequestResult &) {}).has_value(), "Origin unsupported");
        check(!api.acquireResidencyLease(p1, 0, 0).has_value(), "Lease unsupported");
        const std::pair<int, int> coords[] = {{0, 0}};
        check(api.flushChunkSaveFence(p1, coords, [](const ChunkSaveReceipt &) {}).has_value(),
              "Supported fence still works independently");
    }

    // 16. Complete 7-step single-chunk acceptance flow across separate-process reopen (in-memory model)
    {
        std::map<std::pair<int, int>, StoredChunk> disk;
        {
            ReferenceLifecycle proc1("world", ow_dim);
            ChunkRequestResult gen{};
            check(proc1.requestChunk(p1, -128, -128, true, [&](const ChunkRequestResult &r) { gen = r; }).has_value(),
                  "Process 1 request accepted");
            proc1.complete_requests();
            proc1.flush_callbacks();
            check(gen.status == ChunkLifecycleStatus::Completed && gen.origin == ChunkLoadOrigin::GeneratedFresh,
                  "Process 1 reports GeneratedFresh");
            ChunkSaveReceipt save{};
            const std::pair<int, int> coords[] = {{-128, -128}};
            check(proc1.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { save = r; }).has_value(),
                  "Process 1 save fence accepted");
            proc1.complete_fences();
            proc1.flush_callbacks();
            check(save.allTerrainVerified(), "Process 1 confirms CleanShutdownVerified terrain");
            static_cast<endstone::core::IChunkLifecycleHost &>(proc1).onWorldClosing();
            disk = proc1.storage;
        }
        {
            ReferenceLifecycle proc2("world", ow_dim);
            proc2.storage = disk;
            ChunkRequestResult reopen{};
            check(proc2.requestChunk(p1, -128, -128, false, [&](const ChunkRequestResult &r) { reopen = r; }).has_value(),
                  "Process 2 reopen request accepted");
            proc2.complete_requests();
            proc2.flush_callbacks();
            check(reopen.status == ChunkLifecycleStatus::Completed &&
                      reopen.origin == ChunkLoadOrigin::LoadedFromStorage && !reopen.was_already_resident,
                  "Process 2 proves LoadedFromStorage without regeneration");
        }
    }

    // 17. Save-fence deferred execution & queued cancellation
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{1, 2}] = {true, false, "sha256:12"};
        std::vector<ChunkLifecycleStatus> outcomes;
        const std::pair<int, int> coords[] = {{1, 2}};
        auto fid = api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { outcomes.push_back(r.status); });
        check(fid.has_value() && outcomes.empty(), "flushChunkSaveFence must defer callback");
        check(api.cancelSaveFence(p1, *fid) && outcomes.empty(), "cancelSaveFence must defer callback");
        check(!api.cancelSaveFence(p1, *fid), "Second cancel on queued fence rejected");
        api.flush_callbacks();
        check(outcomes.size() == 1 && outcomes[0] == ChunkLifecycleStatus::Cancelled &&
                  api.completed_engine_writes == 0,
              "Queued save-fence cancel emits Cancelled once without executing storage write");
    }

    // 18. Running save-fence completes safely (never aborted mid-write) and emits exactly one terminal receipt
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{3, 4}] = {true, false, "sha256:34"};
        std::vector<ChunkLifecycleStatus> outcomes;
        const std::pair<int, int> coords[] = {{3, 4}};
        auto fid = api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { outcomes.push_back(r.status); });
        check(fid.has_value(), "Fence accepted");
        api.mark_fence_running(*fid);
        check(api.cancelSaveFence(p1, *fid) && outcomes.empty(), "Running save-fence cancel is best-effort deferred");
        api.complete_fences();
        api.flush_callbacks();
        check(api.completed_engine_writes == 1 && outcomes.size() == 1 &&
                  outcomes[0] == ChunkLifecycleStatus::Completed,
              "Running save fence completes safely and emits exactly one terminal receipt");
    }

    // 19. Plugin disable while save fence is running: engine write finishes, disabled plugin receives zero callbacks
    {
        ReferenceLifecycle api("world", ow_dim);
        api.storage[{5, 6}] = {true, false, "sha256:56"};
        int p1_fired = 0;
        int p2_fired = 0;
        const std::pair<int, int> coords[] = {{5, 6}};
        auto f1 = api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &) { ++p1_fired; });
        auto f2 = api.flushChunkSaveFence(p2, coords, [&](const ChunkSaveReceipt &) { ++p2_fired; });
        check(f1.has_value() && f2.has_value(), "Both fences accepted");
        api.mark_fence_running(*f1);
        static_cast<endstone::core::IChunkLifecycleHost &>(api).onPluginDisabled(p1);
        api.complete_fences();
        api.flush_callbacks();
        check(api.completed_engine_writes == 2 && p1_fired == 0 && p2_fired == 1,
              "Running save completes safely while disabled plugin gets zero callbacks and other plugin completes");
    }

    // 20. Ownership identity & durability floor enforcement
    {
        ReferenceLifecycle api("world", ow_dim);
        check(&api.getDimension() == &ow_dim && api.getDimensionName() == "Overworld" &&
                  api.getWorldName() == "world",
              "Dimension ownership identity and by-value names match");
        api.simulated_durability = ChunkDurabilityLevel::StorageWriteAcknowledged;
        api.storage[{8, 9}] = {true, false, "sha256:89"};
        ChunkSaveReceipt rec{};
        const std::pair<int, int> coords[] = {{8, 9}};
        check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { rec = r; }).has_value(), "Fence");
        api.complete_fences();
        api.flush_callbacks();
        check(!rec.allTerrainVerified(ChunkDurabilityLevel::Queued), "Queued floor rejected as invalid");
        check(!rec.allTerrainVerified(), "StorageWriteAcknowledged fails default CleanShutdownVerified");
        check(rec.allTerrainVerified(ChunkDurabilityLevel::StorageWriteAcknowledged),
              "StorageWriteAcknowledged passes explicit StorageWriteAcknowledged floor");
    }

    std::cout << "All 20 in-memory IChunkLifecycleApi contract tests passed.\n";
    return 0;
} catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
