#pragma once
// Display, with a monitor plugged in: both screens or one, which is the main one, where the
// other stands (dragged, or chosen), and how large things are on it (com.freebsdx.Screens).
#include "frame.h"
#include "part.h"
#include "xkit/canvas.h"
#include <optional>

namespace settings {

class Screens {
public:
    // "screens", "mainscreen", "screenplace", "monitorscale", "monitormode": hidden while
    // there's no monitor.
    [[nodiscard]] Section section();
    void start(Frame& frame, std::function<void(uint32_t)> laptop_scale);   // there's a connection
    void tell(const XBusMessage& m);                   // Changed

private:
    void show(const fbx::shared::ScreensState& now);
    void choose(uint32_t show, bool main, bool left);
    void setMode(fbx::shared::ScreenMode m);
    void draw(Painter& p, float w, float h) const;
    void button(bool down, float x, float y);

    fbx::shared::ScreensState now_{};
    Frame* frame_ = nullptr;
    std::function<void(uint32_t)> laptop_scale_;
    std::shared_ptr<Part> how_, main_, place_, scale_, mode_;
    fbx::shared::ScreenModes modes_{};                 // the monitor's, asked for as one comes
    std::string modes_of_;                             // (the one they're of)
    std::shared_ptr<CanvasWidget> picture_;

    // The picture: the monitor held by the pointer, which is `held_` from its middle.
    struct Box { float x, y, w, h; };
    struct Boxes { Box laptop, monitor; float middle; };
    [[nodiscard]] Boxes boxes(float w, float h) const;
    mutable float width_ = 0;
    std::optional<float> held_;
    float pointer_ = 0;
};

}  // namespace settings
