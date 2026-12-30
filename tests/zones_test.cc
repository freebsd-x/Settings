// The time zones by their cities, and finding one.
#include "proxy_address.h"
#include "zones.h"
#include <gtest/gtest.h>
#include <fstream>
#include <iterator>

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
    EXPECT_EQ(first("fiji"), "none");
}

TEST(Zones, FindsACountry) {
    const auto z = zonesFrom("KP\t+3901+12545\tAsia/Pyongyang\n"
                             "KR\t+3733+12658\tAsia/Seoul\n"
                             "DE,DK,NO,SE,SJ\t+5230+01322\tEurope/Berlin\tmost of Germany\n"
                             "MX\t+2838-10605\tAmerica/Chihuahua\n"
                             "MX\t+1924-09909\tAmerica/Mexico_City\tCentral Mexico\n"
                             "FJ\t-1808+17825\tPacific/Fiji\n"
                             "XX\t-1808+17825\tPacific/Nowhere\n",
                             "# a comment\nbroken\n\nKP\tPRK\t408\tKorea (Democratic People's Republic of)\n"
                             "KR\tKOR\t410\tKorea (Republic of)\nFJ\tFJI\t242\tFiji\nNO\tNOR\t578\tNorway");
    const auto first = [&](const char* typed) { const auto f = zonesLike(z, typed); return f.empty() ? std::string("none") : z[f[0]].id; };
    for (const char* typed : {"korea", "Korea", "kor", "south korea", "republic of korea", "한국", "대한민국", "대한"})
        EXPECT_EQ(first(typed), "Asia/Seoul") << typed;
    EXPECT_EQ(first("north korea"), "Asia/Pyongyang");
    EXPECT_EQ(first("norway"), "Europe/Berlin");     // (one zone for several countries)
    EXPECT_EQ(first("deutsch"), "Europe/Berlin");
    EXPECT_EQ(first("mexico"), "America/Mexico_City");
    EXPECT_EQ(zonesLike(z, "mexico").size(), 2u);
    EXPECT_EQ(first("fiji"), "Pacific/Fiji");
    EXPECT_EQ(first("berlin"), "Europe/Berlin");
    for (const auto& one : z) {
        if (one.id == "Asia/Seoul") EXPECT_EQ(one.where(), "Korea");
        if (one.id == "Europe/Berlin") EXPECT_EQ(one.where(), "Germany");
        if (one.id == "Pacific/Nowhere") EXPECT_EQ(one.where(), "Pacific");
    }
}

// The lists this computer has: every language the installer offers finds a zone by its country.
TEST(Zones, TheRealLists) {
    std::ifstream tab("/usr/share/zoneinfo/zone1970.tab"), names("/usr/share/misc/iso3166");
    if (!tab || !names) GTEST_SKIP() << "not on this computer";
    const auto z = zonesFrom(std::string(std::istreambuf_iterator<char>(tab), {}), std::string(std::istreambuf_iterator<char>(names), {}));
    const auto first = [&](const char* typed) { const auto f = zonesLike(z, typed); return f.empty() ? std::string("none") : z[f[0]].id; };
    EXPECT_EQ(first("korea"), "Asia/Seoul");
    EXPECT_EQ(first("한국"), "Asia/Seoul");
    EXPECT_EQ(first("japan"), "Asia/Tokyo");
    EXPECT_EQ(first("日本"), "Asia/Tokyo");
    EXPECT_EQ(first("france"), "Europe/Paris");
    EXPECT_EQ(first("türkiye"), "Europe/Istanbul");
    EXPECT_EQ(first("uk"), "Europe/London");
    for (const auto& one : z) EXPECT_FALSE(one.id != "UTC" && one.country.empty()) << one.id;
}

// (Another of Settings' lists that's only text: no test of its own for so little.)
TEST(ProxyAddress, AsItIsPasted) {
    const auto is = [](const char* host, const char* port, const char* h, const char* p) {
        const auto a = settings::proxyAddress(host, port);
        EXPECT_EQ(a.host, h) << host;
        EXPECT_EQ(a.port, p) << host;
    };
    is("proxy.example", "3128", "proxy.example", "3128");
    is("http://proxy.example:3128/", "", "proxy.example", "3128");
    is(" proxy.example:3128 ", "8080", "proxy.example", "8080");
    is("https://10.0.0.1", " 80 ", "10.0.0.1", "80");
    is("2001:db8::1", "80", "[2001:db8::1]", "80");
    is("http://[2001:db8::1]:3128", "", "[2001:db8::1]", "3128");
    is("[2001:db8::1]", "80", "[2001:db8::1]", "80");
    is("", "", "", "");
    is("http://", "80", "", "80");
    is(":", "80", "", "80");
    EXPECT_TRUE(settings::oneHost("proxy.example"));
    for (const char* no : {"", "a b", "proxy.example/path", "me@proxy.example"}) EXPECT_FALSE(settings::oneHost(no)) << no;
}
