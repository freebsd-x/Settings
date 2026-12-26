#pragma once
// A row that says what its page knows, and is said again (rebuild) when that changed.
#include "ui.h"
#include "xkit/component.h"

namespace settings {

class Part : public Component {
public:
    explicit Part(std::function<W()> what) : what_(std::move(what)) {}
private:
    W build() override { return what_(); }
    std::function<W()> what_;
};

// Every page of a service's list (one thing a page), then `done` with them.
template <typename P, typename Op>
void every(const char* service, Op op, std::function<void(std::vector<P>)> done, uint32_t most, uint32_t page = 0, std::vector<P> got = {}) {
    call(service, op, page, [=](const XBusMessage& m) {
        auto all = got;
        const P p = as<P>(m);
        if (p.valid_) all.push_back(p);
        if (p.valid_ && p.has_more_ && page + 1 < most) every<P>(service, op, done, most, page + 1, std::move(all));
        else done(std::move(all));
    });
}

}  // namespace settings
