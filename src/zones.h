#pragma once
// The time zones, by their cities and countries.
#include <string>
#include <string_view>
#include <vector>

namespace settings {

struct Zone {
    std::string id, city, region;       // "America/New_York", "New York", "America"
    std::string country;                // its (first) country's name; "" where it isn't known
    std::vector<std::string> names;     // what its countries are called, in English and by themselves
    // What's shown beside the city.
    [[nodiscard]] const std::string& where() const noexcept { return country.empty() ? region : country; }
};

// From the text of zone1970.tab: in order of their cities, with UTC first. `countries` is the
// text of iso3166, which has the countries' names.
[[nodiscard]] std::vector<Zone> zonesFrom(std::string_view tab, std::string_view countries = {});

// Those with what was typed in their names ("new y", "asia") or their countries' ("korea"), as
// places in `all`, the likeliest first.
[[nodiscard]] std::vector<size_t> zonesLike(const std::vector<Zone>& all, std::string_view typed);

}  // namespace settings
