#include "licence_list.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <sys/capsicum.h>
#include <unistd.h>
#include <system_error>

namespace settings {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// In order of their names, whatever the case.
bool before(const LicencePart& a, const LicencePart& b) {
    const std::string x = lower(a.name), y = lower(b.name);
    return x != y ? x < y : a.version < b.version;
}

}  // namespace

LicencePart ownPart(const std::string& root, const std::string& name, const std::string& licences) {
    namespace fs = std::filesystem;
    LicencePart p{.name = name, .version = "", .folder = root + "/" + name + "/licence", .texts = {}, .licences = licences, .own = true};
    std::error_code e;
    for (fs::directory_iterator f(p.folder, e), none; !e && f != none; f.increment(e)) {
        const std::string file = f->path().filename().string();
        std::error_code is;
        if (file != "SOURCE" && !file.ends_with(".sh") && !file.starts_with('.') && f->is_regular_file(is)) p.texts.push_back(file);
    }
    std::sort(p.texts.begin(), p.texts.end());
    std::string archive;
    std::ifstream(p.folder + "/SOURCE") >> archive;
    if (const size_t end = archive.rfind(".tar."), dash = archive.rfind('-', end); end != std::string::npos && dash != std::string::npos)
        p.version = archive.substr(dash + 1, end - dash - 1);
    return p;
}

void inOrder(std::vector<LicencePart>& parts) { std::sort(parts.begin(), parts.end(), before); }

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
    inOrder(out);
    return out;
}

std::vector<size_t> licencesLike(const std::vector<LicencePart>& all, std::string_view typed) {
    const std::string want = lower(typed);
    std::vector<size_t> out;
    for (size_t i = 0; i < all.size(); ++i)
        if (want.empty() || lower(all[i].name).find(want) != std::string::npos || lower(all[i].licences).find(want) != std::string::npos) out.push_back(i);
    return out;
}

int openLicences(const char* folder) {
    const int fd = ::open(folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    cap_rights_t rights;
    cap_rights_init(&rights, CAP_LOOKUP, CAP_READ, CAP_FSTAT);
    if (cap_rights_limit(fd, &rights) != 0 && errno != ENOSYS) { ::close(fd); return -1; }
    return fd;
}

std::string licenceText(int folder, const std::string& file) {
    const int fd = folder < 0 ? -1 : ::openat(folder, file.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return "";
    std::string in(size_t{1} << 20, '\0');
    size_t got = 0;
    for (ssize_t n; got < in.size() && (n = ::read(fd, in.data() + got, in.size() - got)) > 0;) got += static_cast<size_t>(n);
    ::close(fd);
    in.resize(got);
    // How long the UTF-8 letter at `i` is; 0: it isn't one.
    const auto letter = [&in](size_t i) -> size_t {
        const auto c = static_cast<unsigned char>(in[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!n || i + n > in.size()) return 0;
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(in[i + k]) & 0xC0) != 0x80) return 0;
        return n;
    };
    std::string out;
    out.reserve(in.size());
    for (size_t i = in.starts_with("\xEF\xBB\xBF") ? 3 : 0; i < in.size();) {
        const auto c = static_cast<unsigned char>(in[i]);
        const size_t n = letter(i);
        if (c == '\f') out += '\n';
        else if (c == '\r') { if (i + 1 >= in.size() || in[i + 1] != '\n') out += '\n'; }
        else if (n > 1 || (n == 1 && (c >= 32 || c == '\n' || c == '\t'))) out.append(in, i, n);
        else if (n == 0 && c >= 0xA0) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        i += std::max<size_t>(1, n);
    }
    return out;
}

}  // namespace settings
