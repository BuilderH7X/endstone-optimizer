#include "optimizer/AddonEngine.hpp"
#include "optimizer/BoundedFile.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <numeric>
#include <set>
#include <sstream>

namespace eo {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr std::size_t kMaxManifestBytes = 1024 * 1024;
constexpr std::array<std::string_view, 4> kPackDirs = {
    "behavior_packs",
    "development_behavior_packs",
    "resource_packs",
    "development_resource_packs",
};

bool is_symlink_or_reparse(const fs::path &p) {
    std::error_code ec;
    const auto st = fs::symlink_status(p, ec);
    return ec || fs::is_symlink(st);
}

std::string lowercase_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string make_slot_key(std::string_view addon_id, std::string_view category) {
    std::string k;
    k.reserve(addon_id.size() + 1 + category.size());
    k.append(addon_id);
    k.push_back('\x1f');
    k.append(category);
    return k;
}

std::size_t hash_packs(const std::vector<PackRecord> &packs) {
    std::size_t h = packs.size();
    auto mix = [&](std::size_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    };
    for (const auto &p : packs) {
        mix(std::hash<std::string>{}(p.folder));
        mix(std::hash<std::string>{}(p.uuid));
        mix(static_cast<std::size_t>(p.file_size));
        mix(static_cast<std::size_t>(p.last_write_ns));
        mix(static_cast<std::size_t>(p.active ? (*p.active ? 2 : 1) : 0));
    }
    return h;
}

double percentile_sorted(const std::vector<double> &sorted, double q) {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted[0];
    const double idx = q * static_cast<double>(sorted.size() - 1);
    const auto lo = static_cast<std::size_t>(std::floor(idx));
    const auto hi = static_cast<std::size_t>(std::ceil(idx));
    const double frac = idx - static_cast<double>(lo);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * frac;
}

std::optional<double> pearson_r(const std::vector<double> &xs, const std::vector<double> &ys) {
    if (xs.size() != ys.size() || xs.size() < 5) return std::nullopt;
    const double n = static_cast<double>(xs.size());
    const double mean_x = std::accumulate(xs.begin(), xs.end(), 0.0) / n;
    const double mean_y = std::accumulate(ys.begin(), ys.end(), 0.0) / n;
    double cov = 0.0, vx = 0.0, vy = 0.0;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const double dx = xs[i] - mean_x;
        const double dy = ys[i] - mean_y;
        cov += dx * dy;
        vx += dx * dx;
        vy += dy * dy;
    }
    if (vx <= 1e-12 || vy <= 1e-12) return std::nullopt;
    const double r = cov / std::sqrt(vx * vy);
    if (!std::isfinite(r)) return std::nullopt;
    return std::clamp(r, -1.0, 1.0);
}

std::set<std::pair<std::string, std::string>> read_active_world_packs(const fs::path &world_dir) {
    std::set<std::pair<std::string, std::string>> active;
    if (world_dir.empty()) return active;
    std::error_code ec;
    if (is_symlink_or_reparse(world_dir) || !fs::is_directory(world_dir, ec)) return active;
    for (const char *filename : {"world_behavior_packs.json", "world_resource_packs.json"}) {
        const auto p = world_dir / filename;
        if (is_symlink_or_reparse(p) || !fs::is_regular_file(p, ec)) continue;
        try {
            const auto doc = json::parse(read_bounded(p, kMaxManifestBytes), nullptr, false);
            if (!doc.is_array()) continue;
            for (const auto &row : doc) {
                if (!row.is_object()) continue;
                const auto id_it = row.find("pack_id");
                const auto ver_it = row.find("version");
                if (id_it == row.end() || !id_it->is_string() || ver_it == row.end() || !ver_it->is_array()) continue;
                std::string ver_key;
                bool ok = true;
                for (std::size_t i = 0; i < ver_it->size(); ++i) {
                    if (!(*ver_it)[i].is_number_integer()) { ok = false; break; }
                    if (i > 0) ver_key.push_back('.');
                    ver_key += std::to_string((*ver_it)[i].get<int>());
                }
                if (ok) active.emplace(lowercase_ascii(id_it->get<std::string>()), std::move(ver_key));
            }
        } catch (const std::exception &) {
            // Unreadable world pack list leaves active status unknown/unset safely.
        }
    }
    return active;
}

std::string version_key(const std::vector<int> &v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0) out.push_back('.');
        out += std::to_string(v[i]);
    }
    return out;
}

PackRecord parse_pack_manifest(const fs::path &folder,
                               const fs::path &manifest_path,
                               std::string_view pack_type,
                               std::uint64_t fsize,
                               std::int64_t mtime_ns) {
    PackRecord rec;
    rec.folder = folder.filename().string();
    rec.pack_type = std::string(pack_type);
    rec.file_size = fsize;
    rec.last_write_ns = mtime_ns;

    try {
        const auto doc = json::parse(read_bounded(manifest_path, kMaxManifestBytes), nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) {
            rec.error = "Invalid JSON manifest";
            return rec;
        }
        rec.format_version = doc.contains("format_version") && doc["format_version"].is_number_integer()
            ? doc["format_version"].get<int>() : 0;
        const auto hdr_it = doc.find("header");
        if (hdr_it == doc.end() || !hdr_it->is_object()) {
            rec.error = "Missing header object";
            return rec;
        }
        const auto &hdr = *hdr_it;
        if (hdr.contains("name") && hdr["name"].is_string()) rec.name = hdr["name"].get<std::string>().substr(0, 256);
        if (hdr.contains("uuid") && hdr["uuid"].is_string()) rec.uuid = lowercase_ascii(hdr["uuid"].get<std::string>().substr(0, 64));
        if (hdr.contains("version") && hdr["version"].is_array()) {
            for (const auto &part : hdr["version"]) {
                if (part.is_number_integer()) rec.version.push_back(part.get<int>());
            }
        }
        if (rec.uuid.empty() || rec.version.size() != 3) {
            rec.error = "Incomplete header UUID or version";
            return rec;
        }
        if (const auto mods = doc.find("modules"); mods != doc.end() && mods->is_array()) {
            for (const auto &m : *mods) {
                if (m.is_object() && m.value("type", std::string{}) == "script") {
                    rec.has_script_module = true;
                    break;
                }
            }
        }
        if (const auto deps = doc.find("dependencies"); deps != doc.end() && deps->is_array()) {
            const std::size_t cap = std::min<std::size_t>(deps->size(), 256);
            for (std::size_t i = 0; i < cap; ++i) {
                const auto &d = (*deps)[i];
                if (!d.is_object()) continue;
                PackDependency pd;
                if (d.contains("module_name") && d["module_name"].is_string()) {
                    pd.module_name = d["module_name"].get<std::string>().substr(0, 128);
                    if (d.contains("version") && d["version"].is_string())
                        pd.module_version = d["version"].get<std::string>().substr(0, 64);
                    rec.dependencies.push_back(std::move(pd));
                } else if (d.contains("uuid") && d["uuid"].is_string()) {
                    pd.uuid = lowercase_ascii(d["uuid"].get<std::string>().substr(0, 64));
                    if (d.contains("version") && d["version"].is_array()) {
                        for (const auto &part : d["version"]) {
                            if (part.is_number_integer()) pd.version.push_back(part.get<int>());
                        }
                    }
                    rec.dependencies.push_back(std::move(pd));
                }
            }
        }
        rec.manifest_valid = true;
    } catch (const std::exception &ex) {
        rec.error = ex.what();
    }
    return rec;
}

std::string severity_string(HotspotSeverity s) {
    return std::string(name(s));
}

} // namespace

std::string_view name(AddonStatus status) {
    switch (status) {
        case AddonStatus::Discovered: return "discovered";
        case AddonStatus::Installed: return "installed";
        case AddonStatus::Loaded: return "loaded";
        case AddonStatus::Enabled: return "enabled";
        case AddonStatus::FailedToLoad: return "failed_to_load";
        case AddonStatus::MissingDependency: return "missing_dependency";
        case AddonStatus::UnsupportedRuntime: return "unsupported_runtime";
        case AddonStatus::Unknown: return "unknown";
    }
    return "unknown";
}

std::string_view name(ProfilingMode mode) {
    switch (mode) {
        case ProfilingMode::Off: return "off";
        case ProfilingMode::Basic: return "basic";
        case ProfilingMode::Detailed: return "detailed";
        case ProfilingMode::Adaptive: return "adaptive";
    }
    return "off";
}

std::optional<ProfilingMode> parse_profiling_mode(std::string_view text) {
    if (text == "off") return ProfilingMode::Off;
    if (text == "basic") return ProfilingMode::Basic;
    if (text == "detailed") return ProfilingMode::Detailed;
    if (text == "adaptive") return ProfilingMode::Adaptive;
    return std::nullopt;
}

std::string_view name(AttributionScope scope) {
    switch (scope) {
        case AttributionScope::DirectMeasured: return "direct_measured";
        case AttributionScope::ObservedSchedulerPressure: return "observed_scheduler_pressure";
        case AttributionScope::ImportedProfileEvidence: return "imported_profile_evidence";
    }
    return "direct_measured";
}

std::string_view name(HotspotSeverity severity) {
    switch (severity) {
        case HotspotSeverity::Informational: return "informational";
        case HotspotSeverity::Low: return "low";
        case HotspotSeverity::Moderate: return "moderate";
        case HotspotSeverity::High: return "high";
        case HotspotSeverity::Critical: return "critical";
    }
    return "informational";
}

std::string_view name(PolicyMode mode) {
    switch (mode) {
        case PolicyMode::Disabled: return "disabled";
        case PolicyMode::MonitoringOnly: return "monitoring_only";
        case PolicyMode::RecommendationsOnly: return "recommendations_only";
        case PolicyMode::OptIn: return "opt_in";
        case PolicyMode::Enabled: return "enabled";
    }
    return "disabled";
}

std::optional<PolicyMode> parse_policy_mode(std::string_view text) {
    if (text == "disabled") return PolicyMode::Disabled;
    if (text == "monitoring_only") return PolicyMode::MonitoringOnly;
    if (text == "recommendations_only") return PolicyMode::RecommendationsOnly;
    if (text == "opt_in") return PolicyMode::OptIn;
    if (text == "enabled") return PolicyMode::Enabled;
    return std::nullopt;
}

MetadataCache::MetadataCache(std::size_t max_entries) : max_entries_(std::max<std::size_t>(1, max_entries)) {
    meta_stats_.capacity = max_entries_;
    dep_stats_.capacity = 1;
}

void MetadataCache::set_enabled(bool metadata_enabled, bool dependency_enabled) {
    std::lock_guard lock(mutex_);
    if (metadata_enabled_ && !metadata_enabled) {
        entries_.clear();
        insertion_order_.clear();
        ++meta_stats_.invalidations;
    }
    if (dependency_enabled_ && !dependency_enabled) {
        has_cached_audit_ = false;
        audit_cached_result_.clear();
        ++dep_stats_.invalidations;
    }
    metadata_enabled_ = metadata_enabled;
    dependency_enabled_ = dependency_enabled;
}

bool MetadataCache::metadata_enabled() const {
    std::lock_guard lock(mutex_);
    return metadata_enabled_;
}

bool MetadataCache::dependency_enabled() const {
    std::lock_guard lock(mutex_);
    return dependency_enabled_;
}

void MetadataCache::bump_generation() {
    std::lock_guard lock(mutex_);
    ++generation_;
    has_cached_audit_ = false;
    audit_cached_result_.clear();
    ++dep_stats_.invalidations;
}

void MetadataCache::clear() {
    std::lock_guard lock(mutex_);
    entries_.clear();
    insertion_order_.clear();
    has_cached_audit_ = false;
    audit_cached_result_.clear();
    ++generation_;
    ++meta_stats_.invalidations;
    ++dep_stats_.invalidations;
}

std::vector<PackRecord> MetadataCache::scan_packs(const fs::path &server_root,
                                                  const fs::path &world_dir,
                                                  std::size_t max_dirs) {
    std::vector<PackRecord> results;
    std::error_code ec;
    if (server_root.empty() || is_symlink_or_reparse(server_root) || !fs::is_directory(server_root, ec)) {
        return results;
    }
    const auto active = read_active_world_packs(world_dir);
    const bool has_world = !world_dir.empty();
    std::size_t seen = 0;

    for (const auto dir_name : kPackDirs) {
        const fs::path dir = server_root / dir_name;
        if (is_symlink_or_reparse(dir) || !fs::is_directory(dir, ec)) continue;
        const std::string_view pack_type = dir_name.find("behavior") != std::string_view::npos ? "behavior" : "resource";

        std::vector<fs::path> entries;
        for (const auto &it : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
            if (++seen > max_dirs) break;
            if (is_symlink_or_reparse(it.path()) || !it.is_directory(ec)) continue;
            entries.push_back(it.path());
        }
        std::sort(entries.begin(), entries.end());

        for (const auto &folder : entries) {
            const fs::path manifest = folder / "manifest.json";
            if (is_symlink_or_reparse(manifest) || !fs::is_regular_file(manifest, ec)) continue;
            const auto fsize = static_cast<std::uint64_t>(fs::file_size(manifest, ec));
            if (ec) continue;
            const auto ftime = fs::last_write_time(manifest, ec);
            if (ec) continue;
            const auto mtime_ns = static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(ftime.time_since_epoch()).count());
            const std::string key = manifest.lexically_normal().string();

            PackRecord rec;
            bool cache_hit = false;
            {
                std::lock_guard lock(mutex_);
                if (metadata_enabled_) {
                    const auto found = entries_.find(key);
                    if (found != entries_.end() &&
                        found->second.file_size == fsize &&
                        found->second.last_write_ns == mtime_ns) {
                        rec = found->second.record;
                        ++meta_stats_.hits;
                        cache_hit = true;
                    } else {
                        if (found != entries_.end()) ++meta_stats_.invalidations;
                        ++meta_stats_.misses;
                    }
                }
            }
            if (!cache_hit) {
                rec = parse_pack_manifest(folder, manifest, pack_type, fsize, mtime_ns);
                std::lock_guard lock(mutex_);
                if (metadata_enabled_) {
                    const bool exists = entries_.contains(key);
                    if (!exists && entries_.size() >= max_entries_ && !insertion_order_.empty()) {
                        entries_.erase(insertion_order_.front());
                        insertion_order_.pop_front();
                        ++meta_stats_.evictions;
                    }
                    entries_[key] = ManifestEntry{fsize, mtime_ns, rec};
                    if (!exists) insertion_order_.push_back(key);
                }
            }
            if (has_world && rec.manifest_valid) {
                rec.active = active.contains({rec.uuid, version_key(rec.version)});
            } else {
                rec.active.reset();
            }
            results.push_back(std::move(rec));
        }
        if (seen > max_dirs) break;
    }
    return results;
}

json MetadataCache::audit_cached(const std::vector<PluginSnapshot> &plugins,
                                 const std::vector<PackRecord> &packs,
                                 std::string_view server_api_version,
                                 std::string_view expected_script_api) {
    const std::size_t pack_hash = hash_packs(packs);
    {
        std::lock_guard lock(mutex_);
        if (dependency_enabled_ && has_cached_audit_ &&
            audit_cached_gen_ == generation_ &&
            audit_cached_pack_hash_ == pack_hash) {
            ++dep_stats_.hits;
            return audit_cached_result_;
        }
        if (dependency_enabled_) ++dep_stats_.misses;
    }
    auto result = audit_addon_inventory(plugins, packs, server_api_version, expected_script_api);
    {
        std::lock_guard lock(mutex_);
        if (dependency_enabled_) {
            audit_cached_result_ = result;
            audit_cached_gen_ = generation_;
            audit_cached_pack_hash_ = pack_hash;
            has_cached_audit_ = true;
        }
    }
    return result;
}

CacheStats MetadataCache::metadata_stats() const {
    std::lock_guard lock(mutex_);
    CacheStats s = meta_stats_;
    s.entry_count = entries_.size();
    s.generation = generation_;
    return s;
}

CacheStats MetadataCache::dependency_stats() const {
    std::lock_guard lock(mutex_);
    CacheStats s = dep_stats_;
    s.entry_count = has_cached_audit_ ? 1 : 0;
    s.generation = generation_;
    return s;
}

json audit_addon_inventory(const std::vector<PluginSnapshot> &plugins,
                           const std::vector<PackRecord> &packs,
                           std::string_view server_api_version,
                           std::string_view expected_script_api) {
    json plugin_list = json::array();
    json pack_list = json::array();
    json findings = json::array();
    bool inconclusive = false;
    bool has_issues = false;

    // 1. Endstone plugin inventory & dependency graph
    std::map<std::string, std::size_t> plugin_providers;
    std::map<std::string, std::vector<std::size_t>> plugin_name_counts;
    for (std::size_t i = 0; i < plugins.size(); ++i) {
        plugin_name_counts[plugins[i].name].push_back(i);
        plugin_providers.try_emplace(plugins[i].name, i);
        for (const auto &prov : plugins[i].provides) plugin_providers.try_emplace(prov, i);
    }
    for (const auto &[pname, idxs] : plugin_name_counts) {
        if (idxs.size() > 1) {
            has_issues = true;
            findings.push_back({{"category", "dependency"}, {"subject_type", "plugin"}, {"subject", pname},
                                {"issue", "duplicate_plugin_name"}, {"severity", "high"}});
        }
    }

    std::vector<std::vector<std::size_t>> plug_dependents(plugins.size());
    std::vector<std::size_t> plug_in_deg(plugins.size(), 0);
    for (std::size_t i = 0; i < plugins.size(); ++i) {
        const auto &p = plugins[i];
        AddonStatus status = p.enabled ? AddonStatus::Enabled : (p.loaded ? AddonStatus::Loaded : AddonStatus::FailedToLoad);
        if (!server_api_version.empty() && !p.api_version.empty() && p.api_version != server_api_version) {
            status = AddonStatus::UnsupportedRuntime;
            has_issues = true;
            findings.push_back({{"category", "compatibility"}, {"subject_type", "plugin"}, {"subject", p.name},
                                {"issue", "api_version_mismatch"}, {"declared", p.api_version},
                                {"server_api", server_api_version}, {"severity", "moderate"}});
        }
        for (const auto &dep : p.depend) {
            const auto found = plugin_providers.find(dep);
            if (found == plugin_providers.end()) {
                status = AddonStatus::MissingDependency;
                has_issues = true;
                findings.push_back({{"category", "dependency"}, {"subject_type", "plugin"}, {"subject", p.name},
                                    {"dependency", dep}, {"issue", "missing_dependency"}, {"severity", "high"}});
            } else {
                plug_dependents[found->second].push_back(i);
                ++plug_in_deg[i];
            }
        }
        for (const auto &sdep : p.soft_depend) {
            if (!plugin_providers.contains(sdep)) {
                findings.push_back({{"category", "dependency"}, {"subject_type", "plugin"}, {"subject", p.name},
                                    {"dependency", sdep}, {"issue", "missing_soft_dependency"}, {"severity", "informational"}});
            }
        }
        plugin_list.push_back({
            {"name", p.name},
            {"version", p.version},
            {"api_version", p.api_version},
            {"description", p.description},
            {"authors", p.authors},
            {"website", p.website},
            {"status", name(status)},
            {"enabled", p.enabled},
            {"loaded", p.loaded},
            {"depend", p.depend},
            {"soft_depend", p.soft_depend},
            {"provides", p.provides},
            {"command_count", p.command_count},
            {"permission_count", p.permission_count},
        });
    }

    std::vector<std::size_t> plug_ready;
    for (std::size_t i = 0; i < plug_in_deg.size(); ++i)
        if (plug_in_deg[i] == 0) plug_ready.push_back(i);
    for (std::size_t next = 0; next < plug_ready.size(); ++next)
        for (std::size_t dep_i : plug_dependents[plug_ready[next]])
            if (--plug_in_deg[dep_i] == 0) plug_ready.push_back(dep_i);
    for (std::size_t i = 0; i < plug_in_deg.size(); ++i) {
        if (plug_in_deg[i] != 0) {
            has_issues = true;
            findings.push_back({{"category", "dependency"}, {"subject_type", "plugin"}, {"subject", plugins[i].name},
                                {"issue", "cycle_or_depends_on_cycle"}, {"severity", "high"}});
        }
    }

    // 2. Bedrock pack inventory & dependency graph
    std::map<std::string, std::vector<std::size_t>> pack_providers;
    for (std::size_t i = 0; i < packs.size(); ++i) {
        if (!packs[i].manifest_valid) {
            inconclusive = true;
            has_issues = true;
            findings.push_back({{"category", "manifest"}, {"subject_type", "pack"}, {"subject", packs[i].folder},
                                {"issue", "invalid_manifest"}, {"detail", packs[i].error}, {"severity", "high"}});
            continue;
        }
        pack_providers[packs[i].uuid].push_back(i);
    }
    for (const auto &[uuid, idxs] : pack_providers) {
        if (idxs.size() > 1) {
            has_issues = true;
            findings.push_back({{"category", "dependency"}, {"subject_type", "pack"}, {"subject", uuid},
                                {"issue", "duplicate_uuid"}, {"severity", "high"}});
        }
    }
    std::vector<std::vector<std::size_t>> pack_dependents(packs.size());
    std::vector<std::size_t> pack_in_deg(packs.size(), 0);
    for (std::size_t i = 0; i < packs.size(); ++i) {
        const auto &pk = packs[i];
        AddonStatus status = pk.manifest_valid
            ? (pk.active ? (*pk.active ? AddonStatus::Enabled : AddonStatus::Installed) : AddonStatus::Discovered)
            : AddonStatus::FailedToLoad;
        if (pk.manifest_valid) {
            for (const auto &dep : pk.dependencies) {
                if (!dep.module_name.empty()) {
                    if (dep.module_name == "@minecraft/server" && !expected_script_api.empty() &&
                        !dep.module_version.empty() && dep.module_version != expected_script_api) {
                        status = AddonStatus::UnsupportedRuntime;
                        has_issues = true;
                        findings.push_back({{"category", "compatibility"}, {"subject_type", "pack"},
                                            {"subject", pk.uuid}, {"module", dep.module_name},
                                            {"declared", dep.module_version}, {"tested_baseline", expected_script_api},
                                            {"issue", "script_api_version_differs"}, {"severity", "moderate"}});
                    }
                    continue;
                }
                const auto found = pack_providers.find(dep.uuid);
                if (found == pack_providers.end() || found->second.size() != 1) {
                    status = AddonStatus::MissingDependency;
                    has_issues = true;
                    findings.push_back({{"category", "dependency"}, {"subject_type", "pack"}, {"subject", pk.uuid},
                                        {"dependency_uuid", dep.uuid},
                                        {"issue", found == pack_providers.end() ? "missing_dependency" : "ambiguous_dependency"},
                                        {"severity", "high"}});
                    continue;
                }
                const auto target = found->second.front();
                if (!dep.version.empty() && packs[target].version != dep.version) {
                    has_issues = true;
                    findings.push_back({{"category", "dependency"}, {"subject_type", "pack"}, {"subject", pk.uuid},
                                        {"dependency_uuid", dep.uuid}, {"required", dep.version},
                                        {"declared", packs[target].version}, {"issue", "declared_version_differs"},
                                        {"severity", "moderate"}});
                    continue;
                }
                pack_dependents[target].push_back(i);
                ++pack_in_deg[i];
            }
        }
        pack_list.push_back({
            {"folder", pk.folder},
            {"type", pk.pack_type},
            {"name", pk.name},
            {"uuid", pk.manifest_valid ? json(pk.uuid) : json(nullptr)},
            {"version", pk.manifest_valid ? json(pk.version) : json(nullptr)},
            {"format_version", pk.format_version},
            {"manifest_valid", pk.manifest_valid},
            {"active", pk.active ? json(*pk.active) : json(nullptr)},
            {"has_script_module", pk.has_script_module},
            {"status", name(status)},
            {"error", pk.error.empty() ? json(nullptr) : json(pk.error)},
        });
    }
    std::vector<std::size_t> pack_ready;
    for (std::size_t i = 0; i < pack_in_deg.size(); ++i)
        if (packs[i].manifest_valid && pack_in_deg[i] == 0) pack_ready.push_back(i);
    for (std::size_t next = 0; next < pack_ready.size(); ++next)
        for (std::size_t dep_i : pack_dependents[pack_ready[next]])
            if (--pack_in_deg[dep_i] == 0) pack_ready.push_back(dep_i);
    for (std::size_t i = 0; i < pack_in_deg.size(); ++i) {
        if (packs[i].manifest_valid && pack_in_deg[i] != 0) {
            has_issues = true;
            findings.push_back({{"category", "dependency"}, {"subject_type", "pack"}, {"subject", packs[i].uuid},
                                {"issue", "cycle_or_depends_on_cycle"}, {"severity", "high"}});
        }
    }

    const char *assessment = inconclusive ? "inconclusive"
        : (has_issues ? "issues_found" : "no_static_issues_found");
    return {
        {"schema_version", 1},
        {"compatibility_assessment", assessment},
        {"note", "Static metadata and dependency audit only; loading once does not prove full runtime compatibility."},
        {"plugins", std::move(plugin_list)},
        {"packs", std::move(pack_list)},
        {"findings", std::move(findings)},
    };
}

// ---------- AddonProfiler ----------

AddonProfiler::AddonProfiler(ProfilingMode mode, std::size_t max_history, double overhead_budget_us)
    : mode_(mode), overhead_budget_us_(overhead_budget_us), max_history_(std::clamp<std::size_t>(max_history, 1, 128)) {
    slots_.reserve(64);
    scratch_.reserve(kRingCapacity);
}

void AddonProfiler::set_mode(ProfilingMode mode) {
    mode_ = mode;
    if (mode != ProfilingMode::Adaptive) stride_ = 1;
}

void AddonProfiler::set_max_history(std::size_t max_history) {
    max_history_ = std::clamp<std::size_t>(max_history, 1, 128);
    while (history_.size() > max_history_) history_.pop_front();
}

void AddonProfiler::set_exclusions(const std::map<std::string, AddonOverride, std::less<>> &overrides) {
    excluded_addons_.clear();
    for (const auto &[id, ov] : overrides) {
        if (ov.exclude_from_profiling || !ov.profile_enabled) excluded_addons_.push_back(id);
    }
    std::sort(excluded_addons_.begin(), excluded_addons_.end());
}

bool AddonProfiler::is_excluded(std::string_view addon_id) const {
    return std::binary_search(excluded_addons_.begin(), excluded_addons_.end(), addon_id);
}

void AddonProfiler::reset_session(double uptime_s) {
    slots_.clear();
    slot_index_.clear();
    addon_cat_counts_.clear();
    scheduler_pressure_.clear();
    session_start_s_ = uptime_s;
    skipped_by_stride_ = 0;
    event_seq_ = 0;
    profiler_self_us_ = 0.0;
    pressure_streak_ = 0;
    recovery_streak_ = 0;
    stride_ = 1;
    ++session_id_;
}

AddonProfiler::Slot *AddonProfiler::find_or_create_slot(std::string_view addon_id,
                                                         std::string_view category,
                                                         AttributionScope scope) {
    const std::string key = make_slot_key(addon_id, category);
    if (const auto it = slot_index_.find(key); it != slot_index_.end()) {
        return &slots_[it->second];
    }
    std::string aid(addon_id);
    const bool new_addon = !addon_cat_counts_.contains(aid);
    if (new_addon && addon_cat_counts_.size() >= kMaxAddons) return nullptr;
    if (addon_cat_counts_[aid] >= kMaxCategoriesPerAddon) return nullptr;
    const std::size_t idx = slots_.size();
    Slot s;
    s.addon_id = aid;
    s.category = std::string(category);
    s.scope = scope;
    slots_.push_back(std::move(s));
    slot_index_.emplace(key, idx);
    ++addon_cat_counts_[aid];
    return &slots_[idx];
}

bool AddonProfiler::record(std::string_view addon_id,
                           std::string_view category,
                           double duration_us,
                           bool main_thread,
                           bool error,
                           AttributionScope scope) {
    if (mode_ == ProfilingMode::Off || !std::isfinite(duration_us) || duration_us < 0.0) return false;
    if (!excluded_addons_.empty() && is_excluded(addon_id)) return false;
    if (mode_ == ProfilingMode::Adaptive && stride_ > 1) {
        if ((event_seq_++ % stride_) != 0) {
            ++skipped_by_stride_;
            return false;
        }
    } else {
        ++event_seq_;
    }

    Slot *slot = find_or_create_slot(addon_id, category, scope);
    if (!slot) return false;

    ++slot->executions;
    if (error) ++slot->errors;
    slot->total_us += duration_us;
    if (duration_us > slot->max_us) slot->max_us = duration_us;
    if (main_thread) slot->main_thread_us += duration_us;
    else slot->background_us += duration_us;

    if (mode_ == ProfilingMode::Detailed || mode_ == ProfilingMode::Adaptive) {
        slot->samples[slot->next] = duration_us;
        slot->next = (slot->next + 1) % kRingCapacity;
        if (slot->count < kRingCapacity) ++slot->count;
        ++slot->sampled;
    }
    return true;
}

void AddonProfiler::record_scheduler_pressure(const std::vector<SchedulerPressureEntry> &entries) {
    if (mode_ == ProfilingMode::Off) return;
    scheduler_pressure_.clear();
    const std::size_t cap = std::min<std::size_t>(entries.size(), kMaxAddons);
    for (std::size_t i = 0; i < cap; ++i) {
        if (!excluded_addons_.empty() && is_excluded(entries[i].addon_id)) continue;
        scheduler_pressure_.push_back(entries[i]);
    }
}

void AddonProfiler::observe_pressure(double mspt, double slow_mspt_threshold, double profiler_self_us) {
    profiler_self_us_ = profiler_self_us;
    if (mode_ != ProfilingMode::Adaptive && !adaptive_backoff_) return;
    const bool high = mspt >= slow_mspt_threshold || profiler_self_us > overhead_budget_us_;
    if (high) {
        recovery_streak_ = 0;
        if (++pressure_streak_ >= 3 && stride_ < 4) {
            stride_ *= 2;
            pressure_streak_ = 0;
        }
    } else {
        pressure_streak_ = 0;
        if (++recovery_streak_ >= 5 && stride_ > 1) {
            stride_ /= 2;
            recovery_streak_ = 0;
        }
    }
}

ProfilerSnapshot AddonProfiler::snapshot(double current_uptime_s) const {
    ProfilerSnapshot snap;
    snap.session_id = session_id_;
    snap.mode = mode_;
    snap.duration_s = current_uptime_s >= session_start_s_ ? (current_uptime_s - session_start_s_) : 0.0;
    snap.sampling_stride = stride_;
    snap.skipped_by_stride = skipped_by_stride_;
    snap.profiler_self_us = profiler_self_us_;
    snap.scheduler_pressure = scheduler_pressure_;
    snap.summaries.reserve(slots_.size());

    for (const auto &s : slots_) {
        ProfileSummary out;
        out.addon_id = s.addon_id;
        out.category = s.category;
        out.scope = s.scope;
        out.executions = s.executions;
        out.sampled = s.sampled;
        out.errors = s.errors;
        out.total_us = s.total_us;
        out.mean_us = s.executions > 0 ? (s.total_us / static_cast<double>(s.executions)) : 0.0;
        out.max_us = s.max_us;
        out.main_thread_us = s.main_thread_us;
        out.background_us = s.background_us;
        out.frequency_hz = snap.duration_s > 0.0 ? (static_cast<double>(s.executions) / snap.duration_s) : 0.0;
        if (s.count > 0) {
            scratch_.assign(s.samples.begin(), s.samples.begin() + static_cast<std::ptrdiff_t>(s.count));
            std::sort(scratch_.begin(), scratch_.end());
            out.median_us = percentile_sorted(scratch_, 0.50);
            out.p95_us = percentile_sorted(scratch_, 0.95);
            out.p99_us = percentile_sorted(scratch_, 0.99);
            out.percentiles_available = true;
        }
        snap.summaries.push_back(std::move(out));
    }
    return snap;
}

void AddonProfiler::commit_history(double current_uptime_s) {
    if (history_.size() >= max_history_) history_.pop_front();
    history_.push_back(snapshot(current_uptime_s));
}

json profiler_snapshot_json(const ProfilerSnapshot &snap) {
    json summaries = json::array();
    for (const auto &s : snap.summaries) {
        summaries.push_back({
            {"addon_id", s.addon_id},
            {"category", s.category},
            {"attribution_scope", name(s.scope)},
            {"executions", s.executions},
            {"sampled", s.sampled},
            {"errors", s.errors},
            {"total_us", s.total_us},
            {"mean_us", s.mean_us},
            {"median_us", s.percentiles_available ? json(s.median_us) : json(nullptr)},
            {"p95_us", s.percentiles_available ? json(s.p95_us) : json(nullptr)},
            {"p99_us", s.percentiles_available ? json(s.p99_us) : json(nullptr)},
            {"max_us", s.max_us},
            {"main_thread_us", s.main_thread_us},
            {"background_us", s.background_us},
            {"frequency_hz", s.frequency_hz},
        });
    }
    json pressure = json::array();
    for (const auto &p : snap.scheduler_pressure) {
        pressure.push_back({
            {"addon_id", p.addon_id},
            {"attribution_scope", name(AttributionScope::ObservedSchedulerPressure)},
            {"sync_pending", p.sync_pending},
            {"async_pending", p.async_pending},
            {"cpu_time_us", nullptr}, // Never guessed from pending task counts.
        });
    }
    return {
        {"schema_version", 1},
        {"session_id", snap.session_id},
        {"mode", name(snap.mode)},
        {"duration_s", snap.duration_s},
        {"sampling_stride", snap.sampling_stride},
        {"skipped_by_stride", snap.skipped_by_stride},
        {"profiler_self_us", snap.profiler_self_us},
        {"summaries", std::move(summaries)},
        {"scheduler_pressure", std::move(pressure)},
    };
}

json compare_profile_sessions(const ProfilerSnapshot &before, const ProfilerSnapshot &after) {
    std::map<std::string, const ProfileSummary *> old_map;
    for (const auto &s : before.summaries) old_map.emplace(make_slot_key(s.addon_id, s.category), &s);
    json deltas = json::array();
    for (const auto &cur : after.summaries) {
        const auto it = old_map.find(make_slot_key(cur.addon_id, cur.category));
        if (it == old_map.end()) continue;
        const auto &prev = *it->second;
        const double mean_delta = cur.mean_us - prev.mean_us;
        const double pct = prev.mean_us > 0.0 ? (mean_delta / prev.mean_us) * 100.0 : 0.0;
        const bool regression = prev.executions >= 5 && cur.executions >= 5 &&
                                mean_delta >= 50.0 && pct >= 20.0;
        deltas.push_back({
            {"addon_id", cur.addon_id},
            {"category", cur.category},
            {"before_mean_us", prev.mean_us},
            {"after_mean_us", cur.mean_us},
            {"delta_us", mean_delta},
            {"delta_pct", pct},
            {"regression", regression},
        });
    }
    return {
        {"schema_version", 1},
        {"before_session", before.session_id},
        {"after_session", after.session_id},
        {"comparisons", std::move(deltas)},
    };
}

// ---------- Hotspot detection & correlation ----------

std::vector<HotspotFinding> detect_hotspots(const ProfilerSnapshot &snap, std::uint64_t min_samples) {
    std::vector<HotspotFinding> findings;
    for (const auto &s : snap.summaries) {
        if (s.executions < min_samples) continue; // Never flag isolated single samples.
        const bool is_optimizer = (s.addon_id == "EndstoneOptimizer" || s.addon_id == "optimizer");
        const double p95_or_max = s.percentiles_available ? s.p95_us : s.max_us;
        const double error_rate = s.executions > 0 ? (static_cast<double>(s.errors) / static_cast<double>(s.executions)) : 0.0;

        if (s.errors >= 3 && error_rate >= 0.05) {
            HotspotFinding f;
            f.finding_id = "errors:" + s.addon_id + ":" + s.category;
            f.addon_id = s.addon_id;
            f.category = s.category;
            f.measurement_period_s = snap.duration_s;
            f.severity = error_rate >= 0.25 ? HotspotSeverity::High : HotspotSeverity::Moderate;
            f.confidence = "high (direct observed errors)";
            f.attribution_scope = s.scope;
            f.metrics = {{"executions", s.executions}, {"errors", s.errors}, {"error_rate", error_rate}};
            f.explanation = "Repeated failures observed in the measured boundary.";
            f.reproduction_hint = "Inspect server console logs during the same measurement window.";
            f.suggested_next_step = is_optimizer
                ? "Review Optimizer configuration and diagnostic logs."
                : "Report the error trace to the add-on maintainer; Optimizer will not modify or disable it.";
            f.optimizer_can_safely_change = false;
            findings.push_back(std::move(f));
        }

        HotspotSeverity sev = HotspotSeverity::Informational;
        if (p95_or_max >= 20000.0 || s.mean_us >= 10000.0) sev = HotspotSeverity::Critical;
        else if (p95_or_max >= 8000.0 || s.mean_us >= 4000.0) sev = HotspotSeverity::High;
        else if (p95_or_max >= 2000.0 || s.mean_us >= 1000.0) sev = HotspotSeverity::Moderate;
        else if (p95_or_max >= 500.0 || s.mean_us >= 250.0) sev = HotspotSeverity::Low;

        if (sev != HotspotSeverity::Informational) {
            HotspotFinding f;
            f.finding_id = "latency:" + s.addon_id + ":" + s.category;
            f.addon_id = s.addon_id;
            f.category = s.category;
            f.measurement_period_s = snap.duration_s;
            f.severity = sev;
            f.confidence = s.executions >= 20 ? "high (multi-sample boundary)" : "moderate (limited samples)";
            f.attribution_scope = s.scope;
            f.metrics = {{"executions", s.executions}, {"total_us", s.total_us}, {"mean_us", s.mean_us},
                         {"p95_us", s.percentiles_available ? json(s.p95_us) : json(nullptr)}, {"max_us", s.max_us}};
            f.explanation = "Repeated boundary execution duration exceeded the latency tier threshold.";
            f.reproduction_hint = "Repeat the workload with profiling in detailed mode to compare median and P95.";
            f.suggested_next_step = is_optimizer
                ? "Lower sampling frequency or disable optional diagnostic features in config.json."
                : "Capture a local Script/Spark profile and share findings with the add-on author.";
            f.optimizer_can_safely_change = false;
            findings.push_back(std::move(f));
        }
    }

    for (const auto &p : snap.scheduler_pressure) {
        const auto total_pending = p.sync_pending + p.async_pending;
        if (total_pending >= 10) {
            HotspotFinding f;
            f.finding_id = "scheduler-pressure:" + p.addon_id;
            f.addon_id = p.addon_id;
            f.category = "pending_scheduler_tasks";
            f.measurement_period_s = snap.duration_s;
            f.severity = total_pending >= 50 ? HotspotSeverity::Moderate : HotspotSeverity::Low;
            f.confidence = "observational (queue count only, not CPU time)";
            f.attribution_scope = AttributionScope::ObservedSchedulerPressure;
            f.metrics = {{"sync_pending", p.sync_pending}, {"async_pending", p.async_pending}};
            f.explanation = "High count of queued/repeating scheduler tasks owned by this plugin (does not prove high CPU usage).";
            f.reproduction_hint = "Check task queue count again during steady gameplay and after idle recovery.";
            f.suggested_next_step = "Confirm task necessity with a local CPU profile before making configuration changes.";
            f.optimizer_can_safely_change = false;
            findings.push_back(std::move(f));
        }
    }

    std::sort(findings.begin(), findings.end(), [](const HotspotFinding &a, const HotspotFinding &b) {
        if (a.severity != b.severity) return static_cast<int>(a.severity) > static_cast<int>(b.severity);
        const double at = a.metrics.value("total_us", 0.0);
        const double bt = b.metrics.value("total_us", 0.0);
        if (at != bt) return at > bt;
        return a.finding_id < b.finding_id;
    });
    return findings;
}

json hotspots_json(const std::vector<HotspotFinding> &findings) {
    json out = json::array();
    for (const auto &f : findings) {
        out.push_back({
            {"finding_id", f.finding_id},
            {"addon_id", f.addon_id},
            {"category", f.category},
            {"measurement_period_s", f.measurement_period_s},
            {"metrics", f.metrics},
            {"severity", severity_string(f.severity)},
            {"confidence", f.confidence},
            {"attribution_scope", name(f.attribution_scope)},
            {"explanation", f.explanation},
            {"reproduction_hint", f.reproduction_hint},
            {"suggested_next_step", f.suggested_next_step},
            {"optimizer_can_safely_change", f.optimizer_can_safely_change},
        });
    }
    return out;
}

json correlate_workloads(const std::vector<CorrelationPoint> &points) {
    std::vector<double> ax_mspt, y_mspt;
    std::vector<double> ax_tps, y_tps;
    std::vector<double> ax_players, y_players;
    std::vector<double> ax_cpu, y_cpu;
    std::vector<double> ax_mem, y_mem;

    for (const auto &p : points) {
        if (p.mspt) { ax_mspt.push_back(p.addon_total_us); y_mspt.push_back(*p.mspt); }
        if (p.tps) { ax_tps.push_back(p.addon_total_us); y_tps.push_back(*p.tps); }
        ax_players.push_back(p.addon_total_us);
        y_players.push_back(p.players);
        if (p.cpu_pct_one_core) { ax_cpu.push_back(p.addon_total_us); y_cpu.push_back(*p.cpu_pct_one_core); }
        if (p.resident_bytes) { ax_mem.push_back(p.addon_total_us); y_mem.push_back(*p.resident_bytes); }
    }

    auto maybe = [](const std::optional<double> &r) -> json { return r ? json(*r) : json(nullptr); };
    return {
        {"schema_version", 1},
        {"windows", points.size()},
        {"interpretation", "correlated_requires_investigation"},
        {"proves_causation", false},
        {"pearson_r", {
            {"mspt", maybe(pearson_r(ax_mspt, y_mspt))},
            {"tps", maybe(pearson_r(ax_tps, y_tps))},
            {"players", maybe(pearson_r(ax_players, y_players))},
            {"cpu_pct_one_core", maybe(pearson_r(ax_cpu, y_cpu))},
            {"resident_bytes", maybe(pearson_r(ax_mem, y_mem))},
        }},
    };
}

// ---------- OptimizationPolicyEngine ----------

OptimizationPolicyEngine::OptimizationPolicyEngine() {
    entries_ = {
        {"addon-metadata-cache",
         "Bounded cache of immutable pack manifest metadata keyed by (path, size, mtime).",
         "Any supported Windows/Linux filesystem",
         "safe_optimizer_owned",
         "Set addon_engine.metadata_cache=false and reload; cache clears immediately.",
         PolicyMode::Enabled, "enabled_active", true, true},
        {"dependency-graph-cache",
         "Caches static plugin/pack dependency audits until lifecycle generation or pack hash changes.",
         "Any supported Endstone 0.11.x runtime",
         "safe_optimizer_owned",
         "Set addon_engine.dependency_cache=false and reload; cache clears immediately.",
         PolicyMode::Enabled, "enabled_active", true, true},
        {"zero-alloc-profiler-aggregation",
         "Uses fixed-capacity circular buffers and a reusable scratch vector for percentile computation.",
         "Any supported Endstone 0.11.x runtime",
         "safe_optimizer_owned",
         "Set addon_engine.profiling_mode=\"basic\" or \"off\" to bypass sample buffers.",
         PolicyMode::Enabled, "enabled_active", true, true},
        {"adaptive-profiler-backoff",
         "Increases profiler sampling stride (1x->2x->4x) when MSPT or profiler self-overhead spikes.",
         "Any supported Endstone 0.11.x runtime",
         "safe_optimizer_owned",
         "Set addon_engine.adaptive_backoff=false or profiling_mode=\"basic\" to lock stride at 1x.",
         PolicyMode::OptIn, "opt_in_inactive", false, true},
    };
}

void OptimizationPolicyEngine::apply_config(const AddonEngineConfig &cfg) {
    overrides_ = cfg.overrides;
    set_policy_mode("addon-metadata-cache", cfg.enabled && cfg.metadata_cache ? PolicyMode::Enabled : PolicyMode::Disabled);
    set_runtime_active("addon-metadata-cache", cfg.enabled && cfg.metadata_cache,
                       cfg.enabled && cfg.metadata_cache ? "enabled_active" : "disabled_rolled_back");

    set_policy_mode("dependency-graph-cache", cfg.enabled && cfg.dependency_cache ? PolicyMode::Enabled : PolicyMode::Disabled);
    set_runtime_active("dependency-graph-cache", cfg.enabled && cfg.dependency_cache,
                       cfg.enabled && cfg.dependency_cache ? "enabled_active" : "disabled_rolled_back");

    const bool prof_on = cfg.enabled && cfg.profiling_mode != ProfilingMode::Off;
    set_policy_mode("zero-alloc-profiler-aggregation", prof_on ? PolicyMode::Enabled : PolicyMode::MonitoringOnly);
    set_runtime_active("zero-alloc-profiler-aggregation", prof_on,
                       prof_on ? "enabled_active" : "monitoring_idle");

    const bool adapt_on = cfg.enabled && (cfg.adaptive_backoff || cfg.profiling_mode == ProfilingMode::Adaptive);
    set_policy_mode("adaptive-profiler-backoff", adapt_on ? PolicyMode::Enabled : PolicyMode::OptIn);
    set_runtime_active("adaptive-profiler-backoff", adapt_on,
                       adapt_on ? "enabled_active" : "opt_in_inactive");
}

void OptimizationPolicyEngine::register_policy(OptimizationPolicyEntry entry) {
    for (auto &e : entries_) {
        if (e.id == entry.id) {
            e = std::move(entry);
            return;
        }
    }
    entries_.push_back(std::move(entry));
}

void OptimizationPolicyEngine::set_runtime_active(std::string_view id, bool active, std::string_view runtime_state) {
    for (auto &e : entries_) {
        if (e.id == id) {
            e.active = active;
            e.runtime_state = std::string(runtime_state);
            return;
        }
    }
}

bool OptimizationPolicyEngine::set_policy_mode(std::string_view id, PolicyMode mode) {
    for (auto &e : entries_) {
        if (e.id == id) {
            e.configured_mode = mode;
            return true;
        }
    }
    return false;
}

std::optional<PolicyMode> OptimizationPolicyEngine::policy_mode(std::string_view id) const {
    for (const auto &e : entries_) {
        if (e.id == id) return e.configured_mode;
    }
    return std::nullopt;
}

json OptimizationPolicyEngine::status_json(const std::vector<PluginSnapshot> &loaded_plugins) const {
    std::set<std::string> loaded_names;
    for (const auto &p : loaded_plugins) loaded_names.insert(p.name);

    json list = json::array();
    for (const auto &e : entries_) {
        list.push_back({
            {"id", e.id},
            {"description", e.description},
            {"runtime_requirements", e.runtime_requirements},
            {"safety_level", e.safety_level},
            {"rollback_instructions", e.rollback_instructions},
            {"configured_mode", name(e.configured_mode)},
            {"runtime_state", e.runtime_state},
            {"active", e.active},
            {"validated", e.validated},
        });
    }
    json ov_json = json::array();
    for (const auto &[id, ov] : overrides_) {
        const bool is_loaded = loaded_names.contains(id);
        ov_json.push_back({
            {"addon_id", id},
            {"profile_enabled", ov.profile_enabled},
            {"exclude_from_profiling", ov.exclude_from_profiling},
            {"policy_mode", ov.policy_mode ? json(name(*ov.policy_mode)) : json(nullptr)},
            {"state", is_loaded ? "active_override" : "inactive_override"},
        });
    }
    return {
        {"schema_version", 1},
        {"policies", std::move(list)},
        {"overrides", std::move(ov_json)},
    };
}

// ---------- AddonEngine coordinator ----------

AddonEngine::AddonEngine() : cache_(512), profiler_(ProfilingMode::Basic, 32, 500.0) {
    apply_config(config_);
}

void AddonEngine::apply_config(const AddonEngineConfig &cfg) {
    std::lock_guard lock(mutex_);
    config_ = cfg;
    cache_.set_enabled(cfg.enabled && cfg.metadata_cache, cfg.enabled && cfg.dependency_cache);
    profiler_.set_mode(cfg.enabled ? cfg.profiling_mode : ProfilingMode::Off);
    profiler_.set_adaptive_backoff(cfg.enabled && cfg.adaptive_backoff);
    profiler_.set_overhead_budget_us(cfg.overhead_budget_us);
    profiler_.set_max_history(cfg.max_history_snapshots);
    profiler_.set_exclusions(cfg.overrides);
    policies_.apply_config(cfg);
}

void AddonEngine::on_plugin_lifecycle_change() {
    cache_.bump_generation();
}

void AddonEngine::update_plugins(std::vector<PluginSnapshot> plugins) {
    std::lock_guard lock(mutex_);
    plugins_ = std::move(plugins);
    cache_.bump_generation();
}

void AddonEngine::clear_caches() {
    cache_.clear();
}

void AddonEngine::record_correlation_point(const CorrelationPoint &point) {
    std::lock_guard lock(mutex_);
    if (correlation_points_.size() >= kMaxCorrelationPoints) correlation_points_.pop_front();
    correlation_points_.push_back(point);
}

json AddonEngine::audit_current(std::string_view server_api_version,
                                const fs::path &server_root,
                                const fs::path &world_dir) {
    std::vector<PluginSnapshot> plugins_copy;
    {
        std::lock_guard lock(mutex_);
        plugins_copy = plugins_;
    }
    std::vector<PackRecord> packs;
    if (!server_root.empty()) {
        packs = cache_.scan_packs(server_root, world_dir);
        std::lock_guard lock(mutex_);
        last_packs_ = packs;
    } else {
        std::lock_guard lock(mutex_);
        packs = last_packs_;
    }
    return cache_.audit_cached(plugins_copy, packs, server_api_version);
}

json AddonEngine::summary_json(double current_uptime_s, std::string_view server_api_version) const {
    std::lock_guard lock(mutex_);
    const auto snap = profiler_.snapshot(current_uptime_s);
    const auto hotspots = detect_hotspots(snap);
    std::vector<CorrelationPoint> pts(correlation_points_.begin(), correlation_points_.end());
    const auto meta = cache_.metadata_stats();
    const auto dep = cache_.dependency_stats();
    return {
        {"schema_version", 1},
        {"enabled", config_.enabled},
        {"server_api_version", server_api_version},
        {"profiler", profiler_snapshot_json(snap)},
        {"hotspots", hotspots_json(hotspots)},
        {"correlation", correlate_workloads(pts)},
        {"policies", policies_.status_json(plugins_)},
        {"caches", {
            {"metadata", {{"hits", meta.hits}, {"misses", meta.misses}, {"invalidations", meta.invalidations},
                          {"evictions", meta.evictions}, {"entries", meta.entry_count}, {"capacity", meta.capacity}}},
            {"dependency", {{"hits", dep.hits}, {"misses", dep.misses}, {"invalidations", dep.invalidations},
                            {"entries", dep.entry_count}, {"generation", dep.generation}}},
        }},
        {"history_snapshots", profiler_.history().size()},
        {"plugin_count", plugins_.size()},
        {"pack_count", last_packs_.size()},
    };
}

void AddonEngine::reset() {
    std::lock_guard lock(mutex_);
    cache_.clear();
    profiler_.reset_session(0.0);
    correlation_points_.clear();
    plugins_.clear();
    last_packs_.clear();
}

} // namespace eo
