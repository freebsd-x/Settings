#include "mobile.h"

#include <cerrno>
#include <cstring>
#include <ctime>

#include "xkit/file_names.h"

namespace settings {

using namespace fbx::shared;

namespace {

constexpr const char* kService = "Modem";               // (call() puts com.freebsdx. before it)

// What modem_info.h's numbers are (shared/protocol/network.h says them too).
enum : uint8_t { kCard = 0, kMbim = 1, kSerial = 2 };
enum : uint8_t { kSimUnknown = 0, kSimReady = 1, kSimPin = 2, kSimPuk = 3, kSimNone = 4, kSimFailed = 5 };
enum : uint8_t { kRegOff = 1, kRegSearching = 2, kRegHome = 3, kRegRoaming = 4, kRegDenied = 5 };

std::shared_ptr<TextWidget> words(const std::string& s) {
    auto t = text(s, textSize(TextRole::Body));
    t->setWrap(true);
    return t;
}
// (The network's and the modem's names are theirs: shown as they are, never looked up as words of ours.)
std::shared_ptr<TextWidget> asItIs(const std::string& s, TextRole role) { return std::make_shared<TextWidget>(s, textSize(role)); }

std::shared_ptr<TextInputWidget> field(const std::string& hint, bool secret, float w = 260) {
    auto f = std::make_shared<TextInputWidget>();
    boxed(*f);
    f->setPlaceholder(fbx::xkit::tr(hint));
    f->setPasswordMode(secret);
    f->setFixedSize(w, 34);
    f->setAccessibilityLabel(fbx::xkit::tr(hint));
    return f;
}

std::shared_ptr<ButtonWidget> button(const std::string& label, std::function<void()> go) {
    auto b = std::make_shared<ButtonWidget>(fbx::xkit::tr(label), std::move(go));
    b->setPadding(8);
    return b;
}

std::string techName(uint8_t t) { return t == 4 ? "LTE" : t == 3 ? "3G" : t == 2 ? "2G" : ""; }

// The modem's state in a line: the network, its kind, the signal, and online or not.
std::string about(const ModemStatus& st) {
    if (st.sim_ == kSimNone) return fbx::xkit::tr("No SIM card");
    if (st.sim_ == kSimPin) return fbx::xkit::tr("The SIM card is locked");
    if (st.sim_ == kSimPuk) return fbx::xkit::tr("The SIM card is blocked");
    if (st.sim_ == kSimFailed) return fbx::xkit::tr("The SIM card can't be used");
    std::vector<std::string> bits;
    if (const std::string net = str(st.provider_); !net.empty()) bits.push_back(net);
    else if (st.reg_ == kRegSearching) bits.push_back(fbx::xkit::tr("Looking for a network…"));
    else if (st.reg_ == kRegDenied) bits.push_back(fbx::xkit::tr("The network refused this SIM card"));
    if (!techName(st.tech_).empty()) bits.push_back(techName(st.tech_));
    if (st.bars_ >= 0) bits.push_back(fbx::xkit::trf("Signal {0} of 4", {std::to_string(st.bars_)}));
    if (st.reg_ == kRegRoaming) bits.push_back(fbx::xkit::tr("Abroad"));
    if (st.connected_) bits.push_back(str(st.address_).empty() ? fbx::xkit::tr("Connected") : fbx::xkit::trf("Connected ({0})", {str(st.address_)}));
    else if (st.kind_ != kSerial) bits.push_back(fbx::xkit::tr("Not connected"));
    std::string out;
    for (size_t i = 0; i < bits.size(); ++i) out += (i ? " · " : "") + bits[i];
    return out;
}

std::string why(int32_t r, bool unlocking) {
    switch (-r) {
    case 0:            return "";
    case EINVAL:       return fbx::xkit::tr(unlocking ? "A SIM card's PIN is 4 to 8 digits."
                                                      : "That access point name can't be used: letters, digits, dots and dashes only.");
    case EACCES:       return fbx::xkit::tr("That isn't the SIM card's PIN.");
    case ETIMEDOUT:    return fbx::xkit::tr("The mobile network gave no address. Check the access point name your provider gives.");
    case EHOSTUNREACH: return fbx::xkit::tr("The modem gave no address.");
    case ENOTSUP:      return fbx::xkit::tr("This modem can't be used to go online here yet.");
    case EIO:          return fbx::xkit::tr(unlocking ? "The modem didn't take the PIN." : "The modem refused it.");
    case ENOTCONN:     return fbx::xkit::tr("The system's service for this isn't running.");
    default:           return fbx::xkit::trf("It couldn't be done (error {0}).", {std::to_string(-r)});
    }
}

}  // namespace

Section Mobile::section() {
    pin_ = field("SIM card's PIN", true, 160);
    pin_->setOnSubmit([this](const std::string& p) { unlock(p); });
    apn_field_ = field("Access point (APN)", false);
    user_field_ = field("User name, if your provider gives one", false);
    password_field_ = field("Password, if your provider gives one", true);
    apn_field_->setOnChanged([this](const std::string& t) { apn_ = t; });
    user_field_->setOnChanged([this](const std::string& t) { user_ = t; });
    now_row_ = std::make_shared<Part>([this] { return now(); });
    access_row_ = std::make_shared<Part>([this] { return access(); });
    return {"Mobile Network", {{"mobile", now_row_}, {"mobileapn", access_row_}}};
}

void Mobile::start() {
    configured("modem.apn", [this](const std::string& v) { apn_ = v; if (apn_field_) apn_field_->setText(v); });
    configured("modem.user", [this](const std::string& v) { user_ = v; if (user_field_) user_field_->setText(v); });
    configured("modem.roaming", [this](const std::string& v) {
        roaming_ = v == "1";
        if (access_row_) access_row_->rebuild();
    });
    ask();
}

void Mobile::ask() {
    call(kService, ModemOpcode::GetStatus, uint32_t{0}, [this](const XBusMessage& m) { show(as<ModemStatus>(m)); });
}

void Mobile::heard(const XBusMessage& m) {
    if (is(m, kService, ModemOpcode::ModemChanged)) show(as<ModemStatus>(m));
}

void Mobile::show(const ModemStatus& st) {
    const bool sim_was_locked = st_.sim_ == kSimPin;
    st_ = st;
    known_ = true;
    if (sim_was_locked && st.sim_ == kSimReady && busy_.empty()) says_ = fbx::xkit::tr("The SIM card is unlocked.");
    if (now_row_) now_row_->rebuild();
    if (access_row_) access_row_->rebuild();
}

void Mobile::unlock(const std::string& pin) {
    if (!busy_.empty()) return;                          // (each wrong one brings the card nearer to being blocked)
    ModemPinRequest q{};
    put(q.interface_, str(st_.interface_));
    put(q.pin_, pin);
    busy_ = "unlock";
    says_.clear();
    if (pin_) pin_->setText("");
    if (now_row_) now_row_->rebuild();
    call(kService, ModemOpcode::EnterPin, q, [this](const XBusMessage& m) {
        const auto st = as<ModemStatus>(m);
        busy_.clear();
        says_ = st.result_ ? why(st.result_, true) : st.sim_ == kSimReady ? fbx::xkit::tr("The SIM card is unlocked.") : "";
        show(st);
    });
    ::explicit_bzero(&q, sizeof(q));
}

void Mobile::connect(bool on) {
    ModemConnectRequest q{};
    put(q.interface_, str(st_.interface_));
    if (on && st_.kind_ == kMbim) {
        if (!fits(q.apn_, apn_) || !fits(q.username_, user_)) return;
        const std::string pw = password_field_ ? password_field_->text() : "";
        if (!fits(q.password_, pw)) return;
        q.roaming_ = roaming_ ? 1 : 0;
        config("modem.apn", apn_);              // (the password isn't kept: typed again when needed)
        config("modem.user", user_);
    }
    busy_ = on ? "connect" : "disconnect";
    says_.clear();
    if (now_row_) now_row_->rebuild();
    call(kService, on ? ModemOpcode::Connect : ModemOpcode::Disconnect, q, [this](const XBusMessage& m) {
        const auto st = as<ModemStatus>(m);
        busy_.clear();
        says_ = st.result_ ? why(st.result_, false) : "";
        show(st);
    });
    ::explicit_bzero(&q, sizeof(q));
}

W Mobile::now() {
    Widgets in;
    if (!known_ || !st_.present_) {
        in.push_back(tile(!known_ ? "—" : "No mobile modem",
                          !known_ ? "" : "Plug in a modem dongle with a SIM card, or a phone sharing its connection over USB."));
        return column(std::move(in), 0);
    }
    const std::string model = str(st_.model_).empty() ? fbx::xkit::tr("Mobile modem") : str(st_.model_);
    const bool ready = st_.sim_ == kSimReady || st_.kind_ == kCard;
    W right;
    if (st_.kind_ != kSerial && ready) {
        const bool on = st_.connected_ != 0;
        auto b = button(busy_ == "connect" ? "Connecting…" : busy_ == "disconnect" ? "Disconnecting…" : on ? "Disconnect" : "Connect",
                        [this, on] { connect(!on); });
        b->setEnabled(busy_.empty());
        b->setAccessibilityLabel(fbx::xkit::tr(on ? "Disconnect from the mobile network" : "Connect to the mobile network"));
        right = b;
    }
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(asItIs(model, TextRole::Subtitle));
    auto line_of = asItIs(about(st_), TextRole::Body);
    line_of->setWrap(true);
    t->setSubtitle(line_of);
    if (right) t->setTrailing(right);
    t->setKey("modem");
    in.push_back(t);

    Widgets under;
    if (st_.sim_ == kSimPin && st_.kind_ == kMbim) {
        auto go = button(busy_ == "unlock" ? "Unlocking…" : "Unlock", [this] { if (pin_) unlock(pin_->text()); });
        go->setEnabled(busy_.empty());
        go->setAccessibilityLabel(fbx::xkit::tr("Unlock the SIM card"));
        under.push_back(words("Type the SIM card's PIN to use it. It's the card's own, from your provider; it's passed to the modem and kept nowhere."));
        under.push_back(line({pin_, go}));
        if (st_.pin_tries_ > 0)
            under.push_back(words(st_.pin_tries_ == 1 ? fbx::xkit::tr("One try left before the SIM card is blocked.")
                                                      : fbx::xkit::trf("{0} tries left before the SIM card is blocked.", {std::to_string(st_.pin_tries_)})));
    } else if (st_.sim_ == kSimPin) {
        under.push_back(words("The SIM card is locked. Unlock it in a phone, or turn its PIN off there, then plug the modem in again."));
    } else if (st_.sim_ == kSimPuk) {
        under.push_back(words("Too many wrong PINs blocked the SIM card. Unblock it with its PUK, from your provider, in a phone; then plug the modem in again."));
    } else if (st_.kind_ == kSerial) {
        under.push_back(words("This modem shows its signal and network here, but going online through a modem of its kind isn't possible yet."));
    } else if (st_.kind_ == kCard) {
        under.push_back(words("This modem works as a network card: it connects by itself, and the access point is set in the modem, often on its own web page."));
    }
    if (st_.used_month_ || st_.connected_) {
        std::string used = fbx::xkit::trf("Data used this month: {0}", {files::size(st_.used_month_)});
        if (st_.connected_) used += " · " + fbx::xkit::trf("{0} since connecting", {files::size(st_.used_now_)});
        under.push_back(asItIs(used, TextRole::Body));
    }
    if (!says_.empty()) under.push_back(asItIs(says_, TextRole::Body));
    if (st_.connected_ || ready)
        under.push_back(words("If Wi-Fi was connected first, the computer goes on using Wi-Fi; mobile data is used when it's the only connection."));
    if (!under.empty()) {
        auto box = column(std::move(under), 8);
        box->setMargin(4, 16, 12, 16);
        in.push_back(box);
    }
    return column(std::move(in), 0);
}

W Mobile::access() {
    if (!known_ || !st_.present_ || st_.kind_ != kMbim) return column({}, 0);
    auto roaming = std::make_shared<SwitchWidget>(roaming_, [this](bool on) {
        roaming_ = on;
        config("modem.roaming", on ? "1" : "0");
    });
    Widgets in;
    in.push_back(choice("Access point", column({words("The name your provider gives for mobile data (its APN). Left empty, the modem uses the SIM card's own."),
                                                 apn_field_, user_field_, password_field_}, 8)));
    in.push_back(tile("Use mobile data abroad", "Roaming can cost a lot. It's used the next time you connect.", roaming));
    return column(std::move(in), 0);
}

}  // namespace settings
