#pragma once
// Accounts (#37): your picture, your name and your password; an administrator also adds
// and removes people. Each change goes through the desktop to the root broker; what's
// shown is what it says afterwards, and why when it wasn't done.
#include "frame.h"
#include "shared/protocol.h"

namespace settings {

class Accounts {
public:
    [[nodiscard]] Page page();                // "accounts": "picture", "name", "password", "diskpassword", "people"
    void start(Frame& frame);                 // there's a connection
    void heard(const XBusMessage& m);

    // Where the built-in pictures are (share/freebsdx/faces), or "" if nowhere.
    static std::string facesFolder();

private:
    void load();
    void showMe(const fbx::shared::AccountPerson& me);
    void loadPeople(uint32_t page = 0);
    void choose(const std::string& path);     // "" : none
    void changePassword();
    void addPerson();
    void changeDiskPassword();
    void setSharingPassword(bool remove);
    void showPin(bool has);
    void setPin(bool remove);
    void showSharing(bool has);
    void removePerson(const std::string& login, const std::string& name);
    [[nodiscard]] W pictureOf(const std::string& path, const std::string& name, float size) const;
    static std::string why(int32_t result);

    Frame* frame_ = nullptr;
    fbx::shared::AccountPerson me_{};
    std::vector<fbx::shared::AccountPerson> people_, coming_;
    uint32_t people_asked_ = 0;                  // the last list asked for: only its answers count
    uint32_t chooser_ = 0;                    // the file chooser's request, ours

    std::shared_ptr<FlexRow> me_row_;
    std::shared_ptr<FlexColumn> people_rows_, add_form_;
    std::shared_ptr<TextWidget> me_name_, me_kind_, picture_says_, name_says_, password_says_, people_says_, add_says_, disk_says_, sharing_says_, sharing_state_, pin_says_, pin_state_;
    std::shared_ptr<TextInputWidget> name_, current_, next_, again_, new_login_, new_name_, new_password_, new_again_, disk_current_, disk_next_, disk_again_,
        sharing_current_, sharing_next_, sharing_again_, pin_current_, pin_next_, pin_again_;
    std::shared_ptr<SwitchWidget> new_admin_;
    std::shared_ptr<ButtonWidget> change_password_, add_, change_disk_, set_sharing_, remove_sharing_, set_pin_, remove_pin_;
};

}  // namespace settings
