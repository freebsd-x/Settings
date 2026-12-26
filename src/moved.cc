#include "moved.h"
#include "xkit/translator.h"
#include "xkit/local_time.h"
#include "xkit/application.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <format>
#include <fstream>
#include <iterator>
#include "shared/icons.h"

namespace settings {

using namespace fbx::shared;

namespace {

struct Layout { const char* code; const char* variant; const char* name; };
constexpr Layout kLayouts[] = {
    {"us", "", "English (US)"}, {"us", "dvorak", "English (US, Dvorak)"}, {"us", "colemak", "English (US, Colemak)"}, {"gb", "", "English (UK)"},
    {"kr", "", "Korean"}, {"jp", "", "Japanese"}, {"de", "", "German"}, {"ch", "", "Swiss"}, {"fr", "", "French"}, {"es", "", "Spanish"}, {"it", "", "Italian"},
    {"pt", "", "Portuguese"}, {"br", "", "Portuguese (Brazil)"}, {"se", "", "Swedish"}, {"no", "", "Norwegian"}, {"dk", "", "Danish"}, {"fi", "", "Finnish"},
    {"pl", "", "Polish"}, {"tr", "", "Turkish"}, {"ru", "", "Russian"}, {"ua", "", "Ukrainian"},
};
std::vector<std::string> layoutNames() {
    std::vector<std::string> v;
    for (const auto& l : kLayouts) v.push_back(l.name);
    return v;
}
constexpr uint32_t kDelays[] = {250, 500, 800}, kRates[] = {80, 33, 20};

template <size_t N>
int nearest(const uint32_t (&steps)[N], uint32_t v) {
    size_t best = 0;
    for (size_t i = 1; i < N; ++i)
        if (std::abs(static_cast<int>(steps[i]) - static_cast<int>(v)) < std::abs(static_cast<int>(steps[best]) - static_cast<int>(v))) best = i;
    return static_cast<int>(best);
}

// The button or switch for each of a list, one under another.
std::shared_ptr<FlexColumn> listOf(const char* none) {
    auto c = std::make_shared<FlexColumn>();
    c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    c->addChild(tile(none, ""));
    return c;
}
void addTo(const std::shared_ptr<FlexColumn>& c, W w, bool first) {
    if (first) c->clearChildren();
    else c->addChild(std::make_shared<DividerWidget>(0.5f));
    c->addChild(std::move(w));
}

std::string size(double bytes) {
    const char* unit[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    int u = 0;
    while (bytes >= 1000 && u < 5) { bytes /= 1000; ++u; }
    return std::format("{:.{}f} {}", bytes, u > 2 && bytes < 100 ? 1 : 0, unit[u]);
}

}  // namespace

Moved::Moved() {
    for (const char* p : {"/usr/share/zoneinfo/zone1970.tab", "/usr/share/zoneinfo/zone.tab"}) {
        std::ifstream f(p);
        if (!f) continue;
        zones_ = zonesFrom(std::string(std::istreambuf_iterator<char>(f), {}));
        break;
    }
    if (zones_.empty()) zones_ = zonesFrom("");
}

// ── Mouse and touchpad ──────────────────────────────────────────────────────────

Page Moved::mouse() {
    const auto send = [this] { if (pointer_known_) call("Pointer", PointerOpcode::SetConfig, pointer_); };
    speed_ = std::make_shared<StepperWidget>(5.0f, 1.0f, 10.0f, 1.0f, [this, send](float v) { pointer_.speed_ = static_cast<uint32_t>(std::lround(v)); send(); });
    speed_->setWidth(150.0f);
    speed_->setAccessibilityLabel(fbx::xkit::tr("Pointer Speed"));
    accel_ = std::make_shared<SwitchWidget>(true, [this, send](bool on) { pointer_.acceleration_ = on; send(); });
    tap_ = std::make_shared<SwitchWidget>(true, [this, send](bool on) { pointer_.tap_to_click_ = on; send(); });
    natural_ = std::make_shared<SwitchWidget>(false, [](bool on) { call("ScrollDir", ScrollDirOpcode::SetNatural, ScrollDirRequest{on ? 1u : 0u, {}}); });
    touchpad_ = std::make_shared<SwitchWidget>(true, [](bool on) { call("Touchpad", TouchpadOpcode::SetEnabled, TouchpadRequest{on ? 1u : 0u, {}}); });
    return {"mouse", ICON_MOUSE, "Mouse & Touchpad", {
        {"Pointer", {{"pointer", tile("Pointer Speed", "From 1, slow, to 10, fast", speed_)},
                     {"", tile("Faster when moved fast", "A quick move goes further than a slow one", accel_)}}},
        {"Scrolling", {{"scrolling", tile("Move the page with your fingers", "Off: as a mouse wheel does, the other way round", natural_)}}},
        {"Touchpad", {{"touchpad", tile("Touchpad", "Off: only a mouse moves the pointer", touchpad_)},
                      {"tap", tile("Tap to Click", "A light tap counts as a press", tap_)}}},
    }};
}

void Moved::askPointer() {
    call("Pointer", PointerOpcode::GetConfig, 0u, [this](const XBusMessage& m) { heard(m); });
    call("ScrollDir", ScrollDirOpcode::GetDir, 0u, [this](const XBusMessage& m) { heard(m); });
    call("Touchpad", TouchpadOpcode::GetState, 0u, [this](const XBusMessage& m) { heard(m); });
}

// ── Keyboard and languages ──────────────────────────────────────────────────────

Page Moved::keyboard() {
    layout_ = std::make_shared<DropdownWidget>(layoutNames(), 0, [](int i) {
        if (i < 0 || i >= static_cast<int>(std::size(kLayouts))) return;
        KeymapRequest r{};
        put(r.layout_, kLayouts[i].code);
        put(r.variant_, kLayouts[i].variant);
        call("Keymap", KeymapOpcode::SetLayout, r);
    }, "Another one");
    layout_->setAccessibilityLabel(fbx::xkit::tr("Keyboard Layout"));
    // The languages there are: as ImeService has them.
    languages_ = {"us-qwerty", "hangul-2beolsik"};
    language_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("As on the keys"), fbx::xkit::tr("Korean")}, 0, [this](int i) {
        if (i < 0 || i >= static_cast<int>(languages_.size())) return;
        ImSetRequest r{};
        put(r.name_, languages_[static_cast<size_t>(i)]);
        call("InputMethod", ImOpcode::SetActive, r);
    }, 130.0f);
    const auto send = [this] { if (repeat_.delay_ms_) call("Keymap", KeymapOpcode::SetRepeat, repeat_); };
    delay_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("Short"), fbx::xkit::tr("Normal"), fbx::xkit::tr("Long")}, 1,
                                                      [this, send](int i) { if (i >= 0 && i < 3) { repeat_.delay_ms_ = kDelays[i]; send(); } });
    rate_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("Slow"), fbx::xkit::tr("Normal"), fbx::xkit::tr("Fast")}, 1,
                                                     [this, send](int i) { if (i >= 0 && i < 3) { repeat_.interval_ms_ = kRates[i]; send(); } });
    auto try_it = std::make_shared<TextInputWidget>();
    boxed(*try_it);
    try_it->setPlaceholder(fbx::xkit::tr("Try it here"));
    try_it->setAccessibilityLabel(fbx::xkit::tr("Try the keyboard here"));
    try_it->setFixedSize(380, 36);
    shortcuts_ = listOf("One moment…");
    // Each in its own words, as a user who can't read the other one would look for it.
    words_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("English"), fbx::xkit::tr("한국어")}, 0, [](int i) {
        if (i < 0 || i >= static_cast<int>(std::size(kDesktopLocales))) return;
        LocaleSetRequest r{};
        put(r.locale_, kDesktopLocales[i]);
        call("Locale", LocaleOpcode::SetLocale, r);
    }, 110.0f);
    words_->setAccessibilityLabel(fbx::xkit::tr("Language"));
    return {"keyboard", ICON_KEYBOARD, "Keyboard & Languages", {
        {"Language", {{"words", choice("Language", column({text("The taskbar changes at once; each app, as it next opens", textSize(TextRole::Body)), words_}))}}},
        {"Typing", {{"layout", choice("Keyboard Layout", column({text("Which letter is on which key", textSize(TextRole::Body)), layout_}))},
                    {"language", choice("Input Language", column({text("What the letters you type become", textSize(TextRole::Body)), language_}))},
                    {"", try_it}}},
        {"A Key Held Down", {{"repeat", choice("Wait before it repeats", delay_)}, {"", choice("How fast it repeats", rate_)}}},
        {"Keyboard Shortcuts", {{"shortcuts", shortcuts_}}},
    }};
}

void Moved::askKeyboard() {
    call("Keymap", KeymapOpcode::GetLayout, 0u, [this](const XBusMessage& m) {
        const auto now = as<KeymapRequest>(m);
        int at = -1;
        for (size_t i = 0; i < std::size(kLayouts); ++i)
            if (str(now.layout_) == kLayouts[i].code && str(now.variant_) == kLayouts[i].variant) at = static_cast<int>(i);
        layout_->setSelected(at);
        XApplication::requestFrame();
    });
    call("Keymap", KeymapOpcode::GetRepeat, 0u, [this](const XBusMessage& m) {
        repeat_ = as<KeyRepeatState>(m);
        delay_->setSelected(nearest(kDelays, repeat_.delay_ms_));
        rate_->setSelected(nearest(kRates, repeat_.interval_ms_));
        XApplication::requestFrame();
    });
}

void Moved::askLanguages() {
    call("Locale", LocaleOpcode::GetLocale, 0u, [this](const XBusMessage& m) {
        const auto now = as<LocaleState>(m);
        for (size_t i = 0; i < std::size(kDesktopLocales); ++i)
            if (str(now.locale_) == kDesktopLocales[i]) words_->setSelected(static_cast<int>(i));
        XApplication::requestFrame();
    });
    call("InputMethod", ImOpcode::ListMethods, 0u, [this](const XBusMessage& m) {
        const auto p = as<ImPage>(m);
        for (uint32_t i = 0; i < std::min(p.count_, 3u); ++i)
            if (p.entries_[i].active_)
                if (const auto it = std::ranges::find(languages_, str(p.entries_[i].name_)); it != languages_.end()) language_->setSelected(static_cast<int>(it - languages_.begin()));
        XApplication::requestFrame();
    });
}

void Moved::askShortcuts(uint32_t page) {
    call("KeyboardShortcuts", KeyboardShortcutOpcode::ListShortcuts, page, [this, page](const XBusMessage& m) {
        const auto p = as<KeyShortcutPage>(m);
        if (!p.valid_ || page > 100) return;
        const std::string what = str(p.action_);
        auto on = std::make_shared<SwitchWidget>(p.enabled_ != 0, [what](bool v) {
            KeyShortcutRequest r{};
            put(r.action_, what);
            r.enabled_ = v;
            call("KeyboardShortcuts", KeyboardShortcutOpcode::SetShortcut, r);
        });
        addTo(shortcuts_, tile(what, str(p.binding_), on), page == 0);
        if (p.has_more_) askShortcuts(page + 1);
        else XApplication::requestFrame();
    });
}

// ── Date and time ───────────────────────────────────────────────────────────────

Page Moved::time() {
    now_ = text("", textSize(TextRole::Display));
    zone_now_ = text("", textSize(TextRole::Body));
    hour12_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("12 hours (3:05 PM)"), fbx::xkit::tr("24 hours (15:05)")}, 0,
                                                       [](int i) { call("Timezone", TimezoneOpcode::SetHour12, i == 0 ? 1u : 0u); }, 160.0f);
    zone_field_ = std::make_shared<TextInputWidget>();
    boxed(*zone_field_);
    zone_field_->setPlaceholder(fbx::xkit::tr("Find a city"));
    zone_field_->setAccessibilityLabel(fbx::xkit::tr("Find a city"));
    zone_field_->setFixedSize(380, 36);
    zone_field_->setOnChanged([this](const std::string&) { showZones(); });
    zone_list_ = std::make_shared<ListViewWidget>();
    zone_list_->setPlain(true);
    zone_list_->setAccessibilityLabel(fbx::xkit::tr("Time Zone"));
    zone_list_->setOnOpen([this](size_t i) {
        if (i >= found_.size()) return;
        TimezoneSetRequest r{};
        put(r.tz_name_, zones_[found_[i]].id);
        call("Timezone", TimezoneOpcode::SetTZ, r, [this](const XBusMessage& m) { showTime(as<TimezoneState>(m)); });
    });
    auto list = std::make_shared<ScrollViewWidget>(zone_list_);
    list->setFixedSize(380, 300);
    showZones();
    return {"time", ICON_CLOCK, "Date & Time", {
        {"", {{"", column({now_, zone_now_}, 4)}}},
        {"Clock", {{"hour12", choice("12 or 24 Hours", column({text("On the taskbar, the lock screen and in the notifications", textSize(TextRole::Body)), hour12_}))}}},
        {"Time Zone", {{"timezone", column({zone_field_, list})}}},
    }};
}

void Moved::showZones() {
    found_ = zonesLike(zones_, zone_field_->text());
    std::vector<ListRow> rows;
    size_t current = ListViewWidget::kNone;
    for (const size_t z : found_) {
        if (zones_[z].id == zone_) current = rows.size();
        rows.push_back({.text = zones_[z].city, .detail = zones_[z].region});
    }
    zone_list_->setRows(std::move(rows));
    if (current != ListViewWidget::kNone) zone_list_->show(current);
    XApplication::requestFrame();
}

void Moved::showTime(const TimezoneState& t) {
    const bool other = zone_ != str(t.tz_name_);
    zone_ = str(t.tz_name_);
    hour12_->setSelected(t.hour12_ ? 0 : 1);
    const std::string at = str(t.local_time_);
    const int h = std::atoi(at.c_str());
    const std::string min = at.size() > 4 ? at.substr(3, 2) : "00";
    now_->setText(!t.hour12_ ? std::format("{:02}:{}", h, min)
                  : fbx::xkit::korean() ? std::format("{} {}:{}", h < 12 ? "오전" : "오후", (h + 11) % 12 + 1, min)
                  : std::format("{}:{} {}", (h + 11) % 12 + 1, min, h < 12 ? "AM" : "PM"));
    std::string city = zone_;
    for (const auto& z : zones_) if (z.id == zone_) city = z.city;
    // Its date as well, as it is there.
    const std::time_t then = std::time(nullptr) + t.utc_offset_sec_;
    std::tm tm{};
    char day[64]{};
    if (::gmtime_r(&then, &tm)) std::strftime(day, sizeof(day), "%A, %e %B %Y", &tm);
    zone_now_->setText(std::string(day) + "  ·  " + city + "  ·  " + str(t.display_name_));
    if (other) showZones();
    XApplication::requestFrame();
}

void Moved::askTime() { call("Timezone", TimezoneOpcode::GetTZ, 0u, [this](const XBusMessage& m) { showTime(as<TimezoneState>(m)); }); }

// ── Notifications ───────────────────────────────────────────────────────────────

std::vector<Section> Moved::notifications() {
    dnd_for_ = std::make_shared<DropdownWidget>(std::vector<std::string>{fbx::xkit::tr("Until I turn it off"), fbx::xkit::tr("For an hour"), fbx::xkit::tr("For 8 hours"), fbx::xkit::tr("Until tomorrow")}, 0, [this](int) {
        if (dnd_->value()) dnd_->onChanged()(true);
    });
    dnd_for_->setAccessibilityLabel(fbx::xkit::tr("Do Not Disturb for how long"));
    dnd_ = std::make_shared<SwitchWidget>(false, [this](bool on) {
        DoNotDisturbRequest r{};
        r.enabled_ = on;
        r.duration_ = static_cast<uint32_t>(std::max(0, dnd_for_->selected()));
        call("DoNotDisturb", DoNotDisturbOpcode::SetState, r);
    });
    dnd_until_ = text("No cards and no sounds. What comes is in the list.", textSize(TextRole::Body));
    dnd_->setAccessibilityLabel(fbx::xkit::tr("Do Not Disturb"));
    auto quiet = std::make_shared<ListTileWidget>();
    quiet->setTitle(text("Do Not Disturb", textSize(TextRole::Subtitle))).setSubtitle(dnd_until_).setTrailing(dnd_);
    senders_ = listOf("No app has sent any yet.");
    return {{"Quiet", {{"dnd", quiet}, {"", choice("How Long", dnd_for_)}}},
            {"Who May Notify You", {{"senders", senders_}}}};
}

void Moved::askNotices() {
    call("DoNotDisturb", DoNotDisturbOpcode::GetState, 0u, [this](const XBusMessage& m) { heard(m); });
    askSender(0);
}

void Moved::askSender(uint32_t i) {
    call("Notification", NotificationOpcode::Senders, i, [this, i](const XBusMessage& m) {
        const auto s = as<NotificationSender>(m);
        if (i >= s.total_ || i > 200) return;
        const std::string name = str(s.app_name_);
        auto on = std::make_shared<SwitchWidget>(!s.muted_, [name](bool may) {
            NotifAppMuteRequest r{};
            put(r.app_name_, name);
            call("Notification", may ? NotificationOpcode::UnmuteApp : NotificationOpcode::MuteApp, r);
        });
        addTo(senders_, tile(name, "", on), i == 0);
        askSender(i + 1);
        XApplication::requestFrame();
    });
}

// ── Apps ────────────────────────────────────────────────────────────────────────

std::vector<Section> Moved::apps() {
    defaults_ = listOf("One moment…");
    startup_ = listOf("One moment…");
    return {{"Default Apps", {{"defaults", defaults_}}}, {"Start With the Desktop", {{"startup", startup_}}}};
}

void Moved::askDefaults(uint32_t page) {
    call("DefaultApps", DefaultAppsOpcode::ListDefaults, page, [this, page](const XBusMessage& m) {
        const auto p = as<DefaultAppPage>(m);
        if (!p.valid_ || page > 50) return;
        const std::string category = str(p.category_);
        addTo(defaults_, tile(category, "", text(str(p.handler_), textSize(TextRole::Subtitle))), page == 0);
        askChoices(category, 0, {}, defaults_->childCount() - 1);
        if (p.has_more_) askDefaults(page + 1);
        XApplication::requestFrame();
    });
}

// With more than one app for it, they can be chosen from.
void Moved::askChoices(const std::string& category, uint32_t i, std::vector<DefaultAppChoice> so_far, size_t row) {
    DefaultAppChoice ask{};
    put(ask.category_, category);
    ask.index_ = i;
    call("DefaultApps", DefaultAppsOpcode::ListChoices, ask, [this, category, i, so_far, row](const XBusMessage& m) mutable {
        const auto c = as<DefaultAppChoice>(m);
        if (i < c.total_ && i < 50) {
            so_far.push_back(c);
            if (i + 1 < c.total_) return askChoices(category, i + 1, std::move(so_far), row);
        }
        const auto t = std::dynamic_pointer_cast<ListTileWidget>(defaults_->childAt(row));
        if (so_far.size() < 2 || !t) return;
        std::vector<std::string> names;
        int chosen = -1;
        for (const auto& o : so_far) { if (o.chosen_) chosen = static_cast<int>(names.size()); names.push_back(str(o.name_)); }
        auto pick = std::make_shared<DropdownWidget>(std::move(names), chosen, [so_far](int at) {
            if (at >= 0 && at < static_cast<int>(so_far.size())) call("DefaultApps", DefaultAppsOpcode::SetDefault, so_far[static_cast<size_t>(at)]);
        });
        pick->setAccessibilityLabel(category);
        t->setTrailing(pick);
        XApplication::requestFrame();
    });
}

void Moved::askStartup(uint32_t page) {
    call("LoginItems", LoginItemOpcode::ListItems, page, [this, page](const XBusMessage& m) {
        const auto p = as<LoginItemPage>(m);
        if (!p.valid_ || page > 300) return;
        const std::string name = str(p.app_name_);
        auto on = std::make_shared<SwitchWidget>(p.enabled_ != 0, [name](bool v) {
            LoginItemRequest r{};
            put(r.app_name_, name);
            r.enabled_ = v;
            call("LoginItems", LoginItemOpcode::SetItem, r);
        });
        addTo(startup_, tile(name, "", on), page == 0);
        if (p.has_more_) askStartup(page + 1);
        else XApplication::requestFrame();
    });
}

// ── What apps may do ────────────────────────────────────────────────────────────

std::vector<Section> Moved::permissions() {
    camera_ = std::make_shared<SwitchWidget>(true, [](bool on) { call("Privacy", PrivacyOpcode::SetCameraBlocked, PrivacyDeviceRequest{on ? 0u : 1u, {}}); });
    microphone_ = std::make_shared<SwitchWidget>(true, [](bool on) { call("Privacy", PrivacyOpcode::SetMicBlocked, PrivacyDeviceRequest{on ? 0u : 1u, {}}); });
    allowed_ = listOf("No app has asked for anything yet.");
    return {{"For All Apps", {{"devices", tile("Camera", "Off: no app can use it, whatever it was allowed", camera_)},
                              {"", tile("Microphone", "Off: no app can listen, whatever it was allowed", microphone_)}}},
            {"What You Allowed", {{"allowed", allowed_}}}};
}

void Moved::askPrivacy() { call("Privacy", PrivacyOpcode::GetStatus, 0u, [this](const XBusMessage& m) { heard(m); }); }

void Moved::askPermissions(uint32_t page) {
    call("AppSandbox", AppSandboxOpcode::ListApps, page, [this, page](const XBusMessage& m) {
        const auto p = as<AppSandboxPage>(m);
        if (page == 0) {
            allowed_->clearChildren();
            allowed_->addChild(tile("No app has asked for anything yet.", ""));
        }
        if (!p.valid_ || page > 300) { XApplication::requestFrame(); return; }
        const std::string app = str(p.identifier_), name = str(p.display_name_);
        const struct { uint32_t bit; const char* may; uint32_t yes; } all[] = {
            {1, "Camera", p.cam_allowed_}, {2, "Microphone", p.mic_allowed_}, {5, "See the screen", p.screencap_allowed_}, {0, "Network", p.net_allowed_}};
        for (const auto& c : all) {
            if (!(p.decided_ & (1u << c.bit))) continue;
            auto on = std::make_shared<SwitchWidget>(c.yes != 0, [app, bit = c.bit](bool v) {
                AppSandboxPermRequest r{};
                put(r.identifier_, app);
                r.permission_ = bit;
                r.allowed_ = v;
                call("AppSandbox", AppSandboxOpcode::SetPermission, r);
            });
            on->setAccessibilityLabel(name + ": " + c.may);
            const auto first = std::dynamic_pointer_cast<ListTileWidget>(allowed_->childAt(0));
            const bool none = allowed_->childCount() == 1 && first && !first->trailing();
            addTo(allowed_, tile(name, c.may, on), none);
        }
        if (p.has_more_) askPermissions(page + 1);
        else XApplication::requestFrame();
    });
}

// ── Storage ─────────────────────────────────────────────────────────────────────

Section Moved::storage() {
    disks_ = listOf("One moment…");
    return {"How Full It Is", {{"disks", disks_}}};
}

void Moved::addDisk(const std::string& name, const std::string& what, double used, double all) {
    if (all <= 0) return;
    const double part = std::clamp(used / all, 0.0, 1.0);
    auto bar = std::make_shared<ProgressBarWidget>(static_cast<float>(part));
    bar->setFixedSize(380, 8);
    bar->setAccessibilityLabel(trFormat("{}: {:.0f}% full", name, part * 100));
    const auto first = std::dynamic_pointer_cast<ListTileWidget>(disks_->childAt(0));
    const bool none = disks_->childCount() == 1 && first && !first->subtitle();
    addTo(disks_, choice(name, column({text(what, textSize(TextRole::Body)), bar, text(trFormat("{} free of {}", size(all - used), size(all)), 13.0f)})), none);
    XApplication::requestFrame();
}

void Moved::askPools(uint32_t page) {
    call("Disk", DiskOpcode::ListZpools, page, [this, page](const XBusMessage& m) {
        const auto p = as<ZpoolListPage>(m);
        if (p.count_ && page < 50) {
            addDisk(str(p.pool_.name_), "This computer's storage (ZFS)", static_cast<double>(p.pool_.used_bytes_), static_cast<double>(p.pool_.size_bytes_));
            if (p.has_more_) return askPools(page + 1);
        }
        askVolumes(0);
    });
}

// What isn't ZFS: those share a pool's room, which is told already.
void Moved::askVolumes(uint32_t page) {
    call("MountedVolumes", MountedVolOpcode::ListVolumes, page, [this, page](const XBusMessage& m) {
        const auto p = as<VolumePage>(m);
        for (uint32_t i = 0; i < std::min(p.count_, 3u); ++i) {
            const VolumeEntry& v = p.entries_[i];
            const std::string kind = str(v.fstype_), at = str(v.mount_);
            if (kind != "ufs" && kind != "msdosfs" && kind != "ext2fs" && kind != "xtfs" && kind != "fusefs") continue;
            if (at == "/boot/efi") continue;                // (the computer's own, to start from)
            addDisk(at == "/" ? "This computer" : at.substr(at.rfind('/') + 1), at, static_cast<double>(v.used_kb_) * 1024, static_cast<double>(v.total_kb_) * 1024);
        }
        if (p.has_more_ && page < 100) askVolumes(page + 1);
        else if (const auto first = std::dynamic_pointer_cast<ListTileWidget>(disks_->childAt(0)); disks_->childCount() == 1 && first && !first->subtitle()) {
            disks_->clearChildren();
            disks_->addChild(tile("There's no disk to tell about.", ""));
        }
        XApplication::requestFrame();
    });
}

// ── All of it ───────────────────────────────────────────────────────────────────

void Moved::start(Frame& frame) {
    frame_ = &frame;
    askPointer();
    askKeyboard();
    askLanguages();
    askShortcuts(0);
    askTime();
    askNotices();
    askDefaults(0);
    askStartup(0);
    askPrivacy();
    askPermissions(0);
    askPools(0);
}

void Moved::heard(const XBusMessage& m) {
    const std::string from = str(m.service_name_);
    if (from == "com.freebsdx.Pointer") {
        pointer_ = as<PointerConfig>(m);
        pointer_known_ = true;
        speed_->setValue(static_cast<float>(pointer_.speed_));
        accel_->setValue(pointer_.acceleration_ != 0);
        tap_->setValue(pointer_.tap_to_click_ != 0);
        if (frame_) for (const char* r : {"touchpad", "tap"}) frame_->hide(r, !pointer_.touchpad_);
    } else if (from == "com.freebsdx.ScrollDir") natural_->setValue(as<ScrollDirState>(m).natural_ != 0);
    else if (from == "com.freebsdx.Touchpad") touchpad_->setValue(as<TouchpadState>(m).enabled_ != 0);
    else if (is(m, "Keymap", KeymapOpcode::LayoutChanged)) askKeyboard();
    else if (is(m, "InputMethod", ImOpcode::MethodChanged)) askLanguages();
    else if (is(m, "KeyboardShortcuts", KeyboardShortcutOpcode::ShortcutsChanged)) askShortcuts(0);
    else if (is(m, "Timezone", TimezoneOpcode::TZChanged)) showTime(as<TimezoneState>(m));
    else if (from == "com.freebsdx.DoNotDisturb") {
        const auto d = as<DoNotDisturbState>(m);
        dnd_->setValue(d.enabled_ != 0);
        if (d.enabled_) dnd_for_->setSelected(static_cast<int>(std::min(d.duration_, 3u)));
        std::string until = fbx::xkit::tr("No cards and no sounds. What comes is in the list.");
        if (d.enabled_ && d.ends_at_ts_) {
            const std::time_t t = d.ends_at_ts_;
            std::tm tm{};
            if (::localtime_r(&t, &tm)) {
                std::string clock = fbx::xkit::localTime(tm, XApplication::hour12() ? "%l:%M %p" : "%H:%M", fbx::xkit::kClock, XApplication::hour12());
                while (!clock.empty() && clock.front() == ' ') clock.erase(0, 1);   // (%l's space)
                until = fbx::xkit::trf("On until {0}", {clock});
            }
        }
        dnd_until_->setText(until);
    } else if (is(m, "Notification", NotificationOpcode::MutedAppsChanged)) askSender(0);
    else if (is(m, "DefaultApps", DefaultAppsOpcode::DefaultsChanged)) askDefaults(0);
    else if (is(m, "LoginItems", LoginItemOpcode::ItemsChanged)) askStartup(0);
    else if (is(m, "AppSandbox", AppSandboxOpcode::PermsChanged)) askPermissions(0);
    else if (from == "com.freebsdx.Privacy") {
        const auto p = as<PrivacyStatus>(m);
        camera_->setValue(!p.camera_blocked_);
        microphone_->setValue(!p.mic_blocked_);
    } else return;
    XApplication::requestFrame();
}

}  // namespace settings
