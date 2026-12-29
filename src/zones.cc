#include "zones.h"
#include "shared/settings_index.h"
#include <algorithm>
#include <map>

namespace settings {
namespace {

// Countries by a plainer name than iso3166's, which these replace, and what people there call
// them: whoever looks for their country types that. (Both Koreas' official names begin alike.)
struct Called { std::string_view code, name, own; };
constexpr Called kCalled[] = {
    {"KR", "Korea", "South Korea|Republic of Korea|대한민국|한국"}, {"KP", "North Korea", "북한"},
    {"JP", "Japan", "日本|にほん"}, {"CN", "China", "中国"}, {"TW", "Taiwan", "台灣|臺灣|台湾"}, {"HK", "Hong Kong", "香港"},
    {"VN", "Vietnam", "Việt Nam|Viet Nam"}, {"TH", "Thailand", "ประเทศไทย|ไทย"}, {"IN", "India", "भारत"},
    {"DE", "Germany", "Deutschland"}, {"AT", "Austria", "Österreich"}, {"CH", "Switzerland", "Schweiz|Suisse|Svizzera"},
    {"FR", "France", ""}, {"IT", "Italy", "Italia"}, {"ES", "Spain", "España"}, {"PT", "Portugal", ""}, {"BR", "Brazil", "Brasil"},
    {"MX", "Mexico", "México"}, {"NL", "Netherlands", "Nederland|Holland"}, {"PL", "Poland", "Polska"}, {"SE", "Sweden", "Sverige"},
    {"TR", "Turkey", "Türkiye"}, {"RU", "Russia", "Россия"}, {"UA", "Ukraine", "Україна"},
    {"GB", "United Kingdom", "UK|Great Britain|England|Scotland|Wales"}, {"US", "United States", "USA|America"}};

std::map<std::string, std::vector<std::string>, std::less<>> countriesFrom(std::string_view text) {
    std::map<std::string, std::vector<std::string>, std::less<>> out;
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view l = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        // Two letters, three letters, a number, the name; tabs between.
        if (l.size() < 3 || l[0] == '#' || l[2] != '\t') continue;
        const std::string_view name = l.substr(l.rfind('\t') + 1);
        if (!name.empty()) out[std::string(l.substr(0, 2))].emplace_back(name);
    }
    for (const auto& c : kCalled) {
        auto& names = out[std::string(c.code)];
        names.assign(1, std::string(c.name));
        for (std::string_view own = c.own; !own.empty();) {
            const size_t bar = std::min(own.find('|'), own.size());
            names.emplace_back(own.substr(0, bar));
            own.remove_prefix(std::min(bar + 1, own.size()));
        }
    }
    return out;
}

}  // namespace

std::vector<Zone> zonesFrom(std::string_view tab, std::string_view countries) {
    std::vector<Zone> out;
    const auto called = countriesFrom(countries);
    while (!tab.empty()) {
        const size_t end = std::min(tab.find('\n'), tab.size());
        std::string_view l = tab.substr(0, end);
        tab.remove_prefix(std::min(end + 1, tab.size()));
        if (l.empty() || l[0] == '#') continue;
        // Countries, where it is, its name, and maybe a remark; tabs between.
        std::string_view codes = l.substr(0, l.find('\t'));
        for (int i = 0; i < 2; ++i) l.remove_prefix(l.find('\t') == l.npos ? l.size() : l.find('\t') + 1);
        l = l.substr(0, l.find('\t'));
        const size_t slash = l.find('/');
        if (slash == l.npos || l.size() > 47) continue;
        Zone z{std::string(l), std::string(l.substr(slash + 1)), std::string(l.substr(0, slash)), {}, {}};
        for (; !codes.empty(); codes.remove_prefix(std::min<size_t>(3, codes.size())))      // ("DE,DK,NO")
            if (const auto c = called.find(codes.substr(0, 2)); c != called.end()) {
                if (z.names.empty()) z.country = c->second.front();
                z.names.insert(z.names.end(), c->second.begin(), c->second.end());
            }
        for (char& c : z.city) if (c == '_') c = ' '; else if (c == '/') c = ',';
        for (size_t at = 0; (at = z.city.find(',', at)) != z.city.npos; at += 2) z.city.insert(at + 1, " ");
        out.push_back(std::move(z));
    }
    std::sort(out.begin(), out.end(), [](const Zone& a, const Zone& b) { return a.city < b.city; });
    out.insert(out.begin(), Zone{"UTC", "UTC", "everywhere", {}, {}});
    return out;
}

std::vector<size_t> zonesLike(const std::vector<Zone>& all, std::string_view typed) {
    const std::string want = ::find::folded(typed);
    const bool any = want.find_first_not_of(' ') != want.npos;
    std::vector<std::pair<int, size_t>> hits;
    for (size_t i = 0; i < all.size(); ++i) {
        int m = !any ? 1 : std::max(::find::match(want, ::find::folded(all[i].city)), ::find::match(want, ::find::folded(all[i].region + " " + all[i].city)) / 2);
        // (A little less than a city with that name: "Mexico" is Mexico City first.)
        if (any) for (const auto& name : all[i].names) m = std::max(m, ::find::match(want, ::find::folded(name)) * 4 / 5);
        if (m) hits.push_back({m, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<size_t> out;
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

}  // namespace settings
