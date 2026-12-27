#pragma once
// Settings > Printers: those this computer prints to, and a look on the network for more.
// It looks only when the button's pressed. Which is added is said by its number: the desktop
// keeps what it found, and the administrator's part does no more than add that one.
#include "part.h"
#include "shared/protocol/desktop.h"

namespace settings {

class Printers {
public:
    [[nodiscard]] Page page();                   // "printers": "", "addprinter"
    void start();                                // there's a connection

private:
    [[nodiscard]] W mine();
    [[nodiscard]] W more();
    void ask(uint32_t page = 0, std::vector<fbx::shared::PrinterInfo> got = {});
    void look();
    void add(const fbx::shared::FoundPrinterPage& p);

    bool known_ = false, running_ = false, looking_ = false, looked_ = false;
    uint32_t adding_ = 0;                        // the one being added
    std::string says_;                           // how that went
    std::vector<fbx::shared::PrinterInfo> mine_;
    std::vector<fbx::shared::FoundPrinterPage> found_;
    std::vector<uint32_t> added_;
    std::shared_ptr<Part> mine_row_, more_row_;
};

}  // namespace settings
