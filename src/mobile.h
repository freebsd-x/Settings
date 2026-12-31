#pragma once
// Settings > Network > Mobile Network: the modem there is (a USB dongle, a phone sharing its
// connection over USB, a built-in one), its SIM, network and signal, and going online through
// it (com.freebsdx.Modem, ROADMAP "Mobile internet"). The SIM's PIN is asked for when the SIM
// wants it and passed on, never kept. The access point (APN) and roaming are kept in the
// person's settings (modem.apn, modem.user, modem.roaming); an APN's password isn't kept.
#include "part.h"
#include "shared/protocol/network.h"

namespace settings {

class Mobile {
public:
    [[nodiscard]] Section section();             // "mobile", "mobileapn"
    void start();                                // there's a connection
    void heard(const XBusMessage& m);            // ModemChanged

private:
    [[nodiscard]] W now();                       // the modem, its SIM, and Connect
    [[nodiscard]] W access();                    // the APN and roaming (an MBIM modem's)
    void ask();
    void show(const fbx::shared::ModemStatus& st);
    void unlock(const std::string& pin);
    void connect(bool on);

    fbx::shared::ModemStatus st_{};
    bool known_ = false;
    std::string busy_;                           // what's being done ("unlock", "connect", "disconnect")
    std::string says_;                           // how the last request went
    std::string apn_, user_;
    bool roaming_ = false;
    std::shared_ptr<TextInputWidget> pin_, apn_field_, user_field_, password_field_;
    std::shared_ptr<Part> now_row_, access_row_;
};

}  // namespace settings
