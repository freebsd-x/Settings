#pragma once
// Settings > Printers: those this computer prints to (each can be removed), and a look on the
// network for more, or one added by its address.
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
    void ask(uint32_t page = 0, std::vector<fbx::shared::PrinterInfo> got = {}, std::vector<uint32_t> problems = {});
    void look();
    void add(const fbx::shared::FoundPrinterPage& p);
    void remove(const std::string& name, const std::string& shown);
    void addAddress();

    bool known_ = false, running_ = false, looking_ = false, looked_ = false;
    uint32_t adding_ = 0;                        // the one being added
    std::string says_;                           // how that went
    std::vector<fbx::shared::PrinterInfo> mine_;
    std::vector<uint32_t> problems_;             // each one's PrinterProblem
    std::string removing_, mine_says_;           // the one being removed; how that went
    std::string address_;                        // what's typed in the address field
    bool by_address_ = false;                    // being added by its address
    std::vector<fbx::shared::FoundPrinterPage> found_;
    std::vector<uint32_t> added_;
    std::shared_ptr<Part> mine_row_, more_row_;
};

}  // namespace settings
