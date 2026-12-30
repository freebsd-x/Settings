#pragma once
// Settings > Apps > Installed Apps: every app there is (the system's, the person's, and
// those that can't be used, with why), what each keeps, and for each: its data folder in
// Files, Reset (what it keeps deleted), Uninstall (the person's own; its data kept or
// not), its permissions. And a package installed (AppManager Inspect, then Install). What's shown is what the desktop says (AppManager ListAll).
#include "frame.h"
#include "shared/protocol.h"

namespace settings {

class Installed {
public:
    [[nodiscard]] Section section();             // "installed"
    void start(Frame& frame);                    // there's a connection
    void heard(const XBusMessage& m);            // an app was installed or uninstalled
    // A package opened (Files, a download, "Choose a file…"): what it is and who signed it is
    // shown, and it's installed if that's said yes to.
    void package(const std::string& path);
    [[nodiscard]] static bool isPackage(const std::string& what) { return what.starts_with('/') && what.ends_with(".xpkg"); }

    [[nodiscard]] static std::string inWords(const std::string& s);
    // "1.2 MB" (in the desktop's language's way of writing it).
    [[nodiscard]] static std::string bytes(uint64_t n);

private:
    void ask();
    void askFrom(uint32_t page, uint32_t asked);
    void show();
    void open(size_t i);                         // its row's buttons, under it
    void reset(const fbx::shared::AppEntry& e);
    void uninstall(const fbx::shared::AppEntry& e);
    void question(const std::string& path, const fbx::shared::AppPackageInfo& p);
    void say(const std::string& what);           // of an install, under "Install an App"

    Frame* frame_ = nullptr;
    std::shared_ptr<FlexColumn> rows_ = std::make_shared<FlexColumn>();
    std::vector<fbx::shared::AppEntry> apps_, coming_;
    std::string open_;                           // whose buttons are shown (identifier, or folder)
    uint32_t asked_ = 0;                         // an answer to an older question is dropped
    uint32_t looking_ = 0;                       // the package asked about last
    bool installing_ = false;
    std::shared_ptr<TextWidget> says_;
    std::shared_ptr<ButtonWidget> choose_;
};

}  // namespace settings
