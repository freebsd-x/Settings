#pragma once
#include <string>

// A proxy as it's written down and pasted: "http://proxy.example:3128/" is its name, proxy.example,
// and its port. (Kept whole, the address made of it was no address, and nothing was reached.)
namespace settings {

struct ProxyAddress { std::string host, port; };

// `port` is what the port's own field has: it stays, unless it's empty and the name has one.
inline ProxyAddress proxyAddress(std::string host, std::string port) {
    const auto trim = [](std::string& s) {
        const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
        s = a == std::string::npos ? "" : s.substr(a, b - a + 1);
    };
    trim(host);
    trim(port);
    if (const size_t at = host.find("://"); at != std::string::npos) host.erase(0, at + 3);
    while (!host.empty() && host.back() == '/') host.pop_back();
    const size_t colon = host.rfind(':'), first = host.find(':');
    if (!host.empty() && host[0] != '[' && colon != first) return {"[" + host + "]", port};       // 2001:db8::1, all of it a name
    if (colon != std::string::npos && (host[0] != '[' || host[colon - (colon > 0)] == ']')) {
        if (port.empty()) port = host.substr(colon + 1);
        host.erase(colon);
    }
    return {host, port};
}
// Is it one name or address? (No spaces, and nothing after a /.)
inline bool oneHost(const std::string& host) { return !host.empty() && host.find_first_of(" \t\r\n/@\"'") == std::string::npos; }

}  // namespace settings
