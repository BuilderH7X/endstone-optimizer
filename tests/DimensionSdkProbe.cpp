#include <array>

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
    }

private:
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
    description = "Isolated test of public SDK dimension lookups";
}
