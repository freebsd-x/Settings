// The time zones by their cities, and finding one.
#include "zones.h"
#include <gtest/gtest.h>

using namespace settings;

static const char kTab[] = "# a comment\n"
                           "KR\t+3733+12658\tAsia/Seoul\n"
                           "US\t+404251-0740023\tAmerica/New_York\tEastern (most areas)\n"
                           "US\t+381515-0854534\tAmerica/Kentucky/Louisville\tEastern - KY\n"
                           "broken\n\n"
                           "JP\t+353916+1394441\tAsia/Tokyo";

TEST(Zones, ReadsTheList) {
    const auto z = zonesFrom(kTab);
    ASSERT_EQ(z.size(), 5u);
    EXPECT_EQ(z[0].id, "UTC");
    EXPECT_EQ(z[1].city, "Kentucky, Louisville");
    EXPECT_EQ(z[2].city, "New York");
    EXPECT_EQ(z[2].id, "America/New_York");
    EXPECT_EQ(z[4].region, "Asia");
    EXPECT_EQ(zonesFrom("").size(), 1u);             // UTC, if the list can't be read
}

TEST(Zones, FindsACity) {
    const auto z = zonesFrom(kTab);
    const auto first = [&](const char* typed) { const auto f = zonesLike(z, typed); return f.empty() ? std::string("none") : z[f[0]].id; };
    EXPECT_EQ(zonesLike(z, "").size(), z.size());
    EXPECT_EQ(zonesLike(z, "  ").size(), z.size());
    EXPECT_EQ(first("seo"), "Asia/Seoul");
    EXPECT_EQ(first("new y"), "America/New_York");
    EXPECT_EQ(first("louis"), "America/Kentucky/Louisville");
    EXPECT_EQ(zonesLike(z, "asia").size(), 2u);
    EXPECT_EQ(first("atlantis"), "none");
}
