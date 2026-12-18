#pragma once
// What was in Quick Settings and the notifications panel and isn't set every day: some of it
// on the pages it belongs to, the rest on the Advanced page. What's shown is what the desktop
// says, never what was pressed; what can't be taken back asks first.
#include "frame.h"
#include "shared/protocol.h"
#include <map>

namespace settings {

class Advanced {
public:
    [[nodiscard]] Page page();                                // "advanced"
    [[nodiscard]] std::vector<Section> network();
    [[nodiscard]] Section display();
    [[nodiscard]] Section rotation();
    [[nodiscard]] std::vector<Section> sound();
    [[nodiscard]] std::vector<Section> notifications();
    [[nodiscard]] Section battery();
    [[nodiscard]] Section gestures();
    [[nodiscard]] Section replacements();
    [[nodiscard]] std::vector<Section> apps();
    [[nodiscard]] std::vector<Section> privacy();
    [[nodiscard]] std::vector<Section> system();
    [[nodiscard]] std::vector<Section> seeing();
    [[nodiscard]] std::vector<Section> remote();
    [[nodiscard]] Section keyLight();                         // "keylight": hidden, if there's none
    [[nodiscard]] Section clearing();

    void start(Frame& frame);                                 // there's a connection
    void heard(const XBusMessage& m);

private:
    // Rows that are asked for. `most`: answers, so a list without an end has one.
    struct List {
        std::shared_ptr<FlexColumn> rows = std::make_shared<FlexColumn>();
        std::shared_ptr<ButtonWidget> show;                   // (none: it's always open)
        std::function<void()> load;
        std::string none;
        uint32_t asked = 0;                                   // an answer to an older question is dropped
        uint32_t shown = 0;
        bool open = false;
    };
    List& list(const std::string& id, std::string none, std::function<void()> load, bool open);
    // A title and Show, and the rows under it.
    [[nodiscard]] W listed(const std::string& id, const std::string& title, const std::string& what, std::string none, std::function<void()> load);
    void reload(const std::string& id);                       // if it's open
    static void add(List& l, W row);
    template <typename P, typename Op, typename Each>
    void pages(const std::string& id, const char* service, Op op, Each each, uint32_t most = 60, uint32_t page = 0);
    template <typename P, typename Op, typename Each>
    void entries(const std::string& id, const char* service, Op op, Each each, uint32_t most = 60);

    void sendEq();
    void sendSchedule();
    void sendRotation();
    void askUpdates();
    static void config(const std::string& key, const std::string& value);
    static void configured(const std::string& key, std::function<void(const std::string&)> then);

    Frame* frame_ = nullptr;
    std::map<std::string, List> lists_;

    std::shared_ptr<SwitchWidget> filter_, grey_, mono_, remote_, key_light_, x11_, clear_;
    std::shared_ptr<SegmentedControlWidget> filter_kind_;
    std::shared_ptr<SliderWidget> filter_much_, balance_, key_light_much_;
    std::shared_ptr<StepperWidget> clear_under_;
    std::shared_ptr<TextWidget> remote_says_, x11_says_, clear_says_;
    bool remote_password_ = false;

    std::shared_ptr<SwitchWidget> firewall_, adblock_, ntp_, ssh_, sounds_, schedule_, weekends_, alarms_, gestures_, restore_, location_, rotate_;
    std::shared_ptr<TextWidget> firewall_says_, adblock_says_, ntp_says_, ssh_says_, focus_says_, health_says_, update_says_, keychain_says_, rotate_says_;
    std::shared_ptr<SegmentedControlWidget> proxy_, colours_, eq_;
    std::shared_ptr<TextInputWidget> proxy_host_, proxy_port_, proxy_not_, dns_, dns2_;
    std::shared_ptr<SliderWidget> bands_[5], sounds_loud_;
    std::shared_ptr<DropdownWidget> from_, until_, rotate_every_;
    std::shared_ptr<StepperWidget> three_, four_, pinch_;
    std::shared_ptr<ButtonWidget> focus_, install_;
    fbx::shared::ProxyConfig proxy_now_{};
    fbx::shared::DnsResolverConfig dns_now_{};
    fbx::shared::NotifSchedule schedule_now_{};
    fbx::shared::GestureConfig gestures_now_{};
    bool schedule_known_ = false, gestures_known_ = false, focusing_ = false;
    std::string rotate_folder_;
    uint32_t folder_asked_ = 0;
    std::vector<std::string> interrupt_;
};

}  // namespace settings
