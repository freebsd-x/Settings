#pragma once
// Multitasking (#38): how windows snap side by side. Each switch is a setting the desktop
// reads ("snap.drag", "snap.layouts", "snap.assist", "snap.groups", "snap.together"); all
// are on until switched off.
#include "frame.h"

namespace settings {

class Multitasking {
public:
    [[nodiscard]] Page page();                // "multitasking": "snapping", "snaplayouts", …
    // Appearance → Taskbar (#40): "taskbarweather", the widgets board's button ("taskbar.weather").
    [[nodiscard]] Section taskbar();
    void start();                             // there's a connection: how they're set

private:
    struct Switch { std::string key; std::shared_ptr<SwitchWidget> on; };
    std::vector<Switch> switches_;
};

}  // namespace settings
