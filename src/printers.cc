#include "printers.h"
#include "shared/icons.h"
#include <algorithm>
#include <cerrno>
#include <cstring>

namespace settings {

using namespace fbx::shared;

namespace {

constexpr uint32_t kMost = 50;

std::shared_ptr<TextWidget> words(const std::string& s) {
    auto t = text(s, textSize(TextRole::Body));
    t->setWrap(true);
    return t;
}
// (A name from the network is shown as it is: never looked up as words of ours.)
std::shared_ptr<TextWidget> asItIs(const std::string& s, TextRole role) { return std::make_shared<TextWidget>(s, textSize(role)); }
std::shared_ptr<ButtonWidget> press(const std::string& label, std::function<void()> go) {
    auto b = std::make_shared<ButtonWidget>(fbx::xkit::tr(label), std::move(go));
    b->setPadding(8);
    return b;
}
std::string joined(const std::vector<std::string>& parts) {
    std::string s;
    for (const auto& p : parts) if (!p.empty()) s += (s.empty() ? "" : " · ") + p;
    return s;
}
W row(const std::string& name, const std::string& about, W at_right) {
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(asItIs(name, TextRole::Subtitle)).setSubtitle(asItIs(about, TextRole::Body));
    if (at_right) t->setTrailing(std::move(at_right));
    return t;
}

}  // namespace

Page Printers::page() {
    mine_row_ = std::make_shared<Part>([this] { return mine(); });
    more_row_ = std::make_shared<Part>([this] { return more(); });
    return {"printers", ICON_PRINTER, "Printers", {{"Your Printers", {{"", mine_row_}}}, {"Add a Printer", {{"addprinter", more_row_}}}}};
}

W Printers::mine() {
    Widgets in;
    for (size_t i = 0; i < mine_.size(); ++i) {
        const auto& p = mine_[i];
        const std::string name = str(p.description_).empty() ? str(p.name_) : str(p.description_);
        const uint32_t problem = i < problems_.size() ? problems_[i] : 0;
        const std::string how = problem != 0 ? tr(printerProblemWords(problem)) : tr(p.state_ == 1 ? "Printing" : p.state_ == 2 ? "Stopped" : "Ready");
        auto gone = press(removing_ == str(p.name_) ? "Removing…" : "Remove", [this, n = str(p.name_), name] { remove(n, name); });
        gone->setEnabled(removing_.empty());
        gone->setAccessibilityLabel(fbx::xkit::trf("Remove {0}", {name}));
        auto one = row(name, joined({str(p.location_), how, p.is_default_ ? tr("Used unless you choose another") : ""}), gone);
        one->setKey(str(p.name_));
        in.push_back(one);
    }
    if (in.empty()) in.push_back(tile(known_ ? "No printers yet" : "—", known_ ? "Save as PDF is always there when you print." : ""));
    if (!mine_says_.empty()) {
        auto t = asItIs(mine_says_, TextRole::Body);
        t->setWrap(true);
        auto box = column({t}, 0);
        box->setMargin(4, 16, 12, 16);
        in.push_back(box);
    }
    return column(std::move(in), 0);
}

W Printers::more() {
    auto go = press(looking_ ? "Looking…" : looked_ ? "Look Again" : "Look for Printers", [this] { look(); });
    go->setEnabled(!looking_ && adding_ == 0);
    Widgets in{tile("Printers on this network", "Those that need no driver: most sold since about 2015 (AirPrint, IPP Everywhere). Turn the printer on first.", go)};
    for (const auto& p : found_) {
        const bool added = std::ranges::find(added_, p.id_) != added_.end();
        W right;
        if (added) right = text("Added", textSize(TextRole::Body));
        else {
            auto b = press(adding_ == p.id_ ? "Adding…" : "Add", [this, p] { add(p); });
            b->setEnabled(adding_ == 0 && !looking_);
            b->setAccessibilityLabel(fbx::xkit::trf("Add {0}", {str(p.name_)}));
            right = b;
        }
        const std::string model = str(p.model_) == str(p.name_) ? "" : str(p.model_);
        auto one = row(str(p.name_), joined({model, str(p.place_), tr(p.color_ ? "Colour" : "Black and white"), p.two_sided_ ? tr("Both sides") : "", str(p.address_)}), right);
        one->setKey(std::to_string(p.id_));
        in.push_back(one);
    }
    Widgets under;
    if (looked_ && !looking_ && found_.empty()) under.push_back(words("No printer answered. Is it on, and on the same network as this computer?"));
    if (!says_.empty()) {
        auto t = asItIs(says_, TextRole::Body);
        t->setWrap(true);
        under.push_back(t);
    }
    // One the look doesn't find (on another part of the network, or quiet): by its address.
    auto field = std::make_shared<TextInputWidget>();
    boxed(*field);
    field->setText(address_);
    field->setPlaceholder(fbx::xkit::tr("192.168.0.9"));
    field->setAccessibilityLabel(fbx::xkit::tr("The printer's address"));
    field->setFixedSize(180, 34);
    field->setOnChanged([this](const std::string& t) { address_ = t; });
    field->setOnSubmit([this](const std::string&) { addAddress(); });
    auto by = press(by_address_ ? "Adding…" : "Add", [this] { addAddress(); });
    by->setEnabled(adding_ == 0 && !looking_ && !by_address_);
    by->setAccessibilityLabel(fbx::xkit::tr("Add the printer at this address"));
    auto pair = line({field, by});
    in.push_back(tile("By its address", "A printer the look doesn't find: its IP address, from its own screen or settings page.", pair));
    under.push_back(words("Everyone who uses this computer can print to a printer you add. Only an administrator can add or remove one."));
    if (!under.empty()) {
        auto box = column(std::move(under), 8);
        box->setMargin(4, 16, 12, 16);
        in.push_back(box);
    }
    return column(std::move(in), 0);
}

void Printers::start() { ask(); }

void Printers::ask(uint32_t page, std::vector<PrinterInfo> got, std::vector<uint32_t> problems) {
    call("Print", PrintSpoolerOpcode::ListPrinters, page, [this, page, got = std::move(got), problems = std::move(problems)](const XBusMessage& m) mutable {
        const auto p = as<PrinterListPage>(m);
        if (p.count_ && p.page_ == page) { got.push_back(p.printer_); problems.push_back(p.problem_); }
        if (p.count_ && page + 1 < std::min(p.total_, kMost)) return ask(page + 1, std::move(got), std::move(problems));
        known_ = true;
        running_ = p.running_ != 0;
        problems_ = std::move(problems);
        mine_ = std::move(got);
        mine_row_->rebuild();
        more_row_->rebuild();
    });
}

void Printers::look() {
    if (looking_ || adding_) return;
    looking_ = true;
    says_.clear();
    more_row_->rebuild();
    every<FoundPrinterPage>("Print", PrintSpoolerOpcode::Find, [this](std::vector<FoundPrinterPage> all) {
        looking_ = false;
        looked_ = true;
        found_ = std::move(all);
        added_.clear();
        more_row_->rebuild();
    }, kMost);
}

void Printers::add(const FoundPrinterPage& p) {
    if (looking_ || adding_) return;
    adding_ = p.id_;
    says_ = fbx::xkit::trf("Asking {0} what it can do. This can take a minute if it's asleep…", {str(p.name_)});
    more_row_->rebuild();
    call("Print", PrintSpoolerOpcode::Add, p.id_, [this, p](const XBusMessage& m) {
        const auto r = as<AddedPrinter>(m);
        adding_ = 0;
        if (r.result_ == 0) {
            added_.push_back(p.id_);
            says_ = fbx::xkit::trf("{0} is added: choose it when you print.", {str(p.name_)});
            ask();
        } else {
            says_ = tr(r.result_ == -ENEEDAUTH      ? "Only an administrator can add a printer."
                     : r.result_ == -EHOSTUNREACH   ? "The printer didn't answer, or can't print without a driver. Nothing was added."
                     : r.result_ == -ESTALE         ? "That was found a while ago. Look again."
                     : r.result_ == -ENOSPC         ? "This computer has as many printers as it can keep."
                                                    : "The printer couldn't be added.");
        }
        more_row_->rebuild();
    });
}

void Printers::remove(const std::string& name, const std::string& shown) {
    if (!removing_.empty()) return;
    removing_ = name;
    mine_says_.clear();
    mine_row_->rebuild();
    PrinterName n{};
    std::strncpy(n.name_, name.c_str(), sizeof(n.name_) - 1);
    call("Print", PrintSpoolerOpcode::Remove, n, [this, shown](const XBusMessage& m) {
        const auto r = as<AddedPrinter>(m);
        removing_.clear();
        mine_says_ = r.result_ == 0           ? fbx::xkit::trf("{0} is removed.", {shown})
                   : r.result_ == -ENEEDAUTH  ? tr("Only an administrator can remove a printer.")
                   : r.result_ == -ENOENT     ? tr("It had been removed already.")
                                              : tr("The printer couldn't be removed.");
        ask();
    });
}

void Printers::addAddress() {
    if (looking_ || adding_ || by_address_) return;
    std::string a = address_;
    std::erase_if(a, [](unsigned char c) { return c == ' ' || c == '\t'; });
    if (a.empty()) return;
    by_address_ = true;
    says_ = fbx::xkit::trf("Asking the printer at {0} what it can do. This can take a minute if it's asleep…", {a});
    more_row_->rebuild();
    PrinterAddress pa{};
    std::strncpy(pa.address_, a.c_str(), sizeof(pa.address_) - 1);
    call("Print", PrintSpoolerOpcode::AddAddress, pa, [this, a](const XBusMessage& m) {
        const auto r = as<AddedPrinter>(m);
        by_address_ = false;
        if (r.result_ == 0) {
            says_ = fbx::xkit::trf("{0} is added: choose it when you print.", {str(r.name_)});
            address_.clear();
            ask();
        } else {
            says_ = r.result_ == -EEXIST     ? fbx::xkit::trf("{0} is one of this computer's printers already.", {str(r.name_)})
                  : tr(r.result_ == -EINVAL       ? "That isn't an address: four numbers with dots, as 192.168.0.9."
                     : r.result_ == -ENEEDAUTH    ? "Only an administrator can add a printer."
                     : r.result_ == -EHOSTUNREACH ? "The printer didn't answer, or can't print without a driver. Nothing was added."
                     : r.result_ == -ENOSPC       ? "This computer has as many printers as it can keep."
                                                  : "The printer couldn't be added.");
        }
        more_row_->rebuild();
    });
}

}  // namespace settings
