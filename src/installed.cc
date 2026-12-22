#include "installed.h"
#include "xkit/application.h"
#include "xkit/dialog.h"
#include "xkit/translator.h"
#include <format>

namespace settings {

using namespace fbx::shared;
using fbx::xkit::tr;
using fbx::xkit::trf;

namespace {

std::shared_ptr<ButtonWidget> button(const std::string& what, std::function<void()> go, const std::string& says) {
    auto b = std::make_shared<ButtonWidget>(tr(what), std::move(go));
    b->setPadding(8);
    b->setAccessibilityLabel(says);
    return b;
}
// Which one it is: its identifier, or (one that can't be used) its folder's name.
std::string whose(const AppEntry& e) { return str(e.identifier_).empty() ? "folder:" + str(e.folder_) : str(e.identifier_); }

}  // namespace

std::string Installed::bytes(uint64_t n) {
    const char* unit[] = {"B", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(n);
    int u = 0;
    while (v >= 1000 && u < 4) { v /= 1000; ++u; }
    return std::format("{:.{}f} {}", v, u >= 2 && v < 100 ? 1 : 0, unit[u]);
}

Section Installed::section() {
    rows_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    rows_->addChild(tile("One moment…", ""));
    return {"Installed Apps", {{"installed", rows_}}};
}

void Installed::start(Frame& frame) {
    frame_ = &frame;
    ask();
}

void Installed::heard(const XBusMessage& m) {
    // An install or an uninstall done (by Settings, the App Manager or xpkg): asked again.
    if (!is(m, "AppManager", AppManagerOpcode::InstallProgress)) return;
    if (as<AppInstallProgress>(m).status_ != 0) ask();
}

void Installed::ask() { askFrom(0, ++asked_); }

void Installed::askFrom(uint32_t page, uint32_t asked) {
    if (page == 0) coming_.clear();
    call("AppManager", AppManagerOpcode::ListAll, page, [this, page, asked](const XBusMessage& m) {
        if (asked != asked_) return;
        const auto e = as<AppEntry>(m);
        if (e.total_ > 0 && e.page_ == page) coming_.push_back(e);
        if (e.has_more_ && page < 500) return askFrom(page + 1, asked);
        apps_ = coming_;
        show();
    });
}

void Installed::show() {
    rows_->clearChildren();
    if (apps_.empty()) rows_->addChild(tile("No apps were found.", ""));
    for (size_t i = 0; i < apps_.size(); ++i) {
        const AppEntry& e = apps_[i];
        const auto kind = static_cast<AppKind>(e.kind_);
        const uint64_t kept = e.data_bytes_ + e.cache_bytes_ + e.settings_bytes_;
        std::string what = kind == AppKind::Broken ? trf("Can't be used: {0}", {tr(str(e.problem_))})
                         : trf(kind == AppKind::System ? "Built-in · {0}" : "Installed by you · {0}", {bytes(kept)});
        if (e.running_) what += " · " + tr("Open");
        const bool open = open_ == whose(e);
        if (i) rows_->addChild(std::make_shared<DividerWidget>(0.5f));
        rows_->addChild(tile(str(e.name_), what,
                             button(open ? "Close" : kind == AppKind::Broken ? "Remove" : "Manage", [this, i] { this->open(i); },
                                    trf(open ? "Close {0}" : "Manage {0}", {str(e.name_)}))));
        if (!open) continue;
        // Under it: what it keeps, and what can be done with it.
        auto acts = line({});
        acts->setPadding(8);
        if (kind != AppKind::Broken) {
            acts->addChild(button("Open data folder", [id = str(e.identifier_)] {
                AppIdentifierRequest r{};
                put(r.identifier_, id);
                call("AppManager", AppManagerOpcode::OpenData, r);
            }, trf("Open the data folder of {0}", {str(e.name_)})));
            acts->addChild(button("Reset", [this, e] { reset(e); }, trf("Reset {0}", {str(e.name_)})));
            acts->addChild(button("Permissions", [this] { if (frame_) frame_->open("permissions"); },
                                  trf("Permissions of {0}", {str(e.name_)})));
        }
        if (kind != AppKind::System)
            acts->addChild(button(kind == AppKind::Broken ? "Remove" : "Uninstall", [this, e] { uninstall(e); },
                                  trf("Uninstall {0}", {str(e.name_)})));
        auto sizes = text(kind == AppKind::Broken ? str(e.problem_)
                          : trf("Data {0} · Cache {1} · Settings {2}", {bytes(e.data_bytes_), bytes(e.cache_bytes_), bytes(e.settings_bytes_)}), 12.0f);
        auto under = column({sizes, acts}, 4);
        under->setPadding(8);
        rows_->addChild(under);
    }
    XApplication::requestFrame();
}

void Installed::open(size_t i) {
    if (i >= apps_.size()) return;
    const AppEntry& e = apps_[i];
    if (static_cast<AppKind>(e.kind_) == AppKind::Broken && open_ != whose(e)) {
        open_ = whose(e);
        show();
        return uninstall(e);                       // (there's nothing else to do with it)
    }
    open_ = open_ == whose(e) ? "" : whose(e);
    show();
}

void Installed::reset(const AppEntry& e) {
    const std::string name = str(e.name_), id = str(e.identifier_);
    Dialog::confirm(trf("Reset {0}?", {name}),
                    tr("What it keeps is deleted: its data, its cache and its settings. If it's open, it closes. It starts as new."),
                    tr("Reset"), [this, id, name] {
        AppIdentifierRequest r{};
        put(r.identifier_, id);
        call("AppManager", AppManagerOpcode::Reset, r, [this, name](const XBusMessage& m) {
            if (as<AppDone>(m).result_ != 0) Dialog::alert(trf("{0} wasn't reset", {name}), tr("It may have been uninstalled. Try again."));
            ask();
        });
    });
}

void Installed::uninstall(const AppEntry& e) {
    const std::string name = str(e.name_);
    AppUninstallRequest r{};
    put(r.identifier_, str(e.identifier_));
    put(r.folder_, str(e.identifier_).empty() ? str(e.folder_) : "");
    const auto go = [this, r](bool data) {
        AppUninstallRequest with = r;
        with.delete_data_ = data ? 1 : 0;
        open_.clear();
        call("AppManager", AppManagerOpcode::Uninstall, with);   // (done: InstallProgress, then it's asked again)
    };
    if (static_cast<AppKind>(e.kind_) == AppKind::Broken) {
        Dialog::confirm(trf("Remove {0}?", {name}), tr("It can't be used, and its folder is deleted."), tr("Remove"), [go] { go(false); },
                        [this] { open_.clear(); show(); });
        return;
    }
    Dialog::show(trf("Uninstall {0}?", {name}),
                 tr("If you keep its data, it's there again if you install it again."),
                 {{tr("Uninstall, delete its data"), [go] { go(true); }, true},
                  {tr("Uninstall, keep its data"), [go] { go(false); }},
                  {tr("Cancel"), nullptr}});
}

}  // namespace settings
