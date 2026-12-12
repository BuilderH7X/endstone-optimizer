#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <span>
#include <string>
#include <string_view>

#include <endstone/event/chunk/chunk_load_event.h>
#include <endstone/event/chunk/chunk_unload_event.h>
#include <endstone/event/server/server_load_event.h>
#include <endstone/level/dimension.h>
#include <endstone/level/level.h>
#include <endstone/plugin/plugin.h>

namespace {
using Kind = endstone::Dimension::Type;

class DimensionSdkProbe : public endstone::Plugin {
public:
    void onEnable() override {
        registerEvent(&DimensionSdkProbe::onLoad, *this);
        registerEvent(&DimensionSdkProbe::onChunkLoad, *this);
        registerEvent(&DimensionSdkProbe::onChunkUnload, *this);
    }

    bool onCommand(endstone::CommandSender &sender, const endstone::Command &,
                   const std::vector<std::string> &args) override {
        if (args.size() == 1 && args[0] == "actors") return probeActors(sender);
        if (args.size() != 1 || (args[0] != "stone" && args[0] != "glass" && args[0] != "ready")) return false;
        try {
            const auto *level = getServer().getLevel();
            auto *dimension = level ? level->getDimension("overworld") : nullptr;
            if (!dimension) return false;
            using Clock = std::chrono::steady_clock;
            const auto capture_start = Clock::now();
            {
                const auto chunks = dimension->getLoadedChunks();
                if (!std::ranges::any_of(chunks, [](const auto &chunk) {
                        return chunk->getX() == 0 && chunk->getZ() == 0;
                    })) {
                    sender.sendMessage("EO_CHUNK_SDK not_ready");
                    return true;
                }
            }
            if (args[0] == "ready") {
                sender.sendMessage("EO_CHUNK_SDK ready");
                return true;
            }
            std::array<std::string, 256> snapshot;
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    const auto block = dimension->getBlockAt(x, 105, z);
                    if (!block) return false;
                    snapshot[x * 16 + z] = block->getType();
                }
            }
            const auto capture_end = Clock::now();
            const auto expected = "minecraft:" + args[0];
            const auto count = [&expected](std::span<const std::string> blocks) {
                return std::ranges::count(blocks, expected);
            };
            const auto serial = count(snapshot);
            const auto serial_end = Clock::now();

            const std::span<const std::string> blocks(snapshot);
            const auto start = Clock::now();
            // Threads see only copied strings. The command remains on the owner thread.
            auto first = std::async(std::launch::async, count, blocks.first(86));
            auto second = std::async(std::launch::async, count, blocks.subspan(86, 85));
            const auto local = count(blocks.last(85));
            const auto combined = local + first.get() + second.get();
            const auto end = Clock::now();
            const auto us = [](auto elapsed) {
                return std::chrono::duration<double, std::micro>(elapsed).count();
            };
            sender.sendMessage("EO_CHUNK_SDK {} serial {} combined {} capture_us {:.2f} serial_us {:.2f} dispatch_join_us {:.2f}",
                               args[0], serial, combined, us(capture_end - capture_start), us(serial_end - capture_end),
                               us(end - start));
            return true;
        } catch (const std::exception &) {
            sender.sendMessage("EO_CHUNK_SDK failed");
            return true;
        }
    }

private:
    bool probeActors(endstone::CommandSender &sender) const {
        const auto *level = getServer().getLevel();
        if (!level || !getServer().isPrimaryThread()) return false;
        const auto actors = level->getActors();
        const auto again = level->getActors();
        const bool ordered = std::ranges::equal(actors, again);
        constexpr int scans = 200;
        std::size_t visits = 0;
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < scans; ++i) visits += level->getActors().size();
        const std::chrono::duration<double, std::micro> duration = std::chrono::steady_clock::now() - begin;
        sender.sendMessage("EO_ACTOR_SCAN actors {} capacity {} scans {} visits {} ordered {} us {:.2f}",
                           actors.size(), actors.capacity(), scans, visits, ordered, duration.count());
        return true;
    }

    void observeChunk(endstone::ChunkEvent &event, const char *operation) {
        const auto &chunk = event.getChunk();
        if (chunk.getX() != 64 || chunk.getZ() != 64 ||
            chunk.getDimension().getType() != Kind::Overworld) return;
        getLogger().info("EO_CHUNK_EVENT v1 {} 64 64 owner {}", operation, getServer().isPrimaryThread());
    }

    void onChunkLoad(endstone::ChunkLoadEvent &event) { observeChunk(event, "load"); }
    void onChunkUnload(endstone::ChunkUnloadEvent &event) { observeChunk(event, "unload"); }

    void onLoad(endstone::ServerLoadEvent &) {
        const auto *level = getServer().getLevel();
        constexpr std::array names{"overworld", "nether", "the_end"};
        constexpr std::array types{Kind::Overworld, Kind::Nether, Kind::TheEnd};
        std::array<endstone::Dimension *, names.size()> expected{};
        if (!level || level->getDimension("eobench_missing")) {
            getLogger().error("EO_DIMENSION_SDK unavailable");
            return;
        }
        for (std::size_t i = 0; i < names.size(); ++i) {
            expected[i] = level->getDimension(names[i]);
            if (!expected[i] || expected[i]->getType() != types[i]) {
                getLogger().error("EO_DIMENSION_SDK unavailable");
                return;
            }
        }

        constexpr int iterations = 4000;
        unsigned mismatches = 0;
        for (int iteration = 0; iteration < iterations; ++iteration) {
            for (std::size_t i = 0; i < names.size(); ++i) {
                mismatches += level->getDimension(names[i]) != expected[i];
            }
        }
        getLogger().info("EO_DIMENSION_SDK lookups {} mismatches {}", iterations * names.size(), mismatches);
    }
};
} // namespace

ENDSTONE_PLUGIN("dimension_sdk_probe", "0.1.0", DimensionSdkProbe)
{
    description = "Isolated test of public SDK dimension and chunk access";
    command("eochunkprobe").description("Check a seeded test chunk").usages("/eochunkprobe <material: string>")
        .permissions("eochunkprobe.run");
    permission("eochunkprobe.run").default_(endstone::PermissionDefault::Operator);
}
