#pragma once
// Settings > Sharing: the folders of this computer that other computers can open (SMB), each
// with its name on the network and whether others may change it; any can stop being shared.
// A folder is shared from Files (Share… on it); only an administrator may share.
#include "part.h"
#include "shared/protocol/security.h"

namespace settings {

class Sharing {
public:
    [[nodiscard]] Page page();                   // "sharing": "sharedfolders", "sharinghow"
    void start();                                // there's a connection

private:
    struct One { std::string name, path; bool writable = false, mine = false; };
    [[nodiscard]] W folders();
    void ask(uint32_t index = 0, std::vector<One> got = {});
    void change(const One& one, bool stop);

    bool known_ = false, others_ = false;
    std::vector<One> shared_;
    std::string busy_, says_;                    // the one being changed; how that went
    std::shared_ptr<Part> folders_row_;
};

}  // namespace settings
