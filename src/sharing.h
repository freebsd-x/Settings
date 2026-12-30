#pragma once
// Settings > Sharing: the folders of this computer that other computers can open (SMB), each
// with its name on the network and whether others may change it; any can stop being shared.
// A folder is shared from Files (Share… on it); only an administrator may share. Who may open
// it: everyone with a sharing password (and guests too, for a read-only one, if switched on),
// its owner alone, or its owner and people chosen here.
#include "part.h"
#include "shared/protocol/security.h"

namespace settings {

class Sharing {
public:
    [[nodiscard]] Page page();                   // "sharing": "sharedfolders", "sharinghow"
    void start();                                // there's a connection

private:
    struct One { std::string name, path; bool writable = false, mine = false; std::vector<std::string> people; bool guest = false; };
    struct Person { std::string login, name; };   // another of this computer's, to choose
    [[nodiscard]] W folders();
    void ask(uint32_t index = 0, std::vector<One> got = {});
    void change(const One& one, bool stop);
    void askPeople(size_t at, std::vector<One> got);   // each folder's chosen, in turn
    void loadOthers(uint32_t page = 0, std::vector<Person> got = {});
    void choose(const One& one, std::vector<std::string> people);
    [[nodiscard]] std::string who(const One& one) const;

    bool known_ = false, others_ = false;
    std::vector<One> shared_;
    std::string busy_, says_;                    // the one being changed; how that went
    std::string choosing_;                       // the folder whose people are shown to tick
    std::vector<Person> others_people_;
    std::shared_ptr<Part> folders_row_;
};

}  // namespace settings
