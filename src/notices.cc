#include "notices.h"
#include "xkit/application.h"
#include "xkit/local_time.h"
#include <algorithm>
#include <ctime>
#include <iterator>
#include <utility>

namespace settings {

using namespace fbx::shared;

namespace {

std::shared_ptr<DropdownWidget> menu(const std::vector<const char*>& of, uint32_t now, const std::string& says, std::function<void(int)> chosen) {
    std::vector<std::string> v;
    for (const char* s : of) v.push_back(fbx::xkit::tr(s));
    auto d = std::make_shared<DropdownWidget>(std::move(v), static_cast<int>(std::min<size_t>(now, of.size() - 1)), std::move(chosen));
    d->setAccessibilityLabel(says);
    return d;
}

// The day's hours. The one in use has its minutes, set elsewhere (22:30).
std::shared_ptr<DropdownWidget> clock(uint32_t hour, uint32_t minute, const char* says, std::function<void(int)> chosen) {
    std::vector<std::string> v;
    for (uint32_t h = 0; h < 24; ++h) {
        const uint32_t m = h == hour ? minute : 0, twelve = (h + 11) % 12 + 1;
        const std::string on = m ? std::format(":{:02}", m) : "";
        v.push_back(!XApplication::hour12() ? std::format("{:02}:{:02}", h, m)
                    : fbx::xkit::korean()   ? std::format("{} {}시{}", h < 12 ? "오전" : "오후", twelve, m ? std::format(" {}분", m) : "")
                                            : std::format("{}{} {}", twelve, on, h < 12 ? "AM" : "PM"));
    }
    auto d = std::make_shared<DropdownWidget>(std::move(v), static_cast<int>(std::min(hour, 23u)), std::move(chosen));
    d->setAccessibilityLabel(fbx::xkit::tr(says));
    return d;
}

// A line an app, or that there's none.
W list(Widgets apps) {
    Widgets in;
    for (auto& a : apps) {
        if (!in.empty()) in.push_back(std::make_shared<DividerWidget>(0.5f));
        in.push_back(std::move(a));
    }
    if (in.empty()) in.push_back(tile("No app has sent any yet.", ""));
    auto c = column(std::move(in), 0);
    c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    return c;
}
W keyed(const std::string& app, W row) {
    row->setKey(app);
    return row;
}

template <typename T>
bool same(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }

}  // namespace

// ── The rows ─────────────────────────────────────────────────────────────────

std::vector<Section> Notices::sections() {
    const auto part = [this](W (Notices::*what)()) { return std::make_shared<Part>([this, what] { return (this->*what)(); }); };
    quiet_row_ = part(&Notices::quiet);
    long_row_ = part(&Notices::howLong);
    senders_row_ = part(&Notices::senders);
    every_row_ = part(&Notices::everyDay);
    hours_row_ = part(&Notices::hours);
    weekends_row_ = part(&Notices::weekends);
    alarms_row_ = part(&Notices::alarms);
    focus_row_ = part(&Notices::focus);
    interrupt_row_ = part(&Notices::interrupting);
    sounds_row_ = part(&Notices::sounds);
    return {{"Quiet", {{"dnd", quiet_row_}, {"", long_row_}}},
            {"Who May Notify You", {{"senders", senders_row_}}},
            {"Quiet Every Day", {{"quiethours", every_row_}, {"", hours_row_}, {"", weekends_row_}, {"", alarms_row_}}},
            {"Focus", {{"focus", focus_row_}}},
            {"These May Interrupt Do Not Disturb", {{"interrupt", interrupt_row_}}},
            {"Sounds", {{"notifsounds", sounds_row_}}}};
}

W Notices::quiet() {
    std::string until = fbx::xkit::tr("No cards and no sounds. What comes is in the list.");
    const std::time_t t = quiet_.ends_at_ts_;
    if (std::tm tm{}; quiet_.enabled_ && t && ::localtime_r(&t, &tm)) {
        std::string clock = fbx::xkit::localTime(tm, XApplication::hour12() ? "%l:%M %p" : "%H:%M", fbx::xkit::kClock, XApplication::hour12());
        clock.erase(0, clock.find_first_not_of(' '));   // (%l's space)
        until = fbx::xkit::trf("On until {0}", {clock});
    }
    return tile("Do Not Disturb", until, std::make_shared<SwitchWidget>(quiet_.enabled_ != 0, [this](bool on) { setQuiet(on, quiet_.duration_); }));
}

W Notices::howLong() {
    return choice("How Long", menu({"Until I turn it off", "For an hour", "For 8 hours", "Until tomorrow"}, quiet_.duration_, fbx::xkit::tr("Do Not Disturb for how long"), [this](int i) {
        if (quiet_.enabled_) return setQuiet(true, static_cast<uint32_t>(i));
        quiet_.duration_ = static_cast<uint32_t>(i);     // (for when it's turned on)
        long_row_->rebuild();
    }));
}

W Notices::senders() {
    Widgets in;
    for (const Sender& s : senders_)
        in.push_back(keyed(s.name, tile(s.name, "", std::make_shared<SwitchWidget>(!s.muted, [this, name = s.name](bool may) {
            for (Sender& x : senders_) if (x.name == name) x.muted = !may;
            senders_row_->rebuild();
            NotifAppMuteRequest r{};
            put(r.app_name_, name);
            call("Notification", may ? NotificationOpcode::UnmuteApp : NotificationOpcode::MuteApp, r);
            askSenders();
        }))));
    return list(std::move(in));
}

W Notices::everyDay() {
    return tile("Do Not Disturb at certain times", "", std::make_shared<SwitchWidget>(schedule_.enabled_ != 0, [this](bool on) { setSchedule([on](NotifSchedule& s) { s.enabled_ = on; }); }));
}
W Notices::hours() {
    // (Another hour is that hour; the same one keeps its minutes.)
    auto from = clock(schedule_.start_hour_, schedule_.start_minute_, "Quiet from", [this](int h) {
        setSchedule([h](NotifSchedule& s) { if (std::exchange(s.start_hour_, static_cast<uint32_t>(h)) != static_cast<uint32_t>(h)) s.start_minute_ = 0; });
    });
    auto until = clock(schedule_.end_hour_, schedule_.end_minute_, "Quiet until", [this](int h) {
        setSchedule([h](NotifSchedule& s) { if (std::exchange(s.end_hour_, static_cast<uint32_t>(h)) != static_cast<uint32_t>(h)) s.end_minute_ = 0; });
    });
    return choice("From and until", line({from, text("to"), until}));
}
W Notices::weekends() {
    return tile("On weekends only", "", std::make_shared<SwitchWidget>(schedule_.weekend_only_ != 0, [this](bool on) { setSchedule([on](NotifSchedule& s) { s.weekend_only_ = on; }); }));
}
W Notices::alarms() {
    return tile("Alarms still sound", "", std::make_shared<SwitchWidget>(schedule_.allow_alarms_ != 0, [this](bool on) { setSchedule([on](NotifSchedule& s) { s.allow_alarms_ = on; }); }));
}

W Notices::focus() {
    const bool on = focus_.active_ != 0;
    auto length = menu({"25 minutes", "50 minutes", "90 minutes", "Until I end it"}, static_cast<uint32_t>(focus_for_), fbx::xkit::tr("How long"), [this](int i) {
        focus_for_ = i;
        focus_row_->rebuild();
    });
    auto go = std::make_shared<ButtonWidget>(fbx::xkit::tr(on ? "End" : "Start"), [this] {
        if (focus_.active_) return call("FocusMode", FocusModeOpcode::Stop);
        constexpr uint32_t kFor[] = {1500, 3000, 5400, 0};
        FocusStartRequest r{};
        r.duration_secs_ = kFor[std::clamp(focus_for_, 0, 3)];
        call("FocusMode", FocusModeOpcode::Start, r);
    });
    go->setPadding(8);
    go->setAccessibilityLabel(fbx::xkit::tr("Start or end a time to focus"));
    const std::string says = !on ? fbx::xkit::tr("No notifications for a while, to get something done")
                             : focus_.remaining_secs_ ? fbx::xkit::trf("{0} left", {minutes((focus_.remaining_secs_ + 59) / 60)})
                                                      : fbx::xkit::tr("On until you end it");
    return tile("Focus", says, line({length, go}));
}

W Notices::interrupting() {
    Widgets in;
    if (!interrupt_known_) return list({});              // (a change now would forget the others)
    for (const Sender& s : senders_) {
        auto on = std::make_shared<SwitchWidget>(std::ranges::find(interrupt_, s.name) != interrupt_.end(), [this, app = s.name](bool may) {
            auto now = interrupt_;
            std::erase(now, app);
            if (may) now.push_back(app);
            std::string all;                             // (commas part them)
            for (const auto& a : now) all += (all.empty() ? "" : ",") + a;
            interrupt_row_->rebuild();
            if (all.size() >= sizeof(ConfigValue::value_)) return;   // (no room for one more: it goes back)
            interrupt_ = std::move(now);
            config("shell.interrupt", all);
            askInterrupting();
        });
        on->setAccessibilityLabel(fbx::xkit::trf("{0} may interrupt", {fbx::xkit::tr(s.name)}));
        in.push_back(keyed(s.name, tile(s.name, "", on)));
    }
    return list(std::move(in));
}

W Notices::sounds() {
    Widgets in;
    for (const NotifSoundPage& p : sounds_) {
        const std::string app = str(p.app_name_);
        in.push_back(keyed(app, tile(app, "", menu({"Normal", "Chime", "Ping", "None"}, p.sound_id_, fbx::xkit::trf("Sound of {0}", {fbx::xkit::tr(app)}), [this, app](int i) {
            NotifSoundRequest r{};
            put(r.app_name_, app);
            r.sound_id_ = static_cast<uint32_t>(i);
            for (NotifSoundPage& x : sounds_) if (str(x.app_name_) == app) x.sound_id_ = r.sound_id_;
            sounds_row_->rebuild();
            call("NotifSound", NotifSoundOpcode::SetSound, r);
            askSounds();
        }))));
    }
    return list(std::move(in));
}

// ── What's known ─────────────────────────────────────────────────────────────

void Notices::start() {
    askQuiet();
    askSchedule();
    call("FocusMode", FocusModeOpcode::GetState, 0u, [this](const XBusMessage& m) { show(as<FocusModeState>(m)); });
    askSenders();
    askInterrupting();
    askSounds();
}

// (Asked again at any news, and only the last answer counts: the news of one change may come
// when the next has been made here, and would undo it.)
void Notices::askQuiet() {
    call("DoNotDisturb", DoNotDisturbOpcode::GetState, 0u, [this, asked = ++quiet_asked_](const XBusMessage& m) { if (asked == quiet_asked_) show(as<DoNotDisturbState>(m)); });
}
void Notices::askSchedule() {
    call("NotifSchedule", NotifScheduleOpcode::GetSchedule, 0u, [this, asked = ++schedule_asked_](const XBusMessage& m) { if (asked == schedule_asked_) show(as<NotifSchedule>(m)); });
}

void Notices::heard(const XBusMessage& m) {
    if (is(m, "DoNotDisturb", DoNotDisturbOpcode::StateChanged)) askQuiet();
    else if (is(m, "NotifSchedule", NotifScheduleOpcode::ScheduleChanged)) askSchedule();
    else if (is(m, "FocusMode", FocusModeOpcode::StateChanged)) show(as<FocusModeState>(m));
    else if (is(m, "Notification", NotificationOpcode::MutedAppsChanged)) askSenders();
    else if (is(m, "NotifSound", NotifSoundOpcode::SoundsChanged)) askSounds();
}

void Notices::setQuiet(bool on, uint32_t how_long) {
    quiet_.enabled_ = on;
    quiet_.duration_ = how_long;
    quiet_.ends_at_ts_ = 0;                              // (the desktop says until when)
    quiet_row_->rebuild();
    long_row_->rebuild();
    DoNotDisturbRequest r{};
    r.enabled_ = on;
    r.duration_ = how_long;
    call("DoNotDisturb", DoNotDisturbOpcode::SetState, r);
    askQuiet();
}

void Notices::setSchedule(const std::function<void(NotifSchedule&)>& change) {
    if (schedule_known_) {
        NotifSchedule s = schedule_;                     // (its minutes, and whether calls come through, as they are)
        change(s);
        call("NotifSchedule", NotifScheduleOpcode::SetSchedule, s);
        show(s);
    } else {
        for (const auto& row : {every_row_, hours_row_, weekends_row_, alarms_row_}) row->rebuild();   // (not yet: back as it was)
    }
    askSchedule();
}

void Notices::show(const DoNotDisturbState& s) {
    DoNotDisturbState now = s;
    if (!now.enabled_) now.duration_ = quiet_.duration_;   // (off: how long it's to be next stays chosen)
    if (same(now, quiet_)) return;
    quiet_ = now;
    quiet_row_->rebuild();
    long_row_->rebuild();
}
void Notices::show(const NotifSchedule& s) {
    schedule_known_ = true;
    if (same(s, schedule_)) return;
    schedule_ = s;
    for (const auto& row : {every_row_, hours_row_, weekends_row_, alarms_row_}) row->rebuild();
}
void Notices::show(const FocusModeState& s) {
    if (same(s, focus_)) return;
    focus_ = s;
    focus_row_->rebuild();
}

// Who has sent any, or is muted: all of them, then shown.
void Notices::askSenders() { askSender(0, ++senders_asked_, {}); }
void Notices::askSender(uint32_t i, uint32_t asked, std::vector<Sender> so_far) {
    call("Notification", NotificationOpcode::Senders, i, [this, i, asked, so_far](const XBusMessage& m) {
        if (asked != senders_asked_) return;
        const auto s = as<NotificationSender>(m);
        auto now = so_far;
        if (i < s.total_ && i <= 200) {
            now.push_back({str(s.app_name_), s.muted_ != 0});
            return askSender(i + 1, asked, std::move(now));
        }
        if (now == senders_) return;
        senders_ = std::move(now);
        senders_row_->rebuild();
        interrupt_row_->rebuild();
    });
}

void Notices::askInterrupting() {
    configured("shell.interrupt", [this, asked = ++interrupt_asked_](const std::string& v) {
        if (asked != interrupt_asked_) return;
        std::vector<std::string> now;
        for (size_t at = 0; at < v.size();) {
            const size_t end = std::min(v.find(',', at), v.size());
            if (end > at) now.push_back(v.substr(at, end - at));
            at = end + 1;
        }
        if (std::exchange(interrupt_known_, true) && now == interrupt_) return;
        interrupt_ = std::move(now);
        interrupt_row_->rebuild();
    });
}

void Notices::askSounds() {
    every<NotifSoundPage>("NotifSound", NotifSoundOpcode::ListSounds, [this, asked = ++sounds_asked_](std::vector<NotifSoundPage> now) {
        if (asked != sounds_asked_ || std::ranges::equal(now, sounds_, [](const auto& a, const auto& b) { return a.sound_id_ == b.sound_id_ && str(a.app_name_) == str(b.app_name_); })) return;
        sounds_ = std::move(now);
        sounds_row_->rebuild();
    }, 200);
}

}  // namespace settings
