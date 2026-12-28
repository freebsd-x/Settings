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

TEST(Licences, ProgramsBuiltForFreeBSDX) {
    Folder f;
    for (const char* file : {"LICENSE-jsonhpp", "LICENSE", "SOURCE", "mkllama.sh"}) f.put("llama/licence", file);
    std::ofstream(f.at / "llama/licence/SOURCE") << "llama.cpp-b10975.tar.gz 6491ac https://example.org/b10975.tar.gz\n";
    const LicencePart p = ownPart(f.at.string(), "llama", "MIT");
    EXPECT_TRUE(p.own);
    EXPECT_EQ(p.version, "b10975");
    EXPECT_EQ(p.licences, "MIT");
    EXPECT_EQ(p.texts, (std::vector<std::string>{"LICENSE", "LICENSE-jsonhpp"}));   // (not how it was made)
    const int in = openLicences(f.at.string().c_str());
    EXPECT_EQ(licenceText(in, "llama/licence/LICENSE"), "text of LICENSE\n");       // (as the page asks for it)
    ::close(in);
    const LicencePart none = ownPart(f.at.string(), "ffmpeg", "LGPL21+");
    EXPECT_TRUE(none.texts.empty());
    EXPECT_EQ(none.version, "");
    std::ofstream(f.at / "llama/licence/SOURCE") << "odd";                          // (no version in it)
    EXPECT_EQ(ownPart(f.at.string(), "llama", "MIT").version, "");
    std::vector<LicencePart> all(2);
    all[0].name = "wayland";
    all[1].name = "Imath";
    all.push_back(p);
    inOrder(all);
    EXPECT_EQ(all[0].name, "Imath");
    EXPECT_EQ(all[1].name, "llama");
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

TEST(Licences, TextsAreMadeReadable) {
    Folder f;
    fs::create_directories(f.at / "a-1");
    const int folder = openLicences(f.at.c_str());
    ASSERT_GE(folder, 0);
    const auto shown = [&](const std::string& bytes) {
        std::ofstream(f.at / "a-1" / "T", std::ios::binary) << bytes;
        return licenceText(folder, "a-1/T");
    };
    EXPECT_EQ(shown("Plain\tand\nsimple\n"), "Plain\tand\nsimple\n");
    EXPECT_EQ(shown("\xEF\xBB\xBFone\r\ntwo\rthree\f"), "one\ntwo\nthree\n");
    EXPECT_EQ(shown("Niels M\xC3\xB6ller, \xEC\xA0\x95"), "Niels M\xC3\xB6ller, \xEC\xA0\x95");
    EXPECT_EQ(shown("Niels M\xF6ller \xA9"), "Niels M\xC3\xB6ller \xC2\xA9");   // Latin-1
    EXPECT_EQ(shown(std::string("a\0\x1B\x80z", 5)), "az");
    EXPECT_EQ(shown(std::string(3 << 20, 'x')).size(), size_t{1} << 20);
    EXPECT_EQ(licenceText(folder, "none"), "");
    EXPECT_EQ(licenceText(-1, "a-1/T"), "");
    EXPECT_EQ(licenceText(folder, "a-1"), "");                    // (a folder)
    ::close(folder);
    EXPECT_EQ(openLicences("/nonexistent/licences"), -1);
}
