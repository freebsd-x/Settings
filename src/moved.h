#pragma once
// The settings that were in the shell's panels alone: pointer and touchpad, keyboard and
// languages, date and time, notifications, default and startup apps, what apps may do, and
// how full the disks are. What's shown is what the desktop says, never what was pressed.
#include "frame.h"
#include "shared/protocol.h"
#include "zones.h"

namespace settings {

class Moved {
public:
    // Before the sandbox: the zones' names are read from the disk.
    Moved();

    [[nodiscard]] Page mouse();
    [[nodiscard]] Page keyboard();
    [[nodiscard]] Page time();
    [[nodiscard]] std::vector<Section> apps();
    [[nodiscard]] std::vector<Section> permissions();
    [[nodiscard]] Section storage();

    void start(Frame& frame);                    // there's a connection: ask how it all is
    void heard(const XBusMessage& m);            // something changed, here or elsewhere
    void tick();                                 // each frame: the clock

private:
    void askPointer();
    void askKeyboard();
    void askShortcuts(uint32_t page);
    void askLanguages();
    void askTime();
    void showTime(const fbx::shared::TimezoneState& t);
    void showZones();
    void askDefaults(uint32_t page);
    void askChoices(const std::string& category, uint32_t i, std::vector<fbx::shared::DefaultAppChoice> so_far, size_t row);
    void askStartup(uint32_t page);
    void askPermissions(uint32_t page);
    void askPrivacy();
    void askPools(uint32_t page);
    void askVolumes(uint32_t page);
    void addDisk(const std::string& name, const std::string& what, double used, double all);

    Frame* frame_ = nullptr;

    fbx::shared::PointerConfig pointer_{};
    bool pointer_known_ = false;
    std::shared_ptr<StepperWidget> speed_;
    std::shared_ptr<SwitchWidget> accel_, natural_, touchpad_, tap_;

    std::shared_ptr<DropdownWidget> layout_;
    std::shared_ptr<SegmentedControlWidget> language_, delay_, rate_;
    std::shared_ptr<SegmentedControlWidget> words_;   // the desktop's language (kDesktopLocales)
    std::vector<std::string> languages_;         // their names for the service
    fbx::shared::KeyRepeatState repeat_{};
    std::shared_ptr<FlexColumn> shortcuts_;

    std::vector<Zone> zones_;
    std::vector<size_t> found_;
    std::string zone_;
    std::shared_ptr<TextWidget> now_, zone_now_;
    std::shared_ptr<TextInputWidget> zone_field_;
    std::shared_ptr<ListViewWidget> zone_list_;
    std::shared_ptr<SegmentedControlWidget> hour12_;

    std::shared_ptr<FlexColumn> defaults_, startup_, allowed_, disks_;
    // The last of each asked for: a list changed twice in a moment is asked for twice, and
    // the older answers, still coming in, were added to the newer ones.
    uint32_t shortcuts_asked_ = 0, defaults_asked_ = 0, startup_asked_ = 0, allowed_asked_ = 0;
    std::time_t minute_ = 0;
    std::shared_ptr<SwitchWidget> camera_, microphone_;
};

}  // namespace settings
