#include "xserver/pin.h"
#include "accounts.h"
#include "xkit/translator.h"
#include "shared/icons.h"
#include "xkit/application.h"
#include "xkit/dialog.h"
#include "xkit/sign_in.h"
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <fcntl.h>
#include <sys/capsicum.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>
#include "xrender/image_decoder.h"

namespace settings {

using namespace fbx::shared;
namespace fs = std::filesystem;

namespace {

constexpr const char* kService = "Accounts";

std::string home() {
    const char* h = std::getenv("HOME");
    return h && h[0] == '/' ? h : "";
}
// The picture you chose, as the desktop keeps it for you (the broker takes it from there).
std::string myPicture() { return home() + "/.config/freebsd-x/account-picture"; }

// Where the sign-in screen's copies are (a made-up folder in the headless tests).
std::string facesKept() {
    if (const char* p = std::getenv("FBX_FACES_DIR"); p && p[0] == '/') return p;
    return "/var/db/freebsd-x/faces";
}

// The folders pictures are read from, opened before the sandbox (read-only): in it
// a path can't be opened, only a name in a folder kept open.
struct Kept { std::string path; int fd = -1; };
Kept g_kept[2];

void keepFolders() {
    static bool done = false;
    if (done) return;
    done = true;
    const std::string where[2] = {home().empty() ? "" : home() + "/.config/freebsd-x", facesKept()};
    cap_rights_t r;
    cap_rights_init(&r, CAP_LOOKUP, CAP_READ, CAP_FSTAT, CAP_FSTATAT, CAP_SEEK, CAP_FCNTL);
    for (int i = 0; i < 2; ++i) {
        if (where[i].empty()) continue;
        g_kept[i].path = where[i];            // (a folder made later is still never read by path)
        const int fd = ::open(where[i].c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) continue;
        if (cap_rights_limit(fd, &r) < 0) { ::close(fd); continue; }
        g_kept[i].fd = fd;
    }
}

bool inKept(const std::string& p) {
    for (const Kept& k : g_kept)
        if (!k.path.empty() && p.size() > k.path.size() && p.compare(0, k.path.size(), k.path) == 0 && p[k.path.size()] == '/') return true;
    return false;
}

// A picture's bytes, from a kept folder (at most 16 MB), or "".
std::string pictureBytes(const std::string& p) {
    for (const Kept& k : g_kept) {
        if (k.fd < 0 || p.size() <= k.path.size() + 1 || p.compare(0, k.path.size(), k.path) != 0 || p[k.path.size()] != '/') continue;
        const std::string name = p.substr(k.path.size() + 1);
        if (name.find('/') != std::string::npos || name == "..") return "";
        const int fd = ::openat(k.fd, name.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return "";
        struct stat st{};
        std::string bytes;
        if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= (16 << 20)) {
            bytes.resize(static_cast<size_t>(st.st_size));
            size_t got = 0;
            while (got < bytes.size()) {
                const ssize_t n = ::read(fd, bytes.data() + got, bytes.size() - got);
                if (n <= 0) break;
                got += static_cast<size_t>(n);
            }
            bytes.resize(got);
        }
        ::close(fd);
        return bytes;
    }
    return "";
}

bool exists(const std::string& p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(p, ec);
}

std::shared_ptr<TextInputWidget> field(const std::string& hint, bool password, float w = 260) {
    auto f = std::make_shared<TextInputWidget>();
    boxed(*f);
    f->setPlaceholder(fbx::xkit::tr(hint));
    f->setPasswordMode(password);
    f->setFixedSize(w, 34);
    f->setAccessibilityLabel(fbx::xkit::tr(hint));
    return f;
}

std::shared_ptr<ButtonWidget> button(const std::string& label, std::function<void()> go, float w = 0) {
    // (As wide as its words in the desktop's language: a Korean letter is three bytes.)
    const std::string shown = fbx::xkit::tr(label);
    auto b = std::make_shared<ButtonWidget>(shown, std::move(go));
    b->setFixedSize(w > 0 ? w : 28.0f + fbx::xrender::FontManager::measureText(shown, 14.0f * fbx::xkit::textScale()), 34);
    return b;
}

// What's wrong with a full name, or "" (as the broker takes it: account_ops.h).
std::string nameProblem(const std::string& s) {
    if (s.empty()) return "Type a name.";
    if (s.size() > 64) return "That name is too long.";
    if (s.front() == ' ' || s.back() == ' ') return "A name can't begin or end with a space.";
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f || c == ':' || c == ',') return "A name can't have ':' or ',' in it.";
    return "";
}
std::string loginProblem(const std::string& s) {
    if (s.empty()) return "Type a user name.";
    if (s.size() > 16) return "A user name has at most 16 letters.";
    if (!(s[0] >= 'a' && s[0] <= 'z') && s[0] != '_') return "A user name begins with a small letter.";
    for (char c : s)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '-')
            return "A user name has only small letters, digits, '-' and '_'.";
    return "";
}
std::string passwordProblem(const std::string& a, const std::string& b) {
    if (a.empty()) return "Type a password.";
    if (a.size() > 127) return "That password is too long.";
    for (unsigned char c : a) if (c < 0x20 || c == 0x7f) return "A password can't have that in it.";
    if (a != b) return "The two passwords aren't the same.";
    return "";
}

// The disk's: typed when the computer starts, where every keyboard is a US one (install_plan.h).
std::string diskPasswordProblem(const std::string& a, const std::string& b) {
    if (a.size() < 8) return "At least 8 letters";
    if (a.size() > sizeof(AccountPasswordRequest{}.next_)) return "At most 128 letters";
    for (unsigned char c : a) if (c < 0x20 || c > 0x7e) return "Only English letters, digits and signs can be typed when the computer starts";
    return a == b ? "" : "The two passwords aren't the same.";
}

void say(const std::shared_ptr<TextWidget>& t, const std::string& s) {
    t->setText(fbx::xkit::tr(s));
    t->setVisibility(!s.empty());
    XApplication::requestFrame();
}

}  // namespace

std::string Accounts::facesFolder() {
    std::vector<std::string> places;
    char self[PATH_MAX] = {};
    size_t len = sizeof(self) - 1;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    if (::sysctl(mib, 4, self, &len, nullptr, 0) == 0)
        places.push_back(fs::path(self).parent_path().string() + "/../share/freebsdx/faces");
    places.push_back("/usr/local/share/freebsdx/faces");
    places.push_back("core/xserver/data/faces");          // (run from the source tree)
    places.push_back("../core/xserver/data/faces");
    for (const auto& p : places) {
        std::error_code ec;
        if (fs::exists(p + "/cat.png", ec)) return fs::weakly_canonical(p, ec).string();
    }
    return "";
}

std::string Accounts::why(int32_t r) {
    switch (-r) {
    case 0:        return "";
    case EACCES:   return "Your current password isn't right.";
    case EPERM:    return "Only an administrator can do that.";
    case EEXIST:   return "That user name is taken.";
    case EBUSY:    return "You can't remove yourself.";
    case EMLINK:   return "There would be no administrator left.";
    case EINVAL:   return "That isn't something an account can have.";
    case EFTYPE:   return "That isn't a PNG or JPEG picture.";
    case ENOENT:   return "It isn't there.";
    case ENOTCONN: return "The system's account service isn't running.";
    case EAGAIN:   return "Busy with another change. Try again in a moment.";
    default:       return fbx::xkit::trf("It couldn't be done (error {0}).", {std::to_string(-r)});
    }
}

W Accounts::pictureOf(const std::string& path, const std::string& name, float size) const {
    if (const std::string bytes = pictureBytes(path); !bytes.empty()) {
        if (auto d = fbx::xrender::ImageDecoder::decodeBytes(bytes); d && d->width_ > 0 && d->height_ > 0) {
            auto img = std::make_shared<ImageWidget>(std::move(d->pixels_), d->width_, d->height_);
            img->setFitMode(ImageFitMode::Cover);
            img->setFixedSize(size, size);
            img->setBorderRadius(size / 2);
            img->setAccessibilityLabel(fbx::xkit::trf("{0}'s picture", {name}));
            return img;
        }
    } else if (!inKept(path) && exists(path)) {
        auto img = std::make_shared<ImageWidget>(path);
        img->setFitMode(ImageFitMode::Cover);
        img->setFixedSize(size, size);
        img->setBorderRadius(size / 2);
        img->setAccessibilityLabel(fbx::xkit::trf("{0}'s picture", {name}));
        return img;
    }
    return fbx::xkit::signin::picture(name.empty() ? "?" : name, size);
}

Page Accounts::page() {
    keepFolders();                            // (before the sandbox)
    me_row_ = line({}, 16);
    me_name_ = text("", textSize(TextRole::Title));
    me_kind_ = text("", textSize(TextRole::Body));
    picture_says_ = text("", textSize(TextRole::Body));
    name_says_ = text("", textSize(TextRole::Body));
    password_says_ = text("", textSize(TextRole::Body));
    people_says_ = text("", textSize(TextRole::Body));
    add_says_ = text("", textSize(TextRole::Body));
    for (const auto& t : {picture_says_, name_says_, password_says_, people_says_, add_says_}) t->setVisibility(false);

    // ── Your picture: a drawing of ours, or one of yours ──
    Widgets drawings;
    const std::string folder = facesFolder();
    for (const char* d : {"cat", "cup", "flower", "mountain", "rocket", "tree"}) {
        const std::string path = folder.empty() ? "" : folder + "/" + d + ".png";
        if (!exists(path)) continue;
        // Read now, before the sandbox: an image read by path when first drawn
        // can't open the file in it, and would be blank.
        std::ifstream in(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), {});
        auto img_d = fbx::xrender::ImageDecoder::decodeBytes(bytes);
        if (!img_d || img_d->width_ == 0) continue;
        auto img = std::make_shared<ImageWidget>(std::move(img_d->pixels_), img_d->width_, img_d->height_);
        img->setFitMode(ImageFitMode::Cover);
        img->setFixedSize(48, 48);
        img->setBorderRadius(radius::pill(48));
        auto tap = std::make_shared<ButtonWidget>(img, [this, path] { choose(path); });
        tap->setPadding(2);
        tap->setBorderRadius(radius::pill(52));   // (the picture and its 2 of padding)
        tap->setBackgroundColor(kTransparent);
        tap->setAccessibilityLabel(fbx::xkit::trf("Use the {0} picture", {fbx::xkit::tr(d)}));
        drawings.push_back(tap);
    }
    auto browse = button("Browse…", [this] {
        if (!g_bus) return;
        FileChooserRequest req{};
        req.opcode_ = static_cast<uint32_t>(FileChooserOpcode::OpenFile);
        put(req.title_, "Choose Your Picture");
        put(req.filter_mime_, "image/*");
        // (The desktop numbers it, and says the number at once: the answer has that one.)
        chooser_ = 0;
        g_bus->Call("com.freebsdx.FileChooser", static_cast<uint32_t>(FileChooserOpcode::OpenFile),
                    {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                    [this](const XBusMessage& m) { chooser_ = as<FileChooserResponse>(m).request_id_; });
    });
    browse->setAccessibilityLabel(fbx::xkit::tr("Choose a picture of yours"));
    auto none = button("No Picture", [this] { choose(""); });
    auto pictures = line(drawings, 10);

    // ── Your name ──
    name_ = field("Your full name", false);
    auto save_name = button("Save", [this] {
        const std::string n = name_->text();
        if (const auto p = nameProblem(n); !p.empty()) { say(name_says_, p); return; }
        AccountNameRequest r{};
        put(r.full_name_, n);
        call(kService, AccountsOpcode::SetName, r, [this](const XBusMessage& m) {
            const int32_t res = as<AccountResult>(m).result_;
            say(name_says_, res == 0 ? "Saved." : why(res));
        });
    }, 72);
    save_name->setAccessibilityLabel(fbx::xkit::tr("Save your name"));

    // ── Your password ──
    current_ = field("Current password", true);
    next_ = field("New password", true);
    again_ = field("New password again", true);
    change_password_ = button("Change Password", [this] { changePassword(); }, 150);
    again_->setOnSubmit([this](const std::string&) { changePassword(); });

    // ── The disk's password ── (hidden until it's known that there is one)
    disk_current_ = field("Current disk password", true);
    disk_next_ = field("New disk password", true);
    disk_again_ = field("New disk password again", true);
    change_disk_ = button("Change Disk Password", [this] { changeDiskPassword(); });
    disk_again_->setOnSubmit([this](const std::string&) { changeDiskPassword(); });
    disk_says_ = text("", textSize(TextRole::Body));
    disk_says_->setVisibility(false);

    // ── The sharing password ── (other computers ask for it, for the folders you share)
    sharing_state_ = text("", textSize(TextRole::Body));
    sharing_current_ = field("Your sign-in password", true);
    sharing_next_ = field("New sharing password", true);
    sharing_again_ = field("New sharing password again", true);
    set_sharing_ = button("Set Sharing Password", [this] { setSharingPassword(false); });
    remove_sharing_ = button("Remove", [this] { setSharingPassword(true); }, 90);
    remove_sharing_->setAccessibilityLabel(fbx::xkit::tr("Remove your sharing password"));
    remove_sharing_->setVisibility(false);
    sharing_again_->setOnSubmit([this](const std::string&) { setSharingPassword(false); });
    sharing_says_ = text("", textSize(TextRole::Body));
    sharing_says_->setVisibility(false);

    // ── The PIN ── (this computer alone: xsessiond keeps it, pin.h)
    pin_state_ = text("", textSize(TextRole::Body));
    pin_current_ = field("Your password", true);
    pin_next_ = field("New PIN, 4 to 12 digits", true);
    pin_again_ = field("New PIN again", true);
    set_pin_ = button("Set Up PIN", [this] { setPin(false); });
    remove_pin_ = button("Remove", [this] { setPin(true); }, 90);
    remove_pin_->setAccessibilityLabel(fbx::xkit::tr("Remove your PIN"));
    remove_pin_->setVisibility(false);
    pin_again_->setOnSubmit([this](const std::string&) { setPin(false); });
    pin_says_ = text("", textSize(TextRole::Body));
    pin_says_->setVisibility(false);

    // ── Other people ──
    people_rows_ = column({}, 8);
    new_login_ = field("User name, like sam", false);
    new_name_ = field("Full name", false);
    new_password_ = field("Password", true);
    new_again_ = field("Password again", true);
    new_admin_ = std::make_shared<SwitchWidget>(false);
    new_admin_->setAccessibilityLabel(fbx::xkit::tr("Administrator"));
    add_ = button("Add Person", [this] { addPerson(); }, 120);
    add_form_ = column({text("Add a person", textSize(TextRole::Subtitle)), new_login_, new_name_, new_password_, new_again_,
                        line({new_admin_, text("Administrator: can add and remove people, and change the system", textSize(TextRole::Body))}),
                        line({add_, add_says_})}, 8);
    add_form_->setVisibility(false);

    return {"accounts", ICON_PERSON, "Accounts", {
        {"Your Account", {
            {"picture", column({me_row_, text("Your picture is shown when you sign in and on the lock screen.", textSize(TextRole::Body)),
                                line({pictures, browse, none}, 10), picture_says_}, 10)},
            {"name", choice("Your name", line({name_, save_name, name_says_}))},
        }},
        {"Password", {
            {"password", column({current_, next_, again_, line({change_password_, password_says_})}, 8)},
        }},
        {"PIN", {
            {"pin", column({text("A PIN unlocks this computer in place of your password, on the lock screen and the sign-in "
                                 "screen. It's for this computer alone: it never leaves it, and other computers can't use it.",
                                 textSize(TextRole::Body)),
                            text("Your password is still asked for after a restart, after 5 wrong PINs, once a week, and "
                                 "for an administrator's changes. Someone who can read this computer's disk could guess a "
                                 "short PIN: it saves typing at home, it doesn't protect the computer by itself.",
                                 textSize(TextRole::Body)),
                            pin_state_, pin_current_, pin_next_, pin_again_,
                            line({set_pin_, remove_pin_, pin_says_})}, 8)},
        }},
        {"Sharing Password", {
            {"sharingpassword", column({text("Other computers ask for it when they open a folder you share. Keep it apart from your "
                                             "sign-in password, which then never has to be typed anywhere else.", textSize(TextRole::Body)),
                                        sharing_state_, sharing_current_, sharing_next_, sharing_again_,
                                        line({set_sharing_, remove_sharing_, sharing_says_})}, 8)},
        }},
        {"Encrypted Disk", {
            {"diskpassword", column({text("This computer asks for the disk's password each time it starts, on a US keyboard.", textSize(TextRole::Body)),
                                     text("Keep it somewhere safe: without it nobody can open the disk again.", textSize(TextRole::Body)),
                                     disk_current_, disk_next_, disk_again_, line({change_disk_, disk_says_})}, 8)},
        }},
        {"Other People", {
            {"people", column({people_rows_, people_says_}, 8)},
            {"addperson", add_form_},
        }},
    }};
}

void Accounts::start(Frame& frame) {
    frame_ = &frame;
    frame.hide("diskpassword", true);
    load();
}

void Accounts::load() {
    call(kService, AccountsOpcode::Me, uint32_t{0}, [this](const XBusMessage& m) { showMe(as<AccountPerson>(m)); });
    loadPeople(0);
}

void Accounts::showMe(const AccountPerson& me) {
    me_ = me;
    const std::string name = str(me.full_name_).empty() ? str(me.login_) : str(me.full_name_);
    me_row_->clearChildren();
    me_row_->addChild(pictureOf(myPicture(), name, 72));
    me_name_->setText(name);
    me_kind_->setText(std::string(me.admin_ ? fbx::xkit::tr("Administrator") : fbx::xkit::tr("Standard user")) + " · " + str(me.login_));
    me_row_->addChild(column({me_name_, me_kind_}, 4));
    if (name_->text().empty()) name_->setText(str(me.full_name_));
    add_form_->setVisibility(me.admin_ != 0);
    call(kService, AccountsOpcode::SharingPassword, AccountPasswordRequest{}, [this](const XBusMessage& m) {
        showSharing(as<AccountResult>(m).result_ == 0);
    });
    call(kService, AccountsOpcode::Pin, AccountPasswordRequest{}, [this](const XBusMessage& m) {
        showPin(as<AccountResult>(m).result_ == 0);
    });
    if (me.admin_)
        call(kService, AccountsOpcode::DiskPassword, AccountPasswordRequest{}, [this](const XBusMessage& m) {
            if (frame_) frame_->hide("diskpassword", as<AccountResult>(m).result_ != 0);
        });
    // (An administrator's last news stays: what was just done is said there.)
    static constexpr const char* kOnlyAdmin = "Only an administrator can add or remove people.";
    if (!me.admin_) say(people_says_, kOnlyAdmin);
    else if (people_says_->text() == fbx::xkit::tr(kOnlyAdmin)) say(people_says_, "");
    XApplication::requestFrame();
}

void Accounts::loadPeople(uint32_t page) {
    if (page == 0) { ++people_asked_; coming_.clear(); }     // (an older list still coming in is dropped)
    call(kService, AccountsOpcode::People, page, [this, page, asked = people_asked_](const XBusMessage& m) {
        const auto pg = as<AccountPage>(m);
        if (asked != people_asked_ || pg.page_ != page) return;
        for (uint32_t i = 0; i < std::min<uint32_t>(pg.count_, 2); ++i) coming_.push_back(pg.entries_[i]);
        if (pg.has_more_ && page < 100) { loadPeople(page + 1); return; }
        people_ = std::move(coming_);
        coming_.clear();
        people_rows_->clearChildren();
        for (const auto& p : people_) {
            const std::string login = str(p.login_), name = str(p.full_name_).empty() ? login : str(p.full_name_);
            const std::string pic = p.me_ ? myPicture() : (p.has_picture_ ? facesKept() + "/" + login : "");
            Widgets row{pictureOf(pic, name, 40),
                        column({text(p.me_ ? fbx::xkit::trf("{0} (you)", {name}) : name, textSize(TextRole::Subtitle)),
                                text(fbx::xkit::tr(p.admin_ ? "Administrator" : "Standard user") + " · " + login, textSize(TextRole::Body))}, 2),
                        std::make_shared<Spacer>(0, 1)};
            row.back()->setFlexGrow(1);
            if (me_.admin_ && !p.me_) {
                auto remove = button("Remove", [this, login, name] { removePerson(login, name); }, 90);
                remove->setAccessibilityLabel(fbx::xkit::trf("Remove {0}", {name}));
                row.push_back(remove);
            }
            auto r = line(row, 12);
            r->setFixedSize(520, 48);
            people_rows_->addChild(r);
        }
        XApplication::requestFrame();
    });
}

void Accounts::choose(const std::string& path) {
    AccountPictureRequest r{};
    put(r.path_, path);
    say(picture_says_, path.empty() ? "Taking your picture away…" : "Saving your picture…");
    call(kService, AccountsOpcode::SetPicture, r, [this](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        say(picture_says_, res == 0 ? "" : why(res));
        if (res == 0) showMe(me_);
    });
}

void Accounts::changePassword() {
    const std::string cur = current_->text(), a = next_->text(), b = again_->text();
    if (cur.empty()) { say(password_says_, "Type your current password."); return; }
    if (const auto p = passwordProblem(a, b); !p.empty()) { say(password_says_, p); return; }
    if (cur.size() > 127) { say(password_says_, why(-EACCES)); return; }
    AccountPasswordRequest r{};
    put(r.current_, cur);
    put(r.next_, a);
    change_password_->setEnabled(false);
    say(password_says_, "Checking…");
    call(kService, AccountsOpcode::SetPassword, r, [this](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        change_password_->setEnabled(true);
        current_->setText(fbx::xkit::tr(""));
        if (res == 0) { next_->setText(fbx::xkit::tr("")); again_->setText(fbx::xkit::tr("")); }
        say(password_says_, res == 0 ? "Your password has been changed." : why(res));
    });
    std::memset(&r, 0, sizeof(r));
}

void Accounts::changeDiskPassword() {
    const std::string cur = disk_current_->text(), a = disk_next_->text(), b = disk_again_->text();
    if (cur.empty()) { say(disk_says_, "Type the disk's current password."); return; }
    if (const auto p = diskPasswordProblem(a, b); !p.empty()) { say(disk_says_, p); return; }
    AccountPasswordRequest r{};
    if (cur.size() > sizeof(r.current_)) { say(disk_says_, "The disk's current password isn't right."); return; }
    std::memcpy(r.current_, cur.data(), cur.size());       // (all 128 may be used: no zero at the end then)
    std::memcpy(r.next_, a.data(), a.size());
    change_disk_->setEnabled(false);
    say(disk_says_, "Checking…");
    call(kService, AccountsOpcode::DiskPassword, r, [this](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        change_disk_->setEnabled(true);
        disk_current_->setText(fbx::xkit::tr(""));
        if (res == 0) { disk_next_->setText(fbx::xkit::tr("")); disk_again_->setText(fbx::xkit::tr("")); }
        say(disk_says_, res == 0         ? "The disk's password has been changed."
                      : res == -EACCES   ? "The disk's current password isn't right."
                      : res == -EIO      ? "It couldn't be changed. The current password still opens the disk."
                      : res == -EILSEQ   ? "Something went wrong. Copy your files to another disk before you restart this computer."
                                         : why(res));
    });
    ::explicit_bzero(&r, sizeof(r));
}

void Accounts::showSharing(bool has) {
    sharing_state_->setText(fbx::xkit::tr(has ? "You have a sharing password." : "You have no sharing password yet."));
    set_sharing_->setText(fbx::xkit::tr(has ? "Change Sharing Password" : "Set Sharing Password"));
    remove_sharing_->setVisibility(has);
    XApplication::requestFrame();
}

void Accounts::setSharingPassword(bool remove) {
    const std::string cur = sharing_current_->text(), a = sharing_next_->text(), b = sharing_again_->text();
    if (cur.empty()) { say(sharing_says_, "Type your sign-in password."); return; }
    if (!remove) {
        if (const auto p = passwordProblem(a, b); !p.empty()) { say(sharing_says_, p); return; }
        if (a == cur) { say(sharing_says_, "Choose one that isn't your sign-in password."); return; }
    }
    if (cur.size() > 127) { say(sharing_says_, why(-EACCES)); return; }
    AccountPasswordRequest r{};
    put(r.current_, cur);
    if (!remove) put(r.next_, a);
    set_sharing_->setEnabled(false);
    remove_sharing_->setEnabled(false);
    say(sharing_says_, "Checking…");
    call(kService, AccountsOpcode::SharingPassword, r, [this, remove](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        set_sharing_->setEnabled(true);
        remove_sharing_->setEnabled(true);
        sharing_current_->setText(fbx::xkit::tr(""));
        if (res == 0) {
            sharing_next_->setText(fbx::xkit::tr(""));
            sharing_again_->setText(fbx::xkit::tr(""));
            showSharing(!remove);
        }
        say(sharing_says_, res == 0 ? (remove ? "Your sharing password has been removed." : "Your sharing password has been set.")
                                    : res == -EACCES ? "Your sign-in password isn't right." : why(res));
    });
    ::explicit_bzero(&r, sizeof(r));
}

void Accounts::showPin(bool has) {
    pin_state_->setText(fbx::xkit::tr(has ? "You have a PIN." : "You have no PIN."));
    set_pin_->setText(fbx::xkit::tr(has ? "Change PIN" : "Set Up PIN"));
    remove_pin_->setVisibility(has);
    XApplication::requestFrame();
}

void Accounts::setPin(bool remove) {
    const std::string cur = pin_current_->text(), a = pin_next_->text(), b = pin_again_->text();
    if (cur.empty()) { say(pin_says_, "Type your password."); return; }
    if (!remove) {
        if (!fbx::xserver::pin::valid(a)) { say(pin_says_, "A PIN is 4 to 12 digits."); return; }
        if (a != b) { say(pin_says_, "The two PINs aren't the same."); return; }
    }
    if (cur.size() > 127) { say(pin_says_, "Your password isn't right."); return; }
    AccountPasswordRequest r{};
    put(r.current_, cur);
    if (!remove) put(r.next_, a);
    set_pin_->setEnabled(false);
    remove_pin_->setEnabled(false);
    say(pin_says_, "Checking…");
    call(kService, AccountsOpcode::Pin, r, [this, remove](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        set_pin_->setEnabled(true);
        remove_pin_->setEnabled(true);
        pin_current_->setText(fbx::xkit::tr(""));
        if (res == 0) {
            pin_next_->setText(fbx::xkit::tr(""));
            pin_again_->setText(fbx::xkit::tr(""));
            showPin(!remove);
        }
        say(pin_says_, res == 0 ? (remove ? "Your PIN has been removed." : "Your PIN has been set.")
                                : res == -EACCES ? "Your password isn't right." : why(res));
    });
    ::explicit_bzero(&r, sizeof(r));
}

void Accounts::addPerson() {
    const std::string login = new_login_->text(), name = new_name_->text(), a = new_password_->text(), b = new_again_->text();
    for (const auto& p : {loginProblem(login), nameProblem(name), passwordProblem(a, b)})
        if (!p.empty()) { say(add_says_, p); return; }
    AccountAddRequest r{};
    put(r.login_, login);
    put(r.full_name_, name);
    put(r.password_, a);
    r.admin_ = new_admin_->value() ? 1 : 0;
    add_->setEnabled(false);
    say(add_says_, "Adding…");
    call(kService, AccountsOpcode::AddPerson, r, [this, name](const XBusMessage& m) {
        const int32_t res = as<AccountResult>(m).result_;
        add_->setEnabled(true);
        if (res == 0) {
            for (const auto& f : {new_login_, new_name_, new_password_, new_again_}) f->setText(fbx::xkit::tr(""));
            new_admin_->setValue(false);
        }
        say(add_says_, res == 0 ? fbx::xkit::trf("Added {0}. They can sign in now.", {name}) : why(res));
    });
    std::memset(&r, 0, sizeof(r));
}

void Accounts::removePerson(const std::string& login, const std::string& name) {
    const auto go = [this, login, name](bool delete_files) {
        AccountRemoveRequest r{};
        put(r.login_, login);
        r.delete_files_ = delete_files ? 1 : 0;
        call(kService, AccountsOpcode::RemovePerson, r, [this, name](const XBusMessage& m) {
            const int32_t res = as<AccountResult>(m).result_;
            say(people_says_, res == 0 ? fbx::xkit::trf("Removed {0}.", {name}) : why(res));
        });
    };
    Dialog::show(fbx::xkit::trf("Remove {0}?", {name}),
                 fbx::xkit::trf("They won't be able to sign in any more. Their files can be kept, in {0}, or deleted.", {"/home/" + login}),
                 {{"Cancel", nullptr},
                  {"Keep Their Files", [go] { go(false); }},
                  {"Delete Their Files", [go] { go(true); }, true}});
}

void Accounts::heard(const XBusMessage& m) {
    if (is(m, kService, AccountsOpcode::Changed)) { load(); return; }
    if (is(m, "FileChooser", FileChooserOpcode::Response)) {
        const auto r = as<FileChooserResponse>(m);
        if (r.request_id_ != chooser_ || chooser_ == 0) return;
        chooser_ = 0;
        if (!r.cancelled_ && r.path_[0]) choose(str(r.path_));
    }
}

}  // namespace settings
