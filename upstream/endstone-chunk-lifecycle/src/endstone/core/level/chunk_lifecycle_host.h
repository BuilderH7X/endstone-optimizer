// Copyright (c) 2024, The Endstone Project. (https://endstone.dev) All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

namespace endstone {
class Plugin;
}  // namespace endstone

namespace endstone::core {

/**
 * @brief Implementation-only host-lifecycle interface for chunk lifecycle coordinators.
 *
 * Mirrors Endstone's separation between public SDK headers under
 * `include/endstone/level/` and internal runtime headers under
 * `src/endstone/core/level/`. Plugins MUST NOT include or depend on this header.
 *
 * Invoked exclusively by Endstone's server and plugin lifecycle hooks so pending
 * callbacks are suppressed before plugin unloading and leases are invalidated
 * cleanly during world teardown.
 */
class IChunkLifecycleHost {
public:
    virtual ~IChunkLifecycleHost() = default;

    /**
     * @brief Notifies the coordinator that a plugin has been disabled.
     *
     * Cancels queued requests and queued save fences owned by @p owner,
     * invalidates all active leases held by @p owner, allows any already-running
     * storage writes to complete safely inside the engine, and guarantees that
     * ZERO callbacks execute into @p owner.
     */
    virtual void onPluginDisabled(Plugin &owner) = 0;

    /**
     * @brief Notifies the coordinator that the owning world/dimension is closing.
     *
     * Fails unstarted requests and unstarted save fences with
     * `ChunkLifecycleStatus::FailedWorldClosing` for still-enabled plugins,
     * allows already-running storage writes to finish safely during shutdown,
     * and invalidates all active leases. Disabled plugins receive ZERO callbacks.
     */
    virtual void onWorldClosing() = 0;
};

}  // namespace endstone::core
