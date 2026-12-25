#include "optimizer/WorkloadGovernor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numeric>
#include <unordered_set>

namespace eo {
using nlohmann::json;

namespace {

constexpr std::array<std::string_view, 10> kAnimals = {
    "minecraft:cow", "minecraft:sheep", "minecraft:pig", "minecraft:chicken", "minecraft:horse",
    "minecraft:donkey", "minecraft:mule", "minecraft:wolf", "minecraft:cat", "minecraft:rabbit",
};
constexpr std::array<std::string_view, 10> kAnimalsMore = {
    "minecraft:fox", "minecraft:bee", "minecraft:axolotl", "minecraft:goat", "minecraft:frog",
    "minecraft:turtle", "minecraft:panda", "minecraft:llama", "minecraft:camel", "minecraft:sniffer",
};
constexpr std::array<std::string_view, 12> kMonsters = {
    "minecraft:zombie", "minecraft:skeleton", "minecraft:creeper", "minecraft:spider",
    "minecraft:cave_spider", "minecraft:enderman", "minecraft:witch", "minecraft:slime",
    "minecraft:magma_cube", "minecraft:blaze", "minecraft:ghast", "minecraft:drowned",
};
constexpr std::array<std::string_view, 8> kMonstersMore = {
    "minecraft:husk", "minecraft:stray", "minecraft:pillager", "minecraft:vindicator",
    "minecraft:evoker", "minecraft:piglin", "minecraft:wither_skeleton", "minecraft:warden",
};
constexpr std::array<std::string_view, 8> kProjectiles = {
    "minecraft:arrow", "minecraft:snowball", "minecraft:egg", "minecraft:ender_pearl",
    "minecraft:fireball", "minecraft:small_fireball", "minecraft:thrown_trident", "minecraft:splash_potion",
};
constexpr std::array<std::string_view, 4> kVehicles = {
    "minecraft:boat", "minecraft:chest_boat", "minecraft:minecart", "minecraft:hopper_minecart",
};

template <std::size_t N>
bool contains(const std::array<std::string_view, N> &list, std::string_view needle) {
    return std::find(list.begin(), list.end(), needle) != list.end();
}

std::optional<double> pearson_r(const std::vector<double> &xs, const std::vector<double> &ys) {
    if (xs.size() != ys.size() || xs.size() < 5) return std::nullopt;
    const double n = static_cast<double>(xs.size());
    const double mx = std::accumulate(xs.begin(), xs.end(), 0.0) / n;
    const double my = std::accumulate(ys.begin(), ys.end(), 0.0) / n;
    double cov = 0.0, vx = 0.0, vy = 0.0;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const double dx = xs[i] - mx;
        const double dy = ys[i] - my;
        cov += dx * dy;
        vx += dx * dx;
        vy += dy * dy;
    }
    if (vx <= 1e-12 || vy <= 1e-12) return std::nullopt;
    const double r = cov / std::sqrt(vx * vy);
    if (!std::isfinite(r)) return std::nullopt;
    return std::clamp(r, -1.0, 1.0);
}

std::string make_hotspot_id(const RegionKey &rk) {
    return std::format("{}:{}:{}", rk.dimension, rk.rx, rk.rz);
}

} // namespace

std::string_view name(EntityCategory cat) {
    switch (cat) {
        case EntityCategory::Player: return "player";
        case EntityCategory::Animal: return "animal";
        case EntityCategory::Monster: return "monster";
        case EntityCategory::Villager: return "villager";
        case EntityCategory::MobOther: return "mob_other";
        case EntityCategory::Item: return "item";
        case EntityCategory::Projectile: return "projectile";
        case EntityCategory::Vehicle: return "vehicle";
        case EntityCategory::Custom: return "custom";
        case EntityCategory::Other: return "other";
    }
    return "other";
}

std::string_view name(ClassificationSource src) {
    switch (src) {
        case ClassificationSource::EndstoneSdk: return "endstone_sdk";
        case ClassificationSource::MetadataInferred: return "metadata_inferred";
        case ClassificationSource::CustomNamespace: return "custom_namespace";
    }
    return "metadata_inferred";
}

std::string_view name(GovernorMode mode) {
    switch (mode) {
        case GovernorMode::Disabled: return "disabled";
        case GovernorMode::Monitoring: return "monitoring";
        case GovernorMode::Advisory: return "advisory";
        case GovernorMode::Adaptive: return "adaptive";
    }
    return "monitoring";
}

std::optional<GovernorMode> parse_governor_mode(std::string_view text) {
    if (text == "disabled") return GovernorMode::Disabled;
    if (text == "monitoring") return GovernorMode::Monitoring;
    if (text == "advisory") return GovernorMode::Advisory;
    if (text == "adaptive") return GovernorMode::Adaptive;
    return std::nullopt;
}

std::string_view name(IncidentState state) {
    switch (state) {
        case IncidentState::Detected: return "detected";
        case IncidentState::Active: return "active";
        case IncidentState::Recovering: return "recovering";
        case IncidentState::Resolved: return "resolved";
        case IncidentState::Dismissed: return "dismissed";
    }
    return "detected";
}

std::string_view name(HotspotState state) {
    switch (state) {
        case HotspotState::Active: return "active";
        case HotspotState::Resolved: return "resolved";
        case HotspotState::Dismissed: return "dismissed";
    }
    return "active";
}

EntityClassification classify_entity(std::string_view type, bool is_player, bool is_item, bool is_mob) {
    if (is_player || type == "minecraft:player") {
        return {EntityCategory::Player, ClassificationSource::EndstoneSdk};
    }
    if (is_item || type == "minecraft:item") {
        return {EntityCategory::Item, ClassificationSource::EndstoneSdk};
    }
    if (!type.empty() && !type.starts_with("minecraft:") && type.find(':') != std::string_view::npos) {
        return {EntityCategory::Custom, ClassificationSource::CustomNamespace};
    }
    if (type == "minecraft:villager" || type == "minecraft:villager_v2" || type == "minecraft:wandering_trader") {
        return {EntityCategory::Villager, ClassificationSource::MetadataInferred};
    }
    if (contains(kAnimals, type) || contains(kAnimalsMore, type)) {
        return {EntityCategory::Animal, ClassificationSource::MetadataInferred};
    }
    if (contains(kMonsters, type) || contains(kMonstersMore, type)) {
        return {EntityCategory::Monster, ClassificationSource::MetadataInferred};
    }
    if (contains(kProjectiles, type)) {
        return {EntityCategory::Projectile, ClassificationSource::MetadataInferred};
    }
    if (contains(kVehicles, type)) {
        return {EntityCategory::Vehicle, ClassificationSource::MetadataInferred};
    }
    if (is_mob) {
        return {EntityCategory::MobOther, ClassificationSource::EndstoneSdk};
    }
    return {EntityCategory::Other, ClassificationSource::MetadataInferred};
}

int region_coord(double block_pos, int region_size_chunks) {
    const double span = 16.0 * static_cast<double>(std::clamp(region_size_chunks, 1, 16));
    return static_cast<int>(std::floor(block_pos / span));
}

EntityGovernor::EntityGovernor() = default;

void EntityGovernor::register_policies(OptimizationPolicyEngine &policy_engine) const {
    policy_engine.register_policy({
        "entity-workload-monitoring",
        "Captures bounded immutable entity snapshots for classification, trends, and correlation.",
        "Any supported Endstone 0.11.x runtime",
        "safe_read_only",
        "Set entity_governor.mode=\"disabled\" to stop snapshot processing.",
        PolicyMode::MonitoringOnly, "monitoring_active", true, true});
    policy_engine.register_policy({
        "spatial-hotspot-sampling",
        "Aggregates observed actors into bounded chunk-aligned spatial regions with multi-window hysteresis.",
        "Any supported Endstone 0.11.x runtime",
        "safe_read_only",
        "Set entity_governor.mode=\"disabled\" or raise spatial_interval_seconds.",
        PolicyMode::MonitoringOnly, "monitoring_active", true, true});
    policy_engine.register_policy({
        "adaptive-entity-sampling",
        "Adjusts Optimizer-owned entity sampling stride (1x->2x->4x) under sustained pressure; never modifies entities.",
        "Any supported Endstone 0.11.x runtime",
        "safe_optimizer_owned",
        "Set entity_governor.mode=\"monitoring\" to lock sampling stride at 1x.",
        PolicyMode::OptIn, "opt_in_inactive", false, true});
    sync_policies(&policy_engine);
}

void EntityGovernor::sync_policies(OptimizationPolicyEngine *policy_engine) const {
    if (!policy_engine) return;
    const bool active_mon = config_.mode != GovernorMode::Disabled;
    policy_engine->set_policy_mode("entity-workload-monitoring",
                                   active_mon ? PolicyMode::MonitoringOnly : PolicyMode::Disabled);
    policy_engine->set_runtime_active("entity-workload-monitoring", active_mon,
                                      active_mon ? "monitoring_active" : "disabled");

    policy_engine->set_policy_mode("spatial-hotspot-sampling",
                                   active_mon ? PolicyMode::MonitoringOnly : PolicyMode::Disabled);
    policy_engine->set_runtime_active("spatial-hotspot-sampling", active_mon,
                                      active_mon ? "monitoring_active" : "disabled");

    const bool adaptive_on = config_.mode == GovernorMode::Adaptive;
    policy_engine->set_policy_mode("adaptive-entity-sampling",
                                   adaptive_on ? PolicyMode::Enabled : PolicyMode::OptIn);
    policy_engine->set_runtime_active("adaptive-entity-sampling", adaptive_on,
                                      adaptive_on ? (stride_ > 1 ? "degraded_sampling" : "enabled_active") : "opt_in_inactive");
}

void EntityGovernor::apply_config(const EntityGovernorConfig &cfg, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    config_ = cfg;
    config_.region_size_chunks = std::clamp(config_.region_size_chunks, 1, 16);
    config_.max_tracked_regions = std::clamp<std::size_t>(config_.max_tracked_regions, 16, 1024);
    config_.max_history = std::clamp<std::size_t>(config_.max_history, 8, 240);
    config_.spatial_interval_seconds = std::clamp(config_.spatial_interval_seconds, 5, 3600);
    config_.collection_budget_us = std::clamp(config_.collection_budget_us, 100.0, 20000.0);
    config_.recovery_seconds = std::clamp(config_.recovery_seconds, 5, 600);
    config_.entity_warning_threshold = std::clamp<std::size_t>(config_.entity_warning_threshold, 100, 50000);
    config_.region_density_threshold = std::clamp<std::size_t>(config_.region_density_threshold, 16, 4096);
    if (config_.mode != GovernorMode::Adaptive) {
        stride_ = 1;
        pressure_streak_ = 0;
        recovery_streak_ = 0;
    }
    while (history_.size() > config_.max_history) history_.pop_front();
    while (windows_.size() > config_.max_history) windows_.pop_front();
    sync_policies(policy_engine);
}

bool EntityGovernor::set_mode(GovernorMode mode, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    const auto old_stride = stride_;
    config_.mode = mode;
    if (mode != GovernorMode::Adaptive) {
        stride_ = 1;
        pressure_streak_ = 0;
        recovery_streak_ = 0;
    }
    if (old_stride != stride_) {
        record_decision(last_sample_s_ < 0.0 ? 0.0 : last_sample_s_, old_stride, stride_,
                        "mode_change_reset_stride", 0.0, prev_observed_);
    }
    sync_policies(policy_engine);
    return true;
}

GovernorMode EntityGovernor::mode() const {
    std::lock_guard lock(mutex_);
    return config_.mode;
}

std::uint32_t EntityGovernor::sampling_stride() const {
    std::lock_guard lock(mutex_);
    return stride_;
}

bool EntityGovernor::should_sample(double uptime_s, int base_interval_seconds) const {
    std::lock_guard lock(mutex_);
    if (config_.mode == GovernorMode::Disabled) return false;
    if (last_sample_s_ < 0.0) return true;
    const double cadence = static_cast<double>(std::max(1, base_interval_seconds)) * static_cast<double>(stride_);
    return (uptime_s - last_sample_s_) >= cadence;
}

void EntityGovernor::record_decision(double uptime_s, std::uint32_t old_stride, std::uint32_t new_stride,
                                     std::string reason, double mspt, std::size_t entities) {
    if (decisions_.size() >= kMaxDecisionHistory) decisions_.pop_front();
    decisions_.push_back({uptime_s, config_.mode, old_stride, new_stride, std::move(reason), mspt, entities});
}

void EntityGovernor::update_adaptive_stride(const Sample &server_sample, std::size_t observed, double collection_us) {
    if (config_.mode != GovernorMode::Adaptive) return;
    const double mspt = server_sample.mspt.value_or(0.0);
    const double tps = server_sample.tps.value_or(20.0);
    const bool high = mspt >= config_.slow_mspt_threshold ||
                      tps < config_.tps_warning_threshold ||
                      collection_us > config_.collection_budget_us;
    if (high) {
        recovery_streak_ = 0;
        if (++pressure_streak_ >= 3 && stride_ < 4) {
            const auto old = stride_;
            stride_ *= 2;
            pressure_streak_ = 0;
            last_stride_change_s_ = server_sample.uptime_s;
            record_decision(server_sample.uptime_s, old, stride_,
                            collection_us > config_.collection_budget_us
                                ? "collection_budget_exceeded"
                                : "sustained_server_pressure",
                            mspt, observed);
        }
    } else {
        pressure_streak_ = 0;
        const bool cooled = (server_sample.uptime_s - last_stride_change_s_) >= config_.recovery_seconds;
        if (cooled && ++recovery_streak_ >= 5 && stride_ > 1) {
            const auto old = stride_;
            stride_ /= 2;
            recovery_streak_ = 0;
            last_stride_change_s_ = server_sample.uptime_s;
            record_decision(server_sample.uptime_s, old, stride_, "sustained_headroom_recovery", mspt, observed);
        }
    }
}

void EntityGovernor::update_hotspots(const EntitySnapshot &snap, const Sample &server_sample) {
    std::unordered_set<std::string> seen_this_window;
    for (const auto &[rk, count] : snap.regions) {
        double &baseline = region_baselines_[rk];
        if (baseline <= 0.0) baseline = static_cast<double>(count);
        else baseline = baseline * 0.8 + static_cast<double>(count) * 0.2;

        if (count < config_.region_density_threshold) continue;
        const std::string hid = make_hotspot_id(rk);
        seen_this_window.insert(hid);

        auto it = hotspots_.find(hid);
        if (it == hotspots_.end()) {
            if (hotspots_.size() >= kMaxHotspots) {
                // Evict oldest resolved/dismissed entry if full, otherwise skip new entry.
                auto evict = hotspots_.end();
                for (auto cand = hotspots_.begin(); cand != hotspots_.end(); ++cand) {
                    if (cand->second.state != HotspotState::Active) {
                        if (evict == hotspots_.end() || cand->second.last_seen_s < evict->second.last_seen_s)
                            evict = cand;
                    }
                }
                if (evict == hotspots_.end()) continue;
                hotspots_.erase(evict);
            }
            EntityHotspot h;
            h.hotspot_id = hid;
            h.dimension = rk.dimension;
            h.region_x = rk.rx;
            h.region_z = rk.rz;
            h.region_size_chunks = config_.region_size_chunks;
            h.first_seen_s = snap.uptime_s;
            h.state = HotspotState::Active;
            it = hotspots_.emplace(hid, std::move(h)).first;
        }
        auto &h = it->second;
        h.entity_count = count;
        h.baseline_mean = baseline;
        h.last_seen_s = snap.uptime_s;
        ++h.windows_observed;
        h.clean_windows = 0;
        if (!h.dismissed) h.state = HotspotState::Active;
        if (const auto cit = snap.region_categories.find(rk); cit != snap.region_categories.end()) {
            h.category_breakdown = cit->second;
        }
        const bool high_mspt = server_sample.mspt && *server_sample.mspt >= config_.slow_mspt_threshold;
        if (h.windows_observed < 3) {
            h.severity = HotspotSeverity::Informational;
            h.confidence = "low (fewer than 3 observation windows)";
        } else if (count >= config_.region_density_threshold * 4 && high_mspt) {
            h.severity = HotspotSeverity::High;
            h.confidence = "moderate (sustained density alongside elevated MSPT; not causation)";
        } else if (count >= config_.region_density_threshold * 2) {
            h.severity = HotspotSeverity::Moderate;
            h.confidence = "moderate (sustained multi-window concentration)";
        } else {
            h.severity = HotspotSeverity::Low;
            h.confidence = "low (concentrated region; may be intentional farm or build)";
        }
        h.reason = std::format("Observed {} entities in {}x{} chunk region (threshold {}).",
                               count, config_.region_size_chunks, config_.region_size_chunks,
                               config_.region_density_threshold);
        h.performance_context = high_mspt
            ? std::format("MSPT {:.2f} ms during observation window.", *server_sample.mspt)
            : "MSPT within nominal threshold during observation window.";
        h.suggested_investigation = "Inspect the region manually before taking any action; Optimizer will not delete or freeze entities.";
    }

    // Track recovery for hotspots no longer over threshold (keeps history intact).
    for (auto &[hid, h] : hotspots_) {
        if (seen_this_window.contains(hid) || h.state != HotspotState::Active) continue;
        if (++h.clean_windows >= 3) h.state = HotspotState::Resolved;
    }
    // Keep baseline map bounded.
    if (region_baselines_.size() > config_.max_tracked_regions * 2) {
        region_baselines_.clear();
    }
}

void EntityGovernor::update_incidents(const EntitySnapshot &snap, const Sample &server_sample) {
    const double mspt = server_sample.mspt.value_or(0.0);
    const bool over_pop = snap.observed_count >= config_.entity_warning_threshold;
    const bool over_density = snap.peak_region_density >= config_.region_density_threshold;
    const bool high_mspt = server_sample.mspt && *server_sample.mspt >= config_.slow_mspt_threshold;
    const bool triggered = (over_pop || over_density) && high_mspt;

    auto find_open = [&](std::string_view trig) -> WorkloadIncident * {
        for (auto &inc : incidents_) {
            if (inc.trigger == trig && inc.state != IncidentState::Resolved && inc.state != IncidentState::Dismissed)
                return &inc;
        }
        return nullptr;
    };

    const std::string trig = over_density ? "region_density_with_high_mspt" : "population_with_high_mspt";
    if (triggered) {
        if (auto *existing = find_open(trig)) {
            existing->updated_s = snap.uptime_s;
            existing->recovery_streak = 0;
            if (++existing->active_streak >= 2) existing->state = IncidentState::Active;
        } else {
            if (incidents_.size() >= kMaxIncidents) incidents_.pop_front();
            WorkloadIncident inc;
            inc.incident_id = next_incident_id_++;
            inc.trigger = trig;
            inc.location = std::format("{}:{}:{}", snap.peak_dimension, snap.peak_region_x, snap.peak_region_z);
            inc.state = IncidentState::Detected;
            inc.severity = (snap.peak_region_density >= config_.region_density_threshold * 2)
                ? HotspotSeverity::Moderate : HotspotSeverity::Low;
            inc.detected_s = snap.uptime_s;
            inc.updated_s = snap.uptime_s;
            inc.active_streak = 1;
            inc.explanation = std::format("Observed {} entities (peak region {}) alongside MSPT {:.2f} ms (correlation only).",
                                          snap.observed_count, snap.peak_region_density, mspt);
            inc.recommended_action = "Inspect active hotspots and add-on scheduler pressure before making any server changes.";
            incidents_.push_back(std::move(inc));
        }
    } else {
        for (auto &inc : incidents_) {
            if (inc.state == IncidentState::Resolved || inc.state == IncidentState::Dismissed) continue;
            if (++inc.recovery_streak >= 3) inc.state = IncidentState::Resolved;
            else inc.state = IncidentState::Recovering;
            inc.updated_s = snap.uptime_s;
        }
    }
}

EntitySnapshot EntityGovernor::observe(std::span<const ActorSample> actors,
                                       std::size_t total_in_level,
                                       const Sample &server_sample,
                                       std::uint64_t addon_pending_tasks,
                                       double collection_us,
                                       OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    EntitySnapshot snap;
    snap.uptime_s = server_sample.uptime_s;
    snap.timestamp_ms = server_sample.timestamp_ms;
    snap.total_in_level = total_in_level;
    last_collection_us_ = collection_us;

    if (config_.mode == GovernorMode::Disabled) {
        ++dropped_observations_;
        return snap;
    }

    std::unordered_set<std::uint64_t> seen_ids;
    seen_ids.reserve(actors.size());

    for (const auto &a : actors) {
        if (!a.valid || !std::isfinite(a.x) || !std::isfinite(a.z) ||
            std::abs(a.x) > 32'000'000.0 || std::abs(a.z) > 32'000'000.0) {
            ++snap.invalid_skipped;
            continue;
        }
        if (a.runtime_id != 0 && !seen_ids.insert(a.runtime_id).second) {
            ++snap.duplicates_skipped;
            continue;
        }
        ++snap.observed_count;
        if (a.speed_sq > 1e-4) ++snap.moving_count;

        const auto cls = classify_entity(a.type, a.is_player, a.is_item, a.is_mob);
        const std::string cat_name(name(cls.category));
        if (cls.category == EntityCategory::Player) ++snap.player_count;
        ++snap.by_category[cat_name];
        const std::string dim = a.dimension.empty() ? std::string("unknown") : a.dimension;
        ++snap.by_dimension[dim];

        const std::string tkey = a.type.substr(0, 128);
        if (snap.by_type.size() < kMaxTrackedTypes || snap.by_type.contains(tkey)) ++snap.by_type[tkey];
        else ++snap.omitted_types;

        const RegionKey rk{dim, region_coord(a.x, config_.region_size_chunks),
                           region_coord(a.z, config_.region_size_chunks)};
        auto rit = snap.regions.find(rk);
        if (rit == snap.regions.end()) {
            if (snap.regions.size() < config_.max_tracked_regions) {
                rit = snap.regions.emplace(rk, 0).first;
            } else {
                ++snap.omitted_regions;
            }
        }
        if (rit != snap.regions.end()) {
            const auto new_count = ++rit->second;
            ++snap.region_categories[rk][cat_name];
            if (new_count > snap.peak_region_density) {
                snap.peak_region_density = new_count;
                snap.peak_dimension = rk.dimension;
                snap.peak_region_x = rk.rx;
                snap.peak_region_z = rk.rz;
            }
        }
    }

    snap.complete = (snap.observed_count + snap.duplicates_skipped + snap.invalid_skipped == total_in_level) &&
                    snap.omitted_regions == 0;
    if (has_prev_observed_) {
        snap.net_delta = static_cast<std::int64_t>(snap.observed_count) - static_cast<std::int64_t>(prev_observed_);
    }
    prev_observed_ = snap.observed_count;
    has_prev_observed_ = true;
    last_sample_s_ = snap.uptime_s;

    std::string top_dim;
    std::size_t top_dim_count = 0;
    for (const auto &[d, cnt] : snap.by_dimension) {
        if (cnt > top_dim_count) { top_dim_count = cnt; top_dim = d; }
    }
    const double top_share = snap.observed_count > 0
        ? static_cast<double>(top_dim_count) / static_cast<double>(snap.observed_count) : 0.0;

    WorkloadWindow win;
    win.uptime_s = snap.uptime_s;
    win.observed_entities = snap.observed_count;
    win.peak_region_density = snap.peak_region_density;
    win.mspt = server_sample.mspt;
    win.tps = server_sample.tps;
    win.players = static_cast<double>(snap.player_count > 0 ? snap.player_count : server_sample.players);
    win.cpu_pct_one_core = server_sample.cpu_pct_one_core;
    win.resident_bytes = server_sample.resident_bytes;
    win.addon_pending_tasks = addon_pending_tasks;
    win.top_dimension = std::move(top_dim);
    win.top_dimension_share = top_share;

    if (history_.size() >= config_.max_history) history_.pop_front();
    history_.push_back(snap);
    if (windows_.size() >= config_.max_history) windows_.pop_front();
    windows_.push_back(std::move(win));

    update_hotspots(snap, server_sample);
    update_adaptive_stride(server_sample, snap.observed_count, collection_us);
    update_incidents(snap, server_sample);
    sync_policies(policy_engine);
    return snap;
}

bool EntityGovernor::dismiss_hotspot(std::string_view hotspot_id) {
    std::lock_guard lock(mutex_);
    const auto it = hotspots_.find(std::string(hotspot_id));
    if (it == hotspots_.end()) return false;
    it->second.dismissed = true;
    it->second.state = HotspotState::Dismissed;
    return true;
}

bool EntityGovernor::dismiss_incident(std::uint64_t incident_id) {
    std::lock_guard lock(mutex_);
    for (auto &inc : incidents_) {
        if (inc.incident_id == incident_id) {
            inc.state = IncidentState::Dismissed;
            return true;
        }
    }
    return false;
}

json EntityGovernor::correlate() const {
    std::lock_guard lock(mutex_);
    std::vector<double> ent_mspt, y_mspt;
    std::vector<double> ent_tps, y_tps;
    std::vector<double> dens_mspt, yd_mspt;
    std::vector<double> ent_cpu, y_cpu;
    std::vector<double> ent_addon, y_addon;

    for (const auto &w : windows_) {
        if (w.mspt) {
            ent_mspt.push_back(static_cast<double>(w.observed_entities));
            y_mspt.push_back(*w.mspt);
            dens_mspt.push_back(static_cast<double>(w.peak_region_density));
            yd_mspt.push_back(*w.mspt);
        }
        if (w.tps) {
            ent_tps.push_back(static_cast<double>(w.observed_entities));
            y_tps.push_back(*w.tps);
        }
        if (w.cpu_pct_one_core) {
            ent_cpu.push_back(static_cast<double>(w.observed_entities));
            y_cpu.push_back(*w.cpu_pct_one_core);
        }
        ent_addon.push_back(static_cast<double>(w.observed_entities));
        y_addon.push_back(static_cast<double>(w.addon_pending_tasks));
    }
    auto maybe = [](const std::optional<double> &r) -> json { return r ? json(*r) : json(nullptr); };
    return {
        {"schema_version", 1},
        {"windows", windows_.size()},
        {"interpretation", "correlated_requires_investigation"},
        {"proves_causation", false},
        {"pearson_r", {
            {"entities_vs_mspt", maybe(pearson_r(ent_mspt, y_mspt))},
            {"entities_vs_tps", maybe(pearson_r(ent_tps, y_tps))},
            {"peak_region_density_vs_mspt", maybe(pearson_r(dens_mspt, yd_mspt))},
            {"entities_vs_cpu_pct_one_core", maybe(pearson_r(ent_cpu, y_cpu))},
            {"entities_vs_addon_pending_tasks", maybe(pearson_r(ent_addon, y_addon))},
        }},
    };
}

json EntityGovernor::assess_workload() const {
    std::lock_guard lock(mutex_);
    if (windows_.size() < 3) {
        return {
            {"schema_version", 1},
            {"classification", "insufficient_evidence"},
            {"evidence_count", windows_.size()},
            {"observation_period_s", 0.0},
            {"confidence", "low"},
            {"severity", "informational"},
            {"measurement_scope", "sampled_primary_thread_actor_snapshots"},
            {"explanation", "Fewer than 3 synchronized workload windows collected."},
            {"limitations", "Correlation and classification require at least 3 windows (5 for Pearson r)."},
            {"recommended_next_step", "Allow additional sampling intervals before evaluating entity pressure."},
            {"proves_causation", false},
        };
    }

    const auto &latest = windows_.back();
    const auto &first = windows_.front();
    const double period_s = latest.uptime_s >= first.uptime_s ? (latest.uptime_s - first.uptime_s) : 0.0;
    const bool high_ent = latest.observed_entities >= config_.entity_warning_threshold;
    const bool high_mspt = latest.mspt && *latest.mspt >= config_.slow_mspt_threshold;
    const bool high_cpu = latest.cpu_pct_one_core && *latest.cpu_pct_one_core >= 80.0;
    const bool concentrated = latest.top_dimension_share >= 0.85 && latest.peak_region_density >= config_.region_density_threshold;
    const bool ent_rising = latest.observed_entities > first.observed_entities + std::max<std::size_t>(10, first.observed_entities / 5);
    const bool mspt_rising = first.mspt && latest.mspt && (*latest.mspt - *first.mspt) >= 5.0;
    const bool addon_rising = latest.addon_pending_tasks > first.addon_pending_tasks + 5;

    std::string cls = "nominal";
    std::string sev = "informational";
    std::string explanation = "Observed entity population and MSPT are within configured nominal bounds.";
    std::string next = "No action required; continue passive monitoring.";

    if (ent_rising && mspt_rising && addon_rising) {
        cls = "addon_and_entity_pressure_rising";
        sev = "moderate";
        explanation = "Observed entity count, pending add-on scheduler tasks, and MSPT increased together (correlation only).";
        next = "Inspect both /eo entities hotspots and /eo addons hotspots alongside a local Script/Spark profile.";
    } else if (ent_rising && mspt_rising) {
        cls = "rising_entities_and_mspt_correlated";
        sev = "moderate";
        explanation = "Observed entity population and MSPT rose over the same synchronized period (correlation does not prove causation).";
        next = "Inspect concentrated regions with /eo entities hotspots before attributing lag to entities.";
    } else if (high_cpu && !concentrated && !high_ent) {
        cls = "high_cpu_no_entity_concentration";
        sev = "moderate";
        explanation = "Elevated server CPU usage observed without unusual entity concentration.";
        next = "Investigate non-entity workloads (chunk generation, scripts, I/O) with a local profile.";
    } else if (concentrated) {
        cls = "concentrated_dimension_density";
        sev = high_mspt ? "moderate" : "low";
        explanation = std::format("Most observed entities ({:.0f}%) are concentrated in '{}' with peak region density {}.",
                                  latest.top_dimension_share * 100.0, latest.top_dimension, latest.peak_region_density);
        next = "Verify whether the region is an intentional farm/build; Optimizer will not remove or freeze entities.";
    } else if (high_ent && !high_mspt) {
        cls = "high_entities_stable_mspt";
        sev = "informational";
        explanation = "Observed entity count exceeds warning threshold, but MSPT remains within nominal bounds.";
        next = "Continue monitoring; high entity count alone does not indicate lag.";
    } else if (!high_ent && high_mspt) {
        cls = "moderate_entities_high_mspt";
        sev = "moderate";
        explanation = "Elevated MSPT observed despite moderate entity population.";
        next = "Check add-on profiles, chunk activity, and disk I/O rather than assuming entity lag.";
    }

    return {
        {"schema_version", 1},
        {"classification", cls},
        {"evidence_count", windows_.size()},
        {"observation_period_s", period_s},
        {"confidence", windows_.size() >= 10 ? "moderate" : "low"},
        {"severity", sev},
        {"measurement_scope", "sampled_primary_thread_actor_snapshots"},
        {"explanation", explanation},
        {"limitations", "Does not measure per-entity AI/engine CPU time; correlations never prove causation."},
        {"recommended_next_step", next},
        {"proves_causation", false},
    };
}

json EntityGovernor::status_json() const {
    std::lock_guard lock(mutex_);
    json decs = json::array();
    for (const auto &d : decisions_) {
        decs.push_back({
            {"uptime_s", d.uptime_s},
            {"mode", name(d.mode)},
            {"old_stride", d.old_stride},
            {"new_stride", d.new_stride},
            {"reason", d.reason},
            {"trigger_mspt", d.trigger_mspt},
            {"trigger_entities", d.trigger_entities},
        });
    }
    const std::size_t latest_obs = history_.empty() ? 0 : history_.back().observed_count;
    const std::size_t latest_total = history_.empty() ? 0 : history_.back().total_in_level;
    const bool latest_complete = !history_.empty() && history_.back().complete;
    return {
        {"schema_version", 1},
        {"mode", name(config_.mode)},
        {"sampling_stride", stride_},
        {"degraded_sampling", stride_ > 1},
        {"dropped_observations", dropped_observations_},
        {"last_collection_us", last_collection_us_},
        {"observed_entities", latest_obs},
        {"total_in_level", latest_total},
        {"snapshot_complete", latest_complete},
        {"history_snapshots", history_.size()},
        {"active_hotspots", std::count_if(hotspots_.begin(), hotspots_.end(),
                                          [](const auto &kv) { return kv.second.state == HotspotState::Active; })},
        {"active_incidents", std::count_if(incidents_.begin(), incidents_.end(),
                                           [](const auto &inc) {
                                               return inc.state == IncidentState::Detected || inc.state == IncidentState::Active;
                                           })},
        {"thresholds", {
            {"entity_warning_threshold", config_.entity_warning_threshold},
            {"region_density_threshold", config_.region_density_threshold},
            {"region_size_chunks", config_.region_size_chunks},
            {"max_tracked_regions", config_.max_tracked_regions},
            {"collection_budget_us", config_.collection_budget_us},
            {"recovery_seconds", config_.recovery_seconds},
        }},
        {"decisions", std::move(decs)},
    };
}

json EntityGovernor::types_json() const {
    std::lock_guard lock(mutex_);
    if (history_.empty()) return {{"available", false}};
    const auto &s = history_.back();
    return {{"available", true}, {"uptime_s", s.uptime_s}, {"observed_count", s.observed_count},
            {"by_category", s.by_category}, {"by_type", s.by_type}, {"omitted_types", s.omitted_types}};
}

json EntityGovernor::dimensions_json() const {
    std::lock_guard lock(mutex_);
    if (history_.empty()) return {{"available", false}};
    const auto &s = history_.back();
    return {{"available", true}, {"uptime_s", s.uptime_s}, {"observed_count", s.observed_count},
            {"by_dimension", s.by_dimension}, {"peak_dimension", s.peak_dimension},
            {"peak_region_density", s.peak_region_density}};
}

json EntityGovernor::hotspots_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &[hid, h] : hotspots_) {
        arr.push_back({
            {"hotspot_id", h.hotspot_id},
            {"dimension", h.dimension},
            {"region_x", h.region_x},
            {"region_z", h.region_z},
            {"region_size_chunks", h.region_size_chunks},
            {"entity_count", h.entity_count},
            {"baseline_mean", h.baseline_mean},
            {"category_breakdown", h.category_breakdown},
            {"first_seen_s", h.first_seen_s},
            {"last_seen_s", h.last_seen_s},
            {"windows_observed", h.windows_observed},
            {"severity", name(h.severity)},
            {"confidence", h.confidence},
            {"reason", h.reason},
            {"performance_context", h.performance_context},
            {"suggested_investigation", h.suggested_investigation},
            {"state", name(h.state)},
        });
    }
    return arr;
}

json EntityGovernor::history_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &s : history_) {
        arr.push_back({
            {"uptime_s", s.uptime_s},
            {"timestamp_ms", s.timestamp_ms},
            {"total_in_level", s.total_in_level},
            {"observed_count", s.observed_count},
            {"duplicates_skipped", s.duplicates_skipped},
            {"invalid_skipped", s.invalid_skipped},
            {"moving_count", s.moving_count},
            {"player_count", s.player_count},
            {"peak_region_density", s.peak_region_density},
            {"net_delta", s.net_delta},
            {"complete", s.complete},
        });
    }
    return arr;
}

json EntityGovernor::incidents_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &inc : incidents_) {
        arr.push_back({
            {"incident_id", inc.incident_id},
            {"trigger", inc.trigger},
            {"location", inc.location},
            {"state", name(inc.state)},
            {"severity", name(inc.severity)},
            {"detected_s", inc.detected_s},
            {"updated_s", inc.updated_s},
            {"active_streak", inc.active_streak},
            {"recovery_streak", inc.recovery_streak},
            {"explanation", inc.explanation},
            {"recommended_action", inc.recommended_action},
        });
    }
    return arr;
}

json EntityGovernor::export_json() const {
    return {
        {"schema_version", 1},
        {"status", status_json()},
        {"assessment", assess_workload()},
        {"correlation", correlate()},
        {"types", types_json()},
        {"dimensions", dimensions_json()},
        {"hotspots", hotspots_json()},
        {"incidents", incidents_json()},
        {"history", history_json()},
    };
}

void EntityGovernor::reset() {
    std::lock_guard lock(mutex_);
    stride_ = 1;
    last_sample_s_ = -1.0;
    last_stride_change_s_ = -1000.0;
    pressure_streak_ = 0;
    recovery_streak_ = 0;
    dropped_observations_ = 0;
    prev_observed_ = 0;
    has_prev_observed_ = false;
    last_collection_us_ = 0.0;
    history_.clear();
    windows_.clear();
    hotspots_.clear();
    incidents_.clear();
    decisions_.clear();
    region_baselines_.clear();
}

} // namespace eo
