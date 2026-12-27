#include "afresh.h"
#include "shared/protocol.h"
#include "xkit/application.h"
#include "xkit/local_time.h"
#include "xkit/translator.h"
#include <cerrno>
#include <cstring>
#include <ctime>

namespace settings {

using namespace fbx::shared;
using fbx::xkit::tr;
using fbx::xkit::trf;

namespace {

std::shared_ptr<TextWidget> words(const std::string& s) {
    auto t = text(s, textSize(TextRole::Body));
    t->setWrap(true);
    return t;
}
std::shared_ptr<ButtonWidget> press(const std::string& label, std::function<void()> go) {
    auto b = std::make_shared<ButtonWidget>(tr(label), std::move(go));
    b->setPadding(8);
    return b;
}
std::string day(int64_t t) {
    const std::time_t at = static_cast<std::time_t>(t);
    std::tm tm{};
    char s[64]{};
    if (!::localtime_r(&at, &tm)) return "";
    if (fbx::xkit::korean()) return fbx::xkit::localTime(tm, "", fbx::xkit::kMonthDay, XApplication::hour12());
    std::strftime(s, sizeof(s), "%B %e", &tm);
    return s;
}

}  // namespace

Afresh::Form Afresh::form(What what, std::vector<W> above, const std::string& yes) {
    Form f;
    f.password = std::make_shared<TextInputWidget>();
    boxed(*f.password);
    f.password->setPasswordMode(true);
    f.password->setPlaceholder(tr("Your password"));
    f.password->setAccessibilityLabel(tr("Your password"));
    f.password->setFixedSize(260, 36);
    f.password->setOnSubmit([this, what](const std::string&) { send(what); });
    f.go = press(yes, [this, what] { send(what); });
    f.says = text("", textSize(TextRole::Body));
    above.push_back(words("The desktop starts again and closes your windows: save your work first."));
    above.push_back(words("Type your password to go on:"));       // (the field's own words go once it's typed in)
    above.push_back(line({f.password, f.go, press("Cancel", [this, what] { open(what == Reset ? reset_ : back_, false); })}));
    above.push_back(f.says);
    f.box = column(std::move(above), 10);
    f.box->setMargin(0, 16, 12, 16);                 // (in line with the row's words)
    f.box->setVisibility(false);
    return f;
}

void Afresh::open(Form& f, bool on) {
    f.box->setVisibility(on);
    f.password->setText(tr(""));
    f.says->setText(tr(""));
    XApplication::requestFrame();
    if (on) XApplication::post([p = f.password] { (void)XApplication::focusWidget(p); });
}

Section Afresh::section() {
    reset_ = form(Reset, {
        words("Goes back to how it was at first: the taskbar, wallpaper and colours; the mouse, sound and screen; which app opens what; "
              "each app's settings and window places, the Browser's too. Apps ask again before they use your files or the camera."),
        words("Stays: your files, notes, calendar, contacts, mail, bookmarks and passwords; your account, language and keyboard; "
              "accessibility, the screen lock, a blocked camera or microphone and limits for apps; and the Assistant's settings."),
    }, "Reset My Settings");
    back_ = form(PutBack, {words("What you've set since the reset is replaced by your old settings.")}, "Put Them Back");
    kept_ = text("", textSize(TextRole::Body));
    auto old = tile("My old settings", "", press("Put Back…", [this] { open(back_, true); }));
    old->setSubtitle(kept_);
    const auto show = [this](bool on) { leave_->setVisibility(on); XApplication::requestFrame(); };
    leave_ = column({words("The computer restarts and Recovery opens. Nothing is changed until you choose something there."),
                     line({press("Restart Now", [show] { show(false); call("Power", PowerOpcode::RebootRecovery); }), press("Cancel", [show] { show(false); })})}, 10);
    leave_->setMargin(0, 16, 12, 16);
    leave_->setVisibility(false);
    return {"Starting Afresh", {
        {"resetsettings", column({tile("Reset my settings", "Your desktop and apps as they were at first. Your files and everything you made stay.",
                                       press("Reset…", [this] { open(reset_, true); })), reset_.box})},
        {"putback", column({old, back_.box})},
        {"recovery", column({tile("Recovery", "Repair this computer, reset it and keep your files, or remove everything.",
                                  press("Open Recovery…", [show] { show(true); })), leave_})},
    }};
}

void Afresh::start(Frame& frame) {
    frame_ = &frame;
    frame.hide("putback", true);
    frame.hide("recovery", true);
    call("Power", PowerOpcode::GetPowerState, 0u, [this](const XBusMessage& m) {
        frame_->hide("recovery", as<PowerState>(m).recovery_ == 0);
        XApplication::requestFrame();
    });
    send(Ask);
}

void Afresh::send(What what) {
    AccountResetRequest r{};
    r.what_ = what;
    if (what != Ask) {
        Form& f = what == Reset ? reset_ : back_;
        const std::string p = f.password->text();
        if (p.empty() || p.size() >= sizeof(r.password_)) { f.says->setText(tr(p.empty() ? "Type your password." : "Your password isn't right.")); return XApplication::requestFrame(); }
        put(r.password_, p);
        f.go->setEnabled(false);
        f.says->setText(tr("Checking…"));
    }
    call("Accounts", AccountsOpcode::ResetSettings, r, [this, what](const XBusMessage& m) {
        const auto a = as<AccountResetState>(m);
        if (what != Ask) {
            Form& f = what == Reset ? reset_ : back_;
            f.go->setEnabled(true);
            f.password->setText(tr(""));
            f.says->setText(tr(a.result_ == 0        ? "The desktop starts again now…"
                             : a.result_ == -EACCES ? "Your password isn't right."
                                                    : "It couldn't be done. Nothing has changed."));
        }
        if (a.last_ > 0) kept_->setText(trf("From before the reset on {0}. Kept until {1}.", {day(a.last_), day(a.last_ + a.kept_seconds_)}));
        frame_->hide("putback", a.last_ == 0);
        XApplication::requestFrame();
    });
    ::explicit_bzero(&r, sizeof(r));
}

}  // namespace settings
