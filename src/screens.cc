#include "screens.h"

#include <algorithm>
#include <cmath>

namespace settings {

using namespace fbx::shared;

namespace {
constexpr uint32_t kScales[] = {100, 125, 150, 200};
constexpr float kPicture = 150.0f;                     // as tall as the picture is

std::shared_ptr<SegmentedControlWidget> pick(const char* what, std::vector<std::string> names, int now, std::function<void(int)> f) {
    for (auto& n : names) n = fbx::xkit::tr(n);
    auto seg = std::make_shared<SegmentedControlWidget>(std::move(names), now, std::move(f), 110.0f * textScale());
    seg->setAccessibilityLabel(fbx::xkit::tr(what));
    return seg;
}
}  // namespace

Section Screens::section() {
    picture_ = std::make_shared<CanvasWidget>([this](Painter& p, float w, float h) { draw(p, w, h); });
    picture_->setHeight(kPicture);
    picture_->setAccessibilityLabel(fbx::xkit::tr("Where the screens stand"));
    picture_->setOnPointer([this](float x, float, bool over) {
        if (!over && held_) return;                    // (still held, beyond the picture's edge)
        pointer_ = x;
        if (held_) picture_->redraw();
    });
    picture_->setOnButton([this](uint32_t b, bool down, float x, float y) { if (b == CanvasWidget::kLeftButton) button(down, x, y); });

    how_ = std::make_shared<Part>([this]() -> W {
        std::vector<std::string> names{fbx::xkit::tr("Both screens"), fbx::xkit::tr("The same on both"), fbx::xkit::tr("The laptop's screen only"), fbx::xkit::tr("The monitor only")};
        std::vector<uint32_t> means{0, 1, 2, 3};
        if (!now_.can_same_) { names.erase(names.begin() + 1); means.erase(means.begin() + 1); }
        const auto at = std::ranges::find(means, now_.show_);
        auto drop = std::make_shared<DropdownWidget>(names, at == means.end() ? 0 : static_cast<int>(at - means.begin()), [this, means](int i) {
            if (i >= 0 && i < static_cast<int>(means.size())) choose(means[static_cast<size_t>(i)], now_.monitor_main_, now_.monitor_left_);
        });
        drop->setAccessibilityLabel(fbx::xkit::tr("Screens"));
        Widgets all{drop};
        const auto say = [&all](const std::string& s) {
            auto t = text(s, textSize(TextRole::Body));
            t->setWrap(true);
            all.push_back(t);
        };
        if (now_.lid_shut_ && now_.show_ != 3) say("The laptop's lid is shut: only the monitor is used until it's opened.");
        if (now_.keep_) {
            say(trFormat("Keep it so? If you don't, it goes back after {0} seconds.", kScreensKeepSecs));
            all.push_back(line({
                std::make_shared<ButtonWidget>(fbx::xkit::tr("Keep"), [this] { call("Screens", ScreensOpcode::Keep, 0u, [this](const XBusMessage& m) { tell(m); }); }),
                std::make_shared<ButtonWidget>(fbx::xkit::tr("Go back"), [this] { choose(now_.keep_ - 1, now_.monitor_main_, now_.monitor_left_); }),
            }));
        }
        return column(std::move(all), 8);
    });
    main_ = std::make_shared<Part>([this]() -> W {
        return pick("Main screen", {"Laptop", "Monitor"}, now_.monitor_main_ ? 1 : 0, [this](int i) { choose(now_.show_, i == 1, now_.monitor_left_); });
    });
    place_ = std::make_shared<Part>([this]() -> W {
        return pick("Where the monitor stands", {"Left", "Right"}, now_.monitor_left_ ? 0 : 1, [this](int i) { choose(now_.show_, now_.monitor_main_, i == 0); });
    });
    scale_ = std::make_shared<Part>([this]() -> W {
        const auto at = std::ranges::find(kScales, now_.monitor_scale_pct_);
        std::vector<std::string> names;
        for (const uint32_t p : kScales) names.push_back(std::to_string(p) + "%");
        return pick("Size of things on the monitor", names, at == std::end(kScales) ? -1 : static_cast<int>(at - std::begin(kScales)), [this](int i) {
            if (i < 0 || i >= static_cast<int>(std::size(kScales))) return;
            ScreenScaleRequest req{};
            req.of_monitor_ = 1;
            req.pct_ = kScales[i];
            call("Screens", ScreensOpcode::SetScale, req, [this](const XBusMessage& m) { tell(m); });
        });
    });
    // The monitor's resolution: what it offers, the one it prefers marked; kept, or back.
    mode_ = std::make_shared<Part>([this]() -> W {
        const auto near = [](const ScreenMode& a, const ScreenMode& b) {
            return a.w_ == b.w_ && a.h_ == b.h_ && a.hz_ + 1 >= b.hz_ && b.hz_ + 1 >= a.hz_;
        };
        std::vector<std::string> names;
        int at = -1;
        const uint32_t n = std::min<uint32_t>(modes_.count_, std::size(modes_.modes_));
        for (uint32_t i = 0; i < n; ++i) {
            const ScreenMode& m = modes_.modes_[i];
            std::string name = trFormat("{0} × {1}, {2} Hz", m.w_, m.h_, m.hz_);
            if (near(m, modes_.preferred_)) name += " " + fbx::xkit::tr("(recommended)");
            names.push_back(std::move(name));
            if (at < 0 && near(m, now_.monitor_mode_)) at = static_cast<int>(i);
        }
        auto drop = std::make_shared<DropdownWidget>(names, at, [this, n](int i) {
            if (i >= 0 && static_cast<uint32_t>(i) < n) setMode(modes_.modes_[i]);
        });
        drop->setAccessibilityLabel(fbx::xkit::tr("Resolution of the monitor"));
        Widgets all{drop};
        const auto say = [&all](const std::string& s) {
            auto t = text(s, textSize(TextRole::Body));
            t->setWrap(true);
            all.push_back(t);
        };
        if (now_.monitor_mode_.hz_ && now_.monitor_mode_.hz_ < 50)
            say(trFormat("At {0} Hz, the pointer and anything moving aren't as smooth.", now_.monitor_mode_.hz_));
        if (now_.mode_keep_) {
            say(trFormat("Keep it so? If you don't, it goes back after {0} seconds.", kScreensKeepSecs));
            all.push_back(line({
                std::make_shared<ButtonWidget>(fbx::xkit::tr("Keep"), [this] { call("Screens", ScreensOpcode::Keep, 0u, [this](const XBusMessage& m) { tell(m); }); }),
                std::make_shared<ButtonWidget>(fbx::xkit::tr("Go back"), [this] { setMode(now_.mode_back_); }),
            }));
        }
        return column(std::move(all), 8);
    });
    return {"Screens", {
        {"screens", choice("Screens", how_)},
        {"mainscreen", choice("Main screen", column({text("The taskbar is on it", textSize(TextRole::Body)), main_}, 8))},
        {"screenplace", choice("Where the monitor stands", column({text("Drag it to the other side, or choose", textSize(TextRole::Body)), picture_, place_}, 8))},
        {"monitorscale", choice("Size of things on the monitor", scale_)},
        {"monitormode", choice("Resolution of the monitor", column({text("More pixels make things sharper", textSize(TextRole::Body)), mode_}, 8))},
    }};
}

void Screens::start(Frame& frame, std::function<void(uint32_t)> laptop_scale) {
    frame_ = &frame;
    laptop_scale_ = std::move(laptop_scale);
    call("Screens", ScreensOpcode::Get, 0u, [this](const XBusMessage& m) { tell(m); });
}

void Screens::tell(const XBusMessage& m) { show(as<ScreensState>(m)); }

void Screens::show(const ScreensState& now) {
    now_ = now;
    now_.name_[sizeof(now_.name_) - 1] = '\0';
    held_.reset();
    const bool there = now_.monitor_ != 0, both = there && now_.show_ == 0 && !now_.lid_shut_;
    if (frame_) {
        frame_->hide("screens", !there);
        frame_->hide("mainscreen", !both);
        frame_->hide("screenplace", !both);
        frame_->hide("monitorscale", !there || now_.show_ == 1 || now_.show_ == 2);
        frame_->hide("monitormode", !there || now_.show_ == 1 || now_.show_ == 2 || modes_.count_ < 2);
    }
    // Another monitor (or the first): what it offers.
    const std::string of = there ? "monitor:" + std::string(now_.name_) : std::string{};
    if (of != modes_of_) {
        modes_of_ = of;
        if (!there) modes_ = {};
        else call("Screens", ScreensOpcode::GetModes, 0u, [this](const XBusMessage& m) {
            modes_ = as<ScreenModes>(m);
            if (frame_) frame_->hide("monitormode", now_.monitor_ == 0 || now_.show_ == 1 || now_.show_ == 2 || modes_.count_ < 2);
            if (mode_) mode_->rebuild();
            XApplication::requestFrame();
        });
    }
    for (const auto& part : {how_, main_, place_, scale_, mode_}) if (part) part->rebuild();
    if (picture_) picture_->redraw();
    if (laptop_scale_) laptop_scale_(now_.laptop_scale_pct_);
    XApplication::requestFrame();
}

void Screens::choose(uint32_t show, bool main, bool left) {
    ScreensRequest req{};
    req.show_ = show;
    req.monitor_main_ = main;
    req.monitor_left_ = left;
    call("Screens", ScreensOpcode::Set, req, [this](const XBusMessage& m) { tell(m); });
}

void Screens::setMode(ScreenMode m) {
    ScreenModeRequest req{};
    req.mode_ = m;
    call("Screens", ScreensOpcode::SetMode, req, [this](const XBusMessage& msg) { tell(msg); });
}

Screens::Boxes Screens::boxes(float w, float h) const {
    const float lw = static_cast<float>(std::max(1u, now_.laptop_w_)), lh = static_cast<float>(std::max(1u, now_.laptop_h_));
    const float mw = static_cast<float>(std::max(1u, now_.monitor_w_)), mh = static_cast<float>(std::max(1u, now_.monitor_h_));
    // (Room at both ends for the monitor while it's dragged across.)
    const float s = std::min((h - 8) / std::max(lh, mh), (w - 16) / (lw + 2 * mw));
    const float middle = std::round(w / 2), gap = 3;
    Boxes b{};
    b.laptop = {std::round(middle - lw * s / 2), 4, std::round(lw * s), std::round(lh * s)};
    b.monitor = {0, 4, std::round(mw * s), std::round(mh * s)};
    b.monitor.x = now_.monitor_left_ ? b.laptop.x - gap - b.monitor.w : b.laptop.x + b.laptop.w + gap;
    b.middle = middle;
    if (held_) b.monitor.x = std::clamp(pointer_ - *held_, 2.0f, std::max(2.0f, w - b.monitor.w - 2));
    return b;
}

void Screens::draw(Painter& p, float w, float h) const {
    width_ = w;
    const auto& theme = ThemeManager::getInstance().getCurrentTheme();
    const Boxes b = boxes(w, h);
    const auto screen = [&](const Box& at, std::string name, bool main, bool held) {
        const Path shape = Path().roundedRect(at.x, at.y, at.w, at.h, 5);
        p.fill(shape, main ? theme.accentFill : theme.surfaceRaised);
        p.stroke(shape, held ? theme.accent : theme.border, {.width = held ? 2.0f : 1.0f});
        const float size = textSize(TextRole::Caption);
        while (name.size() > 3 && Painter::measureText(name, size).width > at.w - 8) {      // (whole letters)
            do name.pop_back(); while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80);
        }
        const auto wide = Painter::measureText(name, size);
        p.drawText(name, at.x + (at.w - wide.width) / 2, at.y + (at.h + wide.ascent - wide.descent) / 2, size, main ? theme.onAccent : theme.text);
    };
    screen(b.laptop, fbx::xkit::tr("Laptop"), !now_.monitor_main_, false);
    screen(b.monitor, now_.name_[0] ? now_.name_ : fbx::xkit::tr("Monitor"), now_.monitor_main_, held_.has_value());
}

void Screens::button(bool down, float x, float y) {
    pointer_ = x;
    if (down) {
        const Box at = boxes(width_, kPicture).monitor;
        if (x >= at.x && x < at.x + at.w && y >= at.y && y < at.y + at.h) held_ = x - at.x;
    } else if (held_) {
        const Boxes b = boxes(width_, kPicture);
        held_.reset();
        const bool left = b.monitor.x + b.monitor.w / 2 < b.middle;
        if (left != (now_.monitor_left_ != 0)) choose(now_.show_, now_.monitor_main_, left);
    }
    picture_->redraw();
}

}  // namespace settings
