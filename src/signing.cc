#include "signing.h"
#include "xkit/application.h"
#include "xkit/dialog.h"
#include "xkit/file_dialog.h"

namespace settings {

using namespace fbx::shared;
using fbx::xkit::tr;
using fbx::xkit::trf;

static const char* const kService = "PackageSigning";

static std::shared_ptr<ButtonWidget> button(const std::string& what, std::function<void()> go, const std::string& says) {
    auto b = std::make_shared<ButtonWidget>(tr(what), std::move(go));
    b->setPadding(8);
    b->setAccessibilityLabel(says);
    return b;
}
static std::string nameOf(const PkgKeyEntry& k) { return str(k.name_).empty() ? str(k.fingerprint_) : str(k.name_); }

Section Signing::section() {
    only_ = std::make_shared<SwitchWidget>(false, [this](bool on) {
        PkgSigningPolicy p{};
        p.require_signed_ = on ? 1u : 0u;
        p.allow_unknown_ = on ? 0u : 1u;
        call(kService, PackageSigningOpcode::SetPolicy, p, [this, on](const XBusMessage& m) {
            const auto r = as<PkgSigningStatusResponse>(m);
            if (r.success_) return;
            only_->setValue(!on);                // (not kept: it's as it was)
            Dialog::alert(tr("That wasn't changed"), tr(str(r.message_)));
        });
    });
    list_ = std::make_shared<Part>([this] { return keys(); });
    return {"App Signing", {{"signing", tile("Require signed packages", "Apps are installed only if they're signed with a key you trust", only_)},
                            {"signingkeys", list_}}};
}

W Signing::keys() {
    Widgets rows{tile("Trusted Keys", !known_ ? "One moment…" : keys_.empty() ? "None yet. Whoever makes an app gives out their key as a file." : "",
                      button("Add a key…", [this] { add(); }, tr("Add a key to trust")))};
    for (const auto& k : keys_)
        rows.push_back(tile(nameOf(k), std::string(str(k.type_) == "ms" ? "minisign" : "GPG") + " · " + str(k.fingerprint_),
                            button("Remove", [this, k] { remove(k); }, trf("Remove {0}", {nameOf(k)}))));
    return column(std::move(rows), 0);
}

void Signing::start() { ask(); }

void Signing::heard(const XBusMessage& m) {
    if (is(m, kService, PackageSigningOpcode::SigningChanged)) ask();
}

void Signing::ask() {
    call(kService, PackageSigningOpcode::GetPolicy, 0u, [this](const XBusMessage& m) { only_->setValue(as<PkgSigningPolicy>(m).require_signed_ != 0); });
    coming_.clear();
    keysFrom(0, ++asked_);
}

void Signing::keysFrom(uint32_t page, uint32_t asked) {
    PkgKeyPageRequest q{};
    q.page_ = page;
    call(kService, PackageSigningOpcode::ListKeys, q, [this, page, asked](const XBusMessage& m) {
        if (asked != asked_) return;
        const auto p = as<PkgKeyListPage>(m);
        for (uint32_t i = 0; i < p.count_ && i < std::size(p.entries_); ++i) coming_.push_back(p.entries_[i]);
        if (p.has_more_ && page < 100) return keysFrom(page + 1, asked);
        keys_ = coming_;
        known_ = true;
        list_->rebuild();
        XApplication::requestFrame();
    });
}

void Signing::add() {
    if (!g_bus) return;
    XFileDialog::pickToOpen(*g_bus, tr("Choose a key (.pub or .asc)"), "", [this](XFileDialog::Picked p) {
        if (p.path.empty()) return;
        PkgKeyImportRequest r{};
        if (p.path.size() >= sizeof(r.path_)) {
            Dialog::alert(tr("The key wasn't added"), tr("The path is too long. Move the file to a folder nearer the top."));
            return;
        }
        put(r.path_, p.path);
        call(kService, PackageSigningOpcode::ImportKey, r, [this](const XBusMessage& m) {
            const auto r = as<PkgSigningStatusResponse>(m);
            if (r.success_) ask();
            else Dialog::alert(tr("The key wasn't added"), tr("That file isn't a key: a .pub of minisign's, or an .asc of GPG's."));
        });
    });
}

void Signing::remove(const PkgKeyEntry& k) {
    Dialog::confirm("Remove this key?", trf("{0}: apps signed with it aren't trusted any more. To trust them again, add the key again.", {nameOf(k)}), "Remove", [this, k] {
        PkgKeyIdRequest r{};
        put(r.fingerprint_, str(k.fingerprint_));
        call(kService, PackageSigningOpcode::RemoveKey, r, [this](const XBusMessage& m) {
            if (!as<PkgSigningStatusResponse>(m).success_) Dialog::alert(tr("The key wasn't removed"), tr("Try again."));
            ask();
        });
    });
}

}  // namespace settings
