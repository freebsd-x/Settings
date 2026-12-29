#include "frame.h"
#include "shared/logger.h"
#include "shared/settings_index.h"
#include "xkit/application.h"
#include "xkit/translator.h"
#include <algorithm>
#include <cmath>
#include "shared/icons.h"

namespace settings {

namespace {
constexpr float kSide = 270.0f, kNarrow = 720.0f;
constexpr const char* kApp = "com.freebsdx.settings";
}  // namespace

Frame::Frame(std::vector<Page> pages) : pages_(std::move(pages)) {
    for (Page& p : pages_) p.title = fbx::xkit::tr(p.title);   // (in the desktop's language)
    // (The desktop's search offers these too.)
    for (const auto& s : ::find::kSettings)
        if (std::string_view(s.app) == kApp && !find(s.section)) LOG_WARN("Settings: '{}' is in the list, but on no page", s.section);
}

std::optional<Frame::Place> Frame::find(const std::string& id) const {
    for (size_t p = 0; p < pages_.size(); ++p) if (pages_[p].id == id) return Place{p, ""};
    for (size_t p = 0; p < pages_.size(); ++p)
        for (const auto& s : pages_[p].sections)
            for (const auto& r : s.rows) if (r.id == id) return Place{p, id};
    return std::nullopt;
}

bool Frame::shown(const Page& p) const {
    if (hidden_.contains(p.id)) return false;
    for (const auto& s : p.sections) for (const auto& r : s.rows) if (r.id.empty() || !hidden_.contains(r.id)) return true;
    return false;
}

W Frame::build() {
    field_ = std::make_shared<TextInputWidget>();
    field_->setPlaceholder(fbx::xkit::tr("Find a setting"));
    field_->setAccessibilityLabel(fbx::xkit::tr("Find a setting"));
    field_->setFontSize(textSize(TextRole::Subtitle));
    field_->setFixedSize((kSide - 24) * textScale(), 36 * textScale());
    field_->setPadding(8);
    field_->setBorderRadius(radius::control);
    field_->setBackgroundColor(ThemeManager::getInstance().getCurrentTheme().surface);
    field_->setOnChanged([this](const std::string&) { list(); });
    field_->setOnSubmit([this](const std::string&) {
        if (field_->text().empty() || listed_.empty()) return;
        const auto first = listed_.front();
        field_->setText(fbx::xkit::tr(""));
        go(first.second, first.first);
    });

    places_ = std::make_shared<ListViewWidget>();
    places_->setPlain(true);
    places_->setAccessibilityLabel(fbx::xkit::tr("Settings"));
    places_->setOnOpen([this](size_t i) {
        if (i >= listed_.size()) return;
        const auto to = listed_[i];
        field_->setText(fbx::xkit::tr(""));
        go(to.second, to.first);
    });
    none_ = text("Nothing is called that.", textSize(TextRole::Body));
    none_->setPadding(12);

    auto heading = text("Settings", textSize(TextRole::LargeTitle));
    heading->setPadding(4);
    top_ = column({heading, field_}, 8);
    top_->setPadding(12);
    found_ = std::make_shared<ScrollViewWidget>(places_);
    found_->setFlexGrow(1.0f);
    side_ = std::make_shared<FlexColumn>(Widgets{top_, found_});
    side_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);

    back_ = std::make_shared<ButtonWidget>(ICON_ARROW_LEFT, [this] { back(); });
    back_->setPadding(8);
    back_->setAccessibilityLabel(fbx::xkit::tr("Back"));
    title_ = text("", textSize(TextRole::LargeTitle));
    auto head = line({back_, title_}, 12);
    head->setPadding(14);
    content_ = std::make_shared<FlexColumn>();
    content_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    content_->setPadding(20);
    scroll_ = std::make_shared<ScrollViewWidget>(content_);
    scroll_->setFlexGrow(1.0f);
    main_ = std::make_shared<FlexColumn>(Widgets{head, scroll_});
    main_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    main_->setFlexGrow(1.0f);

    root_ = std::make_shared<FlexRow>();
    root_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    arrange();
    this->list();
    fill();

    XApplication::setOnFrame([this] { frame(); });
    XApplication::setOnShortcut([this](const fbx::shared::InputMessage& e) {
        if (e.type_ != fbx::shared::InputEventType::KeyPress || e.value_b_ != 1) return false;
        if (e.value_a_ == 33 && (e.modifiers_ & 2u)) {                // Ctrl+F
            if (narrow_ && !at_list_) { at_list_ = true; arrange(); }
            XApplication::post([this] { (void)XApplication::focusWidget(field_); });
            return true;
        }
        if (e.value_a_ == 105 && (e.modifiers_ & 4u)) { back(); return true; }            // Alt+←
        if (e.value_a_ == 1 && !field_->text().empty()) { field_->setText(fbx::xkit::tr("")); this->list(); return true; }     // Esc
        return false;
    });
    return root_;
}

void Frame::open(const std::string& what) {
    if (what.empty()) return;
    const auto at = find(what);
    if (!at) { LOG_WARN("Settings: there's no '{}'", what); return; }
    field_->setText(fbx::xkit::tr(""));
    go(at->page, at->row);
}

void Frame::hide(const std::string& id, bool hidden) {
    if (hidden ? !hidden_.insert(id).second : !hidden_.erase(id)) return;
    if (!root_) return;
    list();
    fill();
}

void Frame::go(size_t page, const std::string& row) {
    if (page >= pages_.size()) return;
    const bool other = page != page_;
    if (other) { before_.push_back(page_); if (before_.size() > 50) before_.erase(before_.begin()); }
    page_ = page;
    at_list_ = false;
    reveal_ = row;
    below_ = -1;                                    // (not brought there yet)
    wait_ = 2;                                      // (laid out in the next frame, scrolled after)
    held_ = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    if (other) scroll_->scrollToTop();
    arrange();
    list();
    fill();
    XApplication::announce(pages_[page].title);
}

void Frame::back() {
    if (narrow_ && !at_list_) at_list_ = true;
    else if (!before_.empty()) {
        page_ = before_.back();
        before_.pop_back();
        reveal_.clear();
        scroll_->scrollToTop();
    } else return;
    arrange();
    list();
    fill();
}

void Frame::list() {
    listed_.clear();
    std::vector<ListRow> rows;
    const std::string typed = ::find::folded(field_->text());
    size_t current = ListViewWidget::kNone;
    if (typed.find_first_not_of(' ') == std::string::npos) {
        for (size_t p = 0; p < pages_.size(); ++p) {
            if (!shown(pages_[p])) continue;
            if (p == page_) current = rows.size();
            listed_.push_back({"", p});
            rows.push_back({.text = pages_[p].title, .glyph = pages_[p].icon});
        }
    } else {
        struct Hit { int score; const ::find::Setting* s; Place at; };
        std::vector<Hit> hits;
        for (const auto& s : ::find::kSettings) {
            if (std::string_view(s.app) != kApp) continue;
            const int m = ::find::match(typed, s);
            const auto at = m ? find(s.section) : std::nullopt;
            if (at && shown(pages_[at->page]) && !hidden_.contains(at->row)) hits.push_back({m, &s, *at});
        }
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
        for (const auto& h : hits) {
            listed_.push_back({h.at.row, h.at.page});
            rows.push_back({.text = h.s->label});
        }
    }
    side_->clearChildren();                         // (what's hidden would take its room)
    side_->addChild(top_);
    side_->addChild(rows.empty() ? W(none_) : W(found_));
    places_->setRows(std::move(rows));
    places_->setCurrent(current);
    XApplication::requestFrame();
}

void Frame::fill() {
    const Page& p = pages_[page_];
    title_->setText(p.title);
    back_->setDisabled(before_.empty() && !narrow_);
    content_->clearChildren();
    for (const auto& s : p.sections) {
        auto rows = std::make_shared<FlexColumn>();
        rows->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        for (const auto& r : s.rows) {
            if (!r.id.empty() && hidden_.contains(r.id)) continue;
            if (rows->childCount()) rows->addChild(std::make_shared<DividerWidget>(0.5f));
            rows->addChild(r.widget);
        }
        if (!rows->childCount()) continue;
        if (content_->childCount()) content_->addChild(space(1, 18));
        if (!s.title.empty()) {
            auto h = text(s.title, textSize(TextRole::Subtitle));
            h->setPadding(4);
            content_->addChild(h);
            content_->addChild(space(1, 4));
        }
        content_->addChild(std::make_shared<CardWidget>(rows));
    }
    content_->addChild(space(1, 24));
    XApplication::requestFrame();
    if (told_ != p.id) { told_ = p.id; if (on_page) on_page(told_); }
}

void Frame::arrange() {
    side_->setFixedSize(narrow_ ? 0 : kSide * textScale(), 0);
    side_->setFlexGrow(narrow_ ? 1.0f : 0.0f);
    root_->clearChildren();
    if (!narrow_ || at_list_) root_->addChild(side_);
    if (!narrow_ || !at_list_) root_->addChild(main_);
    XApplication::requestFrame();
}

void Frame::frame() {
    if (each_frame) each_frame();
    int w = 0, h = 0;
    XApplication::windowSize(w, h);
    if (const bool narrow = w > 0 && static_cast<float>(w) < kNarrow * textScale(); narrow != narrow_) {
        narrow_ = narrow;
        at_list_ = false;
        arrange();
        fill();
    }
    if (wait_ > 0) --wait_;
    if (!reveal_.empty() && wait_ == 0) {
        // Scrolled: somebody did that, and is left alone (a page that got shorter than where it
        // was is at its end, and nobody did). Longer or shorter, and not scrolled: a list has
        // come in (the installed apps), and what was asked for would be pushed out of view.
        const float below = scroll_->below(), above = scroll_->above();
        const bool first = below_ < 0, shorter = above < above_ && below < 1;
        if (std::chrono::steady_clock::now() >= held_ && !first) reveal_.clear();
        else if (!first && std::abs(above - above_) > 1 && !shorter) reveal_.clear();
        else if (first || shorter || std::abs(below - below_) > 1) {
            for (const auto& s : pages_[page_].sections) for (const auto& r : s.rows) if (r.id == reveal_) (void)XApplication::scrollTo(r.widget);
            below_ = scroll_->below();
            above_ = scroll_->above();
        }
        // (Seen in the frame after the one it's laid out in, and nothing else may ask for that.)
        if (!reveal_.empty()) XApplication::wakeIn(100);
    }
    if (wait_ > 0) XApplication::requestFrame();
}

}  // namespace settings
