#pragma once
// Settings > Apps > App Signing: whether only signed packages may be installed, and the keys
// that are trusted (the PackageSigning service's).
#include "part.h"
#include "shared/protocol.h"

namespace settings {

class Signing {
public:
    [[nodiscard]] Section section();             // "signing"
    void start();                                // there's a connection
    void heard(const XBusMessage& m);            // a key or the rule changed

private:
    void ask();
    void keysFrom(uint32_t page, uint32_t asked);
    W keys();
    void add();
    void remove(const fbx::shared::PkgKeyEntry& k);

    std::shared_ptr<SwitchWidget> only_;
    std::shared_ptr<Part> list_;
    std::vector<fbx::shared::PkgKeyEntry> keys_, coming_;
    bool known_ = false;
    uint32_t asked_ = 0;                         // an answer to an older question is dropped
};

}  // namespace settings
