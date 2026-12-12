#pragma once

#include "optimizer/Advisor.hpp"

#include <endstone/server.h>

namespace eo {

class Pregeneration {
public:
    void start(endstone::Server &server, const std::filesystem::path &folder);
    void tick(endstone::Server &server);
    void pause(endstone::Server &server);
    void resume();
    void stop(endstone::Server &server);
    bool active() const { return running_; }
    nlohmann::json status() const;

private:
    endstone::Level *level(endstone::Server &server) const;
    void clear_area(endstone::Server &server);
    void finish(endstone::Server &server, std::string_view state);

    std::filesystem::path marker_, volume_;
    std::string world_, area_, state_ = "idle";
    std::int64_t seed_{};
    int x_{}, z_{}, width_{}, depth_{}, completed_{};
    std::uintmax_t initial_space_{}, disk_budget_{};
    double cpu_limit_{}, mspt_limit_{};
    Number last_cpu_, cpu_;
    Clock::time_point last_sample_{}, requested_{};
    unsigned recovered_{};
    bool running_{}, area_live_{}, paused_{};
};
} // namespace eo
