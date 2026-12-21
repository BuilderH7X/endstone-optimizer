#include <algorithm>
#include <array>
#include <dlfcn.h>
#include <string>

#include <endstone/plugin/plugin.h>

namespace {
class AllocatorSdkProbe : public endstone::Plugin {
public:
    bool onCommand(endstone::CommandSender &sender, const endstone::Command &,
                   const std::vector<std::string> &args) override {
        if (!args.empty()) return false;
        using ReadStats = char *(*)(std::size_t, char *);
        const auto read_stats = reinterpret_cast<ReadStats>(dlsym(RTLD_DEFAULT, "mi_stats_get_json"));
        std::array<char, 65536> buffer{};
        if (!read_stats || read_stats(buffer.size(), buffer.data()) != buffer.data()) {
            sender.sendMessage("EO_ALLOCATOR unavailable");
            return true;
        }
        auto report = std::string(buffer.data());
        std::erase(report, '\n');
        sender.sendMessage("EO_ALLOCATOR " + report);
        return true;
    }
};
}

ENDSTONE_PLUGIN("allocator_sdk_probe", "0.1.0", AllocatorSdkProbe)
{
    description = "Read-only mimalloc counters for isolated benchmark servers";
    command("eomallocprobe").description("Read the active fixture allocator").permissions("eomallocprobe.run");
    permission("eomallocprobe.run").default_(endstone::PermissionDefault::Operator);
}
