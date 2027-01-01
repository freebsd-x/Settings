#include "xkit/widget.h"
#include "xkit/translator.h"
#include "xkit/application.h"
#include "xkit/xbus_client.h"
#include "frame.h"
#include "advanced.h"
#include "accounts.h"
#include "multitasking.h"
#include "screens.h"
#include "sound.h"
#include "moved.h"
#include "notices.h"
#include "part.h"
#include "installed.h"
#include "signing.h"
#include "licences.h"
#include "printers.h"
#include "sharing.h"
#include "mobile.h"
#include "afresh.h"
#include "backgrounds.h"
#include "shared/protocol.h"
#include <sys/utsname.h>
#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <thread>
#include <cstdlib>
#include <memory>
#include <cerrno>
#include <cstring>
#include <iostream>
#include "shared/icons.h"

using namespace fbx::xkit;
using namespace fbx::shared;

static XBusClient* g_xbus     = nullptr;
XBusClient* settings::g_bus   = nullptr;

// ─── helpers ────────────────────────────────────────────────────────────────

// Send the current dark_mode + accent_idx to the Theme service.
// All apps receive a ThemeChanged broadcast and re-render immediately.
// An "ask:" request from another app: shown for Allow / Don't Allow (main).
static std::function<void(const std::string&)> g_ask_open;

// The Assistant waits for the answer: "ask:answer=<its number>:yes|no" back to it
// (and to it only: an answer never opens another app).
static void answer_asker(const std::string& reply, bool yes) {
    if (!g_xbus || reply.empty() || reply.size() > 12 ||
        reply.find_first_not_of("0123456789") != std::string::npos) return;
    ShellLaunchRequest req{};
    std::strncpy(req.app_id_, "com.freebsdx.assistant", sizeof(req.app_id_) - 1);
    const std::string what = "ask:answer=" + reply + (yes ? ":yes" : ":no");
    std::strncpy(req.file_path_, what.c_str(), sizeof(req.file_path_) - 1);
    g_xbus->Call("com.freebsdx.Shell", static_cast<uint32_t>(ShellOpcode::LaunchWithFile),
                 {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, nullptr);
}

// (The two are sent together, so the other goes as it is now, not as it was at the start:
// quick settings change it too.)
static void theme_set(bool dark, int accent_idx) {
    if (!g_xbus) return;
    ThemeSetRequest req{};
    req.dark_mode_   = dark ? 1u : 0u;
    req.accent_idx_  = static_cast<uint32_t>(accent_idx);
    g_xbus->Call("com.freebsdx.Theme",
        static_cast<uint32_t>(ThemeOpcode::SetTheme),
        {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
        nullptr);
}

[[maybe_unused]] static void hw_set(HardwareOpcode op, uint32_t level) {
    if (!g_xbus) return;
    HardwareStatus hs{};
    if (op == HardwareOpcode::SetVolume)    hs.volume_level_    = level;
    if (op == HardwareOpcode::SetBacklight) hs.backlight_level_ = level;
    g_xbus->Call("com.freebsdx.Hardware", static_cast<uint32_t>(op),
        {reinterpret_cast<const uint8_t*>(&hs), sizeof(hs)}, [](const XBusMessage&) {});
}

static void cfg_set(const char* key, const char* value) {
    if (!g_xbus) return;
    ConfigValue cv{};
    std::strncpy(cv.key_,   key,   sizeof(cv.key_)   - 1);
    std::strncpy(cv.value_, value, sizeof(cv.value_) - 1);
    g_xbus->Call("com.freebsdx.Configuration", 0x02,
        {reinterpret_cast<const uint8_t*>(&cv), sizeof(cv)}, [](const XBusMessage&) {});
}

// A row of choices: each circle and its label on one line, level with each other.
// The power rows (a laptop has one of each for plugged in and on battery): told what's set,
// and whether it's a desktop (one of each).
static std::function<void(uint32_t plugged, uint32_t battery)> g_sleep_now, g_off_now;
static std::function<void(bool desktop)> g_power_rows;
static std::function<void(const PowerProfileState&)> g_profile_now;    // the processor's power profile, as it is
static std::function<void(const WallpaperSetRequest&)> g_wallpaper_now;  // the wallpaper there is
static std::function<void(const PowerState&)> g_battery_now;            // the battery, as it is
static std::function<void()> g_look_for_networks;                      // …and a new scan, as the page comes up
static std::function<void()> g_load_networks;                          // the last scan's networks, all of them

static std::shared_ptr<Widget> radio_row(const std::shared_ptr<RadioGroupController>& group,
                                         const std::vector<std::string>& labels) {
    std::vector<std::shared_ptr<Widget>> row;
    for (size_t i = 0; i < labels.size(); ++i) {
        if (i) row.push_back(std::make_shared<Spacer>(14, 1));
        auto dot = std::make_shared<RadioButtonWidget>(group, static_cast<int>(i));
        dot->setCursor(CursorShape::Pointer);     // (a hand over it, and Tab reaches it)
        dot->setAccessibilityLabel(fbx::xkit::tr(labels[i]));
        auto pair = std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{
            dot, std::make_shared<Spacer>(6, 1), std::make_shared<TextWidget>(fbx::xkit::tr(labels[i]), textSize(TextRole::Body))});
        pair->setCrossAxisAlignment(CrossAxisAlignment::Center);
        // Its name chooses it too.
        row.push_back(std::make_shared<GestureDetectorWidget>(pair,
            [group, i](float, float) { group->select(static_cast<int>(i)); }));
    }
    auto out = std::make_shared<FlexRow>(std::move(row));
    out->setCrossAxisAlignment(CrossAxisAlignment::Center);
    return out;
}

// The system this runs on: "FreeBSD 15.1-RELEASE-p5".
static std::string os_release() {
    utsname u{};
    if (::uname(&u) != 0) return "FreeBSD";
    return std::string(u.sysname) + " " + u.release;
}

// What the primary output can do (the pages' to know).
static std::function<void(const DisplayOutputInfo&)> g_screen;

// The primary screen's refresh rate, and those it has (a reply, or the broadcast of a change).
static std::function<void(const XBusMessage&)> g_rate_now;
static void ask_rate() {
    settings::call("RefreshRate", RefreshRateOpcode::GetRate, 0u, [](const XBusMessage& m) { if (g_rate_now) g_rate_now(m); });
}

// What the primary output has, from the list of outputs (its reply, or the broadcast of a change).
static void show_screen(const XBusMessage& m) {
    DisplayOutputList list{};
    std::memcpy(&list, m.payload_, sizeof(list));
    if (list.count_ == 0) return;
    if (g_screen) g_screen(list.outputs_[0]);
}

// ─── main ───────────────────────────────────────────────────────────────────

// The folders given to players, one after the other.
static std::function<void()> g_load_folders;
// The Bluetooth page's device list, asked for again when a device is found or
// changes; and its line under it ("Scanning…" while a scan runs).
static std::function<void()> g_load_bt_devices;
static std::function<void(const BluetoothState&)> g_bt_state;
static std::function<void(const std::string&)> g_bt_note;     // a line under the list: why pairing didn't work

// Yours first, each with Connect or Disconnect, and Remove; then those a scan found, to pair.
static void showBluetoothDevices(FlexColumn& list, const std::vector<BluetoothDevice>& all) {
    using fbx::xkit::tr, fbx::xkit::trf;
    const auto ask = [](BluetoothOpcode op, const std::string& addr) {
        if (!g_xbus) return;
        if (g_bt_note) g_bt_note("");
        BluetoothDeviceRequest req{};
        std::strncpy(req.addr_.str_, addr.c_str(), sizeof(req.addr_.str_) - 1);
        g_xbus->Call("com.freebsdx.Bluetooth", static_cast<uint32_t>(op), {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                     [op](const XBusMessage&) { if (op == BluetoothOpcode::Forget && g_load_bt_devices) g_load_bt_devices(); });
    };
    list.clearChildren();
    for (const bool yours : {true, false}) {
        bool first = true;
        for (const auto& dev : all) {
            if ((dev.paired_ != 0) != yours) continue;
            if (std::exchange(first, false)) {
                auto head = std::make_shared<TextWidget>(tr(yours ? "My devices" : "Other devices"), textSize(TextRole::Caption));
                head->setColor(ThemeRole::TextSecondary);
                list.addChild(std::make_shared<Spacer>(1, 8));
                list.addChild(head);
            }
            const std::string addr = dev.addr_.str_, name = dev.name_[0] ? dev.name_ : dev.addr_.str_;
            auto label = std::make_shared<TextWidget>(
                name + (dev.connected_ ? "  " ICON_DOT : "  " ICON_RING) + (yours ? "  " + tr(dev.connected_ ? "Connected" : "Not connected") : ""),
                textSize(TextRole::Body));
            label->setWrap(true);
            label->setFlexGrow(1.0f);
            const auto op = dev.connected_ ? BluetoothOpcode::Disconnect : yours ? BluetoothOpcode::Connect : BluetoothOpcode::Pair;
            const char* word = op == BluetoothOpcode::Disconnect ? "Disconnect" : op == BluetoothOpcode::Connect ? "Connect" : "Pair";
            const char* doing = op == BluetoothOpcode::Disconnect ? "Disconnecting…" : op == BluetoothOpcode::Connect ? "Connecting…" : "Pairing…";
            auto act = std::make_shared<ButtonWidget>(tr(word), nullptr);
            act->setOnPressed([weak = std::weak_ptr(act), ask, op, doing, addr] {
                if (auto b = weak.lock()) b->setText(tr(doing));
                ask(op, addr);
            });
            act->setFixedSize(124, 30);
            act->setAccessibilityLabel(name + ", " + tr(word));
            auto row = std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{label, std::make_shared<Spacer>(12, 1), act});
            if (yours) {
                auto remove = std::make_shared<ButtonWidget>(tr("Remove"), [ask, addr, name] {
                    Dialog::confirm(trf("Remove {0}?", {name}), tr("To use it here again, pair it again."), tr("Remove"),
                                    [ask, addr] { ask(BluetoothOpcode::Forget, addr); });
                });
                remove->setFixedSize(90, 30);
                remove->setAccessibilityLabel(trf("Remove {0}", {name}));
                row->addChild(std::make_shared<Spacer>(8, 1));
                row->addChild(remove);
            }
            row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            list.addChild(std::make_shared<Spacer>(1, 4));
            list.addChild(row);
        }
    }
    if (all.empty()) list.addChild(std::make_shared<TextWidget>(tr("No devices"), textSize(TextRole::Body)));
    XApplication::requestFrame();
}
// Why a VPN's file wasn't added, in the desktop's language.
static std::string vpnRefusal(std::string_view s) {
    constexpr std::string_view before = "The system has one named ", after = " already. Rename the file.";
    if (s.size() > before.size() + after.size() && s.starts_with(before) && s.ends_with(after))
        return fbx::xkit::trf("The system has one named {0} already. Rename the file.", {s.substr(before.size(), s.size() - before.size() - after.size())});
    return fbx::xkit::tr(s);
}

static void askFolder(uint32_t index, std::function<void(const MediaFolderEntry&)> each) {
    if (!g_xbus) return;
    g_xbus->Call("com.freebsdx.MediaFolder", static_cast<uint32_t>(MediaFolderOpcode::List),
                 {reinterpret_cast<const uint8_t*>(&index), sizeof(index)}, [index, each](const XBusMessage& m) {
                     MediaFolderEntry e{};
                     std::memcpy(&e, m.payload_, sizeof(e));
                     e.app_[sizeof(e.app_) - 1] = e.folder_[sizeof(e.folder_) - 1] = '\0';
                     if (index >= e.count_ || !e.app_[0]) return;
                     each(e);
                     askFolder(index + 1, each);
                 });
}

int main(int argc, char** argv) {
    std::string open;                                   // --open <what>: from a notification or the search
    for (int i = 1; i + 1 < argc; ++i) if (std::strcmp(argv[i], "--open") == 0) open = argv[i + 1];
    // ── Appearance ─────────────────────────────────────────────────────────
    // (Parts: said again whenever the theme changes, here or elsewhere.)
    auto tile_dark = std::make_shared<settings::Part>([] {
        return settings::tile("Dark Mode", "Use dark colour scheme", std::make_shared<SwitchWidget>(ThemeManager::getInstance().isDarkMode(),
            [](bool v) { theme_set(v, ThemeManager::getInstance().accentIndex()); }));
    });
    auto tile_accent = std::make_shared<settings::Part>([] {
        return settings::choice("Accent Colour", std::make_shared<SegmentedControlWidget>(
            std::vector<std::string>{fbx::xkit::tr("Blue"), fbx::xkit::tr("Purple"), fbx::xkit::tr("Orange")}, ThemeManager::getInstance().accentIndex(),
            [](int idx) { if (idx >= 0 && idx < 3) theme_set(ThemeManager::getInstance().isDarkMode(), idx); }));
    });

    // The desktop's font: the standard, X Hangul (our own) for Korean text, or for Korean and
    // English, and X Hangul's style (shared/desktop_font.h). Each app reads it when it opens, so
    // it says when the change shows. The two are saved together, so nothing is sent before what
    // was saved is known: one choice would reset the other.
    auto font_seg_ref = std::make_shared<std::weak_ptr<SegmentedControlWidget>>();
    auto style_seg_ref = std::make_shared<std::weak_ptr<SegmentedControlWidget>>();
    auto font_now = std::make_shared<DesktopFontState>();
    auto font_known = std::make_shared<bool>(false);
    auto font_show = [font_seg_ref, style_seg_ref, font_now, font_known](const XBusMessage& resp) {   // (what was saved)
        std::memcpy(font_now.get(), resp.payload_, sizeof(*font_now));
        *font_known = true;
        if (auto seg = font_seg_ref->lock()) seg->setSelected(static_cast<int>(std::min(font_now->font_, 2u)));
        if (auto seg = style_seg_ref->lock()) {
            seg->setSelected(static_cast<int>(std::min(font_now->style_, 2u)));
            seg->setDisabled(font_now->font_ == 0);   // (the standard font has no styles)
        }
    };
    auto font_send = [font_show](const DesktopFontState& want) {
        g_xbus->Call("com.freebsdx.FontManager", static_cast<uint32_t>(FontManagerOpcode::SetDesktopFont),
                     {reinterpret_cast<const uint8_t*>(&want), sizeof(want)}, font_show);
    };
    auto font_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("Standard"), fbx::xkit::tr("Korean"), fbx::xkit::tr("Korean and English")}, 0,
        [font_now, font_known, font_send](int idx) {
            if (!g_xbus || !*font_known || idx < 0 || idx > 2) return;
            DesktopFontState want = *font_now;
            want.font_ = static_cast<uint32_t>(idx);
            font_send(want);
        },
        150.0f);   // ("Korean and English", in either language)
    *font_seg_ref = font_seg;
    auto style_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("Plain"), fbx::xkit::tr("Round"), fbx::xkit::tr("Serif")}, 0,
        [font_now, font_known, font_send](int idx) {
            if (!g_xbus || !*font_known || idx < 0 || idx > 2) return;
            DesktopFontState want = *font_now;
            want.style_ = static_cast<uint32_t>(idx);
            font_send(want);
        },
        150.0f);
    style_seg->setDisabled(true);
    *style_seg_ref = style_seg;
    // (The choices under the words, as the accent's: three of them are wider than the row's end.)
    auto font_col = std::make_shared<FlexColumn>(std::vector<std::shared_ptr<Widget>>{});
    auto font_words = std::make_shared<TextWidget>(
            fbx::xkit::tr("Our own font, still being made, for Korean text or for Korean and English. Apps you open from now on use it; sign out and back in to see it everywhere."),
            textSize(TextRole::Body));
    font_words->setWrap(true);   // (a long sentence, in a column: it has the card's width)
    font_col->addChild(font_words);
    font_col->addChild(std::make_shared<Spacer>(1.0f, fbx::xkit::space::s));
    font_col->addChild(font_seg);
    font_col->addChild(std::make_shared<Spacer>(1.0f, fbx::xkit::space::s));
    font_col->addChild(style_seg);
    auto tile_font = std::make_shared<ListTileWidget>();
    tile_font
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("X Hangul"), textSize(TextRole::Subtitle)))
        .setSubtitle(font_col);


    // ── Accessibility ──────────────────────────────────────────────────────
    // One setting each, shared with the shell's panels; the compositor applies
    // them at once and tells every app. Sent whole (A11yPanel), but for the text
    // size, which has four steps there's only an on/off for in it.
    auto a11y = std::make_shared<AccessibilitySettings>();
    a11y->magnifier_scale_    = 200;
    a11y->slow_keys_delay_ms_ = 300;
    a11y->cursor_size_        = 1;
    // Nothing is sent before the settings were read: it would reset the others.
    auto a11y_known = std::make_shared<bool>(false);
    auto a11y_send = [a11y, a11y_known]() {
        if (!g_xbus || !*a11y_known) return;
        g_xbus->Call("com.freebsdx.A11yPanel",
            static_cast<uint32_t>(AccessibilityPanelOpcode::SetSettings),
            {reinterpret_cast<const uint8_t*>(a11y.get()), sizeof(*a11y)}, nullptr);
    };
    auto a11y_switch = [a11y, a11y_send](uint32_t AccessibilitySettings::* field) {
        return std::make_shared<SwitchWidget>(false, [a11y, a11y_send, field](bool v) {
            (*a11y).*field = v ? 1u : 0u;
            a11y_send();
        });
    };
    auto a11y_contrast_sw  = a11y_switch(&AccessibilitySettings::high_contrast_);
    auto a11y_magnifier_sw = a11y_switch(&AccessibilitySettings::magnifier_);
    auto a11y_motion_sw    = a11y_switch(&AccessibilitySettings::reduce_motion_);
    auto a11y_reader_sw    = a11y_switch(&AccessibilitySettings::screen_reader_);
    auto a11y_sticky_sw    = a11y_switch(&AccessibilitySettings::sticky_keys_);
    auto a11y_slow_sw      = a11y_switch(&AccessibilitySettings::slow_keys_);
    auto a11y_bounce_sw    = a11y_switch(&AccessibilitySettings::bounce_keys_);

    auto a11y_text_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("Small"), fbx::xkit::tr("Normal"), fbx::xkit::tr("Large"), fbx::xkit::tr("Larger")}, 1,
        [a11y](int idx) {
            if (!g_xbus || idx < 0 || idx > 3) return;
            a11y->large_text_ = idx >= 2 ? 1u : 0u;   // the same setting, as A11yPanel has it
            AccessibilityFontRequest req{};
            req.preset_ = static_cast<uint32_t>(idx);
            g_xbus->Call("com.freebsdx.A11ySettings",
                static_cast<uint32_t>(AccessibilitySettingsOpcode::SetFontSize),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, nullptr);
        });
    auto a11y_cursor_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("Normal"), fbx::xkit::tr("Large"), fbx::xkit::tr("Larger"), fbx::xkit::tr("Largest")}, 0,
        [a11y, a11y_send](int idx) {
            if (idx < 0 || idx > 3) return;
            a11y->cursor_size_ = static_cast<uint32_t>(idx) + 1;
            a11y_send();
        });
    static constexpr uint32_t kZooms[]  = {150, 200, 300, 400};    // percent
    static constexpr uint32_t kDelays[] = {100, 300, 500, 1000};   // ms
    auto a11y_zoom_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("150%"), fbx::xkit::tr("200%"), fbx::xkit::tr("300%"), fbx::xkit::tr("400%")}, 1,
        [a11y, a11y_send](int idx) {
            if (idx < 0 || idx > 3) return;
            a11y->magnifier_scale_ = kZooms[idx];
            a11y_send();
        });
    auto a11y_delay_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("0.1 s"), fbx::xkit::tr("0.3 s"), fbx::xkit::tr("0.5 s"), fbx::xkit::tr("1 s")}, 1,
        [a11y, a11y_send](int idx) {
            if (idx < 0 || idx > 3) return;
            a11y->slow_keys_delay_ms_ = kDelays[idx];
            a11y_send();
        });

    // Show the settings as they are (read at start, and whenever one changes).
    auto a11y_show = [=](const AccessibilitySettings& st) {
        const auto nearest = [](const uint32_t (&steps)[4], uint32_t v) {
            int best = 0;
            for (int i = 1; i < 4; ++i)
                if (std::abs(static_cast<int>(steps[i]) - static_cast<int>(v)) <
                    std::abs(static_cast<int>(steps[best]) - static_cast<int>(v))) best = i;
            return best;
        };
        *a11y = st;
        *a11y_known = true;
        a11y_contrast_sw->setValue(st.high_contrast_ != 0);
        a11y_magnifier_sw->setValue(st.magnifier_ != 0);
        a11y_motion_sw->setValue(st.reduce_motion_ != 0);
        a11y_reader_sw->setValue(st.screen_reader_ != 0);
        a11y_sticky_sw->setValue(st.sticky_keys_ != 0);
        a11y_slow_sw->setValue(st.slow_keys_ != 0);
        a11y_bounce_sw->setValue(st.bounce_keys_ != 0);
        a11y_cursor_seg->setSelected(static_cast<int>(std::clamp(st.cursor_size_, 1u, 4u)) - 1);
        a11y_zoom_seg->setSelected(nearest(kZooms, st.magnifier_scale_));
        a11y_delay_seg->setSelected(nearest(kDelays, st.slow_keys_delay_ms_));
    };

    auto a11y_tile = [](const char* title, const char* what, std::shared_ptr<Widget> sw) {
        auto t = std::make_shared<ListTileWidget>();
        t->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr(title), textSize(TextRole::Subtitle)))
          .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr(what), textSize(TextRole::Body)))
          .setTrailing(std::move(sw));
        return t;
    };
    auto a11y_choice = [](const char* title, std::shared_ptr<Widget> seg) {
        auto t = std::make_shared<ListTileWidget>();
        t->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr(title), textSize(TextRole::Subtitle))).setSubtitle(std::move(seg));
        return t;
    };
    const std::vector<settings::Row> accessibility{
        {"contrast", a11y_tile("High Contrast", "Dark areas turn black and light text turns white", a11y_contrast_sw)},
        {"textsize", a11y_choice("Text Size", a11y_text_seg)},
        {"cursorsize", a11y_choice("Cursor Size", a11y_cursor_seg)},
        {"magnifier", a11y_tile("Magnifier", "Zoom the screen in around the pointer", a11y_magnifier_sw)},
        {"", a11y_choice("Magnifier Zoom", a11y_zoom_seg)},
        {"motion", a11y_tile("Reduce Motion", "Windows and scrolling move at once, without sliding", a11y_motion_sw)},
        {"reader", a11y_tile("Screen Reader", "Speak the control that has the keyboard", a11y_reader_sw)},
        {"stickykeys", a11y_tile("Sticky Keys", "Tap Ctrl, Shift, Alt or Super, then the other key; tap twice to lock", a11y_sticky_sw)},
        {"", a11y_tile("Slow Keys", "A key counts only once it's held for the key delay", a11y_slow_sw)},
        {"", a11y_tile("Bounce Keys", "Ignore the same key pressed again within the key delay", a11y_bounce_sw)},
        {"", a11y_choice("Key Delay", a11y_delay_seg)},
    };

    // ── Wallpaper ──────────────────────────────────────────────────────────
    // Shows the current/selected path (filled by the file picker). Also a
    // fallback: typing a path + Enter applies it directly, no picker needed.
    auto wallpaper_path_input = std::make_shared<TextInputWidget>("");
    settings::boxed(*wallpaper_path_input);
    wallpaper_path_input->setPlaceholder(fbx::xkit::tr("Type a path + Enter, or click Choose…"));
    wallpaper_path_input->setFixedSize(300.0f, 36.0f);

    // The one there is, kept by what the desktop says: it changes by itself too
    // (rotation), and what's typed in the field isn't one yet.
    auto wallpaper_now = std::make_shared<std::string>();
    // Fit mode: 0=Cover, 1=Contain, 2=Stretch, 3=Center. Changing it re-applies
    // the current wallpaper live (no need to re-pick the image).
    auto wallpaper_fit = std::make_shared<DropdownWidget>(
        std::vector<std::string>{fbx::xkit::tr("Cover"), fbx::xkit::tr("Contain"), fbx::xkit::tr("Stretch"), fbx::xkit::tr("Center")}, 0,
        [wallpaper_now](int idx) {
            if (!g_xbus) return;
            const std::string& path = *wallpaper_now;
            if (path.empty()) return;  // nothing set yet
            WallpaperSetRequest req{};
            std::strncpy(req.path_, path.c_str(), sizeof(req.path_) - 1);
            req.fit_mode_ = static_cast<uint32_t>(idx >= 0 ? idx : 0);
            g_xbus->Call("com.freebsdx.Wallpaper",
                static_cast<uint32_t>(WallpaperOpcode::SetWallpaper),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                [](const XBusMessage&) {});
        });

    g_wallpaper_now = [wallpaper_now, wallpaper_path_input, wallpaper_fit](const WallpaperSetRequest& r) {
        const std::string path = settings::str(r.path_);
        // (A path being typed stays.)
        if (wallpaper_path_input->text() == *wallpaper_now) wallpaper_path_input->setText(path);
        *wallpaper_now = path;
        if (r.fit_mode_ < 4) wallpaper_fit->setSelected(static_cast<int>(r.fit_mode_));
    };

    // Fallback path: typing an absolute path + Enter applies it with the current
    // fit mode, so the wallpaper is settable even without the file picker.
    wallpaper_path_input->setOnSubmit([wallpaper_fit](const std::string& path) {
        if (!g_xbus || path.empty()) return;
        WallpaperSetRequest req{};
        if (!settings::fits(req.path_, path)) return;
        int idx = wallpaper_fit->selected();
        req.fit_mode_ = static_cast<uint32_t>(idx >= 0 ? idx : 0);
        g_xbus->Call("com.freebsdx.Wallpaper",
            static_cast<uint32_t>(WallpaperOpcode::SetWallpaper),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });

    // Correlates the async FileChooser Response with this request (see OnBroadcast).
    auto wp_chooser_req = std::make_shared<uint32_t>(0);

    // "Choose…" opens the native file picker (image filter); the selection is
    // applied as the wallpaper in the FileChooser Response handler (OnBroadcast),
    // using whatever fit mode is selected at that point.
    auto wallpaper_set_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Choose…"),
        [wp_chooser_req]() {
            if (!g_xbus) return;
            FileChooserRequest req{};
            req.opcode_ = static_cast<uint32_t>(FileChooserOpcode::OpenFile);
            std::strncpy(req.title_, "Choose Wallpaper", sizeof(req.title_) - 1);
            std::strncpy(req.filter_mime_, "image/*", sizeof(req.filter_mime_) - 1);
            // (The desktop numbers it, and says the number at once: the answer has that one.)
            *wp_chooser_req = 0;
            settings::call("FileChooser", FileChooserOpcode::OpenFile, req, [wp_chooser_req](const XBusMessage& m) {
                *wp_chooser_req = settings::as<FileChooserResponse>(m).request_id_;
            });
        });

    auto wallpaper_clear_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Clear"),
        [wallpaper_path_input]() {
            if (!g_xbus) return;
            wallpaper_path_input->setText(fbx::xkit::tr(""));
            WallpaperSetRequest req{};  // path_[0] == '\0' → clear wallpaper
            g_xbus->Call("com.freebsdx.Wallpaper",
                static_cast<uint32_t>(WallpaperOpcode::SetWallpaper),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                [](const XBusMessage&) {});
        });

    // Explicit sizes so the buttons are reliably visible and hit-testable.
    wallpaper_set_btn->setFixedSize(104.0f, 34.0f);
    wallpaper_clear_btn->setFixedSize(76.0f, 34.0f);

    auto wallpaper_btn_row = std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{
        wallpaper_set_btn, std::make_shared<Spacer>(8, 1), wallpaper_clear_btn});

    // The desktop's own pictures, to choose by a click: with the fit there is.
    auto wallpaper_own = settings::ownBackgrounds([wallpaper_fit](const std::string& path) {
        if (!g_xbus) return;
        WallpaperSetRequest req{};
        if (!settings::fits(req.path_, path)) return;
        const int idx = wallpaper_fit->selected();
        req.fit_mode_ = static_cast<uint32_t>(idx >= 0 ? idx : 0);
        g_xbus->Call("com.freebsdx.Wallpaper",
            static_cast<uint32_t>(WallpaperOpcode::SetWallpaper),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });

    if (!wallpaper_own) wallpaper_own = std::make_shared<Spacer>(1, 1);   // (none installed)

    // Only the path preview goes in the ListTile subtitle; the fit dropdown and
    // the button row are their own full-width section rows. Cramming all three
    // into the subtitle clipped the button row and left "Choose…" unclickable.
    auto tile_wallpaper = std::make_shared<ListTileWidget>();
    tile_wallpaper
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Wallpaper"), textSize(TextRole::Subtitle)))
        .setSubtitle(wallpaper_path_input);


    // ── Display ────────────────────────────────────────────────────────────
    auto brightness_slider = std::make_shared<SliderWidget>(0.75f, 0.0f, 1.0f,
        [](float v) {
            if (!g_xbus) return;
            BacklightState bs{};
            bs.level_ = static_cast<uint32_t>(v * 100.0f);
            g_xbus->Call("com.freebsdx.Backlight",
                static_cast<uint32_t>(BacklightOpcode::SetBrightness),
                {reinterpret_cast<const uint8_t*>(&bs), sizeof(bs)},
                [](const XBusMessage&) {});
        });

    auto tile_brightness = std::make_shared<ListTileWidget>();
    tile_brightness
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Brightness"), textSize(TextRole::Subtitle)))
        .setSubtitle(brightness_slider);

    auto nightshift_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        if (!g_xbus) return;
        NightLightEnableRequest req{};
        req.enabled_ = v ? 1u : 0u;
        g_xbus->Call("com.freebsdx.NightLight", static_cast<uint32_t>(NightLightOpcode::SetEnabled),
                     {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, nullptr);
    });
    auto tile_nightshift = std::make_shared<ListTileWidget>();
    tile_nightshift
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Night Shift"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr("Warmer colors, easier on the eyes at night"), textSize(TextRole::Body)))
        .setTrailing(nightshift_sw);

    // HiDPI scale selector
    auto scale_set = [](uint32_t pct) {
        ScreenScaleRequest req{};                       // (the laptop's own screen's)
        req.pct_ = pct;
        settings::call("Screens", ScreensOpcode::SetScale, req, [](const XBusMessage&) {});
    };

    auto scale_seg = std::make_shared<SegmentedControlWidget>(
        std::vector<std::string>{fbx::xkit::tr("1×"), fbx::xkit::tr("1.5×"), fbx::xkit::tr("2×")}, 0,
        [scale_set](int idx) {
            const uint32_t pct[] = {100, 150, 200};
            if (idx >= 0 && idx < 3) scale_set(pct[idx]);
        });

    auto tile_scale = std::make_shared<ListTileWidget>();
    tile_scale
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Display Scale (HiDPI)"), textSize(TextRole::Subtitle)))
        .setSubtitle(scale_seg);

    // How often the screen is drawn: only where it can be more than 60 times a second.
    auto rate = std::make_shared<RefreshRateState>();
    auto rate_box = std::make_shared<settings::Part>([rate]() -> settings::W {
        std::vector<std::string> names;
        int now = -1;
        for (uint32_t i = 0; i < std::min<uint32_t>(rate->count_, std::size(rate->rates_)); ++i) {
            if (rate->rates_[i] == rate->current_hz_) now = static_cast<int>(i);
            names.push_back(settings::trFormat("{0} Hz", rate->rates_[i]));
        }
        const auto set = [](uint32_t hz) {
            RefreshRateRequest req{};
            req.hz_ = hz;
            settings::call("RefreshRate", RefreshRateOpcode::SetRate, req, [](const XBusMessage& m) { if (g_rate_now) g_rate_now(m); });
        };
        auto pick = std::make_shared<DropdownWidget>(names, now, [rate, set](int i) {
            if (i >= 0 && i < static_cast<int>(rate->count_)) set(rate->rates_[i]);
        });
        pick->setAccessibilityLabel(fbx::xkit::tr("Refresh rate"));
        settings::Widgets all{pick};
        if (rate->back_to_hz_) {
            auto ask = settings::text(settings::trFormat("Keep {0} Hz? If you don't, it goes back to {1} Hz after {2} seconds.",
                                                         rate->current_hz_, rate->back_to_hz_, kRefreshRateKeepSecs), textSize(TextRole::Body));
            ask->setWrap(true);
            all.push_back(ask);
            auto keep = std::make_shared<ButtonWidget>(fbx::xkit::tr("Keep"), [] {
                settings::call("RefreshRate", RefreshRateOpcode::KeepRate, 0u, [](const XBusMessage& m) { if (g_rate_now) g_rate_now(m); });
            });
            auto back = std::make_shared<ButtonWidget>(fbx::xkit::tr("Go back"), [set, hz = rate->back_to_hz_] { set(hz); });
            all.push_back(settings::line({keep, back}));
        }
        return settings::column(std::move(all), 8);
    });
    auto tile_rate = settings::choice("Refresh rate", settings::column({
        settings::text("Faster is smoother, and uses more power", textSize(TextRole::Body)), rate_box}, 8));

    auto vrr_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        if (!g_xbus) return;
        DisplayVrrRequest req{};
        req.output_idx_ = 0;
        req.enabled_    = v ? 1u : 0u;
        g_xbus->Call("com.freebsdx.Display",
            static_cast<uint32_t>(DisplayOpcode::SetVrrEnabled),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });
    auto tile_vrr = std::make_shared<ListTileWidget>();
    tile_vrr
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Variable Refresh Rate"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(
            fbx::xkit::tr("Reduce tearing (FreeSync / G-Sync / AdaptiveSync)"), textSize(TextRole::Body)))
        .setTrailing(vrr_sw);

    auto hdr_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        if (!g_xbus) return;
        DisplayHdrRequest req{};
        req.output_idx_    = 0;
        req.enabled_       = v ? 1u : 0u;
        req.max_luminance_ = 1000u; // HDR10 standard: 1000 nits
        g_xbus->Call("com.freebsdx.Display",
            static_cast<uint32_t>(DisplayOpcode::SetHdrEnabled),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });
    auto tile_hdr = std::make_shared<ListTileWidget>();
    tile_hdr
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("HDR Output"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(
            fbx::xkit::tr("High Dynamic Range — HDR10, 10-bit wide-gamut (BT.2020)"), textSize(TextRole::Body)))
        .setTrailing(hdr_sw);


    // ── Network ────────────────────────────────────────────────────────────
    // Status label — updated from GetStatus on connect and NetworkChanged broadcasts.
    auto wifi_status_label = std::make_shared<TextWidget>(fbx::xkit::tr("Not connected"), textSize(TextRole::Body));
    auto wifi_sw = std::make_shared<SwitchWidget>(true, [](bool v) {
        if (!g_xbus) return;
        g_xbus->Call("com.freebsdx.Network",   // on again: back to the saved network
            static_cast<uint32_t>(v ? NetworkOpcode::Reconnect : NetworkOpcode::TurnOff), {},
            [](const XBusMessage&) {});
    });
    auto tile_wifi = std::make_shared<ListTileWidget>();
    tile_wifi
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Wi-Fi"), textSize(TextRole::Subtitle)))
        .setSubtitle(wifi_status_label)
        .setTrailing(wifi_sw);

    // Network list — populated by Scan; rebuilt on NetworkChanged broadcast.
    auto network_list_col = std::make_shared<FlexColumn>(
        std::vector<std::shared_ptr<Widget>>{});
    network_list_col->setArrowKeys(true);

    // Passphrase entry for secured networks (hidden until user taps a secured SSID).
    auto passphrase_input = std::make_shared<TextInputWidget>("");
    settings::boxed(*passphrase_input);
    passphrase_input->setPlaceholder(fbx::xkit::tr("Password (leave empty if it's saved)"));
    passphrase_input->setAccessibilityLabel(fbx::xkit::tr("Password"));
    passphrase_input->setPasswordMode(true);
    passphrase_input->setFixedSize(300.0f, 36.0f);
    auto selected_ssid   = std::make_shared<std::string>();
    // Which one it's for, then that it's being joined. (That it couldn't be is a notification.)
    auto connect_note    = std::make_shared<TextWidget>("", textSize(TextRole::Body));
    auto passphrase_part = std::make_shared<FlexColumn>(std::vector<std::shared_ptr<Widget>>{});
    auto join = [selected_ssid, passphrase_input, connect_note, part = std::weak_ptr<FlexColumn>(passphrase_part)]() {
            if (!g_xbus || selected_ssid->empty()) return;
            WifiConnectRequest req{};
            std::strncpy(req.ssid_, selected_ssid->c_str(), sizeof(req.ssid_) - 1);
            if (!settings::fits(req.passphrase_, passphrase_input->text())) return;
            g_xbus->Call("com.freebsdx.Network",
                static_cast<uint32_t>(NetworkOpcode::Connect),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                [](const XBusMessage&) {});
            passphrase_input->setText("");
            connect_note->setText(fbx::xkit::trf("Connecting to {0}…", {*selected_ssid}));
            if (auto p = part.lock()) p->setVisibility(false);
            XApplication::requestFrame();
        };
    auto connect_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Connect"), join);
    passphrase_input->setOnSubmit([join](const std::string&) { XApplication::post(join); });
    connect_btn->setPadding(12);
    auto passphrase_eye = std::make_shared<TextWidget>(ICON_EYE, textSize(TextRole::Body));
    auto passphrase_show = std::make_shared<ButtonWidget>(passphrase_eye);
    passphrase_show->setFixedSize(36.0f, 36.0f);
    auto show_passphrase = [passphrase_input, passphrase_eye, btn = std::weak_ptr<ButtonWidget>(passphrase_show)](bool shown) {
        passphrase_input->setPasswordMode(!shown);
        passphrase_eye->setText(shown ? ICON_EYE_OFF : ICON_EYE);
        if (auto b = btn.lock()) b->setAccessibilityLabel(fbx::xkit::tr(shown ? "Hide the password" : "Show the password"));
    };
    show_passphrase(false);
    passphrase_show->setOnPressed([passphrase_input, show_passphrase] {
        show_passphrase(passphrase_input->passwordMode());
        passphrase_input->focus();
        XApplication::requestFrame();
    });
    auto passphrase_row = std::make_shared<FlexRow>(
        std::vector<std::shared_ptr<Widget>>{passphrase_input, std::make_shared<Spacer>(8, 1), passphrase_show, std::make_shared<Spacer>(8, 1), connect_btn});
    passphrase_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
    passphrase_part->addChild(passphrase_row);
    passphrase_part->setVisibility(false);          // (until a network that wants one is chosen)

    auto scan_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Scan"), [network_list_col,
            connect_note]() {
        if (!g_xbus) return;
        connect_note->setText("");
        network_list_col->clearChildren();
        network_list_col->addChild(std::make_shared<TextWidget>(fbx::xkit::tr("Scanning…"), textSize(TextRole::Body)));
        WifiScanRequest req{};
        req.page_ = 0;
        g_xbus->Call("com.freebsdx.Network",
            static_cast<uint32_t>(NetworkOpcode::Scan),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });

    scan_btn->setPadding(12);
    auto tile_networks = std::make_shared<ListTileWidget>();
    tile_networks
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Networks"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<FlexColumn>(
            std::vector<std::shared_ptr<Widget>>{network_list_col, connect_note, passphrase_part}))
        .setTrailing(scan_btn);

    // Helper: a network of the last scan (each page has one) into the list; the first empties it.
    auto add_network = [network_list_col, passphrase_part, connect_note, show_passphrase,
                        passphrase_input, selected_ssid]
                       (const WifiScanPage& pg) {
        if (pg.page_ == 0) network_list_col->clearChildren();
        if (pg.page_ == 0 && !pg.valid_)
            network_list_col->addChild(std::make_shared<TextWidget>(fbx::xkit::tr("Nothing found"), textSize(TextRole::Body)));
        if (pg.valid_) {
            const auto& net = pg.network_;
            // How strong, as the taskbar's own shows it; then the name, and whether it's locked.
            const int dbm = net.signal_strength_;
            const std::string signal = fbx::shared::iconAt(ICON_WIFI, dbm > -50 ? 1.0 : dbm > -65 ? 0.67 : dbm > -80 ? 0.34 : 0.0);
            const std::string label = signal + "  " + net.ssid_ + (net.is_secure_ ? "  " ICON_LOCK : "");
            auto ssid_btn = std::make_shared<ButtonWidget>(label,
                [selected_ssid, passphrase_input, passphrase_part, connect_note, show_passphrase, net]() {
                    *selected_ssid = net.ssid_;
                    passphrase_input->setText("");
                    show_passphrase(false);
                    connect_note->setText(fbx::xkit::trf(net.is_secure_ ? "Connect to: {0}" : "Connecting to {0}…", {std::string(net.ssid_)}));
                    passphrase_part->setVisibility(net.is_secure_ != 0);
                    if (net.is_secure_) XApplication::post([passphrase_input] { passphrase_input->focus(); });   // (once it's there)
                    XApplication::requestFrame();
                    if (!net.is_secure_) {
                        // Open network: connect immediately
                        if (!g_xbus) return;
                        WifiConnectRequest req{};
                        std::strncpy(req.ssid_, net.ssid_, sizeof(req.ssid_) - 1);
                        g_xbus->Call("com.freebsdx.Network",
                            static_cast<uint32_t>(NetworkOpcode::Connect),
                            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                            [](const XBusMessage&) {});
                    }
                });
            ssid_btn->setKey(net.ssid_);
            network_list_col->addChild(ssid_btn);
        }
    };
    // Asked again whenever the network changes: an older answer still coming in is dropped.
    // The last scan's results: a new scan ends with NetworkChanged too, so asking for one
    // here would never stop.
    g_load_networks = [add_network, connect_note, passphrase_part] {
        if (!passphrase_part->isVisible()) connect_note->setText("");     // (joined, or not: it's said elsewhere)
        static uint32_t asked = 0;
        static std::function<void(uint32_t)> fetch;
        fetch = [add_network, mine = ++asked](uint32_t page) {
            WifiScanRequest req{};
            req.page_ = page;
            req.cached_only_ = 1;
            settings::call("Network", NetworkOpcode::Scan, req, [add_network, mine](const XBusMessage& m) {
                if (mine != asked) return;
                const auto pg = settings::as<WifiScanPage>(m);
                add_network(pg);
                if (pg.has_more_ && pg.page_ < 63) fetch(pg.page_ + 1);
                XApplication::requestFrame();
            });
        };
        fetch(0);
    };
    // Its page is up: what was found last, at once, and a new scan. (It used to be empty until
    // "Scan" was pressed.)
    static bool network_page = false;
    g_look_for_networks = [] {
        if (!network_page || !g_xbus) return;
        g_load_networks();
        settings::call("Network", NetworkOpcode::Scan, WifiScanRequest{}, [](const XBusMessage&) {});
    };

    // ── VPN ────────────────────────────────────────────────────────────────
    auto vpn_status_label = std::make_shared<TextWidget>(fbx::xkit::tr("Not connected"), textSize(TextRole::Body));

    auto vpn_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        if (!g_xbus) return;
        VpnConnectRequest req{};  // interface_="" → auto-select first .conf
        g_xbus->Call("com.freebsdx.VPN",
            static_cast<uint32_t>(v ? VpnOpcode::Connect : VpnOpcode::Disconnect),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });

    auto tile_vpn = std::make_shared<ListTileWidget>();
    tile_vpn
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("WireGuard VPN"), textSize(TextRole::Subtitle)))
        .setSubtitle(vpn_status_label)
        .setTrailing(vpn_sw);

    // Import config: TextInput for path + Import button.
    // Also accepts drag-and-drop of a .conf file from the Files app.
    auto vpn_import_input = std::make_shared<TextInputWidget>("");
    settings::boxed(*vpn_import_input);
    vpn_import_input->setPlaceholder(fbx::xkit::tr("Path to .conf  (or drag & drop)"));
    vpn_import_input->setFixedSize(380.0f, 36.0f);

    auto vpn_import_note = std::make_shared<TextWidget>(fbx::xkit::tr(""), textSize(TextRole::Body));
    auto vpn_import_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Import"),
        [vpn_import_input, vpn_import_note]() {
            if (!g_xbus) return;
            VpnImportRequest req{};
            if (!settings::fits(req.path_, vpn_import_input->text())) return;
            g_xbus->Call("com.freebsdx.VPN",
                static_cast<uint32_t>(VpnOpcode::ImportConfig),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                [vpn_import_input, vpn_import_note](const XBusMessage& resp) {
                    VpnImportResult st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    st.message_[sizeof(st.message_) - 1] = st.interface_[sizeof(st.interface_) - 1] = '\0';
                    vpn_import_note->setText(st.failed_ ? vpnRefusal(st.message_)
                                                        : fbx::xkit::trf("Added as {0}.", {st.interface_}));
                    if (!st.failed_) vpn_import_input->setText(fbx::xkit::tr(""));
                });
        });

    auto vpn_import_row = std::make_shared<FlexRow>(
        std::vector<std::shared_ptr<Widget>>{vpn_import_input, std::make_shared<Spacer>(8, 1), vpn_import_btn});
    vpn_import_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
    vpn_import_btn->setPadding(12);

    auto tile_vpn_import = std::make_shared<ListTileWidget>();
    tile_vpn_import
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Import Config"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<FlexColumn>(std::vector<std::shared_ptr<Widget>>{
            vpn_import_row, std::make_shared<Spacer>(1, 6), vpn_import_note}));


    // ── Bluetooth ──────────────────────────────────────────────────────────
    auto bt_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        if (!g_xbus) return;
        BluetoothEnableRequest req{};
        req.enabled_ = v ? 1u : 0u;
        g_xbus->Call("com.freebsdx.Bluetooth",
            static_cast<uint32_t>(BluetoothOpcode::SetEnabled),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });
    auto tile_bt = std::make_shared<ListTileWidget>();
    tile_bt
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Bluetooth"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr("Enable adapter"), textSize(TextRole::Body)))
        .setTrailing(bt_sw);

    // Device list — populated by ListDevices + DeviceFound broadcasts
    auto bt_device_col = std::make_shared<FlexColumn>(
        std::vector<std::shared_ptr<Widget>>{});

    // Under the list: "Scanning…" from Scan until the adapter says the scan is over.
    auto bt_scan_note = std::make_shared<TextWidget>("", textSize(TextRole::Body));
    bt_scan_note->setWrap(true);
    g_bt_note = [bt_scan_note](const std::string& why) { bt_scan_note->setText(why); };
    g_bt_state = [bt_scan_note, bt_sw](const BluetoothState& st) {
        bt_sw->setValue(st.enabled_ != 0);
        bt_scan_note->setText(st.scanning_ ? fbx::xkit::tr("Scanning…") : "");
    };
    auto bt_scan_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Scan"), []() {
        if (!g_xbus) return;
        BluetoothState st{};
        st.enabled_ = 1;
        st.scanning_ = 1;
        if (g_bt_state) g_bt_state(st);
        g_xbus->Call("com.freebsdx.Bluetooth",
            static_cast<uint32_t>(BluetoothOpcode::Scan), {},
            [](const XBusMessage&) {});
    });

    bt_scan_btn->setPadding(12);
    auto tile_bt_scan = std::make_shared<ListTileWidget>();
    tile_bt_scan
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Devices"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<FlexColumn>(std::vector<std::shared_ptr<Widget>>{bt_device_col, bt_scan_note}))
        .setTrailing(bt_scan_btn);


    // ── System ─────────────────────────────────────────────────────────────
    auto tile_about = std::make_shared<ListTileWidget>();
    tile_about
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("About This Device"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::trf("FreeBSD-X 1.0 on {0}", {os_release()}), textSize(TextRole::Body)));

    // The first-sign-in welcome (#41), whenever it's wanted again ("again": not a first
    // sign-in, so it leaves welcome.done alone).
    auto welcome_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Run the Welcome"), []() {
        if (!g_xbus) return;
        ShellLaunchRequest r{};
        std::strncpy(r.app_id_, "com.freebsdx.welcome", sizeof(r.app_id_) - 1);
        std::strncpy(r.file_path_, "again", sizeof(r.file_path_) - 1);
        g_xbus->Call("com.freebsdx.Shell", static_cast<uint32_t>(ShellOpcode::LaunchWithFile),
                     {reinterpret_cast<const uint8_t*>(&r), sizeof(r)}, nullptr);
    });
    welcome_btn->setAccessibilityLabel(fbx::xkit::tr("Run the welcome again"));
    auto tile_welcome = std::make_shared<ListTileWidget>();
    tile_welcome
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Run the welcome again"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr("The first-sign-in setup: name, Wi-Fi, look, picture, privacy, taskbar"), textSize(TextRole::Body)))
        .setTrailing(welcome_btn);

    // What the apps remember (their zoom, volume, recent colours, where their windows
    // were). It asks first; the note then says it's done.
    auto reset_row = std::make_shared<FlexColumn>();
    auto reset_note = std::make_shared<TextWidget>(
        fbx::xkit::tr("Puts back every app's own settings, window size and place. Your files, notes and contacts stay."), textSize(TextRole::Body));
    auto reset_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Reset App Settings"), [reset_row, reset_note]() {
        reset_row->clearChildren();
        auto go = std::make_shared<ButtonWidget>(fbx::xkit::tr("Reset Them"), [reset_row, reset_note]() {
            reset_row->clearChildren();
            if (!g_xbus) return;
            g_xbus->Call("com.freebsdx.AppSettings", static_cast<uint32_t>(AppSettingsOpcode::ResetAll), {},
                [reset_note](const XBusMessage&) {
                    reset_note->setText(fbx::xkit::tr("Done. Each app starts afresh the next time you open it."));
                });
        });
        auto no = std::make_shared<ButtonWidget>(fbx::xkit::tr("Cancel"), [reset_row]() { reset_row->clearChildren(); });
        for (const auto& b : {go, no}) b->setPadding(12);
        reset_row->addChild(std::make_shared<Spacer>(1, 10));
        reset_row->addChild(std::make_shared<TextWidget>(fbx::xkit::tr("Reset what every app remembers? This can't be undone."), textSize(TextRole::Body)));
        reset_row->addChild(std::make_shared<Spacer>(1, 6));
        reset_row->addChild(std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{
            go, std::make_shared<Spacer>(8, 1), no}));
    });
    reset_btn->setPadding(12);
    auto tile_reset = std::make_shared<ListTileWidget>();
    tile_reset->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("App Settings"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<FlexColumn>(std::vector<std::shared_ptr<Widget>>{
            reset_note, std::make_shared<Spacer>(1, 8), reset_btn, reset_row}));

    // The folders the players may read, and the one Code works in: which, and taking them back.
    auto folder_col = std::make_shared<FlexColumn>();
    g_load_folders = [folder_col]() {
        folder_col->clearChildren();
        auto none = std::make_shared<TextWidget>(fbx::xkit::tr("No app has one."), textSize(TextRole::Body));
        folder_col->addChild(none);
        static uint32_t asked = 0;                       // (an older list still coming in is dropped)
        askFolder(0, [folder_col, none, mine = ++asked](const MediaFolderEntry& e) {
            if (mine != asked) return;
            none->setVisibility(false);
            const std::string app = e.app_;
            const std::string name = app == "musicplayer" ? fbx::xkit::tr("Music Player") : app == "videoplayer" ? fbx::xkit::tr("Video Player") : app == "imageviewer" ? fbx::xkit::tr("Image Viewer") : app == "code" ? fbx::xkit::tr("Code") : app;
            auto text = std::make_shared<TextWidget>(fbx::xkit::trf(app == "code" ? "{0} may read and change {1}" : "{0} may read {1}", {name, e.folder_}), textSize(TextRole::Body));
            auto stop = std::make_shared<ButtonWidget>(fbx::xkit::tr("Take Back"), [app]() {
                if (!g_xbus) return;
                MediaFolderEntry r{};
                std::strncpy(r.app_, app.c_str(), sizeof(r.app_) - 1);
                g_xbus->Call("com.freebsdx.MediaFolder", static_cast<uint32_t>(MediaFolderOpcode::Revoke),
                             {reinterpret_cast<const uint8_t*>(&r), sizeof(r)}, [](const XBusMessage&) { if (g_load_folders) g_load_folders(); });
            });
            stop->setPadding(10);
            stop->setAccessibilityLabel(fbx::xkit::trf("Take the folder back from {0}", {name}));
            folder_col->addChild(std::make_shared<Spacer>(1, 8));
            folder_col->addChild(text);
            folder_col->addChild(std::make_shared<Spacer>(1, 4));
            folder_col->addChild(stop);
        });
    };
    auto tile_folders = std::make_shared<ListTileWidget>();
    tile_folders->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Folders Apps May Use"), textSize(TextRole::Subtitle))).setSubtitle(folder_col);


    // ── Developer access ───────────────────────────────────────────────────
    // xscreenshot, a command that captures the screen for whoever works in a
    // terminal (or a coding agent there): off until turned on here, as USB
    // debugging is on a phone. Each capture is announced; the lock screen and the
    // login screen are never captured (the compositor's dev_capture.h).
    auto dev_capture_sw = std::make_shared<SwitchWidget>(false, [](bool v) {
        cfg_set("developer.screen_capture", v ? "1" : "0");
    });
    auto tile_dev_capture = std::make_shared<ListTileWidget>();
    tile_dev_capture
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Screen Capture from the Terminal"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr("xscreenshot may save what's on the screen. Each capture is shown."), textSize(TextRole::Body)))
        .setTrailing(dev_capture_sw);
    // ── USB sticks and cards ───────────────────────────────────────────────
    auto sticks_sw = std::make_shared<SwitchWidget>(false, [](bool on) { cfg_set("sticks.open", on ? "1" : "0"); });
    sticks_sw->setAccessibilityLabel(fbx::xkit::tr("Open USB sticks and cards when they're plugged in"));
    auto tile_sticks = std::make_shared<ListTileWidget>();
    tile_sticks
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Open them when they're plugged in"), textSize(TextRole::Subtitle)))
        .setSubtitle(std::make_shared<TextWidget>(fbx::xkit::tr("When off, you're asked each time. Nothing on one ever starts by itself."), textSize(TextRole::Body)))
        .setTrailing(sticks_sw);


    // ── Power ──────────────────────────────────────────────────────────────
    // Battery status — label updated from GetPowerState on connect.
    auto battery_label = std::make_shared<TextWidget>(fbx::xkit::tr("Battery: —"), textSize(TextRole::Body));
    auto tile_battery = std::make_shared<ListTileWidget>();
    tile_battery
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Battery"), textSize(TextRole::Subtitle)))
        .setSubtitle(battery_label);

    // Sleep timeout — Never / 5 m / 15 m / 30 m / 1 hr, as a compact stepper
    // (index 0..4; default Never). The formatter shows the label; onChanged maps
    // the index to the backend's seconds value.
    // A laptop has one for each: plugged in and on battery (a desktop only the first).
    static const char* kSleepLabels[] = {"Never", "5 m", "15 m", "30 m", "1 hr"};
    static const uint32_t kSleepSeconds[] = {0, 5*60, 15*60, 30*60, 60*60};
    const auto sleepStepper = [](PowerSource which) {
        auto st = std::make_shared<StepperWidget>(0, 0, 4, 1, [which](float v) {
            if (!g_xbus) return;
            int idx = static_cast<int>(v);
            PowerSleepTimeoutRequest req{};
            req.seconds_ = kSleepSeconds[idx >= 0 && idx < 5 ? idx : 2];
            req.which_ = static_cast<uint32_t>(which);
            g_xbus->Call("com.freebsdx.Power",
                static_cast<uint32_t>(PowerOpcode::SetSleepTimeout),
                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                [](const XBusMessage&) {});
        });
        st->setWidth(150.0f);
        st->setFormatter([](float v) {
            int idx = static_cast<int>(v);
            return fbx::xkit::tr(kSleepLabels[idx >= 0 && idx < 5 ? idx : 0]);
        });
        return st;
    };
    auto sleep_stepper = sleepStepper(PowerSource::PluggedIn), sleep_stepper_battery = sleepStepper(PowerSource::OnBattery);
    auto sleep_title = std::make_shared<TextWidget>(fbx::xkit::tr("Sleep After, Plugged In"), textSize(TextRole::Subtitle));
    auto tile_sleep = std::make_shared<ListTileWidget>();
    tile_sleep
        ->setTitle(sleep_title)
        .setSubtitle(sleep_stepper);
    auto tile_sleep_battery = std::make_shared<ListTileWidget>();
    tile_sleep_battery
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Sleep After, On Battery"), textSize(TextRole::Subtitle)))
        .setSubtitle(sleep_stepper_battery);
    g_sleep_now = [sleep_stepper, sleep_stepper_battery](uint32_t plugged, uint32_t battery) {
        for (int i = 0; i < 5; ++i) {
            if (plugged == kSleepSeconds[i]) sleep_stepper->setValue(static_cast<float>(i));
            if (battery == kSleepSeconds[i]) sleep_stepper_battery->setValue(static_cast<float>(i));
        }
    };

    // Lid close action
    auto lid_group = RadioGroupController::create();
    auto lid_row = radio_row(lid_group, {"Nothing", "Sleep", "Shut Down"});
    lid_group->select(0);
    static const PowerLidAction kLidActions[] = {PowerLidAction::DoNothing, PowerLidAction::Suspend, PowerLidAction::Shutdown};
    lid_group->subscribe([](int idx) {
        if (!g_xbus || idx < 0 || idx > 2) return;
        PowerLidPolicyRequest req{};
        req.action_ = static_cast<uint32_t>(kLidActions[idx]);
        g_xbus->Call("com.freebsdx.Power",
            static_cast<uint32_t>(PowerOpcode::SetLidPolicy),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });
    auto tile_lid = std::make_shared<ListTileWidget>();
    tile_lid
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("When Lid Closes"), textSize(TextRole::Subtitle)))
        .setSubtitle(lid_row);

    // Power action buttons
    auto btn_sleep = std::make_shared<ButtonWidget>(fbx::xkit::tr("Sleep"), [](){
        if (!g_xbus) return;
        g_xbus->Call("com.freebsdx.Power",
            static_cast<uint32_t>(PowerOpcode::Suspend), {}, [](const XBusMessage&) {});
    });
    // These two ask first: the row under the buttons says what, and waits for a yes.
    auto power_ask = std::make_shared<FlexColumn>();
    auto askPower = [power_ask](const char* question, const char* yes, const char* service, uint32_t op) {
        power_ask->clearChildren();
        auto label = std::make_shared<TextWidget>(fbx::xkit::tr(question), textSize(TextRole::Body));
        auto go = std::make_shared<ButtonWidget>(fbx::xkit::tr(yes), [power_ask, service, op]() {
            // The shell sees to it that nothing unsaved is lost (this app may be closed for
            // it); without one it's done from here.
            const DesktopLeave leave{op == static_cast<uint32_t>(SystemOpcode::Shutdown) && std::strcmp(service, "com.freebsdx.System") == 0 ? 1u : 0u, 0u};
            if (g_xbus) g_xbus->Call("com.freebsdx.Session", static_cast<uint32_t>(DesktopSessionOpcode::Leave), {reinterpret_cast<const uint8_t*>(&leave), sizeof(leave)},
                                     [service, op](const XBusMessage& m) {
                DesktopLeave said{};
                std::memcpy(&said, m.payload_, sizeof(said));
                if (!said.taken_ && g_xbus) g_xbus->Call(service, op, {}, [](const XBusMessage&) {});
            });
            power_ask->clearChildren();
        });
        auto no = std::make_shared<ButtonWidget>(fbx::xkit::tr("Cancel"), [power_ask]() { power_ask->clearChildren(); });
        for (const auto& b : {go, no}) b->setPadding(12);
        power_ask->addChild(std::make_shared<Spacer>(1, 10));
        power_ask->addChild(label);
        power_ask->addChild(std::make_shared<Spacer>(1, 6));
        power_ask->addChild(std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{
            go, std::make_shared<Spacer>(8, 1), no}));
    };
    auto btn_restart = std::make_shared<ButtonWidget>(fbx::xkit::tr("Restart"), [askPower](){
        askPower("Restart the computer? Save your work first.", "Restart Now", "com.freebsdx.Power",
                 static_cast<uint32_t>(PowerOpcode::Reboot));
    });
    auto btn_shutdown = std::make_shared<ButtonWidget>(fbx::xkit::tr("Shut Down"), [askPower](){
        askPower("Shut the computer down? Save your work first.", "Shut Down Now", "com.freebsdx.System",
                 static_cast<uint32_t>(SystemOpcode::Shutdown));
    });
    for (const auto& b : {btn_sleep, btn_restart, btn_shutdown}) b->setPadding(12);
    auto power_buttons = std::make_shared<FlexRow>(std::vector<std::shared_ptr<Widget>>{
        btn_sleep, std::make_shared<Spacer>(8, 1),
        btn_restart, std::make_shared<Spacer>(8, 1),
        btn_shutdown,
    });
    auto tile_power_btns = std::make_shared<ListTileWidget>();
    tile_power_btns->setSubtitle(std::make_shared<FlexColumn>(
        std::vector<std::shared_ptr<Widget>>{power_buttons, power_ask}));


    // ── Power Profiles ─────────────────────────────────────────────────────────
    auto cpu_freq_label = std::make_shared<TextWidget>(fbx::xkit::tr("CPU: — MHz"), textSize(TextRole::Body));
    cpu_freq_label->setColor(ThemeRole::TextSecondary);

    auto profile_group = RadioGroupController::create();
    auto profile_row = radio_row(profile_group, {"Performance", "Balanced", "Power-Saver", "Emergency"});
    profile_group->select(1); // default: Balanced
    // Only what's pressed here is sent. On battery the desktop saves power by itself, until it's
    // plugged in again: shown here and sent back, it would be the user's own choice, and stay.
    auto profile_known = std::make_shared<bool>(false);
    profile_group->subscribe([profile_known](int idx) {
        if (!g_xbus || !*profile_known || idx < 0 || idx > 3) return;
        PowerProfileRequest req{};
        req.profile_ = static_cast<uint32_t>(idx);
        g_xbus->Call("com.freebsdx.PowerProfile",
            static_cast<uint32_t>(PowerProfileOpcode::SetProfile),
            {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
            [](const XBusMessage&) {});
    });

    g_profile_now = [profile_group, profile_known, cpu_freq_label](const PowerProfileState& ps) {
        *profile_known = false;
        profile_group->select(static_cast<int>(ps.profile_));
        *profile_known = true;
        if (ps.cpu_freq_mhz_ == 0) return;
        const std::string now = std::to_string(ps.cpu_freq_mhz_), most = std::to_string(ps.cpu_max_mhz_);
        const std::string txt = ps.cpu_max_mhz_ > 0 ? fbx::xkit::trf("CPU: {0} MHz  (max {1} MHz)", {now, most}) : fbx::xkit::trf("CPU: {0} MHz", {now});
        cpu_freq_label->setText(txt);
    };

    auto tile_profile = std::make_shared<ListTileWidget>();
    tile_profile
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("CPU Power Profile"), textSize(TextRole::Subtitle)))
        .setSubtitle(profile_row);

    auto tile_cpu_freq = std::make_shared<ListTileWidget>();
    tile_cpu_freq->setSubtitle(cpu_freq_label);


    // ── Seats ──────────────────────────────────────────────────────────────────
    auto seats_label = std::make_shared<TextWidget>(fbx::xkit::tr("Loading seat information…"), textSize(TextRole::Body));
    seats_label->setColor(ThemeRole::TextSecondary);

    auto tile_seats_info = std::make_shared<ListTileWidget>();
    tile_seats_info->setSubtitle(seats_label);


    // ── Lock Screen ────────────────────────────────────────────────────────────
    auto lock_group = RadioGroupController::create();
    static const uint32_t kLockSeconds[] = {0, 1*60, 5*60, 10*60, 30*60, 60*60};
    auto lock_row = radio_row(lock_group, {"Never", "1 m", "5 m", "10 m", "30 m", "1 hr"});
    lock_group->select(3); // default: 10 min
    // What the compositor has, so one choice doesn't undo another.
    auto lock_policy = std::make_shared<ScreenLockPolicy>();
    lock_policy->enabled_ = lock_policy->require_password_ = lock_policy->lock_on_sleep_ = 1;
    lock_policy->timeout_seconds_ = 10 * 60;
    auto send_lock = [lock_policy]() {
        if (!g_xbus) return;
        g_xbus->Call("com.freebsdx.ScreenLock", static_cast<uint32_t>(ScreenLockOpcode::SetPolicy),
                     {reinterpret_cast<const uint8_t*>(lock_policy.get()), sizeof(*lock_policy)}, nullptr);
    };
    lock_group->subscribe([lock_policy, send_lock](int idx) {
        const uint32_t secs = kLockSeconds[idx >= 0 && idx < 6 ? idx : 3];
        const uint32_t on = secs ? 1u : 0u;
        if (lock_policy->enabled_ == on && (!on || lock_policy->timeout_seconds_ == secs)) return;   // as it is
        lock_policy->enabled_ = on;
        if (secs) lock_policy->timeout_seconds_ = secs;
        send_lock();
    });
    auto lock_bg_group = RadioGroupController::create();
    auto lock_bg_row = radio_row(lock_bg_group, {"Wallpaper", "Matrix Rain"});
    lock_bg_group->select(0);
    lock_bg_group->subscribe([lock_policy, send_lock](int idx) {
        const uint32_t bg = idx == 1 ? 2u : 1u;
        if (lock_policy->background_ == bg || lock_policy->background_ == 0) return;   // as it is, or not known yet
        lock_policy->background_ = bg;
        send_lock();
    });
    auto tile_lock_bg = std::make_shared<ListTileWidget>();
    tile_lock_bg
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Background"), textSize(TextRole::Subtitle)))
        .setSubtitle(lock_bg_row);

    static const uint32_t kOffSeconds[] = {0, 2*60, 5*60, 10*60, 30*60};
    // Each of them only sent once it's known (the first answer selects without sending).
    auto off_known = std::make_shared<bool>(false);
    const auto offGroup = [off_known](PowerSource which) {
        auto g = RadioGroupController::create();
        g->select(3);
        g->subscribe([which, off_known](int idx) {
            if (!g_xbus || !*off_known) return;
            ScreenTimeoutRequest req{};
            req.timeout_secs_ = kOffSeconds[idx >= 0 && idx < 5 ? idx : 3];
            req.which_ = static_cast<uint32_t>(which);
            g_xbus->Call("com.freebsdx.ScreenTimeout", static_cast<uint32_t>(ScreenTimeoutOpcode::SetTimeout),
                         {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, nullptr);
        });
        return g;
    };
    auto off_group = offGroup(PowerSource::PluggedIn), off_group_battery = offGroup(PowerSource::OnBattery);
    auto off_title = std::make_shared<TextWidget>(fbx::xkit::tr("Turn Screen Off After, Plugged In"), textSize(TextRole::Subtitle));
    auto tile_screen_off = std::make_shared<ListTileWidget>();
    tile_screen_off
        ->setTitle(off_title)
        .setSubtitle(radio_row(off_group, {"Never", "2 m", "5 m", "10 m", "30 m"}));
    auto tile_screen_off_battery = std::make_shared<ListTileWidget>();
    tile_screen_off_battery
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Turn Screen Off After, On Battery"), textSize(TextRole::Subtitle)))
        .setSubtitle(radio_row(off_group_battery, {"Never", "2 m", "5 m", "10 m", "30 m"}));
    g_off_now = [off_group, off_group_battery, off_known](uint32_t plugged, uint32_t battery) {
        *off_known = false;
        for (int i = 0; i < 5; ++i) {
            if (plugged == kOffSeconds[i]) off_group->select(i);
            if (battery == kOffSeconds[i]) off_group_battery->select(i);
        }
        *off_known = true;
    };
    // A desktop computer: one of each, named as before.
    g_power_rows = [sleep_title, off_title](bool desktop) {
        sleep_title->setText(desktop ? fbx::xkit::tr("Sleep After") : fbx::xkit::tr("Sleep After, Plugged In"));
        off_title->setText(desktop ? fbx::xkit::tr("Turn Screen Off After") : fbx::xkit::tr("Turn Screen Off After, Plugged In"));
    };

    auto tile_lock_timeout = std::make_shared<ListTileWidget>();
    tile_lock_timeout
        ->setTitle(std::make_shared<TextWidget>(fbx::xkit::tr("Lock Screen After"), textSize(TextRole::Subtitle)))
        .setSubtitle(lock_row);

    auto btn_lock_now = std::make_shared<ButtonWidget>(
        std::make_shared<TextWidget>(fbx::xkit::tr("Lock Now"), textSize(TextRole::Subtitle)),
        []() {
            if (!g_xbus) return;
            g_xbus->Call("com.freebsdx.Lock",
                static_cast<uint32_t>(LockOpcode::Lock), {}, nullptr);
        });
    btn_lock_now->setPadding(12);
    auto tile_lock_now = std::make_shared<ListTileWidget>();
    tile_lock_now->setSubtitle(btn_lock_now);


    // ── The pages ──────────────────────────────────────────────────────────
    static settings::Moved moved;
    static settings::Installed installed;
    static settings::Signing signing;
    static settings::Advanced advanced;
    static settings::Accounts accounts;
    static settings::Multitasking multitasking;
    static settings::Screens screens;
    static settings::Licences licences;
    static settings::Printers printers;
    static settings::Sharing sharing;
    static settings::Mobile mobile;
    static settings::Afresh afresh;
    static settings::Notices notices;
    static settings::Sound sound;
    const auto and_then = [](std::vector<settings::Section> a, std::vector<settings::Section> b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    };
    const auto with = [](settings::Page p, settings::Section s) {
        p.sections.push_back(std::move(s));
        return p;
    };
    static settings::Frame frame({
        {"network", ICON_NETWORK, "Network", and_then({{"Wi-Fi", {{"wifi", tile_wifi}, {"", tile_networks}}}, mobile.section(), {"VPN", {{"vpn", tile_vpn}, {"", tile_vpn_import}}}}, advanced.network())},
        {"bluetooth", ICON_HEADPHONES, "Bluetooth", {{"", {{"", tile_bt}, {"", tile_bt_scan}}}}},
        printers.page(),
        sharing.page(),
        {"display", ICON_MONITOR, "Display", {screens.section(), {"", {{"brightness", tile_brightness}, {"nightshift", tile_nightshift}, {"scale", tile_scale}, {"refresh", tile_rate}, {"vrr", tile_vrr}, {"hdr", tile_hdr}}}, advanced.display()}},
        {"appearance", ICON_HALF, "Appearance", {{"Colours", {{"darkmode", tile_dark}, {"accent", tile_accent}}}, {"Font", {{"font", tile_font}}},
                                            {"Wallpaper", {{"wallpaper", tile_wallpaper}, {"", wallpaper_fit}, {"", wallpaper_btn_row}, {"", wallpaper_own}}}, advanced.rotation(), multitasking.taskbar()}},
        multitasking.page(),
        {"sound", ICON_VOLUME, "Sound", and_then({sound.section()}, advanced.sound())},
        {"notifications", ICON_BELL, "Notifications", notices.sections()},
        {"power", ICON_BOLT, "Power", {{"", {{"battery", tile_battery}, {"sleep", tile_sleep}, {"sleepbattery", tile_sleep_battery}, {"lid", tile_lid}, {"leave", tile_power_btns}}},
                                  {"Speed", {{"profiles", tile_profile}, {"", tile_cpu_freq}}}, advanced.battery()}},
        {"lock", ICON_LOCK, "Lock Screen", {{"", {{"locktime", tile_lock_timeout}, {"screenoff", tile_screen_off}, {"screenoffbattery", tile_screen_off_battery}, {"lockbackground", tile_lock_bg}, {"", tile_lock_now}}}}},
        with(moved.mouse(), advanced.gestures()),
        with(with(moved.keyboard(), advanced.replacements()), advanced.keyLight()),
        moved.time(),
        {"apps", ICON_APPS, "Apps", and_then(and_then(and_then({installed.section()}, moved.apps()), advanced.apps()), {signing.section(), {"", {{"reset", tile_reset}}}})},
        accounts.page(),
        {"permissions", ICON_SHIELD, "App Permissions", and_then(and_then(moved.permissions(), {{"Files and Screen", {{"folders", tile_folders}, {"developer", tile_dev_capture}}}}), advanced.privacy())},
        {"storage", ICON_DRIVE, "Storage", {moved.storage(), {"USB Sticks and Cards", {{"sticks", tile_sticks}}}, advanced.clearing()}},
        {"accessibility", ICON_ACCESSIBILITY, "Accessibility", and_then({{"", accessibility}}, advanced.seeing())},
        {"remote", ICON_REMOTE, "Remote Desktop", advanced.remote()},
        {"system", ICON_INFO, "System", and_then({{"", {{"", tile_about}, {"welcome", tile_welcome}, {"seats", tile_seats_info}}}}, and_then(advanced.system(), {afresh.section(), licences.section()}))},
        advanced.page(),
    });
    g_battery_now = [battery_label](const PowerState& ps) {
        const bool none = ps.battery_state_ == 3;            // (a desktop computer)
        for (const char* row : {"battery", "lid", "sleepbattery", "screenoffbattery"}) frame.hide(row, none);
        if (g_power_rows) g_power_rows(none);
        if (none) { battery_label->setText(fbx::xkit::tr("No battery")); return; }
        const auto hm = [](uint32_t m) {
            return m >= 60 ? fbx::xkit::trf("{0} h {1} min", {std::to_string(m / 60), std::format("{:02}", m % 60)}) : fbx::xkit::trf("{0} min", {std::to_string(m)});
        };
        std::string how;
        if (ps.battery_state_ == 1)      how = ps.time_to_full_ != 0xFFFFFFFFu ? fbx::xkit::trf("Charging, full in {0}", {hm(ps.time_to_full_)}) : fbx::xkit::tr("Charging");
        else if (ps.battery_state_ == 2) how = fbx::xkit::tr(ps.battery_life_ >= 99 ? "Full" : "Plugged in, not charging");
        else if (ps.critical_)           how = fbx::xkit::tr("Nearly empty: plug in now");
        else if (ps.time_remaining_ != 0xFFFFFFFFu) how = fbx::xkit::trf("{0} left", {hm(ps.time_remaining_)});
        battery_label->setText(std::to_string(ps.battery_life_) + "%" + (how.empty() ? "" : " — " + how) + "  (" + fbx::xkit::tr(ps.on_ac_ ? "Plugged in" : "On battery") + ")");
    };
    frame.on_page = [](const std::string& id) {
        network_page = id == "network";
        if (g_look_for_networks) g_look_for_networks();
    };
    auto root = frame.build();
    g_screen = [vrr_sw, hdr_sw](const DisplayOutputInfo& o) {
        frame.hide("vrr", !o.vrr_capable_);
        frame.hide("hdr", !o.hdr_capable_);
        vrr_sw->setValue(o.vrr_enabled_ != 0);
        hdr_sw->setValue(o.hdr_enabled_ != 0);
    };
    g_rate_now = [rate, rate_box](const XBusMessage& m) {
        *rate = settings::as<RefreshRateState>(m);
        const uint32_t n = std::min<uint32_t>(rate->count_, std::size(rate->rates_));
        frame.hide("refresh", n < 2 || rate->rates_[n - 1] <= 60);
        rate_box->rebuild();
        XApplication::requestFrame();
    };
    for (const char* row : {"screens", "mainscreen", "screenplace", "monitorscale", "monitormode"}) frame.hide(row, true);   // (until a monitor's there)
    frame.hide("refresh", true);
    frame.hide("vrr", true);                            // (until it's known)
    frame.hide("hdr", true);
    // ── Asked from another app (the Assistant): "ask:dark=1" ────────────────
    // Any app may send one, so nothing changes until the person presses Allow
    // here, in Settings' own window; the card says what would change.
    auto ask_text = std::make_shared<TextWidget>(fbx::xkit::tr(""), textSize(TextRole::Subtitle));
    ask_text->setFlexGrow(1.0f);
    auto asked = std::make_shared<std::function<void()>>();
    auto asker = std::make_shared<std::string>();         // its reply number, if it gave one
    auto ask_row = std::make_shared<FlexRow>();
    // The row is in the page only while it asks: hidden, it would still take its
    // height (xkit lays out hidden widgets, buttons and all) and push the window down.
    auto ask_slot = std::make_shared<FlexColumn>();
    ask_slot->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    auto allow_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Allow"), [asked, asker, ask_slot] {
        ask_slot->clearChildren();
        if (*asked) (*asked)();
        if (*asked) answer_asker(*asker, true);
        *asked = nullptr;
        asker->clear();
    });
    allow_btn->setPadding(10);
    allow_btn->setBackgroundColor(ThemeRole::AccentFill);
    allow_btn->setColor(ThemeRole::OnAccent);
    auto deny_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Don't Allow"), [asked, asker, ask_slot] {
        ask_slot->clearChildren();
        if (*asked) answer_asker(*asker, false);
        *asked = nullptr;
        asker->clear();
    });
    deny_btn->setPadding(10);
    ask_row->addChild(ask_text);
    ask_row->addChild(allow_btn);
    ask_row->addChild(deny_btn);
    ask_row->setGap(8.0f);
    ask_row->setPadding(14.0f);
    ask_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
    ask_row->setBackgroundColor(ThemeRole::SurfaceRaised);
    g_ask_open = [ask_text, ask_row, ask_slot, asked, asker, brightness_slider, bt_sw, wifi_sw](const std::string& asked_for) {
        // "ask:dark=1;reply=7": ;reply= says where the answer goes (answer_asker).
        std::string what = asked_for, reply;
        if (const auto r = what.rfind(";reply="); r != std::string::npos) {
            reply = what.substr(r + 7);
            what.resize(r);
        }
        const auto eq = what.find('=');
        if (eq == std::string::npos) return;
        const std::string key = what.substr(4, eq - 4), value = what.substr(eq + 1);
        const bool on = value == "1" || value == "on";
        std::string doing;
        std::function<void()> act;
        if (key == "dark" && (on || value == "0" || value == "off")) {
            doing = on ? "turn on dark mode" : "turn off dark mode";
            act = [on] { theme_set(on, ThemeManager::getInstance().accentIndex()); };
        } else if (key == "brightness") {
            char* end = nullptr;
            const long level = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || *end || level < 0 || level > 100) return;
            doing = fbx::xkit::trf("set the screen brightness to {0}%", {std::to_string(level)});
            act = [level, brightness_slider] {
                BacklightState bs{};
                bs.level_ = static_cast<uint32_t>(level);
                g_xbus->Call("com.freebsdx.Backlight", static_cast<uint32_t>(BacklightOpcode::SetBrightness),
                             {reinterpret_cast<const uint8_t*>(&bs), sizeof(bs)}, [](const XBusMessage&) {});
                brightness_slider->setValue(static_cast<float>(level) / 100.0f);
            };
        } else if (key == "bluetooth" && (on || value == "0" || value == "off")) {
            doing = on ? "turn Bluetooth on" : "turn Bluetooth off";
            act = [on, bt_sw] {
                BluetoothEnableRequest req{};
                req.enabled_ = on ? 1u : 0u;
                g_xbus->Call("com.freebsdx.Bluetooth", static_cast<uint32_t>(BluetoothOpcode::SetEnabled),
                             {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, [](const XBusMessage&) {});
                bt_sw->setValue(on);
            };
        } else if (key == "wifi" && value == "off") {
            doing = "turn Wi-Fi off";
            act = [wifi_sw] {
                g_xbus->Call("com.freebsdx.Network", static_cast<uint32_t>(NetworkOpcode::TurnOff), {}, [](const XBusMessage&) {});
                wifi_sw->setValue(false);
            };
        } else if (key == "wifi" && !value.empty() && value.size() < sizeof(WifiConnectRequest{}.ssid_)) {
            doing = fbx::xkit::trf("connect to the Wi-Fi network “{0}” (with its saved password)", {value});
            act = [value] {
                WifiConnectRequest req{};
                std::strncpy(req.ssid_, value.c_str(), sizeof(req.ssid_) - 1);
                g_xbus->Call("com.freebsdx.Network", static_cast<uint32_t>(NetworkOpcode::Connect),
                             {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, [](const XBusMessage&) {});
            };
        } else {
            return;
        }
        if (*asked) answer_asker(*asker, false);           // a new question: the one before is a no
        *asked = [act] { if (g_xbus) act(); };
        *asker = reply;
        ask_text->setText(fbx::xkit::trf("Another app asks Settings to {0}.", {fbx::xkit::tr(doing)}));
        if (ask_slot->childCount() == 0) ask_slot->addChild(ask_row);
        XApplication::announce(fbx::xkit::trf("Another app asks Settings to {0}.", {fbx::xkit::tr(doing)}));
        XApplication::requestFrame();
    };
    XApplication::setOnOpen([](const std::string& what) {
        if (what.starts_with("ask:")) { if (g_ask_open) g_ask_open(what); return; }
        if (settings::Installed::isPackage(what)) { installed.package(what); return; }
        frame.open(what);
    });
    auto page = std::make_shared<FlexColumn>();
    page->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    page->addChild(ask_slot);
    root->setFlexGrow(1.0f);
    page->addChild(root);

    return XApplication::Run(page, "/tmp/freebsdx.sock", true, false,
        [font_show, sleep_stepper, lid_group, nightshift_sw,
         brightness_slider, bt_sw, bt_device_col,
         wifi_status_label, wifi_sw,
         vpn_status_label, vpn_sw, vpn_import_input,
         lock_group, lock_policy, lock_bg_group, off_group,
         seats_label,
         wallpaper_path_input, wallpaper_fit, wp_chooser_req, dev_capture_sw, sticks_sw,
         a11y_show, a11y_text_seg, scale_seg, open](XBusClient& xbus) {
            g_xbus = settings::g_bus = &xbus;
            XApplication::setTitle(fbx::xkit::tr("Settings"));
            moved.start(frame);
            installed.start(frame);
            signing.start();
            advanced.start(frame);
            accounts.start(frame);
            afresh.start(frame);
            multitasking.start();
            notices.start();
            sound.start();
            printers.start();
            sharing.start();
            mobile.start();
            if (open.starts_with("ask:")) { if (g_ask_open) g_ask_open(open); }
            else if (settings::Installed::isPackage(open)) installed.package(open);
            else frame.open(open);
            if (g_load_folders) g_load_folders();

            // ── Display scale: as it is ───────────────────────────────────────
            g_xbus->Call("com.freebsdx.Display",
                static_cast<uint32_t>(DisplayOpcode::QueryOutputs), {},
                [](const XBusMessage& m) { show_screen(m); });
            // (One that isn't offered here selects none.)
            screens.start(frame, [scale_seg](uint32_t pct) { scale_seg->setSelected(pct == 100 ? 0 : pct == 150 ? 1 : pct == 200 ? 2 : -1); });

            ask_rate();

            // ── Accessibility: as it's set ────────────────────────────────────
            g_xbus->Call("com.freebsdx.A11yPanel",
                static_cast<uint32_t>(AccessibilityPanelOpcode::GetSettings), {},
                [a11y_show](const XBusMessage& m) {
                    AccessibilitySettings st{};
                    std::memcpy(&st, m.payload_, sizeof(st));
                    a11y_show(st);
                });
            g_xbus->Call("com.freebsdx.A11ySettings",
                static_cast<uint32_t>(AccessibilitySettingsOpcode::GetSettings), {},
                [a11y_text_seg](const XBusMessage& m) {
                    AccessibilityQuickSettings st{};
                    std::memcpy(&st, m.payload_, sizeof(st));
                    a11y_text_seg->setSelected(static_cast<int>(std::min(st.font_size_preset_, 3u)));
                });

            // ── Developer access: as it's set ─────────────────────────────────
            {
                char key[256]{};
                std::strncpy(key, "developer.screen_capture", sizeof(key) - 1);
                g_xbus->Call("com.freebsdx.Configuration", 0x01,
                    {reinterpret_cast<const uint8_t*>(key), sizeof(key)},
                    [dev_capture_sw](const XBusMessage& m) {
                        dev_capture_sw->setValue(std::strncmp(reinterpret_cast<const char*>(m.payload_), "1", 2) == 0);
                    });
            }

            // ── USB sticks: as it's set ───────────────────────────────────────
            {
                char key[256]{};
                std::strncpy(key, "sticks.open", sizeof(key) - 1);
                g_xbus->Call("com.freebsdx.Configuration", 0x01, {reinterpret_cast<const uint8_t*>(key), sizeof(key)}, [sticks_sw](const XBusMessage& m) {
                    sticks_sw->setValue(std::strncmp(reinterpret_cast<const char*>(m.payload_), "1", 2) == 0);
                });
            }

            // ── Wallpaper: restore path + fit mode from server ────────────────
            g_xbus->Call("com.freebsdx.Wallpaper",
                static_cast<uint32_t>(WallpaperOpcode::GetWallpaper), {},
                [](const XBusMessage& resp) { if (g_wallpaper_now) g_wallpaper_now(settings::as<WallpaperSetRequest>(resp)); });

            // Subscribe to broadcasts: VpnChanged, NetworkChanged,
            // ProfileChanged, RemoteDesktop StatusChanged — all handled in one callback.
            g_xbus->OnBroadcast([vpn_status_label, vpn_sw,
                                  wifi_status_label, wifi_sw,
                                  wallpaper_path_input, wallpaper_fit,
                                  wp_chooser_req, a11y_show,
                                  a11y_text_seg, scale_seg, nightshift_sw](const XBusMessage& bcast) {
                moved.heard(bcast);
                installed.heard(bcast);
                signing.heard(bcast);
                advanced.heard(bcast);
                accounts.heard(bcast);
                notices.heard(bcast);
                sound.heard(bcast);
                mobile.heard(bcast);
                std::string svc(bcast.service_name_);
                uint32_t op = bcast.opcode_;

                // ── Bluetooth: a device found or changed; the adapter's power or scan ──
                if (svc == "com.freebsdx.Bluetooth") {
                    if (op == static_cast<uint32_t>(BluetoothOpcode::DeviceFound) ||
                        op == static_cast<uint32_t>(BluetoothOpcode::DeviceChanged)) {
                        if (g_load_bt_devices) g_load_bt_devices();
                    } else if (op == static_cast<uint32_t>(BluetoothOpcode::PairingDone)) {
                        BluetoothPairingDone done{};
                        std::memcpy(&done, bcast.payload_, sizeof(done));
                        if (g_bt_note)
                            g_bt_note(done.result_ == 0 ? "" : fbx::xkit::tr(done.result_ == -EHOSTDOWN
                                ? "It didn't answer. Is it on, near, and ready to pair?"
                                : "It wouldn't pair. Put it in pairing mode and try again."));
                        if (g_load_bt_devices) g_load_bt_devices();
                    } else if (op == static_cast<uint32_t>(BluetoothOpcode::PairingCode)) {
                        auto code = settings::as<BluetoothPairingCode>(bcast);
                        code.code_[sizeof(code.code_) - 1] = '\0';
                        if (g_bt_note) g_bt_note(fbx::xkit::trf("Type {0} on the keyboard, then press Enter.", {code.code_}));
                    } else if (op == static_cast<uint32_t>(BluetoothOpcode::StateChanged)) {
                        BluetoothState st{};
                        std::memcpy(&st, bcast.payload_, sizeof(st));
                        if (g_bt_state) g_bt_state(st);
                        if (g_load_bt_devices) g_load_bt_devices();
                    }
                    return;
                }

                if (svc == "com.freebsdx.Power" && op == static_cast<uint32_t>(PowerOpcode::PowerChanged)) {
                    if (g_battery_now) g_battery_now(settings::as<PowerState>(bcast));
                    return;
                }

                // (Sent on to everyone as it was set.)
                if (svc == "com.freebsdx.Wallpaper" && op == static_cast<uint32_t>(WallpaperOpcode::SetWallpaper)) {
                    if (g_wallpaper_now) g_wallpaper_now(settings::as<WallpaperSetRequest>(bcast));
                    return;
                }

                if (svc == "com.freebsdx.NightLight" && op == static_cast<uint32_t>(NightLightOpcode::StateChanged)) {
                    NightLightState st{};
                    std::memcpy(&st, bcast.payload_, sizeof(st));
                    nightshift_sw->setValue(st.enabled_ != 0);
                    return;
                }

                if (svc == "com.freebsdx.Display" &&
                        op == static_cast<uint32_t>(DisplayOpcode::OutputChanged)) {
                    show_screen(bcast);
                    ask_rate();                          // (another screen, with other rates)
                    return;
                }
                if (settings::is(bcast, "Screens", ScreensOpcode::Changed)) {
                    screens.tell(bcast);
                    return;
                }
                if (settings::is(bcast, "RefreshRate", RefreshRateOpcode::RateChanged)) {
                    if (g_rate_now) g_rate_now(bcast);
                    return;
                }

                // ── Accessibility, changed here or in the shell ───────────────
                if (svc == "com.freebsdx.A11yPanel" &&
                        op == static_cast<uint32_t>(AccessibilityPanelOpcode::SettingsChanged)) {
                    AccessibilitySettings st{};
                    std::memcpy(&st, bcast.payload_, sizeof(st));
                    a11y_show(st);
                    return;
                }
                if (svc == "com.freebsdx.A11ySettings" &&
                        op == static_cast<uint32_t>(AccessibilitySettingsOpcode::SettingsChanged)) {
                    AccessibilityQuickSettings st{};
                    std::memcpy(&st, bcast.payload_, sizeof(st));
                    a11y_text_seg->setSelected(static_cast<int>(std::min(st.font_size_preset_, 3u)));
                    return;
                }

                // ── Wallpaper file picker result ──────────────────────────────
                // Apply the chosen image with the currently-selected fit mode.
                if (svc == "com.freebsdx.FileChooser" &&
                        op == static_cast<uint32_t>(FileChooserOpcode::Response)) {
                    FileChooserResponse resp{};
                    std::memcpy(&resp, bcast.payload_, sizeof(resp));
                    if (!*wp_chooser_req || resp.request_id_ != *wp_chooser_req) return;
                    *wp_chooser_req = 0;
                    if (resp.cancelled_) return;
                    if (resp.path_[0] == '\0') return;
                    wallpaper_path_input->setText(std::string(resp.path_));
                    WallpaperSetRequest wreq{};
                    std::strncpy(wreq.path_, resp.path_, sizeof(wreq.path_) - 1);
                    int idx = wallpaper_fit->selected();
                    wreq.fit_mode_ = static_cast<uint32_t>(idx >= 0 ? idx : 0);
                    g_xbus->Call("com.freebsdx.Wallpaper",
                        static_cast<uint32_t>(WallpaperOpcode::SetWallpaper),
                        {reinterpret_cast<const uint8_t*>(&wreq), sizeof(wreq)},
                        [](const XBusMessage&) {});
                    return;
                }

                if (svc == "com.freebsdx.VPN" &&
                        op == static_cast<uint32_t>(VpnOpcode::VpnChanged)) {
                    VpnStatus st{};
                    std::memcpy(&st, bcast.payload_, sizeof(st));
                    vpn_sw->setValue(st.connected_ != 0);
                    if (st.connected_) {
                        std::string lbl = std::string(st.interface_);
                        if (st.ip_address_[0])
                            lbl += "  " + std::string(st.ip_address_);
                        vpn_status_label->setText(lbl);
                    } else {
                        vpn_status_label->setText(fbx::xkit::tr("Not connected"));
                    }
                } else if (svc == "com.freebsdx.Network" &&
                        op == static_cast<uint32_t>(NetworkOpcode::NetworkChanged)) {
                    NetworkStatus st{};
                    std::memcpy(&st, bcast.payload_, sizeof(st));
                    wifi_sw->setValue(st.is_connected_ && st.current_ssid_[0]);
                    wifi_sw->setDisabled(!st.wifi_);
                    if (st.is_connected_) {
                        std::string lbl = (st.current_ssid_[0] ? std::string(st.current_ssid_) : fbx::xkit::tr("Ethernet"))
                                        + "  " + std::string(st.ip_address_);
                        wifi_status_label->setText(lbl);
                    } else {
                        wifi_status_label->setText(fbx::xkit::tr("Not connected"));
                    }
                    if (g_load_networks) g_load_networks();
                } else if (svc == "com.freebsdx.PowerProfile" &&
                        op == static_cast<uint32_t>(PowerProfileOpcode::ProfileChanged)) {
                    if (g_profile_now) g_profile_now(settings::as<PowerProfileState>(bcast));
                }
            });

            // Fetch VPN status and subscribe to VpnChanged broadcasts.
            g_xbus->Call("com.freebsdx.VPN",
                static_cast<uint32_t>(VpnOpcode::GetStatus),
                {},
                [vpn_status_label, vpn_sw](const XBusMessage& resp) {
                    VpnStatus st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    vpn_sw->setValue(st.connected_ != 0);
                    if (st.connected_) {
                        std::string lbl = std::string(st.interface_);
                        if (st.ip_address_[0])
                            lbl += "  " + std::string(st.ip_address_);
                        vpn_status_label->setText(lbl);
                    } else {
                        vpn_status_label->setText(fbx::xkit::tr("Not connected"));
                    }
                });

            // Drag-and-drop: dropping a .conf from the Files app auto-fills the import path.
            XApplication::setOnDrop("text/uri-list",
                [vpn_import_input](float, float, const std::string& data) {
                    std::string path = data;
                    while (!path.empty() &&
                           (path.back() == '\n' || path.back() == '\r' || path.back() == ' '))
                        path.pop_back();
                    if (path.rfind("file://", 0) == 0) path = path.substr(7);
                    if (path.size() >= 5 && path.substr(path.size() - 5) == ".conf")
                        vpn_import_input->setText(path);
                });

            if (g_look_for_networks) g_look_for_networks();      // (the page was opened before this)

            // Fetch Wi-Fi status and register for NetworkChanged broadcasts.
            g_xbus->Call("com.freebsdx.Network",
                static_cast<uint32_t>(NetworkOpcode::GetStatus),
                {},
                [wifi_status_label, wifi_sw](const XBusMessage& resp) {
                    NetworkStatus st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    wifi_sw->setValue(st.is_connected_ && st.current_ssid_[0]);
                    wifi_sw->setDisabled(!st.wifi_);
                    if (st.is_connected_) {
                        std::string lbl = (st.current_ssid_[0] ? std::string(st.current_ssid_) : fbx::xkit::tr("Ethernet"))
                                        + "  " + std::string(st.ip_address_);
                        wifi_status_label->setText(lbl);
                    } else {
                        wifi_status_label->setText(fbx::xkit::tr("Not connected"));
                    }
                });

            // Fetch Bluetooth adapter state and paired device list.
            g_xbus->Call("com.freebsdx.Bluetooth",
                static_cast<uint32_t>(BluetoothOpcode::GetState),
                {},
                [bt_sw](const XBusMessage& resp) {
                    BluetoothState st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    bt_sw->setValue(st.enabled_ != 0);
                    frame.hide("bluetooth", !st.present_);
                });

            // The known and found devices, a page each. Asked again whenever one is
            // found or changes (the broadcasts below), so a newer answer wins: an
            // older one still coming in is dropped.
            g_load_bt_devices = [bt_device_col]() {
                static uint32_t asked = 0;
                const uint32_t mine = ++asked;
                static std::function<void(uint32_t)> fetch;
                static std::vector<BluetoothDevice> got;
                got.clear();
                fetch = [bt_device_col, mine](uint32_t page) {
                    if (!g_xbus) return;
                    g_xbus->Call("com.freebsdx.Bluetooth",
                        static_cast<uint32_t>(BluetoothOpcode::ListDevices),
                        {reinterpret_cast<const uint8_t*>(&page), sizeof(page)},
                        [bt_device_col, mine, page](const XBusMessage& resp) {
                            if (mine != asked) return;
                            const auto pg = settings::as<BluetoothDevicePage>(resp);
                            if (pg.count_ > 0) got.push_back(pg.devices_[0]);
                            if (pg.has_more_) { fetch(page + 1); return; }
                            showBluetoothDevices(*bt_device_col, got);
                        });
                };
                fetch(0);
            };
            g_load_bt_devices();

            // Initialise brightness slider from current hardware level.
            g_xbus->Call("com.freebsdx.Backlight",
                static_cast<uint32_t>(BacklightOpcode::GetBrightness),
                {},
                [brightness_slider](const XBusMessage& resp) {
                    BacklightState bs{};
                    std::memcpy(&bs, resp.payload_, sizeof(bs));
                    brightness_slider->setValue(
                        static_cast<float>(bs.level_) / 100.0f);
                    frame.hide("brightness", bs.none_ != 0);
                });

            // The desktop's font.
            g_xbus->Call("com.freebsdx.FontManager", static_cast<uint32_t>(FontManagerOpcode::GetDesktopFont), {}, font_show);

            // Fetch power state to populate battery tile and restore settings.
            g_xbus->Call("com.freebsdx.Power",
                static_cast<uint32_t>(PowerOpcode::GetPowerState),
                {},
                [](const XBusMessage& resp) { if (g_battery_now) g_battery_now(settings::as<PowerState>(resp)); });

            g_xbus->Call("com.freebsdx.NightLight",
                static_cast<uint32_t>(NightLightOpcode::GetState), {},
                [nightshift_sw](const XBusMessage& resp) {
                    NightLightState st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    nightshift_sw->setValue(st.enabled_ != 0);
                });

            g_xbus->Call("com.freebsdx.Power",
                static_cast<uint32_t>(PowerOpcode::GetSleepTimeout),
                {},
                [](const XBusMessage& resp) {
                    PowerSleepTimeoutRequest r{};
                    std::memcpy(&r, resp.payload_, sizeof(r));
                    if (g_sleep_now) g_sleep_now(r.plugged_in_secs_, r.on_battery_secs_);
                });

            g_xbus->Call("com.freebsdx.Power",
                static_cast<uint32_t>(PowerOpcode::GetLidPolicy),
                {},
                [lid_group](const XBusMessage& resp) {
                    PowerLidPolicyRequest r{};
                    std::memcpy(&r, resp.payload_, sizeof(r));
                    for (int i = 0; i < 3; ++i)
                        if (r.action_ == static_cast<uint32_t>(kLidActions[i])) lid_group->select(i);
                });

            // Fetch current power profile and CPU freq
            g_xbus->Call("com.freebsdx.PowerProfile",
                static_cast<uint32_t>(PowerProfileOpcode::GetProfile),
                {},
                [](const XBusMessage& resp) { if (g_profile_now) g_profile_now(settings::as<PowerProfileState>(resp)); });

            // Fetch seat list (page 0)
            g_xbus->Call("com.freebsdx.Seat",
                static_cast<uint32_t>(SeatOpcode::ListSeats),
                {},
                [seats_label](const XBusMessage& resp) {
                    SeatPage sp{};
                    std::memcpy(&sp, resp.payload_, sizeof(sp));
                    frame.hide("seats", sp.total_ < 2);           // (one is everyone's)
                    if (sp.valid_) {
                        std::string txt = std::string(sp.name_) + ":";
                        if (sp.has_keyboard_) txt += " keyboard";
                        if (sp.has_pointer_)  txt += " pointer";
                        if (sp.has_touch_)    txt += " touch";
                        if (sp.user_[0])      txt += "  (user: " + std::string(sp.user_) + ")";
                        if (sp.active_surface_)
                            txt += "  focus=" + std::to_string(sp.active_surface_);
                        seats_label->setText(txt);
                    } else {
                        seats_label->setText(fbx::xkit::tr("No seats detected"));
                    }
                });

            // The lock screen's and the screen's delays, as they are now.
            g_xbus->Call("com.freebsdx.ScreenLock",
                static_cast<uint32_t>(ScreenLockOpcode::GetPolicy), {},
                [lock_group, lock_policy, lock_bg_group](const XBusMessage& resp) {
                    ScreenLockPolicy p{};
                    std::memcpy(&p, resp.payload_, sizeof(p));
                    *lock_policy = p;
                    const uint32_t secs = p.enabled_ ? p.timeout_seconds_ : 0;
                    static const uint32_t kSecs[] = {0, 60, 5*60, 10*60, 30*60, 60*60};
                    for (int i = 0; i < 6; ++i)
                        if (secs == kSecs[i]) lock_group->select(i);
                    lock_bg_group->select(p.background_ == 2 ? 1 : 0);
                });
            g_xbus->Call("com.freebsdx.ScreenTimeout",
                static_cast<uint32_t>(ScreenTimeoutOpcode::GetTimeout), {},
                [](const XBusMessage& resp) {
                    ScreenTimeoutState st{};
                    std::memcpy(&st, resp.payload_, sizeof(st));
                    if (g_off_now) g_off_now(st.plugged_in_secs_, st.on_battery_secs_);
                });


        });
}
