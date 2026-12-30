#include "sharing.h"
#include "shared/icons.h"
#include <cerrno>
#include <cstring>
#include <unistd.h>

namespace settings {

using namespace fbx::shared;

namespace {

constexpr const char* kService = "Sharing";            // (call() puts com.freebsdx. before it)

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

void Sharing::start() { ask(); }

void Sharing::ask(uint32_t index, std::vector<One> got) {
    call(kService, SharingOpcode::List, index, [this, index, got](const XBusMessage& m) mutable {
        const auto e = as<SharingEntry>(m);
        if (e.result_ == 0 && index < 64) {
            got.push_back({str(e.name_), str(e.path_), e.writable_ != 0, e.mine_ != 0});
            if (got.size() < e.total_) { ask(index + 1, std::move(got)); return; }
        }
        known_ = true;
        others_ = e.others_ != 0;
        shared_ = std::move(got);
        if (folders_row_) folders_row_->rebuild();
    });
}

void Sharing::change(const One& one, bool stop) {
    SharingFolder f{};
    std::strncpy(f.name_, one.name.c_str(), sizeof(f.name_) - 1);
    std::strncpy(f.path_, one.path.c_str(), sizeof(f.path_) - 1);
    f.writable_ = one.writable ? 1 : 0;
    f.mine_ = one.mine ? 1 : 0;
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
        t->setSubtitle(asItIs(s.path + " · " + fbx::xkit::tr(s.writable ? "Read and write" : "Read only") + " · " +
                              fbx::xkit::tr(s.mine ? "Only you" : "Anyone with a sharing password"), TextRole::Body));
        // Read only, or read and write: a switch, and the folder stays shared either way.
        auto writable = std::make_shared<SwitchWidget>(s.writable, [this, s](bool on) {
            One changed = s;
            changed.writable = on;
            change(changed, false);
        });
        writable->setAccessibilityLabel(fbx::xkit::trf("What's in {0} can be changed from other computers", {s.name}));
        auto stop = std::make_shared<ButtonWidget>(fbx::xkit::tr(busy_ == s.name ? "Stopping…" : "Stop Sharing"), [this, s] { change(s, true); });
        stop->setPadding(8);
        stop->setEnabled(busy_.empty());
        stop->setAccessibilityLabel(fbx::xkit::trf("Stop sharing {0}", {s.name}));
        t->setTrailing(line({writable, stop}));
        t->setKey(s.name);
        in.push_back(t);
    }
    if (in.empty())
        in.push_back(tile(!known_ ? "—" : others_ ? "Someone else's folders are shared" : "No folders are shared",
                          !known_ ? "" : others_ ? "Only one person's folders can be shared at a time."
                                                 : "In Files, right-click a folder of yours and choose Share…"));
    Widgets under;
    if (!says_.empty()) under.push_back(asItIs(says_, TextRole::Body));
    under.push_back(words("Nothing is shared until a folder is: then this computer answers other computers on the network, for those folders only."));
    auto box = column(std::move(under), 8);
    box->setMargin(4, 16, 12, 16);
    in.push_back(box);
    return column(std::move(in), 0);
}

}  // namespace settings
