#pragma once

#include <functional>
#include <memory>

#include "metrics.hpp"

namespace pcpower {

// StatusNotifierItem + DBusMenu (GDBus üzerinden, libdbusmenu başlığı gerekmez).
class Indicator {
   public:
    Indicator(std::function<void(bool settings)> on_open, std::function<void()> on_quit);
    ~Indicator();
    Indicator(const Indicator&) = delete;
    Indicator& operator=(const Indicator&) = delete;

    bool start();
    void stop();
    void update(const State* state);

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace pcpower
