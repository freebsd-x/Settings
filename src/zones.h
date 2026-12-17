#pragma once
// The time zones, by their cities.
#include <string>
#include <string_view>
#include <vector>

namespace settings {

struct Zone { std::string id, city, region; };       // "America/New_York", "New York", "America"

// From the text of zone1970.tab: in order of their cities, with UTC first.
[[nodiscard]] std::vector<Zone> zonesFrom(std::string_view tab);

// Those with what was typed in their names ("new y", "asia"), as places in `all`.
[[nodiscard]] std::vector<size_t> zonesLike(const std::vector<Zone>& all, std::string_view typed);

}  // namespace settings
