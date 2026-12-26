#include "sound.h"
#include "shared/audio_device_icon.h"
#include "xkit/component.h"

namespace settings {

using namespace fbx::shared;

class Sound::Part : public Component {
public:
    explicit Part(std::function<W()> what) : what_(std::move(what)) {}
private:
    W build() override { return what_(); }
    std::function<W()> what_;
};

namespace {

constexpr uint32_t kAsItIs = 0xFFFFFFFFu;     // (of the level or the mute, when the other is set)

// Every page of a list (one device, one app a page), then `done` with them.
template <typename P>
void pages(AudioOpcode op, std::function<void(std::vector<P>)> done, uint32_t page = 0, std::vector<P> got = {}) {
    call("Audio", op, page, [op, done, page, got](const XBusMessage& m) {
        auto all = got;
        const P p = as<P>(m);
        if (p.valid_) all.push_back(p);
        if (p.valid_ && p.has_more_ && page < 16) pages<P>(op, done, page + 1, std::move(all));
        else done(std::move(all));
    });
}

bool same(const std::vector<AudioDevicePage>& a, const std::vector<AudioDevicePage>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const AudioDevicePage& x, const AudioDevicePage& y) {
        return x.kind_ == y.kind_ && x.device_.is_default_ == y.device_.is_default_ && str(x.device_.name_) == str(y.device_.name_) && str(x.device_.path_) == str(y.device_.path_);
    });
}

// A choice per line (names too long to sit side by side): each circle, the sign of what the
// device is, and its name.
W choices(const std::shared_ptr<RadioGroupController>& group, const std::vector<std::pair<std::string, std::string>>& names) {
    Widgets rows{space(1, 6)};
    for (size_t i = 0; i < names.size(); ++i) {
        const auto& [name, icon] = names[i];
        if (i) rows.push_back(space(1, 8));
        auto dot = std::make_shared<RadioButtonWidget>(group, static_cast<int>(i));
        dot->setCursor(CursorShape::Pointer);
        dot->setAccessibilityLabel(fbx::xkit::tr(name));
        Widgets parts{dot, space(8, 1)};
        if (!icon.empty()) {
            auto sign = std::make_shared<TextWidget>(icon, textSize(TextRole::Subtitle));
            sign->setColor(ThemeRole::TextSecondary);
            parts.push_back(sign);
            parts.push_back(space(6, 1));
        }
        parts.push_back(text(name, textSize(TextRole::Body)));
        // The whole line chooses it, its name as well as the circle.
        rows.push_back(std::make_shared<GestureDetectorWidget>(line(std::move(parts), 0), [group, i](float, float) { group->select(static_cast<int>(i)); }));
    }
    return column(std::move(rows), 0);
}

}  // namespace

// ── The rows ─────────────────────────────────────────────────────────────────

Section Sound::section() {
    const auto part = [this](W (Sound::*what)()) { return std::make_shared<Part>([this, what] { return (this->*what)(); }); };
    volume_row_ = part(&Sound::volume);
    mute_row_ = part(&Sound::mute);
    output_row_ = part(&Sound::output);
    input_row_ = part(&Sound::microphone);
    apps_row_ = part(&Sound::apps);
    return {"", {{"volume", volume_row_}, {"", mute_row_}, {"output", output_row_}, {"microphone", input_row_}, {"", apps_row_}}};
}

W Sound::volume() {
    auto level = std::make_shared<SliderWidget>(volume_, 0.0f, 1.0f, [this](float v) {
        volume_ = v;
        volume_row_->rebuild();
        AudioVolumeRequest req{};
        req.volume_ = static_cast<uint32_t>(v * 100.0f);
        req.muted_ = kAsItIs;
        call("Audio", AudioOpcode::SetVolume, req);
    });
    return choice("Output Volume", level);   // (it's what the row's title says, to a screen reader)
}

W Sound::mute() {
    return tile("Mute", "", std::make_shared<SwitchWidget>(muted_, [this](bool on) {
        muted_ = on;
        mute_row_->rebuild();
        AudioVolumeRequest req{};
        req.volume_ = kAsItIs;
        req.muted_ = on ? 1u : 0u;
        call("Audio", AudioOpcode::SetVolume, req);
    }));
}

W Sound::output() {
    std::vector<std::pair<std::string, std::string>> names;
    for (const auto& p : outputs_.all) names.emplace_back(str(p.device_.name_), audioDeviceIcon(p.kind_));
    return choice("Output Device", names.empty() ? column({text(outputs_.known ? "No output devices" : "—", textSize(TextRole::Body))}, 0) : choices(outputs_.group, names));
}

// Which input recordings come from: Automatic (a headset's while it's connected, else the
// built-in one), or one chosen.
W Sound::microphone() {
    if (inputs_.all.empty())
        return choice("Microphone", column({text(inputs_.known ? "No microphone (or the microphone is blocked in Privacy)" : "—", textSize(TextRole::Body))}, 0));
    std::vector<std::pair<std::string, std::string>> names{{"Automatic", ""}};
    std::string in_use;
    for (const auto& p : inputs_.all) {
        if (p.device_.is_default_ & 1u) in_use = str(p.device_.name_);
        names.emplace_back(str(p.device_.name_), audioDeviceIcon(p.kind_));
    }
    Widgets in{choices(inputs_.group, names)};
    if (inputs_.group->selectedIndex() == 0 && !in_use.empty()) {
        in.push_back(space(1, 8));
        in.push_back(std::make_shared<TextWidget>(fbx::xkit::trf("In use: {0}.", {fbx::xkit::tr(in_use)}), 12.0f));
        in.push_back(text("A headset's microphone is used while it's connected.", textSize(TextRole::Body)));
    }
    return choice("Microphone", column(std::move(in), 0));
}

W Sound::apps() {
    Widgets in;
    for (const auto& a : apps_) {
        auto level = std::make_shared<SliderWidget>(static_cast<float>(a.volume_) / 100.0f, 0.0f, 1.0f, [this, id = a.stream_id_](float v) {
            AudioAppVolumeRequest req{};
            req.stream_id_ = id;
            req.volume_ = static_cast<uint32_t>(v * 100.0f);
            for (auto& x : apps_) if (x.stream_id_ == id) x.volume_ = req.volume_;
            apps_row_->rebuild();
            call("Audio", AudioOpcode::SetAppVolume, req);
        });
        level->setAccessibilityLabel(str(a.app_name_));
        auto one = column({std::make_shared<TextWidget>(str(a.app_name_) + ": " + std::to_string(a.volume_) + "%", textSize(TextRole::Body)), level}, 0);
        one->setKey(std::to_string(a.stream_id_));
        in.push_back(one);
    }
    if (in.empty() && apps_known_) in.push_back(text("No active streams", textSize(TextRole::Body)));
    return choice("App Volumes", column(std::move(in), 0));
}

// ── What's known ─────────────────────────────────────────────────────────────

void Sound::start() {
    call("Audio", AudioOpcode::GetVolume, uint32_t{0}, [this](const XBusMessage& m) { show(as<AudioVolumeState>(m)); });
    ask();
}

void Sound::heard(const XBusMessage& m) {
    if (!is(m, "Audio", AudioOpcode::VolumeChanged)) return;
    show(as<AudioVolumeState>(m));
    ask();   // (an input or output came or went, or one was chosen; an app began to play)
}

void Sound::show(const AudioVolumeState& s) {
    if (const float now = static_cast<float>(s.volume_) / 100.0f; now != volume_) {
        volume_ = now;
        volume_row_->rebuild();
    }
    if (const bool now = s.muted_ != 0; now != muted_) {
        muted_ = now;
        mute_row_->rebuild();
    }
}

void Sound::ask() {
    pages<AudioDevicePage>(AudioOpcode::ListSinks, [this](std::vector<AudioDevicePage> now) {
        int chosen = -1;
        for (size_t i = 0; i < now.size(); ++i) if (now[i].device_.is_default_ & 1u) chosen = static_cast<int>(i);
        took(outputs_, std::move(now), chosen, output_row_, [this](int i) {
            if (i >= 0 && i < static_cast<int>(outputs_.all.size())) choose(AudioOpcode::SetDefaultSink, str(outputs_.all[static_cast<size_t>(i)].device_.path_));
        });
    });
    pages<AudioDevicePage>(AudioOpcode::ListSources, [this](std::vector<AudioDevicePage> now) {
        int chosen = 0;                       // Automatic, before them
        for (size_t i = 0; i < now.size(); ++i) if (now[i].device_.is_default_ & 2u) chosen = static_cast<int>(i) + 1;
        took(inputs_, std::move(now), chosen, input_row_, [this](int i) {
            if (i >= 0 && i <= static_cast<int>(inputs_.all.size())) choose(AudioOpcode::SetDefaultSource, i == 0 ? "" : str(inputs_.all[static_cast<size_t>(i) - 1].device_.path_));
        });
    });
    pages<AudioStreamPage>(AudioOpcode::ListStreams, [this](std::vector<AudioStreamPage> now) {
        const bool same = std::equal(now.begin(), now.end(), apps_.begin(), apps_.end(), [](const AudioStreamPage& p, const auto& a) {
            return p.stream_.stream_id_ == a.stream_id_ && p.stream_.volume_ == a.volume_ && str(p.stream_.app_name_) == str(a.app_name_);
        });
        if (std::exchange(apps_known_, true) && same) return;
        apps_.clear();
        for (const auto& p : now) apps_.push_back(p.stream_);
        apps_row_->rebuild();
    });
}

// A volume's change has the devices and the apps asked for too: mostly they're the same, and
// their rows are left alone.
void Sound::took(Devices& d, std::vector<AudioDevicePage> now, int chosen, const std::shared_ptr<Part>& row, std::function<void(int)> choose) {
    const bool other = !d.group || d.group->selectedIndex() != chosen;   // (or what was pressed was refused)
    if (d.known && !other && same(d.all, now)) return;
    d.known = true;
    d.all = std::move(now);
    if (other) {
        d.group = RadioGroupController::create();
        d.group->select(chosen);              // (before anyone listens: it's what is)
        d.group->subscribe(std::move(choose));
    }
    row->rebuild();
}

void Sound::choose(AudioOpcode op, const std::string& path) {
    AudioDeviceRequest req{};
    put(req.path_, path);
    call("Audio", op, req, [this](const XBusMessage&) { ask(); });
}

}  // namespace settings
