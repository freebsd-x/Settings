#pragma once
// Settings > System > Licences: what FreeBSD-X itself is under, and the licence of every
// package that's installed, each with its text to read. Only read from the disk
// (share/licenses, share/freebsdx/licenses): no service is asked and nothing is changed.
#include "frame.h"
#include "licence_list.h"

namespace settings {

class Licences {
public:
    [[nodiscard]] Section section();             // "licences"

private:
    void show();                                 // the list, as typed
    void choose(size_t found);                   // a package: its texts' buttons under the list

    std::vector<LicencePart> parts_;
    std::vector<size_t> found_;
    std::shared_ptr<TextInputWidget> field_;
    std::shared_ptr<ListViewWidget> list_;
    std::shared_ptr<FlexColumn> chosen_ = std::make_shared<FlexColumn>();
};

}  // namespace settings
