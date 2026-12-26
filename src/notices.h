#pragma once
// Notifications: when they're quiet (Do Not Disturb, every day, a time to focus), and which
// apps may send them, may interrupt, and with what sound. What's known is kept here and each
// row says it (part.h). What's changed here is asked for again: refused, it goes back.
#include "part.h"
#include "shared/protocol.h"

namespace settings {

class Notices {
public:
    [[nodiscard]] std::vector<Section> sections();   // "dnd", "senders", "quiethours", "focus", "interrupt", "notifsounds"
    void start();                                    // there's a connection: how it is
    void heard(const XBusMessage& m);

private:
    struct Sender {
        std::string name;
        bool muted = false;
        bool operator==(const Sender&) const = default;
    };

    [[nodiscard]] W quiet();
    [[nodiscard]] W howLong();
    [[nodiscard]] W senders();
    [[nodiscard]] W everyDay();
    [[nodiscard]] W hours();
    [[nodiscard]] W weekends();
    [[nodiscard]] W alarms();
    [[nodiscard]] W focus();
    [[nodiscard]] W interrupting();
    [[nodiscard]] W sounds();

    void setQuiet(bool on, uint32_t how_long);
    void setSchedule(const std::function<void(fbx::shared::NotifSchedule&)>& change);
    void show(const fbx::shared::DoNotDisturbState& s);
    void show(const fbx::shared::NotifSchedule& s);
    void show(const fbx::shared::FocusModeState& s);
    void askQuiet();
    void askSchedule();
    void askSenders();
    void askSender(uint32_t i, uint32_t asked, std::vector<Sender> so_far);
    void askInterrupting();
    void askSounds();

    fbx::shared::DoNotDisturbState quiet_{};
    fbx::shared::NotifSchedule schedule_{.enabled_ = 0, .start_hour_ = 22, .start_minute_ = 0, .end_hour_ = 7, .end_minute_ = 0, .allow_calls_ = 0, .allow_alarms_ = 1, .weekend_only_ = 0, .pad_ = {}};
    bool schedule_known_ = false;
    fbx::shared::FocusModeState focus_{};
    int focus_for_ = 0;                              // which of its lengths
    std::vector<Sender> senders_;
    uint32_t quiet_asked_ = 0, schedule_asked_ = 0, senders_asked_ = 0, interrupt_asked_ = 0, sounds_asked_ = 0;  // an answer to an older question is dropped
    std::vector<std::string> interrupt_;
    bool interrupt_known_ = false;
    std::vector<fbx::shared::NotifSoundPage> sounds_;

    std::shared_ptr<Part> quiet_row_, long_row_, senders_row_, every_row_, hours_row_, weekends_row_, alarms_row_, focus_row_, interrupt_row_, sounds_row_;
};

}  // namespace settings
