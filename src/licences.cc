#include "licences.h"
#include "shared/protocol.h"
#include "xkit/application.h"
#include "xkit/translator.h"
#include <filesystem>

namespace settings {

using namespace fbx::shared;
using fbx::xkit::tr;
using fbx::xkit::trf;

namespace {

constexpr const char* kPackages = "/usr/local/share/licenses";
constexpr const char* kOurs = "/usr/local/share/freebsdx/licenses";

bool there(const std::string& path) {
    std::error_code e;
    return std::filesystem::is_regular_file(path, e);
}

// The text, in the Text Editor: it's long, and can be searched there.
void read(const std::string& path) {
    ShellLaunchRequest r{};
    if (path.size() >= sizeof(r.file_path_)) return;
    put(r.app_id_, "com.freebsdx.texteditor");
    put(r.file_path_, path);
    call("Shell", ShellOpcode::LaunchWithFile, r);
}

std::shared_ptr<ButtonWidget> reads(const std::string& label, const std::string& path, const std::string& says) {
    auto b = std::make_shared<ButtonWidget>(label, [path] { read(path); });
    b->setPadding(8);
    b->setAccessibilityLabel(says);
    return b;
}

}  // namespace

Section Licences::section() {
    // Ours. The source is MIT; a finished program takes the licence of what it's built with.
    auto ours = line({});
    const std::string mit = std::string(kOurs) + "/LICENSE", others = std::string(kOurs) + "/third-party.txt";
    if (there(mit)) ours->addChild(reads(tr("FreeBSD-X's licence"), mit, tr("Read FreeBSD-X's licence")));
    if (there(others)) ours->addChild(reads(tr("Parts from others in it"), others, tr("Read about the parts from others in FreeBSD-X")));
    auto words = text("FreeBSD-X's own source code is under the MIT licence. Its programs are built with FFmpeg and Poppler, "
                      "so as finished programs they are under the GNU General Public License, version 3 or later.", textSize(TextRole::Body));
    words->setWrap(true);                        // (a long sentence, in a column: it has the card's width)
    auto about = column({words, ours});

    parts_ = licenceParts(kPackages);
    field_ = std::make_shared<TextInputWidget>();
    boxed(*field_);
    field_->setPlaceholder(tr("Find a part or a licence"));
    field_->setAccessibilityLabel(tr("Find a part or a licence"));
    field_->setFixedSize(380, 36);
    field_->setOnChanged([this](const std::string&) { show(); });
    list_ = std::make_shared<ListViewWidget>();
    list_->setPlain(true);
    list_->setAccessibilityLabel(tr("Installed parts and their licences"));
    list_->setOnOpen([this](size_t i) { choose(i); });
    auto list = std::make_shared<ScrollViewWidget>(list_);
    list->setFixedSize(520, 300);
    chosen_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    show();
    auto count = text(parts_.empty() ? tr("No licence texts were found on this computer.")
                                     : trf("{0} installed parts come with their licence. Choose one to read it.", {std::to_string(parts_.size())}),
                      textSize(TextRole::Body));
    return {"Licences", {{"licences", choice("FreeBSD-X", about)},
                         {"", choice("What's installed with it", parts_.empty() ? column({count}) : column({count, field_, list, chosen_}))}}};
}

void Licences::show() {
    found_ = licencesLike(parts_, field_->text());
    std::vector<ListRow> rows;
    rows.reserve(found_.size());
    for (const size_t i : found_) rows.push_back({.text = parts_[i].name, .detail = parts_[i].licences});
    list_->setRows(std::move(rows));
    chosen_->clearChildren();
    XApplication::requestFrame();
}

void Licences::choose(size_t found) {
    if (found >= found_.size()) return;
    const LicencePart& p = parts_[found_[found]];
    chosen_->clearChildren();
    auto texts = line({});
    for (const std::string& t : p.texts) texts->addChild(reads(t, p.folder + "/" + t, trf("Read the licence {0} of {1}", {t, p.name})));
    chosen_->addChild(tile(p.version.empty() ? p.name : p.name + " " + p.version, "", texts));
    XApplication::requestFrame();
}

}  // namespace settings
