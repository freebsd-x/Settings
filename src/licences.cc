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
constexpr const char* kBuilt = "/usr/local/lib/freebsdx";         // others' programs, built for FreeBSD-X
constexpr const char* kFfmpeg = "/usr/local/lib/freebsdx/ffmpeg/licence";

bool there(const std::string& path) {
    std::error_code e;
    return std::filesystem::is_regular_file(path, e);
}

// The text in the Text Editor: it can be searched there, and printed.
void edit(const std::string& path) {
    ShellLaunchRequest r{};
    if (path.size() >= sizeof(r.file_path_)) return;
    put(r.app_id_, "com.freebsdx.texteditor");
    put(r.file_path_, path);
    call("Shell", ShellOpcode::LaunchWithFile, r);
}

std::shared_ptr<ButtonWidget> button(const std::string& label, const std::string& says, std::function<void()> does) {
    auto b = std::make_shared<ButtonWidget>(label, std::move(does));
    b->setPadding(8);
    b->setAccessibilityLabel(says);
    return b;
}

}  // namespace

Section Licences::section() {
    // Ours. The source is MIT; a finished program takes the licence of what it's built with.
    auto ours = line({});
    const std::string mit = std::string(kOurs) + "/LICENSE", others = std::string(kOurs) + "/third-party.txt";
    if (own_ < 0) own_ = openLicences(kOurs);
    if (packages_ < 0) packages_ = openLicences(kPackages);
    const auto reads = [this](const std::string& file, const std::string& says) { return [this, file, says] { showText(*ours_, own_, kOurs, file, says, 220); }; };
    if (there(mit)) ours->addChild(button(tr("FreeBSD-X's licence"), tr("Read FreeBSD-X's licence"), reads("LICENSE", tr("FreeBSD-X's licence"))));
    if (there(others)) ours->addChild(button(tr("Parts from others in it"), tr("Read about the parts from others in FreeBSD-X"), reads("third-party.txt", tr("Parts from others in it"))));
    ours_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    // With an FFmpeg of our own (packaging/mkffmpeg.sh) there's nothing under the GPL in it.
    auto words = text(there(std::string(kFfmpeg) + "/COPYING.LGPLv2.1")
                          ? "FreeBSD-X's own source code is under the MIT licence. Its programs use FFmpeg, which is under the GNU Lesser General Public "
                            "License, version 2.1 or later: that, and how it was made, are in /usr/local/lib/freebsdx/ffmpeg/licence."
                          : "FreeBSD-X's own source code is under the MIT licence. Its programs are built with FFmpeg, "
                            "so as finished programs they are under the GNU General Public License, version 3 or later.", textSize(TextRole::Body));
    words->setWrap(true);                        // (a long sentence, in a column: it has the card's width)
    auto about = column({words, ours, ours_});

    parts_ = licenceParts(kPackages);
    if (built_ < 0) built_ = openLicences(kBuilt);
    for (LicencePart p : {ownPart(kBuilt, "ffmpeg", "LGPL21+"), ownPart(kBuilt, "llama", "MIT")}) {
        if (p.texts.empty()) continue;
        p.name = trf("{0} (FreeBSD-X's own)", {p.name == "llama" ? "llama.cpp" : p.name});
        parts_.push_back(std::move(p));
    }
    inOrder(parts_);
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
    chosen_->setPadding(12);
    show();
    auto count = text(parts_.empty() ? tr("No licence texts were found on this computer.")
                                     : trf("{0} installed parts come with their licence. Choose one to read it.", {std::to_string(parts_.size())}),
                      textSize(TextRole::Body));
    return {"Licences", {{"licences", choice("FreeBSD-X", about)},
                         {"", choice("What's installed with it", parts_.empty() ? column({count}) : column({count, field_, list}))},
                         {"", chosen_}}};   // (a row of its own: a tile's contents are 400 tall at most)
}

void Licences::show() {
    found_ = licencesLike(parts_, field_->text());
    std::vector<ListRow> rows;
    rows.reserve(found_.size());
    for (const size_t i : found_) rows.push_back({.text = parts_[i].name, .detail = parts_[i].licences});
    list_->setRows(std::move(rows));
    chosen_->clearChildren();
    chosen_->addChild(text(tr("The licence of the part you choose is shown here."), textSize(TextRole::Body)));
    XApplication::requestFrame();
}

void Licences::showText(FlexColumn& where, int folder, const std::string& root, const std::string& file, const std::string& says, float high) {
    where.clearChildren();
    std::string words = licenceText(folder, file);
    if (words.empty()) {
        where.addChild(text(tr("This text can't be read."), textSize(TextRole::Body)));
    } else {
        auto page = std::make_shared<MultilineTextInputWidget>(std::move(words));
        page->setReadOnly(true);
        page->setFontSize(textSize(TextRole::Body));
        page->setAccessibilityLabel(says);
        auto scroll = std::make_shared<ScrollViewWidget>(page);
        scroll->setFixedSize(600, high);
        where.addChild(tile(says, "", button(tr("Open in Text Editor"), trf("Open {0} in the Text Editor", {says}), [path = root + "/" + file] { edit(path); })));
        where.addChild(line({scroll}));              // (as wide as it is, its bar beside the text)
    }
    XApplication::requestFrame();
}

void Licences::choose(size_t found) {
    if (found >= found_.size()) return;
    const LicencePart& p = parts_[found_[found]];
    chosen_->clearChildren();
    auto texts = line({});
    auto shown = std::make_shared<FlexColumn>();
    shown->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    const char* root = p.own ? kBuilt : kPackages;
    const auto reads = [shown, all = p.own ? built_ : packages_, root, folder = p.folder.substr(std::string_view(root).size() + 1), name = p.name](const std::string& t) {
        showText(*shown, all, root, folder + "/" + t, name + " · " + t, 340);
    };
    // (One licence needs no choosing.)
    if (p.texts.size() > 1)
        for (const std::string& t : p.texts) texts->addChild(button(t, trf("Read the licence {0} of {1}", {t, p.name}), [reads, t] { reads(t); }));
    chosen_->addChild(tile(p.version.empty() ? p.name : p.name + " " + p.version, "", texts));
    if (!p.texts.empty()) reads(p.texts.front());   // (in it before it's on the page: the card is measured with it)
    chosen_->addChild(shown);
    XApplication::requestFrame();
}

}  // namespace settings
