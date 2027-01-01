#include "backgrounds.h"
#include "ui.h"
#include "xkit/translator.h"
#include "xrender/image_decoder.h"
#include <climits>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <vector>

namespace settings {

using namespace fbx::xkit;
namespace fs = std::filesystem;

namespace {
struct Own { const char* file; const char* name; };
constexpr Own kOwn[] = {
    {"glow", "Glow"}, {"blue", "Blue"}, {"horizon", "Horizon"}, {"daylight", "Daylight"},
    {"beam", "Beam"}, {"blade", "Blade"}, {"horizon-blue", "Horizon Blue"}, {"daylight-blue", "Daylight Blue"},
};
constexpr float kWide = 128.0f, kHigh = 72.0f;
}  // namespace

std::string backgroundsFolder() {
    std::vector<std::string> places;
    char self[PATH_MAX] = {};
    size_t len = sizeof(self) - 1;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    if (::sysctl(mib, 4, self, &len, nullptr, 0) == 0) {
        places.push_back(fs::path(self).parent_path().string() + "/../share/freebsdx/wallpapers");
        places.push_back(fs::path(self).parent_path().string() + "/../core/xserver/data/wallpapers");   // (the source tree)
    }
    places.push_back("/usr/local/share/freebsdx/wallpapers");
    for (const auto& p : places) {
        std::error_code ec;
        if (fs::exists(p + "/glow.png", ec)) return fs::weakly_canonical(p, ec).string();
    }
    return "";
}

std::shared_ptr<Widget> ownBackgrounds(std::function<void(const std::string&)> choose) {
    const std::string folder = backgroundsFolder();
    std::vector<std::shared_ptr<Widget>> rows, row;
    for (const Own& o : kOwn) {
        if (folder.empty()) break;
        const std::string path = folder + "/" + o.file + ".png";
        // The small copy, read now: before the sandbox, and not the whole picture eight times.
        std::ifstream in(folder + "/thumbs/" + o.file + ".png", std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), {});
        auto small = fbx::xrender::ImageDecoder::decodeBytes(bytes);
        std::error_code ec;
        if (!small || small->width_ == 0 || !fs::exists(path, ec)) continue;
        auto img = std::make_shared<ImageWidget>(std::move(small->pixels_), small->width_, small->height_);
        img->setFitMode(ImageFitMode::Cover);
        img->setFixedSize(kWide, kHigh);
        img->setBorderRadius(radius::control);
        auto tap = std::make_shared<ButtonWidget>(img, [choose, path] { choose(path); });
        tap->setPadding(2);
        tap->setBorderRadius(radius::control);      // (nothing of it is drawn: the ring when it has the keys)
        tap->setBackgroundColor(kTransparent);
        tap->setAccessibilityLabel(trf("Use the {0} background", {tr(o.name)}));
        if (!row.empty()) row.push_back(std::make_shared<Spacer>(8, 1));
        row.push_back(tap);
        if (row.size() == 7) {                       // (four and the spaces between)
            if (!rows.empty()) rows.push_back(std::make_shared<Spacer>(1, 8));
            rows.push_back(std::make_shared<FlexRow>(std::move(row)));
            row.clear();
        }
    }
    if (!row.empty()) {
        if (!rows.empty()) rows.push_back(std::make_shared<Spacer>(1, 8));
        rows.push_back(std::make_shared<FlexRow>(std::move(row)));
    }
    if (rows.empty()) return nullptr;
    return std::make_shared<FlexColumn>(std::move(rows));
}

}  // namespace settings
