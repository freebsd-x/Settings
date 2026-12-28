#pragma once
// The licences of what's installed: FreeBSD's packages each put theirs in a folder of
// share/licenses, named name-version, with the texts by their short names in it (MIT,
// GPLv3+), a LICENSE that says which apply, and a catalog.mk for the ports.
#include <string>
#include <string_view>
#include <vector>

namespace settings {

struct LicencePart {
    std::string name, version;               // "noto-emoji", "2.051"
    std::string folder;                      // where its texts are
    std::vector<std::string> texts;          // "OFL11"; a file each, in `folder`
    std::string licences;                    // "OFL11" · "GPLv3+, LGPL3+"
    bool own = false;                        // built for FreeBSD-X and in its package (ownPart)
};

// Every package's, in order of their names. An empty list where there's no such folder.
[[nodiscard]] std::vector<LicencePart> licenceParts(const std::string& root);

// A program others made that's built for FreeBSD-X and comes in its package (ffmpeg, llama.cpp),
// not as a package of FreeBSD's: its texts are in `root`/`name`/licence, beside how it was made
// (a script) and of what (SOURCE: "llama.cpp-b10975.tar.gz sum address"). None: no texts.
[[nodiscard]] LicencePart ownPart(const std::string& root, const std::string& name, const std::string& licences);

// By name, whatever the case.
void inOrder(std::vector<LicencePart>& parts);

// Those with what was typed in their name or their licences ("font", "gpl"), as places in `all`.
[[nodiscard]] std::vector<size_t> licencesLike(const std::vector<LicencePart>& all, std::string_view typed);

// A licence's text to show, a megabyte of it at most. Older ones aren't in UTF-8 (a name's
// accent in Latin-1) and have a printer's page breaks. "" for one that can't be read.
// `file` is in `folder`, opened before the sandbox: no path can be opened from inside it.
[[nodiscard]] std::string licenceText(int folder, const std::string& file);
// The folder, for reading only what's in it; -1: there's none.
[[nodiscard]] int openLicences(const char* folder);

}  // namespace settings
