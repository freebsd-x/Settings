#pragma once
// Settings > System > Licences: what FreeBSD-X itself is under, and the licence of every
// package that's installed, each with its text on the page. Only read from the disk
// (share/licenses, share/freebsdx/licenses): no service is asked and nothing is changed.
#include "frame.h"
#include "licence_list.h"

namespace settings {

class Licences {
public:
    [[nodiscard]] Section section();             // "licences"

private:
    void show();                                 // the list, as typed
    void choose(size_t found);                   // a package: its texts under the list, the first one shown
    // The text in `where`, in place of what was there, with a button for the Text Editor.
    static void showText(FlexColumn& where, int folder, const std::string& root, const std::string& file, const std::string& says, float high);

    int packages_ = -1, own_ = -1, built_ = -1;               // the folders, open since before the sandbox
    std::vector<LicencePart> parts_;
    std::vector<size_t> found_;
    std::shared_ptr<TextInputWidget> field_;
    std::shared_ptr<ListViewWidget> list_;
    std::shared_ptr<FlexColumn> chosen_ = std::make_shared<FlexColumn>();
    std::shared_ptr<FlexColumn> ours_ = std::make_shared<FlexColumn>();
};

}  // namespace settings
