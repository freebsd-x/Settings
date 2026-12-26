// The installed packages' licences, read from their folders, and finding one.
#include "licence_list.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace settings;
namespace fs = std::filesystem;

namespace {

struct Folder {
    fs::path at = fs::temp_directory_path() / ("licences-" + std::to_string(::getpid()));
    Folder() { fs::remove_all(at); fs::create_directories(at); }
    ~Folder() { fs::remove_all(at); }
    void put(const std::string& part, const std::string& file) {
        fs::create_directories(at / part);
        std::ofstream(at / part / file) << "text of " << file << "\n";
    }
};

}  // namespace

TEST(Licences, ReadsTheFolders) {
    Folder f;
    for (const char* file : {"LICENSE", "catalog.mk", "OFL11"}) f.put("noto-emoji-2.051", file);
    for (const char* file : {"LICENSE", "catalog.mk", "LGPL3+", "GPLv3+"}) f.put("ffmpeg-9.0.2,1", file);
    for (const char* file : {"LICENSE", "MIT"}) f.put("noto-sans-kr-2.004", file);
    for (const char* file : {"LICENSE", "BSD2CLAUSE"}) f.put("Imath-3.1.12", file);
    for (const char* file : {"LICENSE", "catalog.mk"}) f.put("nothing-1.0", file);       // (no text: left out)
    for (const char* file : {"LICENSE", "catalog.mk", "NA"}) f.put("noto-basic-2.0_4", file);   // (only a list of others: left out)
    std::ofstream(f.at / "a-file") << "not a package";
    const auto parts = licenceParts(f.at.string());
    ASSERT_EQ(parts.size(), 4u);
    EXPECT_EQ(parts[0].name, "ffmpeg");
    EXPECT_EQ(parts[0].version, "9.0.2,1");
    EXPECT_EQ(parts[0].licences, "GPLv3+, LGPL3+");
    EXPECT_EQ(parts[0].texts, (std::vector<std::string>{"GPLv3+", "LGPL3+"}));
    EXPECT_EQ(parts[0].folder, (f.at / "ffmpeg-9.0.2,1").string());
    EXPECT_EQ(parts[1].name, "Imath");       // (in order whatever the case)
    EXPECT_EQ(parts[2].name, "noto-emoji");
    EXPECT_EQ(parts[2].version, "2.051");
    EXPECT_EQ(parts[3].name, "noto-sans-kr");
    EXPECT_EQ(parts[3].version, "2.004");
}

TEST(Licences, NoFolderIsNoParts) {
    EXPECT_TRUE(licenceParts("/nonexistent/licences/of/nothing").empty());
}

TEST(Licences, NamesWithoutAVersionStayWhole) {
    Folder f;
    f.put("some-thing", "MIT");
    f.put("-1.0", "MIT");
    const auto parts = licenceParts(f.at.string());
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0].name, "-1.0");
    EXPECT_EQ(parts[1].name, "some-thing");
    EXPECT_EQ(parts[1].version, "");
}

TEST(Licences, FindsByNameOrLicence) {
    Folder f;
    f.put("noto-emoji-2.051", "OFL11");
    f.put("ffmpeg-9.0.2,1", "GPLv3+");
    f.put("curl-8.23.0", "MIT");
    const auto parts = licenceParts(f.at.string());
    EXPECT_EQ(licencesLike(parts, "").size(), 3u);
    EXPECT_EQ(licencesLike(parts, "NOTO"), (std::vector<size_t>{2}));
    EXPECT_EQ(licencesLike(parts, "gpl"), (std::vector<size_t>{1}));
    EXPECT_EQ(licencesLike(parts, "mit"), (std::vector<size_t>{0}));
    EXPECT_TRUE(licencesLike(parts, "nothing like it").empty());
}
