#pragma once
// What was in Quick Settings and the notifications panel and isn't set every day: some of it
// on the pages it belongs to, the rest on the Advanced page. What's shown is what the desktop
// says, never what was pressed; what can't be taken back asks first.
#include "frame.h"
#include "part.h"
#include "shared/protocol.h"
#include <map>
#include <vector>

namespace settings {

class Advanced {
public:
    [[nodiscard]] Page page();                                // "advanced"
    [[nodiscard]] std::vector<Section> network();
    [[nodiscard]] Section display();
    [[nodiscard]] Section rotation();
    [[nodiscard]] std::vector<Section> sound();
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
    // Rows that are asked for: those shown stay until all the new ones are here, and one that
    // is in both goes on as it is, with the keyboard. `most`: answers, so a list without an
    // end has one.
    struct List {
        std::shared_ptr<Part> rows;
        std::vector<W> now, coming;                           // shown; what has come of the next
        std::map<std::string, int> keys;                      // of those coming: none twice
        std::shared_ptr<ButtonWidget> show;                   // (none: it's always open)
        std::function<void()> load;
        std::string none;
        uint32_t asked = 0;                                   // an answer to an older question is dropped
        bool open = false;
    };
    List& list(const std::string& id, std::string none, std::function<void()> load, bool open);
    // A title and Show, and the rows under it.
    [[nodiscard]] W listed(const std::string& id, const std::string& title, const std::string& what, std::string none, std::function<void()> load);
    void reload(const std::string& id);                       // if it's open
    // `key`: what it's known by when the list is told again, never shown: its number or name.
    static void add(List& l, const std::string& key, W row);
    static void clear(List& l);                               // none, and what's asked for isn't waited for
    template <typename P, typename Op, typename Each>
    void pages(const std::string& id, const char* service, Op op, Each each, uint32_t most = 60, uint32_t page = 0);
    template <typename P, typename Op, typename Each>
    void entries(const std::string& id, const char* service, Op op, Each each, uint32_t most = 60);

    // The Advanced page's switches.
    [[nodiscard]] W firewall();
    [[nodiscard]] W adblock();
    [[nodiscard]] W clock();
    [[nodiscard]] W login();

    void sendEq();
    void sendRotation();
    void askUpdates();

    Frame* frame_ = nullptr;
    std::map<std::string, List> lists_;

    std::shared_ptr<SwitchWidget> filter_, grey_, mono_, remote_, key_light_, clear_;
    std::shared_ptr<SegmentedControlWidget> filter_kind_;
    std::shared_ptr<SliderWidget> filter_much_, balance_, key_light_much_;
    std::shared_ptr<StepperWidget> clear_under_;
    std::shared_ptr<TextWidget> remote_says_, clear_says_, remote_print_a_, remote_print_b_;
    std::shared_ptr<SwitchWidget> remote_encrypt_;
    bool remote_password_ = false;

    std::shared_ptr<SwitchWidget> sounds_, gestures_, restore_, look_daily_, location_, rotate_;
    std::shared_ptr<TextWidget> health_says_, update_says_, keychain_says_, rotate_says_;
    std::shared_ptr<SegmentedControlWidget> proxy_, colours_, eq_;
    std::shared_ptr<TextInputWidget> proxy_host_, proxy_port_, proxy_not_, dns_, dns2_;
    std::shared_ptr<SliderWidget> bands_[5], sounds_loud_;
    std::shared_ptr<DropdownWidget> rotate_every_;
    std::shared_ptr<StepperWidget> three_, four_, pinch_;
    std::shared_ptr<ButtonWidget> install_;
    std::shared_ptr<Part> firewall_row_, adblock_row_, ntp_row_, login_row_;
    fbx::shared::FirewallStatus firewall_now_{};
    fbx::shared::AdBlockStatus adblock_now_{};
    fbx::shared::NtpState ntp_now_{};
    fbx::shared::RemoteLoginState login_now_{};
    fbx::shared::ProxyConfig proxy_now_{};
    fbx::shared::DnsResolverConfig dns_now_{};
    // What was typed and sent, by its service: it stays in its fields until it's taken, as it may be refused.
    using Fields = std::vector<std::shared_ptr<TextInputWidget>>;
    void sent(const std::string& service, Fields fields);
    void taken(const std::string& service);                   // the fields are emptied, unless something else is typed there by now
    std::map<std::string, std::vector<std::pair<std::shared_ptr<TextInputWidget>, std::string>>> sent_;
    std::vector<std::string> proxy_given_, dns_given_;        // what their fields were given last
    int proxy_given_on_ = 0;
    fbx::shared::GestureConfig gestures_now_{};
    bool gestures_known_ = false;
    std::string rotate_folder_;
    uint32_t folder_asked_ = 0;
};

}  // namespace settings
