#include "multitasking.h"
#include "xkit/translator.h"
#include "shared/icons.h"
#include "shared/protocol.h"
#include "xkit/application.h"
#include <cstring>

namespace settings {

using fbx::shared::ConfigValue;

namespace {

void set(const std::string& key, bool on) {
    ConfigValue kv{};
    put(kv.key_, key);
    put(kv.value_, on ? "1" : "0");
    call("Configuration", 0x02u, kv);
}

}  // namespace

Page Multitasking::page() {
    const auto row = [this](const char* id, const char* key, const char* title, const char* what) -> Row {
        auto on = std::make_shared<SwitchWidget>(true, [key = std::string("snap.") + key](bool v) { set(key, v); });
        switches_.push_back({std::string("snap.") + key, on});
        return {id, tile(title, what, on)};
    };
    return {"multitasking", ICON_SPLIT_ACROSS, "Multitasking", {{"Snap Windows", {
        row("snapping", "drag", "Snap by dragging", "Drag a window to an edge or a corner of the screen to fill that half or quarter"),
        row("snaplayouts", "layouts", "Snap layouts", "Point at a window's maximize button, or press Super+Z, to choose where it goes"),
        row("snapassist", "assist", "Snap assist", "After snapping a window, choose what fills the rest of the screen"),
        row("snapgroups", "groups", "Snap groups", "Windows snapped together show as one in the taskbar, to bring them back together"),
        row("snaptogether", "together", "Resize together", "Dragging the edge between snapped windows resizes both"),
    }}}};
}

Section Multitasking::taskbar() {
    auto on = std::make_shared<SwitchWidget>(true, [](bool v) { set("taskbar.weather", v); });
    on->setAccessibilityLabel(fbx::xkit::tr("Weather and widgets button on the taskbar"));
    switches_.push_back({"taskbar.weather", on});
    auto all = std::make_shared<SwitchWidget>(true, [](bool v) { set("taskbar.all_screens", v); });
    all->setAccessibilityLabel(fbx::xkit::tr("Show the taskbar on all screens"));
    switches_.push_back({"taskbar.all_screens", all});
    return {"Taskbar", {{"taskbarweather", tile("Weather and widgets", "The weather at the left of the taskbar; choose it, or press Super+W, for the widgets board", on)},
                        {"taskbarscreens", tile("Show the taskbar on all screens", "A monitor beside this one gets a taskbar too, with its own windows", all)}}};
}

void Multitasking::start() {
    for (const auto& s : switches_) {
        struct Key { char of[256]; } ask{};
        put(ask.of, s.key);
        call("Configuration", 0x01u, ask, [on = s.on](const XBusMessage& m) {
            const std::string v(reinterpret_cast<const char*>(m.payload_), ::strnlen(reinterpret_cast<const char*>(m.payload_), sizeof(m.payload_)));
            on->setValue(v != "0");
            XApplication::requestFrame();
        });
    }
}

}  // namespace settings
