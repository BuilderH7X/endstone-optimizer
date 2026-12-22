// Copyright (c) 2024, The Endstone Project. (https://endstone.dev) All Rights Reserved.
// Apache-2.0 contract tests for the proposed endstone::IChunkLifecycleApi SDK surface.
// Uses a deterministic in-memory reference model — requires zero proprietary BDS binaries.

#include "endstone/level/chunk_lifecycle.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace endstone {
// Opaque test stand-in for ownership identity checks only.
class Plugin {
public:
    explicit Plugin(std::string n) : name(std::move(n)) {}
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
};

class ReferenceLifecycle final : public IChunkLifecycleApi {
public:
    struct PendingRequest {
        std::uint64_t id = 0;
        const Plugin *owner = nullptr;
        int x = 0;
        int z = 0;
        bool allow_generate = false;
        RequestCallback cb;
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
        ReferenceLease(ReferenceLifecycle *parent, std::uint64_t id) : parent_(parent), id_(id) {}
        ReferenceLease(ReferenceLease &&other) noexcept : parent_(other.parent_), id_(other.id_)
        {
            other.parent_ = nullptr;
            other.id_ = 0;
        }
        ReferenceLease &operator=(ReferenceLease &&other) noexcept
        {
            if (this != &other) {
                release();
                parent_ = other.parent_;
                id_ = other.id_;
                other.parent_ = nullptr;
                other.id_ = 0;
            }
            return *this;
        }
        ~ReferenceLease() override { release(); }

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
        std::uint64_t id_ = 0;
    };

    std::thread::id server_thread = std::this_thread::get_id();
    bool dimension_available = true;
    bool world_closing = false;
    bool cap_origin = true;
    bool cap_fence = true;
    bool cap_lease = true;
    std::size_t max_pending_per_plugin = 4;
    std::map<std::pair<int, int>, StoredChunk> storage;
    std::vector<PendingRequest> pending;
    std::map<std::uint64_t, LeaseState> leases;
    std::size_t shared_bytes = 65536;
    std::uint64_t pressure_evictions = 0;
    std::uint64_t next_id = 1;

    bool supportsOriginWitness() const override { return cap_origin; }
    bool supportsDurableSaveFence() const override { return cap_fence; }
    bool supportsNonTickingLease() const override { return cap_lease; }

    Result<std::uint64_t> requestChunk(Plugin &owner, int x, int z, bool allow_generate,
                                       RequestCallback on_complete) override
    {
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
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
        pending.push_back({id, &owner, x, z, allow_generate, std::move(on_complete)});
        return id;
    }

    bool cancelRequest(Plugin &owner, std::uint64_t request_id) override
    {
        if (std::this_thread::get_id() != server_thread) {
            return false;
        }
        for (auto it = pending.begin(); it != pending.end(); ++it) {
            if (it->id == request_id && it->owner == &owner) {
                auto cb = std::move(it->cb);
                const int x = it->x;
                const int z = it->z;
                pending.erase(it);
                cb({request_id, x, z, ChunkLifecycleStatus::Cancelled, ChunkLoadOrigin::Unknown, "cancelled"});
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
        std::vector<PendingRequest> to_cancel;
        for (auto it = pending.begin(); it != pending.end();) {
            if (it->owner == &owner) {
                to_cancel.push_back(std::move(*it));
                it = pending.erase(it);
            } else {
                ++it;
            }
        }
        for (auto &r : to_cancel) {
            r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::Cancelled, ChunkLoadOrigin::Unknown, "plugin_disabled"});
        }
        for (auto &[id, st] : leases) {
            if (st.owner == &owner) {
                st.valid = false;
            }
        }
    }

    Result<std::uint64_t> flushChunkSaveFence(Plugin &owner, std::span<const std::pair<int, int>> coords,
                                              SaveFenceCallback on_durable) override
    {
        (void)owner;
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
        ENDSTONE_CHECK(!world_closing, "failed_world_closing");
        ENDSTONE_CHECK(cap_fence, "failed_unsupported");
        ENDSTONE_CHECK(on_durable != nullptr, "Callback required");
        const auto fence_id = next_id++;
        std::size_t terrain = 0;
        std::size_t meta_only = 0;
        for (const auto &coord : coords) {
            const auto it = storage.find(coord);
            if (it != storage.end() && it->second.has_terrain_payload) {
                ++terrain;
            } else if (it != storage.end() && it->second.has_metadata_only) {
                ++meta_only;
            }
        }
        const auto status = (terrain + meta_only == coords.size()) ? ChunkLifecycleStatus::Completed
                                                                   : ChunkLifecycleStatus::FailedStorageError;
        on_durable({fence_id, status, coords.size(), terrain + meta_only, terrain, meta_only,
                    meta_only > 0 ? "metadata_only_not_durable_terrain" : "ok"});
        return fence_id;
    }

    Result<std::unique_ptr<ChunkResidencyLease>> acquireResidencyLease(Plugin &owner, int x, int z) override
    {
        ENDSTONE_CHECK(std::this_thread::get_id() == server_thread, "Must be called on server thread");
        ENDSTONE_CHECK(!world_closing, "failed_world_closing");
        ENDSTONE_CHECK(cap_lease, "failed_unsupported");
        const auto it = storage.find({x, z});
        ENDSTONE_CHECK(it != storage.end() && it->second.has_terrain_payload, "chunk_not_generated");
        const auto id = next_id++;
        leases[id] = {&owner, x, z, 32768, true};
        return std::unique_ptr<ChunkResidencyLease>(std::make_unique<ReferenceLease>(this, id));
    }

    ChunkResidencyStats getResidencyStats() const override
    {
        ChunkResidencyStats stats{};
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

    void onWorldClosing() override
    {
        world_closing = true;
        auto closing = std::move(pending);
        pending.clear();
        for (auto &r : closing) {
            r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::FailedWorldClosing, ChunkLoadOrigin::Unknown, "world_closing"});
        }
        for (auto &[id, st] : leases) {
            (void)id;
            st.valid = false;
        }
    }

    void complete_pending_as_process()
    {
        auto work = std::move(pending);
        pending.clear();
        for (auto &r : work) {
            const auto key = std::make_pair(r.x, r.z);
            auto it = storage.find(key);
            if (it != storage.end() && it->second.has_terrain_payload) {
                r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::Completed, ChunkLoadOrigin::LoadedFromStorage, "ok"});
            } else if (it != storage.end() && it->second.has_metadata_only) {
                if (r.allow_generate) {
                    it->second.has_terrain_payload = true;
                    it->second.has_metadata_only = false;
                    r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::Completed, ChunkLoadOrigin::MetadataOnlyRegenerated,
                          "missing_terrain_regenerated"});
                } else {
                    r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::FailedStorageError, ChunkLoadOrigin::Unknown,
                          "metadata_only_no_terrain"});
                }
            } else if (r.allow_generate) {
                storage[key] = {true, false};
                r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::Completed, ChunkLoadOrigin::GeneratedFresh, "ok"});
            } else {
                r.cb({r.id, r.x, r.z, ChunkLifecycleStatus::FailedStorageError, ChunkLoadOrigin::Unknown,
                      "missing_and_generate_disabled"});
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
};

}  // namespace

int main() try {
    Plugin p1("plugin_a");
    Plugin p2("plugin_b");

    // 1. Server-thread affinity rejection
    {
        ReferenceLifecycle api;
        bool rejected_off_thread = false;
        std::thread worker([&] {
            auto r = api.requestChunk(p1, 0, 0, true, [](const ChunkRequestResult &) {});
            rejected_off_thread = !r.has_value();
        });
        worker.join();
        check(rejected_off_thread, "Off-thread requestChunk must be rejected");
    }

    // 2. Plugin ownership & automatic cancellation on disable
    {
        ReferenceLifecycle api;
        std::vector<ChunkLifecycleStatus> p1_statuses;
        std::vector<ChunkLifecycleStatus> p2_statuses;
        auto r1 = api.requestChunk(p1, 1, 1, true, [&](const ChunkRequestResult &res) { p1_statuses.push_back(res.status); });
        auto r2 = api.requestChunk(p2, 2, 2, true, [&](const ChunkRequestResult &res) { p2_statuses.push_back(res.status); });
        check(r1.has_value() && r2.has_value(), "Both plugin requests accepted");
        api.cancelAll(p1);
        check(p1_statuses.size() == 1 && p1_statuses[0] == ChunkLifecycleStatus::Cancelled, "p1 cancelled on disable");
        check(p2_statuses.empty(), "p2 unaffected by p1 disable");
        api.complete_pending_as_process();
        check(p2_statuses.size() == 1 && p2_statuses[0] == ChunkLifecycleStatus::Completed, "p2 completed normally");
    }

    // 3. Quota enforcement & unavailable dimension
    {
        ReferenceLifecycle api;
        api.max_pending_per_plugin = 1;
        check(api.requestChunk(p1, 0, 0, true, [](const ChunkRequestResult &) {}).has_value(), "First request fits quota");
        auto over = api.requestChunk(p1, 1, 0, true, [](const ChunkRequestResult &) {});
        check(!over.has_value() && over.error() == "failed_quota_exceeded", "Quota exceeded rejected");
        api.dimension_available = false;
        auto dim = api.requestChunk(p2, 0, 0, true, [](const ChunkRequestResult &) {});
        check(!dim.has_value() && dim.error() == "failed_dimension_unavailable", "Unavailable dimension rejected");
    }

    // 4. Fail-closed unsupported capabilities (never fake durability or origin)
    {
        ReferenceLifecycle api;
        api.cap_origin = false;
        api.cap_fence = false;
        api.cap_lease = false;
        check(!api.requestChunk(p1, 0, 0, true, [](const ChunkRequestResult &) {}).has_value(), "Unsupported origin fails closed");
        const std::pair<int, int> coords[] = {{0, 0}};
        check(!api.flushChunkSaveFence(p1, coords, [](const ChunkSaveReceipt &) {}).has_value(), "Unsupported fence fails closed");
        check(!api.acquireResidencyLease(p1, 0, 0).has_value(), "Unsupported lease fails closed");
    }

    // 5. Metadata-only (0x36) save receipt is NOT durable terrain persistence
    {
        ReferenceLifecycle api;
        api.storage[{-128, -128}] = {false, true};
        ChunkSaveReceipt receipt{};
        const std::pair<int, int> coords[] = {{-128, -128}};
        check(api.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { receipt = r; }).has_value(),
              "Fence accepted");
        check(receipt.terrain_payloads_written == 0 && receipt.metadata_only_records == 1 && !receipt.allTerrainDurable(),
              "Metadata-only record must fail allTerrainDurable()");
    }

    // 6. World close cancels pending work and invalidates leases
    {
        ReferenceLifecycle api;
        api.storage[{3, 3}] = {true, false};
        auto lease = api.acquireResidencyLease(p1, 3, 3);
        check(lease.has_value() && (*lease)->isValid(), "Lease acquired");
        ChunkLifecycleStatus status = ChunkLifecycleStatus::Queued;
        check(api.requestChunk(p1, 4, 4, true, [&](const ChunkRequestResult &r) { status = r.status; }).has_value(),
              "Pending request accepted");
        api.onWorldClosing();
        check(status == ChunkLifecycleStatus::FailedWorldClosing, "Pending request failed with FailedWorldClosing");
        check(!(*lease)->isValid(), "Lease invalidated on world close");
    }

    // 7. Residency lease RAII, idempotent release, pressure eviction & byte accounting
    {
        ReferenceLifecycle api;
        api.storage[{5, 5}] = {true, false};
        auto lease = api.acquireResidencyLease(p1, 5, 5);
        check(lease.has_value() && api.getResidencyStats().active_leases == 1 &&
                  api.getResidencyStats().exclusive_bytes == 32768 && api.getResidencyStats().shared_bytes == 65536,
              "Exclusive vs shared byte accounting");
        (*lease)->release();
        (*lease)->release();
        check(api.getResidencyStats().active_leases == 0 && api.getResidencyStats().exclusive_bytes == 0,
              "Idempotent release clears active lease and exclusive bytes");
        auto lease2 = api.acquireResidencyLease(p1, 5, 5);
        check(lease2.has_value(), "Second lease acquired");
        api.simulate_pressure_eviction();
        check(!(*lease2)->isValid() && api.getResidencyStats().pressure_evictions == 1,
              "Pressure eviction revokes lease and increments eviction counter");
    }

    // 8. Complete 7-step single-chunk acceptance flow across separate process reopen
    {
        std::map<std::pair<int, int>, StoredChunk> disk;
        {
            ReferenceLifecycle proc1;
            ChunkRequestResult gen{};
            check(proc1.requestChunk(p1, -128, -128, true, [&](const ChunkRequestResult &r) { gen = r; }).has_value(),
                  "Process 1 request accepted");
            proc1.complete_pending_as_process();
            check(gen.status == ChunkLifecycleStatus::Completed && gen.origin == ChunkLoadOrigin::GeneratedFresh,
                  "Process 1 reports GeneratedFresh");
            ChunkSaveReceipt save{};
            const std::pair<int, int> coords[] = {{-128, -128}};
            check(proc1.flushChunkSaveFence(p1, coords, [&](const ChunkSaveReceipt &r) { save = r; }).has_value(),
                  "Process 1 save fence accepted");
            check(save.allTerrainDurable(), "Process 1 confirms durable terrain payload");
            proc1.onWorldClosing();
            disk = proc1.storage;
        }
        {
            ReferenceLifecycle proc2;
            proc2.storage = disk;
            ChunkRequestResult reopen{};
            check(proc2.requestChunk(p1, -128, -128, false, [&](const ChunkRequestResult &r) { reopen = r; }).has_value(),
                  "Process 2 reopen request accepted");
            proc2.complete_pending_as_process();
            check(reopen.status == ChunkLifecycleStatus::Completed &&
                      reopen.origin == ChunkLoadOrigin::LoadedFromStorage,
                  "Process 2 proves LoadedFromStorage without regeneration");
        }
    }

    std::cout << "All 8 IChunkLifecycleApi contract tests passed.\n";
    return 0;
} catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
