#include "sharing.h"
#include "shared/icons.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <unistd.h>

namespace settings {

using namespace fbx::shared;

namespace {

constexpr const char* kService = "Sharing";            // (call() puts com.freebsdx. before it)
constexpr const char* kAccounts = "Accounts";

std::shared_ptr<TextWidget> words(const std::string& s) {
    auto t = text(s, textSize(TextRole::Body));
    t->setWrap(true);
    return t;
}
// (Names and paths are the person's own: shown as they are, never looked up as words of ours.)
std::shared_ptr<TextWidget> asItIs(const std::string& s, TextRole role) { return std::make_shared<TextWidget>(s, textSize(role)); }

// This computer's name as other computers know it (share_listener.h's computerName).
std::string computer() {
    char host[256] = "";
    ::gethostname(host, sizeof host - 1);
    std::string out;
    for (const char ch : std::string(host).substr(0, std::string(host).find('.'))) {
        if (out.size() == 15) break;
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) || ch == '-') out += static_cast<char>(std::toupper(u));
    }
    return out.empty() ? "FREEBSDX" : out;
}

std::string why(int32_t r) {
    switch (-r) {
    case EPERM:    return "Only an administrator can share folders with other computers.";
    case EBUSY:    return "Someone else on this computer shares their folders. Only one person's can be shared at a time.";
    case EINVAL:   return "That person couldn't be chosen.";
    case ENOENT:   return "It isn't shared any more.";
    case ENOTCONN: return "The system's service for sharing isn't running.";
    default:       return fbx::xkit::trf("It couldn't be done (error {0}).", {std::to_string(-r)});
    }
}

}  // namespace

Page Sharing::page() {
    folders_row_ = std::make_shared<Part>([this] { return folders(); });
    const std::string name = computer();
    auto how = column({words(fbx::xkit::trf("On Windows, type \\\\{0}\\ and the folder's name in File Explorer's address bar.", {name})),
                       words(fbx::xkit::trf("On a Mac, choose Go > Connect to Server in the Finder and type smb://{0}.local/ and the folder's name.", {name})),
                       words("They sign in with the user name and sharing password of someone who uses this computer. Each person sets their own sharing password in Accounts.")},
                      8);
    how->setMargin(4, 16, 12, 16);
    return {"sharing", ICON_FOLDER_OPEN, "Sharing", {{"Shared Folders", {{"sharedfolders", folders_row_}}},
                                                   {"How Others Open Them", {{"sharinghow", how}}}}};
}

void Sharing::start() {
    ask();
    loadOthers();
}

// The others who use this computer (not the caller): those who can be chosen.
void Sharing::loadOthers(uint32_t page, std::vector<Person> got) {
    call(kAccounts, AccountsOpcode::People, page, [this, page, got](const XBusMessage& m) mutable {
        const auto pg = as<AccountPage>(m);
        if (pg.page_ != page) return;
        for (uint32_t i = 0; i < std::min<uint32_t>(pg.count_, 2); ++i)
            if (!pg.entries_[i].me_) got.push_back({str(pg.entries_[i].login_), str(pg.entries_[i].full_name_)});
        if (pg.has_more_ && page < 100) { loadOthers(page + 1, std::move(got)); return; }
        others_people_ = std::move(got);
        if (folders_row_) folders_row_->rebuild();
    });
}

void Sharing::askPeople(size_t at, std::vector<One> got) {
    if (at >= got.size()) {
        shared_ = std::move(got);
        if (folders_row_) folders_row_->rebuild();
        return;
    }
    SharingPeople q{};
    std::strncpy(q.name_, got[at].name.c_str(), sizeof(q.name_) - 1);
    call(kService, SharingOpcode::People, q, [this, at, got](const XBusMessage& m) mutable {
        const auto r = as<SharingPeople>(m);
        if (r.result_ == 0) got[at].guest = r.guest_ != 0;
        if (r.result_ == 0)
            for (size_t i = 0; i < std::min<size_t>(r.count_, kSharingMostPeople); ++i) got[at].people.push_back(str(r.logins_[i]));
        askPeople(at + 1, std::move(got));
    });
}

void Sharing::choose(const One& one, std::vector<std::string> people) {
    SharingPeople q{};
    std::strncpy(q.name_, one.name.c_str(), sizeof(q.name_) - 1);
    q.count_ = static_cast<uint8_t>(std::min(people.size(), kSharingMostPeople));
    for (size_t i = 0; i < q.count_; ++i) std::strncpy(q.logins_[i], people[i].c_str(), sizeof(q.logins_[i]) - 1);
    busy_ = one.name;
    says_.clear();
    call(kService, SharingOpcode::SetPeople, q, [this](const XBusMessage& m) {
        const int32_t r = as<SharingResult>(m).result_;
        busy_.clear();
        says_ = r != 0 ? fbx::xkit::tr(why(r)) : "";
        ask();
    });
}

// Who may open it, in words: everyone, you, or you and the chosen by name.
std::string Sharing::who(const One& one) const {
    if (!one.mine) return fbx::xkit::tr(one.guest ? "Anyone with a sharing password, and guests" : "Anyone with a sharing password");
    if (one.people.empty()) return fbx::xkit::tr("Only you");
    std::string names;
    for (size_t i = 0; i < one.people.size(); ++i) {
        std::string n = one.people[i];
        for (const Person& p : others_people_)
            if (p.login == n && !p.name.empty()) n = p.name;
        names += (i ? ", " : "") + n;
    }
    return fbx::xkit::trf("You and {0}", {names});
}

void Sharing::ask(uint32_t index, std::vector<One> got) {
    call(kService, SharingOpcode::List, index, [this, index, got](const XBusMessage& m) mutable {
        const auto e = as<SharingEntry>(m);
        if (e.result_ == 0 && index < 64) {
            got.push_back({str(e.name_), str(e.path_), e.writable_ != 0, e.mine_ != 0, {}});
            if (got.size() < e.total_) { ask(index + 1, std::move(got)); return; }
        }
        known_ = true;
        others_ = e.others_ != 0;
        askPeople(0, std::move(got));
    });
}

void Sharing::change(const One& one, bool stop) {
    SharingFolder f{};
    std::strncpy(f.name_, one.name.c_str(), sizeof(f.name_) - 1);
    std::strncpy(f.path_, one.path.c_str(), sizeof(f.path_) - 1);
    f.writable_ = one.writable ? 1 : 0;
    f.mine_ = one.mine ? 1 : 0;
    f.guest_ = one.guest ? 2 : 1;
    busy_ = one.name;
    says_.clear();
    if (folders_row_) folders_row_->rebuild();
    call(kService, stop ? SharingOpcode::Stop : SharingOpcode::Share, f, [this, one, stop](const XBusMessage& m) {
        const int32_t r = as<SharingResult>(m).result_;
        busy_.clear();
        says_ = r != 0 ? fbx::xkit::tr(why(r))
              : stop  ? fbx::xkit::trf("“{0}” isn't shared any more.", {one.name})
                      : "";
        ask();
    });
}

W Sharing::folders() {
    Widgets in;
    for (const One& s : shared_) {
        auto t = std::make_shared<ListTileWidget>();
        t->setTitle(asItIs(s.name, TextRole::Subtitle));
        auto about = asItIs(s.path + " · " + fbx::xkit::tr(s.writable ? "Read and write" : "Read only") + " · " + who(s), TextRole::Body);
        about->setWrap(true);                                    // (a long one isn't cut off by the buttons)
        t->setSubtitle(about);
        // Read only, or read and write: a switch, and the folder stays shared either way.
        auto writable = std::make_shared<SwitchWidget>(s.writable, [this, s](bool on) {
            One changed = s;
            changed.writable = on;
            if (on) changed.guest = false;                       // (never a writable one for guests)
            change(changed, false);
        });
        writable->setAccessibilityLabel(fbx::xkit::trf("What's in {0} can be changed from other computers", {s.name}));
        auto stop = std::make_shared<ButtonWidget>(fbx::xkit::tr(busy_ == s.name ? "Stopping…" : "Stop Sharing"), [this, s] { change(s, true); });
        stop->setPadding(8);
        stop->setEnabled(busy_.empty());
        stop->setAccessibilityLabel(fbx::xkit::trf("Stop sharing {0}", {s.name}));
        // Who may open it: the others of this computer, each to tick (none ticked: you alone).
        auto people = std::make_shared<ButtonWidget>(fbx::xkit::tr(choosing_ == s.name ? "Done" : "Choose People…"), [this, s] {
            choosing_ = choosing_ == s.name ? "" : s.name;
            if (folders_row_) folders_row_->rebuild();
        });
        people->setPadding(8);
        people->setEnabled(busy_.empty() && !others_people_.empty());
        people->setAccessibilityLabel(fbx::xkit::trf("Choose who can open {0}", {s.name}));
        // Guests too: only for a read-only folder that's everyone's (off unless switched on).
        // The switches go on a line of their own under the name, each with its words: bare ones
        // side by side would say nothing, and with words they don't fit beside the buttons.
        Widgets switches{writable, words("Can be changed from other computers")};
        if (!s.writable && !s.mine) {
            auto guests = std::make_shared<SwitchWidget>(s.guest, [this, s](bool on) {
                One changed = s;
                changed.guest = on;
                change(changed, false);
            });
            guests->setAccessibilityLabel(fbx::xkit::trf("Guests can open {0}, without a password", {s.name}));
            switches.push_back(guests);
            switches.push_back(words("Guests can open it, without a password"));
        }
        t->setTrailing(line({people, stop}));
        t->setKey(s.name);
        in.push_back(t);
        auto toggles = line(std::move(switches), 12);
        toggles->setMargin(0, 32, 8, 16);
        in.push_back(toggles);
        if (choosing_ == s.name) {
            Widgets ticks;
            ticks.push_back(words("Besides you, these can open it from another computer with their own sharing password. With none ticked, only you can."));
            for (const Person& p : others_people_) {
                const bool on = std::find(s.people.begin(), s.people.end(), p.login) != s.people.end();
                const bool room = on || s.people.size() < kSharingMostPeople;
                auto box = std::make_shared<CheckboxWidget>(on, [this, s, login = p.login](bool now) {
                    std::vector<std::string> chosen = s.people;
                    std::erase(chosen, login);
                    if (now) chosen.push_back(login);
                    choose(s, std::move(chosen));
                });
                box->setEnabled(busy_.empty() && room);
                const std::string label = p.name.empty() ? p.login : p.name + " (" + p.login + ")";
                box->setAccessibilityLabel(label);
                ticks.push_back(line({box, asItIs(label, TextRole::Body)}));
            }
            auto list = column(std::move(ticks), 8);
            list->setMargin(4, 32, 12, 16);
            in.push_back(list);
        }
    }
    if (in.empty())
        in.push_back(tile(!known_ ? "—" : others_ ? "Someone else's folders are shared" : "No folders are shared",
                          !known_ ? "" : others_ ? "Only one person's folders can be shared at a time."
                                                 : "In Files, right-click a folder of yours and choose Share…"));
    Widgets under;
    if (!says_.empty()) under.push_back(asItIs(says_, TextRole::Body));
    under.push_back(words("Nothing is shared until a folder is: then this computer answers other computers on the network, for those folders only."));
    if (std::any_of(shared_.begin(), shared_.end(), [](const One& o) { return o.guest; }))
        under.push_back(words("Guests sign in without a password and can only read the folders open to them. Windows doesn't allow guests unless it's set to; Macs do."));
    auto box = column(std::move(under), 8);
    box->setMargin(4, 16, 12, 16);
    in.push_back(box);
    return column(std::move(in), 0);
}

}  // namespace settings
