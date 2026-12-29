#pragma once
// Sound: the volume, the output and the microphone used, each app's own volume. What's known
// is kept here, and each row says it (xkit/component.h): a change made here or elsewhere (the
// taskbar, a headset that comes) changes what's known, and the rows that show it are said again.
#include "part.h"
#include "shared/protocol/audio.h"

namespace settings {

class Sound {
public:
    [[nodiscard]] Section section();          // "volume", "output", "microphone"
    void start();                             // there's a connection: how it is
    void heard(const XBusMessage& m);

private:
    // The devices there are, and which is chosen.
    struct Devices {
        bool known = false;
        std::vector<fbx::shared::AudioDevicePage> all;
        std::shared_ptr<RadioGroupController> group;
    };

    [[nodiscard]] W volume();
    [[nodiscard]] W mute();
    [[nodiscard]] W startup();
    [[nodiscard]] W output();
    [[nodiscard]] W microphone();
    [[nodiscard]] W apps();
    void show(const fbx::shared::AudioVolumeState& s);
    void ask();                               // for the devices and the apps
    void took(Devices& d, std::vector<fbx::shared::AudioDevicePage> now, int chosen, const std::shared_ptr<Part>& row, std::function<void(int)> choose);
    void choose(fbx::shared::AudioOpcode op, const std::string& path);

    float volume_ = 0.8f;
    bool  muted_ = false;
    bool  startup_ = true;                    // the sound when the sign-in screen first shows
    Devices outputs_, inputs_;
    bool  apps_known_ = false;
    std::vector<fbx::shared::AudioStreamInfo> apps_;
    std::shared_ptr<Part> volume_row_, mute_row_, startup_row_, output_row_, input_row_, apps_row_;
};

}  // namespace settings
