#include "sound.h"
#include "shared/audio_device_icon.h"
#include <chrono>
#include <cmath>
#include <thread>

namespace settings {

using namespace fbx::shared;

namespace {

constexpr uint32_t kAsItIs = 0xFFFFFFFFu;     // (of the level or the mute, when the other is set)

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

// The Test sound, as Windows' Test does: a soft note from the left, then a higher one from the
// right, so both sides are heard (or found silent). About a second; 44.1 kHz, 16-bit, left and
// right interleaved, for AudioPlayer::play.
std::vector<int16_t> testSound() {
    constexpr double kRate = 44100.0, kNote = 0.42, kGap = 0.08;
    const size_t note = static_cast<size_t>(kNote * kRate), gap = static_cast<size_t>(kGap * kRate);
    std::vector<int16_t> out(2 * (2 * note + gap), 0);
    const auto put = [&](size_t from, double hz, int side) {
        for (size_t i = 0; i < note; ++i) {
            const double t = static_cast<double>(i) / kRate;
            const double swell = std::min({1.0, t / 0.015, (kNote - t) / 0.03}) * std::exp(-4.0 * t);   // (a quick start, a bell's fall, no click at the end)
            const double v = 0.30 * swell * (std::sin(2 * M_PI * hz * t) + 0.25 * std::sin(4 * M_PI * hz * t)) / 1.25;
            out[2 * (from + i) + static_cast<size_t>(side)] = static_cast<int16_t>(v * 32767.0);
        }
    };
    put(0, 659.25, 0);             // E5, left
    put(note + gap, 880.0, 1);     // A5, right
    return out;
}

}  // namespace

// ── The rows ─────────────────────────────────────────────────────────────────

Section Sound::section() {
    const auto part = [this](W (Sound::*what)()) { return std::make_shared<Part>([this, what] { return (this->*what)(); }); };
    volume_row_ = part(&Sound::volume);
    mute_row_ = part(&Sound::mute);
    startup_row_ = part(&Sound::startup);
    output_row_ = part(&Sound::output);
    input_row_ = part(&Sound::microphone);
    apps_row_ = part(&Sound::apps);
    return {"", {{"volume", volume_row_}, {"", mute_row_}, {"", startup_row_}, {"output", output_row_}, {"microphone", input_row_}, {"", apps_row_}}};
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

// The sound when the sign-in screen first shows after the computer starts.
W Sound::startup() {
    return tile("Play a sound at start-up", "", std::make_shared<SwitchWidget>(startup_, [this](bool on) {
        startup_ = on;
        startup_row_->rebuild();
        call("Audio", AudioOpcode::SetStartupSound, uint32_t{on ? 1u : 0u});
    }));
}

W Sound::output() {
    std::vector<std::pair<std::string, std::string>> names;
    for (const auto& p : outputs_.all) names.emplace_back(str(p.device_.name_), audioDeviceIcon(p.kind_));
    if (names.empty()) return choice("Output Device", column({text(outputs_.known ? "No output devices" : "—", textSize(TextRole::Body))}, 0));
    // Test: a short sound on the one chosen (left, then right), to hear that it plays.
    std::string chosen;
    for (const auto& p : outputs_.all) if (p.device_.is_default_ & 1u) chosen = str(p.device_.name_);
    auto press = std::make_shared<ButtonWidget>(fbx::xkit::tr("Test"), [this] { test(); });
    press->setCursor(CursorShape::Pointer);
    press->setAccessibilityLabel(chosen.empty() ? fbx::xkit::tr("Test the sound") : fbx::xkit::trf("Test the sound on {0}", {fbx::xkit::tr(chosen)}));
    return choice("Output Device", column({choices(outputs_.group, names), space(1, 10),
                                           line({press, text("Plays a short sound, left then right.", textSize(TextRole::Body))}, 10)}, 0));
}

void Sound::test() {
    if (!g_bus) return;   // (no connection yet)
    if (!player_) player_ = std::make_unique<fbx::xkit::AudioPlayer>(*g_bus);
    static const std::vector<int16_t> sound = testSound();
    (void)player_->play(sound);   // (a sound playing already is stopped: pressed again, it starts again)
    // Its stream closed once it's over, so it isn't left among the apps playing, silent. (Played
    // to its end the mixer closes it itself; this is for when there was nothing to play it on.)
    const uint32_t mine = ++*tests_;
    std::weak_ptr<uint32_t> now = tests_;
    auto* player = player_.get();
    std::thread([now, mine, player] {
        std::this_thread::sleep_for(std::chrono::milliseconds(sound.size() / 2 * 1000 / 44100 + 700));
        XApplication::post([now, mine, player] {
            if (const auto n = now.lock(); n && *n == mine) player->stop();
        });
    }).detach();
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
        const std::string name = fbx::xkit::tr(str(a.app_name_));
        level->setAccessibilityLabel(name);
        auto one = column({std::make_shared<TextWidget>(name + ": " + std::to_string(a.volume_) + "%", textSize(TextRole::Body)), level}, 0);
        one->setKey(std::to_string(a.stream_id_));
        in.push_back(one);
    }
    if (in.empty() && apps_known_) in.push_back(text("No active streams", textSize(TextRole::Body)));
    return choice("App Volumes", column(std::move(in), 0));
}

// ── What's known ─────────────────────────────────────────────────────────────

void Sound::start() {
    call("Audio", AudioOpcode::GetVolume, uint32_t{0}, [this](const XBusMessage& m) { show(as<AudioVolumeState>(m)); });
    call("Audio", AudioOpcode::GetStartupSound, uint32_t{0}, [this](const XBusMessage& m) {
        const bool on = as<uint32_t>(m) != 0;
        if (on == startup_) return;
        startup_ = on;
        startup_row_->rebuild();
    });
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
    every<AudioDevicePage>("Audio", AudioOpcode::ListSinks, [this](std::vector<AudioDevicePage> now) {
        int chosen = -1;
        for (size_t i = 0; i < now.size(); ++i) if (now[i].device_.is_default_ & 1u) chosen = static_cast<int>(i);
        took(outputs_, std::move(now), chosen, output_row_, [this](int i) {
            if (i >= 0 && i < static_cast<int>(outputs_.all.size())) choose(AudioOpcode::SetDefaultSink, str(outputs_.all[static_cast<size_t>(i)].device_.path_));
        });
    }, 17);
    every<AudioDevicePage>("Audio", AudioOpcode::ListSources, [this](std::vector<AudioDevicePage> now) {
        int chosen = 0;                       // Automatic, before them
        for (size_t i = 0; i < now.size(); ++i) if (now[i].device_.is_default_ & 2u) chosen = static_cast<int>(i) + 1;
        took(inputs_, std::move(now), chosen, input_row_, [this](int i) {
            if (i >= 0 && i <= static_cast<int>(inputs_.all.size())) choose(AudioOpcode::SetDefaultSource, i == 0 ? "" : str(inputs_.all[static_cast<size_t>(i) - 1].device_.path_));
        });
    }, 17);
    every<AudioStreamPage>("Audio", AudioOpcode::ListStreams, [this](std::vector<AudioStreamPage> now) {
        const bool same = std::equal(now.begin(), now.end(), apps_.begin(), apps_.end(), [](const AudioStreamPage& p, const auto& a) {
            return p.stream_.stream_id_ == a.stream_id_ && p.stream_.volume_ == a.volume_ && str(p.stream_.app_name_) == str(a.app_name_);
        });
        if (std::exchange(apps_known_, true) && same) return;
        apps_.clear();
        for (const auto& p : now) apps_.push_back(p.stream_);
        apps_row_->rebuild();
    }, 17);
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
