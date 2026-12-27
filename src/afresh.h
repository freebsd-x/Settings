#pragma once
// Settings > System > Starting afresh: this person's desktop and apps set up as at first,
// and the old settings put back within 30 days. The desktop does it (AccountsOpcode::ResetSettings)
// as it starts again; asked for with the person's password. And the way to Recovery, which
// resets or empties the whole computer, where there is one.
#include "frame.h"

namespace settings {

class Afresh {
public:
    [[nodiscard]] Section section();             // "resetsettings", "putback", "recovery"
    void start(Frame& frame);                    // there's a connection

private:
    enum What : uint8_t { Ask = 0, Reset = 1, PutBack = 2 };       // AccountResetRequest::what_
    struct Form {                                // a password and what it's for
        std::shared_ptr<FlexColumn> box;
        std::shared_ptr<TextInputWidget> password;
        std::shared_ptr<ButtonWidget> go;
        std::shared_ptr<TextWidget> says;
    };
    [[nodiscard]] Form form(What what, std::vector<W> words, const std::string& yes);
    void open(Form& f, bool on);
    void send(What what);

    Frame* frame_ = nullptr;
    Form reset_, back_;
    std::shared_ptr<FlexColumn> leave_;          // Recovery: restart now?
    std::shared_ptr<TextWidget> kept_;
};

}  // namespace settings
