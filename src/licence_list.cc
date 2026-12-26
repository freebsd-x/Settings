#include "licence_list.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace settings {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::vector<LicencePart> licenceParts(const std::string& root) {
    namespace fs = std::filesystem;
    std::vector<LicencePart> out;
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (!it->is_directory(e)) continue;
        LicencePart p;
        p.folder = it->path().string();
        p.name = it->path().filename().string();
        // name-version: the version is what follows the last '-' before a digit ("noto-sans-kr-2.004").
        for (size_t at = p.name.rfind('-'); at != std::string::npos && at > 0; at = p.name.rfind('-', at - 1)) {
            if (at + 1 < p.name.size() && std::isdigit(static_cast<unsigned char>(p.name[at + 1]))) {
                p.version = p.name.substr(at + 1);
                p.name.resize(at);
                break;
            }
        }
        for (fs::directory_iterator f(it->path(), e), none; !e && f != none; f.increment(e)) {
            const std::string file = f->path().filename().string();
            std::error_code is;
            if (file == "LICENSE" || file == "catalog.mk" || file.starts_with('.') || !f->is_regular_file(is)) continue;
            p.texts.push_back(file);
        }
        // "NA": a package that is only a list of others (noto-basic) has no licence of its own.
        std::erase(p.texts, "NA");
        std::sort(p.texts.begin(), p.texts.end());
        for (const std::string& t : p.texts) p.licences += (p.licences.empty() ? "" : ", ") + t;
        if (!p.texts.empty()) out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const LicencePart& a, const LicencePart& b) {
        const std::string x = lower(a.name), y = lower(b.name);
        return x != y ? x < y : a.version < b.version;
    });
    return out;
}

std::vector<size_t> licencesLike(const std::vector<LicencePart>& all, std::string_view typed) {
    const std::string want = lower(typed);
    std::vector<size_t> out;
    for (size_t i = 0; i < all.size(); ++i)
        if (want.empty() || lower(all[i].name).find(want) != std::string::npos || lower(all[i].licences).find(want) != std::string::npos) out.push_back(i);
    return out;
}

}  // namespace settings
