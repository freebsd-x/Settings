#pragma once
// What every page of Settings is made of.
#include "shared/protocol/system.h"
#include "xkit/application.h"
#include "xkit/dialog.h"
#include "xkit/theme.h"
#include "xkit/translator.h"
#include "xkit/widget.h"
#include "xkit/xbus_client.h"
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace settings {

using fbx::shared::XBusMessage;
using namespace fbx::xkit;
using W = std::shared_ptr<Widget>;
using Widgets = std::vector<W>;

// One thing to set. `id`: what it's opened by ("timezone"; shared/settings_index.h).
struct Row { std::string id; W widget; };
struct Section { std::string title; std::vector<Row> rows; };
struct Page { std::string id, icon, title; std::vector<Section> sections; };

// (Settings' words are given in English: shown in the desktop's language. What isn't in
// the catalog, as a name or a number, is shown as it is.)
inline std::shared_ptr<TextWidget> text(const std::string& s, float size = 13.0f) { return std::make_shared<TextWidget>(fbx::xkit::tr(s), size); }
// std::format in the desktop's language: the catalog's "{} free of {}" (its {} in its own
// order, as {0} {1}), or the English if the translation were broken.
template <class... A>
std::string trFormat(std::string_view english, const A&... a) {
    try { return std::vformat(fbx::xkit::tr(english), std::make_format_args(a...)); }
    catch (const std::format_error&) { return std::vformat(english, std::make_format_args(a...)); }
}
// A text field on a card: a box of its own, darker (lighter) than the card it's on,
// or it can't be seen there.
inline void boxed(TextInputWidget& f) {
    f.setPadding(8);
    f.setBorderRadius(radius::control);
    f.setBackgroundColor(ThemeRole::Background);   // (the window's: darker than a card, in either theme)
}
inline std::shared_ptr<Spacer> space(float w, float h) { return std::make_shared<Spacer>(w, h); }

// A title, what it does, and its switch or button at the right.
inline std::shared_ptr<ListTileWidget> tile(const std::string& title, const std::string& what, W at_right = nullptr) {
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text(title, textSize(TextRole::Subtitle)));
    if (!what.empty()) t->setSubtitle(text(what, textSize(TextRole::Body)));
    if (at_right) {
                if (at_right->accessibilityLabel().empty()) at_right->setAccessibilityLabel(fbx::xkit::tr(title));
        t->setTrailing(std::move(at_right));
    }
    return t;
}
// A title, and what's wider than a switch under it.
inline std::shared_ptr<ListTileWidget> choice(const std::string& title, W under) {
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text(title, textSize(TextRole::Subtitle))).setSubtitle(std::move(under));
    return t;
}
inline std::shared_ptr<FlexColumn> column(Widgets w, float gap = 6) {
    auto c = std::make_shared<FlexColumn>(std::move(w));
    c->setGap(gap);
    return c;
}
inline std::shared_ptr<FlexRow> line(Widgets w, float gap = 8) {
    auto r = std::make_shared<FlexRow>(std::move(w));
    r->setGap(gap);
    r->setCrossAxisAlignment(CrossAxisAlignment::Center);
    return r;
}

template <typename T>
T as(const XBusMessage& m) {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(m.payload_));
    T t{};
    std::memcpy(&t, m.payload_, sizeof(t));
    return t;
}
template <size_t N>
std::string str(const char (&c)[N]) { return std::string(c, ::strnlen(c, N)); }
template <size_t N>
void put(char (&c)[N], const std::string& s) { std::memset(c, 0, N); std::memcpy(c, s.data(), std::min(s.size(), N - 1)); }

// What's typed, if there's room for all of it: cut short it would be something else (a folder
// that isn't there, half a sentence). If there isn't, it says so, and nothing is to be sent.
template <size_t N>
bool fits(char (&c)[N], const std::string& s) {
    put(c, s);
    if (s.size() < N) return true;
    Dialog::alert("That's too long", "There isn't room for all of it, so nothing was changed. Try something shorter.");
    return false;
}

// Asks a service ("Pointer"), or tells it something. Nothing, before there's a connection.
extern XBusClient* g_bus;
using Answer = std::function<void(const XBusMessage&)>;
template <typename Op, typename T = uint32_t>
void call(const char* service, Op op, const T& what = {}, Answer then = nullptr) {
    if (!g_bus) return;
    g_bus->Call(std::string("com.freebsdx.") + service, static_cast<uint32_t>(op), {reinterpret_cast<const uint8_t*>(&what), sizeof(what)}, std::move(then));
}
template <typename Op>
bool is(const XBusMessage& m, const char* service, Op op) {
    return m.opcode_ == static_cast<uint32_t>(op) && str(m.service_name_) == std::string("com.freebsdx.") + service;
}

// A setting of the desktop's own, by its name (kept in its configuration).
inline void config(const std::string& key, const std::string& value) {
    fbx::shared::ConfigValue kv{};
    put(kv.key_, key);
    put(kv.value_, value);
    call("Configuration", 0x02u, kv);
}
inline void configured(const std::string& key, std::function<void(const std::string&)> then) {
    struct { char of[256]; } ask{};
    put(ask.of, key);
    call("Configuration", 0x01u, ask, [then = std::move(then)](const XBusMessage& m) {
        then(std::string(reinterpret_cast<const char*>(m.payload_), ::strnlen(reinterpret_cast<const char*>(m.payload_), sizeof(m.payload_))));
        XApplication::requestFrame();
    });
}
inline std::string minutes(uint32_t m) { return m < 60 ? trFormat("{} min", m) : m % 60 ? trFormat("{} h {} min", m / 60, m % 60) : trFormat("{} h", m / 60); }

}  // namespace settings
