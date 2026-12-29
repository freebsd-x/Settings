#pragma once
// The window: the pages at the left with a field to find a setting, and one page at a time
// beside them. A narrow window shows either the one or the other.
#include "ui.h"
#include "xkit/list_view.h"
#include <chrono>
#include <optional>
#include <set>

namespace settings {

class Frame {
public:
    explicit Frame(std::vector<Page> pages);
    [[nodiscard]] W build();

    // A page, or something on one: "sound", "timezone".
    void open(const std::string& what);
    // What this computer hasn't got isn't shown: a row, or (with all its rows) a page.
    void hide(const std::string& id, bool hidden);
    std::function<void()> each_frame;             // called once a frame: what goes on by itself (a clock)
    std::function<void(const std::string& id)> on_page;       // a page has come up
    void back();

private:
    struct Place { size_t page = 0; std::string row; };
    [[nodiscard]] std::optional<Place> find(const std::string& id) const;
    [[nodiscard]] bool shown(const Page& p) const;
    void go(size_t page, const std::string& row);
    void fill();            // the page
    void list();            // the pages, or what was found
    void arrange();         // one beside the other, or one of them
    void frame();

    std::vector<Page> pages_;
    std::set<std::string> hidden_;
    size_t page_ = 0;
    std::vector<size_t> before_;                   // where Back goes
    std::vector<std::pair<std::string, size_t>> listed_;      // what the rows at the left open
    std::string told_;                              // the page on_page was last called for
    std::string reveal_;                            // to be brought in view
    int wait_ = 0;                                  // …once it has been laid out
    std::chrono::steady_clock::time_point held_{};  // …and kept there till then, unless it's scrolled: lists above it come in later
    float below_ = 0, above_ = 0;                   // how much of the page was below and above, then
    bool narrow_ = false, at_list_ = false;

    std::shared_ptr<FlexRow> root_;
    std::shared_ptr<FlexColumn> side_, main_, content_, top_;
    std::shared_ptr<ScrollViewWidget> scroll_, found_;
    std::shared_ptr<ListViewWidget> places_;
    std::shared_ptr<TextInputWidget> field_;
    std::shared_ptr<TextWidget> title_, none_;
    std::shared_ptr<ButtonWidget> back_;
};

}  // namespace settings
