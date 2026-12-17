#include "zones.h"
#include "shared/settings_index.h"
#include <algorithm>

namespace settings {

std::vector<Zone> zonesFrom(std::string_view tab) {
    std::vector<Zone> out;
    while (!tab.empty()) {
        const size_t end = std::min(tab.find('\n'), tab.size());
        std::string_view l = tab.substr(0, end);
        tab.remove_prefix(std::min(end + 1, tab.size()));
        if (l.empty() || l[0] == '#') continue;
        // Countries, where it is, its name, and maybe a remark; tabs between.
        for (int i = 0; i < 2; ++i) l.remove_prefix(l.find('\t') == l.npos ? l.size() : l.find('\t') + 1);
        l = l.substr(0, l.find('\t'));
        const size_t slash = l.find('/');
        if (slash == l.npos || l.size() > 47) continue;
        Zone z{std::string(l), std::string(l.substr(slash + 1)), std::string(l.substr(0, slash))};
        for (char& c : z.city) if (c == '_') c = ' '; else if (c == '/') c = ',';
        for (size_t at = 0; (at = z.city.find(',', at)) != z.city.npos; at += 2) z.city.insert(at + 1, " ");
        out.push_back(std::move(z));
    }
    std::sort(out.begin(), out.end(), [](const Zone& a, const Zone& b) { return a.city < b.city; });
    out.insert(out.begin(), {"UTC", "UTC", "everywhere"});
    return out;
}

std::vector<size_t> zonesLike(const std::vector<Zone>& all, std::string_view typed) {
    const std::string want = ::find::folded(typed);
    const bool any = want.find_first_not_of(' ') != want.npos;
    std::vector<std::pair<int, size_t>> hits;
    for (size_t i = 0; i < all.size(); ++i) {
        const int m = !any ? 1 : std::max(::find::match(want, ::find::folded(all[i].city)), ::find::match(want, ::find::folded(all[i].region + " " + all[i].city)) / 2);
        if (m) hits.push_back({m, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<size_t> out;
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

}  // namespace settings
