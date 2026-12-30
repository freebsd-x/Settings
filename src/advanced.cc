#include "advanced.h"
#include "proxy_address.h"
#include "xkit/translator.h"
#include "xkit/local_time.h"
#include "shared/icons.h"
#include "xkit/application.h"
#include "xkit/dialog.h"
#include <algorithm>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <cmath>
#include <ctime>
#include <format>
#include <iterator>

namespace settings {

using namespace fbx::shared;

namespace {

std::shared_ptr<ButtonWidget> button(const std::string& what, std::function<void()> go, const std::string& says = "") {
    auto b = std::make_shared<ButtonWidget>(fbx::xkit::tr(what), std::move(go));
    b->setPadding(8);
    if (!says.empty()) b->setAccessibilityLabel(fbx::xkit::tr(says));
    return b;
}
std::shared_ptr<TextInputWidget> field(const std::string& holds, float w) {
    auto f = std::make_shared<TextInputWidget>();
    boxed(*f);
    f->setPlaceholder(fbx::xkit::tr(holds));
    f->setAccessibilityLabel(fbx::xkit::tr(holds));
    f->setFixedSize(w, 36);
    return f;
}
// What can't be taken back is asked about.
std::function<void()> asks(std::string title, std::string message, std::string yes, std::function<void()> go) {
    // (In the desktop's language: words joined with a name come already translated, trf.)
    return [=] { Dialog::confirm(fbx::xkit::tr(title), fbx::xkit::tr(message), fbx::xkit::tr(yes), go); };
}
std::string when(std::time_t t) {
    if (t <= 0) return "";
    std::tm tm{};
    char s[64]{};
    if (::localtime_r(&t, &tm) && fbx::xkit::korean()) return fbx::xkit::localTime(tm, "", fbx::xkit::kMonthDay | fbx::xkit::kClock, XApplication::hour12());
    if (::localtime_r(&t, &tm)) std::strftime(s, sizeof(s), XApplication::hour12() ? "%e %b, %l:%M %p" : "%e %b, %H:%M", &tm);
    return s;
}
std::string joined(std::initializer_list<std::string> parts) {
    std::string s;
    for (const auto& p : parts) if (!p.empty()) s += (s.empty() ? "" : "  ·  ") + p;
    return s;
}
constexpr int8_t kEq[4][5] = {{0, 0, 0, 0, 0}, {6, 3, 0, -1, -1}, {-2, -1, 3, 4, 2}, {4, 2, 0, 1, 3}};
constexpr const char* kBands[] = {"Bass", "Low middle", "Middle", "High middle", "Treble"};
constexpr int kEvery[] = {300, 900, 1800, 3600, 86400};

// What the desktop has, into its fields: unless something typed (or chosen, `touched`) there
// isn't saved yet, which stays, all of it. Were they filled?
bool fill(std::vector<std::string>& given, const std::vector<std::pair<std::shared_ptr<TextInputWidget>, std::string>>& now, bool touched = false) {
    given.resize(now.size());
    bool typed = false, saved = true;                         // saved: what's in them is what the desktop has now
    for (size_t i = 0; i < now.size(); ++i) {
        typed = typed || now[i].first->text() != given[i];
        saved = saved && now[i].first->text() == now[i].second;
        given[i] = now[i].second;
    }
    if (touched || (typed && !saved)) return false;
    for (const auto& [field, text] : now) field->setText(text);
    return true;
}

}  // namespace

// ── Lists ───────────────────────────────────────────────────────────────────────

Advanced::List& Advanced::list(const std::string& id, std::string none, std::function<void()> load, bool open) {
    List& l = lists_[id];
    l.none = std::move(none);
    l.load = std::move(load);
    l.open = open;
    l.rows = std::make_shared<Part>([this, id]() -> W {
        const List& now = lists_[id];
        auto c = std::make_shared<FlexColumn>(Widgets(now.now.begin(), now.now.end()));
        c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        return c;
    });
    return l;
}

W Advanced::listed(const std::string& id, const std::string& title, const std::string& what, std::string none, std::function<void()> load) {
    List& l = list(id, std::move(none), std::move(load), false);
    l.show = button("Show", [this, id] {
        List& now = lists_[id];
        now.open = !now.open;
        now.show->setText(fbx::xkit::tr(now.open ? "Hide" : "Show"));
        if (now.open) reload(id);
        else clear(now);
        XApplication::requestFrame();
    }, fbx::xkit::trf("Show {0}", {fbx::xkit::tr(title)}));
    auto c = std::make_shared<FlexColumn>(Widgets{tile(title, what, l.show), l.rows});
    c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    return c;
}

void Advanced::reload(const std::string& id) {
    const auto it = lists_.find(id);
    if (it == lists_.end() || !it->second.open || !it->second.load) return;
    ++it->second.asked;
    it->second.coming.clear();
    it->second.keys.clear();
    it->second.load();
}

void Advanced::add(List& l, const std::string& key, W row) {
    // (The first may have no line over it: its row goes on as it is when it becomes the first.)
    row->setKey("row");
    Widgets in;
    if (!l.coming.empty() || l.show) in.push_back(std::make_shared<DividerWidget>(0.5f));
    in.push_back(std::move(row));
    auto one = std::make_shared<FlexColumn>(std::move(in));
    one->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    const int before = l.keys[key]++;                         // (two connections to one place)
    one->setKey(before ? key + "\n" + std::to_string(before) : key);
    l.coming.push_back(std::move(one));
}

void Advanced::sent(const std::string& service, Fields fields) {
    auto& now = sent_[service];
    now.clear();
    for (auto& f : fields) now.emplace_back(f, f->text());
}

void Advanced::taken(const std::string& service) {
    const auto now = std::exchange(sent_[service], {});
    for (const auto& [f, what] : now) if (f->text() != what) return;
    for (const auto& [f, what] : now) f->setText("");
}

void Advanced::clear(List& l) {
    ++l.asked;
    l.now.clear();
    l.coming.clear();
    l.rows->rebuild();
}

template <typename P, typename Op, typename Each>
void Advanced::pages(const std::string& id, const char* service, Op op, Each each, uint32_t most, uint32_t page) {
    const uint32_t asked = lists_[id].asked;
    call(service, op, page, [=, this](const XBusMessage& m) {
        List& l = lists_[id];
        if (asked != l.asked) return;
        const auto p = as<P>(m);
        each(p, l);
        if (p.has_more_ && page + 1 < most) return pages<P>(id, service, op, each, most, page + 1);
        if (p.has_more_) add(l, "\nmore", tile(trFormat("There are {} in all.", p.total_), ""));
        if (l.coming.empty()) l.coming.push_back(tile(l.none, ""));
        l.now = std::exchange(l.coming, {});
        l.rows->rebuild();
    });
}
// (Some answers have several in one.)
template <typename P, typename Op, typename Each>
void Advanced::entries(const std::string& id, const char* service, Op op, Each each, uint32_t most) {
    pages<P>(id, service, op, [each](const P& p, List& l) {
        for (uint32_t i = 0; i < std::min<uint32_t>(p.count_, std::size(p.entries_)); ++i) each(p.entries_[i], l);
    }, most);
}

// ── The Advanced page ───────────────────────────────────────────────────────────

Page Advanced::page() {
    // Network
    proxy_host_ = field("Its name or address", 220);
    proxy_port_ = field("Port", 80);
    proxy_not_ = field("Not for these (commas between them)", 310);
    proxy_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("None"), fbx::xkit::tr("This one")}, 0, nullptr);
    auto proxy_save = button("Save", [this] {
        ProxyConfig p = proxy_now_;
        p.mode_ = proxy_->selected() == 1 ? 2 : 0;
        const ProxyAddress to = proxyAddress(proxy_host_->text(), proxy_port_->text());
        if (!fits(p.http_host_, to.host) || !fits(p.no_proxy_, proxy_not_->text())) return;
        const int port = std::atoi(to.port.c_str());
        if (p.mode_ && (!oneHost(to.host) || port < 1 || port > 65535)) {
            Dialog::alert("The proxy isn't saved", "It needs a name or an address, and a port from 1 to 65535.");
            return;
        }
        p.http_port_ = p.https_port_ = static_cast<uint16_t>(std::clamp(port, 0, 65535));
        call("Proxy", ProxyOpcode::SetConfig, p);
    }, "Save the proxy");
    dns_ = field("First server, as 9.9.9.9", 200);
    dns2_ = field("Second server", 200);
    auto dns_save = button("Save", [this] {
        if (dns_->text().empty() && !dns2_->text().empty()) { Dialog::alert("The servers aren't saved", "The first one needs an address."); return; }
        DnsResolverConfig c = dns_now_;
        if (!fits(c.primary_, dns_->text()) || !fits(c.secondary_, dns2_->text())) return;
        for (const std::string& s : {dns_->text(), dns2_->text()}) {
            in6_addr to;                                           // (room for either kind)
            if (s.empty() || ::inet_pton(AF_INET, s.c_str(), &to) == 1 || ::inet_pton(AF_INET6, s.c_str(), &to) == 1) continue;
            Dialog::alert("The servers aren't saved", "One of them isn't a valid address.");
            return;
        }
        call("DnsConfig", DnsConfigOpcode::SetConfig, c);
    }, "Save the name servers");
    const auto part = [this](W (Advanced::*what)()) { return std::make_shared<Part>([this, what] { return (this->*what)(); }); };
    firewall_row_ = part(&Advanced::firewall);
    adblock_row_ = part(&Advanced::adblock);
    ntp_row_ = part(&Advanced::clock);
    login_row_ = part(&Advanced::login);
    auto block = button("Block", asks("Block everything coming in?", "Nothing on the network can then connect to this computer, remote login included. Turning the firewall off or on again undoes it.",
                                      "Block", [] { call("Firewall", FirewallOpcode::BlockAllInbound); }), "Block everything coming in");
    auto wol_name = field("Its name", 150), wol_mac = field("Its address, as 00:11:22:33:44:55", 270);
    auto wol_add = button("Add", [this, wol_name, wol_mac] {
        if (wol_name->text().empty() || wol_mac->text().size() != 17) { Dialog::alert("It isn't added", "It needs a name, and a network address such as 00:11:22:33:44:55."); return; }
        WakeOnLanTarget t{};
        if (!fits(t.name_, wol_name->text())) return;
        put(t.mac_, wol_mac->text());
        sent("WakeOnLan", {wol_name, wol_mac});
        call("WakeOnLan", WakeOnLanOpcode::AddTarget, t, [this](const XBusMessage&) { reload("wake"); });
    }, "Add a computer to wake");
    list("wake", "None yet. A computer that's asleep can be woken over the network, if it's set to.", [this] {
        pages<WakeOnLanPage>("wake", "WakeOnLan", WakeOnLanOpcode::ListTargets, [this](const WakeOnLanPage& p, List& l) {
            if (!p.valid_) return;
            const std::string name = str(p.name_), mac = str(p.mac_);
            if (const auto& new_one = sent_["WakeOnLan"]; !new_one.empty() && new_one[0].second == name && new_one[1].second == mac) taken("WakeOnLan");
            add(l, name, tile(name, mac, line({button("Wake", [mac] { WakeOnLanRequest r{}; put(r.mac_, mac); call("WakeOnLan", WakeOnLanOpcode::Send, r); }, fbx::xkit::trf("Wake {0}", {name})),
                                         button(ICON_CLOSE, [this, name] { WakeOnLanRemoveRequest r{}; put(r.name_, name);
                                             call("WakeOnLan", WakeOnLanOpcode::RemoveTarget, r, [this](const XBusMessage&) { reload("wake"); }); }, fbx::xkit::trf("Remove {0}", {name}))})));
        });
    }, true);

    // System
    auto services = listed("services", "Services", "Programs that run in the background", "None.", [this] {
        entries<ServicePage>("services", "Services", ServiceOpcode::ListServices, [](const ServiceEntry& e, List& l) {
            const std::string name = str(e.name_);
            const bool on = str(e.state_) == "running";
            ServiceRequest r{};
            put(r.name_, name);
            auto b = on ? button("Stop", asks(fbx::xkit::trf("Stop {0}?", {name}), "What needs it stops working until it's started again, or the computer is restarted.", "Stop",
                                              [r] { call("Services", ServiceOpcode::StopService, r); }), fbx::xkit::trf("Stop {0}", {name}))
                        : button("Start", [r] { call("Services", ServiceOpcode::StartService, r); }, fbx::xkit::trf("Start {0}", {name}));
            add(l, name, tile(name, on ? trFormat("Running (process {})", e.pid_) : "Not running", b));
        });
    });
    auto boots = listed("boots", "Boot environments", "Copies of the system to start from", "None.", [this] {
        entries<BePage>("boots", "BootEnv", BeOpcode::ListBE, [](const BeEntry& e, List& l) {
            const std::string name = str(e.name_);
            BeActionRequest r{};
            put(r.name_, name);
            r.entry_id_ = e.entry_id_;
            auto what = line({});
            if (!e.next_boot_) what->addChild(button("Use Next", asks(fbx::xkit::trf("Start from {0}?", {name}), "The next time the computer starts, it starts from this copy. What's running now stays as it is.", "Use Next",
                                                                      [r] { call("BootEnv", BeOpcode::ActivateBE, r); }), fbx::xkit::trf("Use {0} next time", {name})));
            if (!e.next_boot_ && !e.active_) what->addChild(button("Delete", asks(fbx::xkit::trf("Delete {0}?", {name}), "This copy of the system is gone then. It can't be undone.", "Delete",
                                                                                  [r] { call("BootEnv", BeOpcode::DeleteBE, r); }), fbx::xkit::trf("Delete {0}", {name})));
            add(l, std::to_string(e.entry_id_) + name, tile(name, joined({str(e.created_), e.active_ ? fbx::xkit::tr("In use now") : "", e.next_boot_ ? fbx::xkit::tr("Used next time") : ""}), what));
        });
    });
    auto modules = listed("modules", "Kernel modules", "Drivers and other parts of the system's core", "None.", [this] {
        entries<KmodPage>("modules", "KernelModules", KmodOpcode::ListModules, [](const KmodEntry& e, List& l) {
            const std::string name = str(e.name_);
            KmodUnloadRequest r{};
            put(r.name_, name);
            add(l, name, tile(name, std::format("{} KB", e.size_kb_), e.refs_ ? nullptr : button("Unload", asks(fbx::xkit::trf("Unload {0}?", {name}), "What it drives stops working until the computer is restarted.", "Unload",
                                                                                                         [r] { call("KernelModules", KmodOpcode::UnloadModule, r); }), fbx::xkit::trf("Unload {0}", {name}))));
        }, 120);
    });
    auto jails = listed("jails", "Jails", "Parts of the system that run apart from the rest", "None is running.", [this] {
        entries<JailPage>("jails", "Jails", JailOpcode::ListJails, [](const JailEntry& e, List& l) {
            const std::string name = str(e.hostname_);
            JailStopRequest r{};
            r.jid_ = e.jid_;
            add(l, std::to_string(e.jid_), tile(name, str(e.ip_), button("Stop", asks(fbx::xkit::trf("Stop {0}?", {name}), "All the programs in it are ended.", "Stop", [r] { call("Jails", JailOpcode::StopJail, r); }), fbx::xkit::trf("Stop {0}", {name}))));
        });
    });
    auto cron = listed("cron", "Timed commands", "What runs by itself at certain times (your crontab)", "None.", [this] {
        entries<CronPage>("cron", "CronJobs", CronOpcode::ListJobs, [](const CronEntry& e, List& l) {
            const std::string what = str(e.command_);
            auto on = std::make_shared<SwitchWidget>(e.enabled_ != 0, [id = e.job_id_](bool v) { call("CronJobs", CronOpcode::SetJobEnabled, CronJobToggleRequest{id, v ? 1u : 0u, {}}); });
            on->setAccessibilityLabel(what);
            CronRunRequest r{};
            r.job_id_ = e.job_id_;
            add(l, std::to_string(e.job_id_) + what, tile(what, str(e.schedule_), line({button("Run Now", [r] { call("CronJobs", CronOpcode::RunNow, r); }, fbx::xkit::trf("Run {0} now", {what})), on})));
        });
    });
    auto keys = listed("sshkeys", "Keys for remote login", "Who may log in without a password", "None.", [this] {
        entries<SshKeyPage>("sshkeys", "SshKeys", SshKeyOpcode::ListKeys, [](const SshKeyEntry& e, List& l) {
            const std::string name = e.comment_[0] ? str(e.comment_) : "A key without a name";
            SshKeyRemoveRequest r{};
            r.key_id_ = e.key_id_;
            add(l, std::to_string(e.key_id_) + name + str(e.algo_), tile(name, str(e.algo_), button("Remove", asks("Remove this key?", fbx::xkit::trf("Whoever has “{0}” can't log in with it any more.", {name}), "Remove",
                                                                  [r] { call("SshKeys", SshKeyOpcode::RemoveKey, r); }), fbx::xkit::trf("Remove {0}", {name}))));
        });
    });
    auto env_name = field("Name", 160), env_value = field("Value", 260);
    auto env_add = button("Set", [this, env_name, env_value] {
        if (env_name->text().empty()) return;
        EnvSetRequest r{};
        if (!fits(r.key_, env_name->text()) || !fits(r.value_, env_value->text())) return;
        sent("EnvVars", {env_name, env_value});
        call("EnvVars", EnvVarOpcode::SetVar, r);
    }, "Set the variable");
    auto env = listed("env", "Environment variables", "What programs started from the desktop are given", "None.", [this] {
        entries<EnvVarPage>("env", "EnvVars", EnvVarOpcode::ListVars, [](const EnvVarEntry& e, List& l) {
            EnvUnsetRequest r{};
            put(r.key_, str(e.key_));
            r.entry_id_ = e.entry_id_;
            add(l, std::to_string(e.entry_id_) + str(e.key_), tile(str(e.key_), str(e.value_), e.readonly_ ? nullptr : button("Remove", [r] { call("EnvVars", EnvVarOpcode::UnsetVar, r); }, fbx::xkit::trf("Remove {0}", {str(e.key_)}))));
        });
    });

    // Looking for problems
    auto log = listed("log", "System log", "What the system wrote last", "Nothing that you may read.", [this] {
        pages<SysLogPageFlat>("log", "SysLog", SysLogOpcode::GetEntries, [](const SysLogPageFlat& p, List& l) {
            if (p.valid_) add(l, std::to_string(p.timestamp_) + str(p.message_), tile(str(p.message_), joined({when(p.timestamp_), str(p.facility_), p.level_ <= 3 ? fbx::xkit::tr("Error") : p.level_ == 4 ? fbx::xkit::tr("Warning") : ""})));
        }, 100);
    });
    auto crashes = listed("crashes", "Crash reports", "Programs that stopped by themselves", "None.", [this] {
        entries<CrashReportPage>("crashes", "CrashReporter", CrashOpcode::ListReports, [this](const CrashReport& e, List& l) {
            CrashDeleteRequest r{};
            r.report_id_ = e.report_id_;
            add(l, std::to_string(e.report_id_), tile(str(e.app_), joined({str(e.signal_), when(static_cast<std::time_t>(e.timestamp_))}),
                        button("Delete", [this, r] { call("CrashReporter", CrashOpcode::DeleteReport, r); XApplication::post([this] { reload("crashes"); }); }, fbx::xkit::trf("Delete the report of {0}", {str(e.app_)}))));
        });
    });
    auto logins = listed("logins", "Security events", "Who logged in, and who tried to", "None.", [this] {
        entries<SecurityEventPage>("logins", "Security", SecurityOpcode::ListEvents, [](const SecurityEvent& e, List& l) {
            add(l, std::to_string(e.timestamp_) + str(e.user_) + str(e.source_) + str(e.type_), tile(str(e.user_).empty() ? str(e.type_) : str(e.user_), joined({e.success_ ? fbx::xkit::tr("Let in") : fbx::xkit::tr("Refused"), str(e.type_), str(e.source_), when(static_cast<std::time_t>(e.timestamp_))})));
        });
    });
    auto sessions = listed("sessions", "Logged in now", "At this computer or from another", "Nobody.", [this] {
        entries<SessionPage>("sessions", "Sessions", SessionOpcode::ListSessions, [](const SessionEntry& e, List& l) {
            const std::string who = str(e.user_);
            SessionKillRequest r{};
            r.session_id_ = e.session_id_;
            add(l, std::to_string(e.session_id_), tile(who, joined({str(e.type_), str(e.source_), when(static_cast<std::time_t>(e.login_time_))}),
                        str(e.type_) == "graphical" ? nullptr : button("End", asks(fbx::xkit::trf("End this login of {0}?", {who}), "The programs started in it are ended, without saving.", "End",
                                                                                  [r] { call("Sessions", SessionOpcode::KillSession, r); }), fbx::xkit::trf("End the login of {0}", {who}))));
        });
    });
    auto drives = listed("drives", "Disk health", "What the disks say about themselves", "No disk tells.", [this] {
        entries<SmartPage>("drives", "Smart", SmartOpcode::ListDrives, [](const SmartDrive& d, List& l) {
            const std::string health = str(d.health_);
            add(l, str(d.name_), tile(str(d.name_), joined({health == "PASSED" ? fbx::xkit::tr("Healthy") : health == "FAILED" ? fbx::xkit::tr("Failing: copy what's on it") : health.empty() ? fbx::xkit::tr("It doesn't say") : health,
                                              d.temp_c_ == INT32_MIN ? "" : std::format("{} °C", d.temp_c_), d.power_on_hours_ ? trFormat("On for {} hours", d.power_on_hours_) : "",
                                              d.reallocated_ ? trFormat("{} bad places replaced", d.reallocated_) : ""})));
        });
    });
    auto heat = listed("heat", "Temperatures", "How warm it is inside", "Nothing measures it.", [this] {
        pages<ThermalZonePage>("heat", "Thermal", ThermalOpcode::GetZones, [](const ThermalZonePage& p, List& l) {
            if (p.valid_) add(l, str(p.label_), tile(str(p.label_), joined({std::format("{} °C", p.temp_c_), p.fan_rpm_ ? trFormat("Fan {} turns a minute", p.fan_rpm_) : ""})));
        });
    });
    auto connections = listed("connections", "Open connections", "Which programs talk to what", "None.", [this] {
        entries<ConnPage>("connections", "NetConns", NetConnOpcode::ListConns, [](const ConnEntry& e, List& l) {
            add(l, str(e.proto_) + str(e.local_) + " " + str(e.remote_), tile(str(e.remote_) == "-" || str(e.remote_).empty() ? fbx::xkit::trf("Waiting at {0}", {str(e.local_)}) : str(e.remote_),
                        joined({str(e.proto_), str(e.state_), fbx::xkit::trf("From {0}", {str(e.local_)}), e.pid_ ? fbx::xkit::trf("Process {0}", {std::to_string(e.pid_)}) : ""})));
        });
    });

    return {"advanced", ICON_SLIDERS, "Advanced", {
        {"", {{"", tile("For people who know what these do", "A wrong setting here can cut off the network, or stop something you need.")}}},
        {"Network", {{"firewall", firewall_row_},
                     {"", tile("Block everything coming in", "In an emergency, or on a network you don't trust", block)},
                     {"dns", choice("Name servers (DNS)", column({text("They find the address for a name such as freebsd.org. Leave both empty to use the network's own.", textSize(TextRole::Body)), line({dns_, dns2_, dns_save})}))},
                     {"adblock", adblock_row_},
                     {"proxy", choice("Proxy", column({text("For apps started after this. Not every app uses it.", textSize(TextRole::Body)), proxy_, line({proxy_host_, proxy_port_}), line({proxy_not_, proxy_save})}))},
                     {"ntp", ntp_row_},
                     {"ssh", login_row_},
                     {"wake", choice("Wake another computer", column({lists_["wake"].rows, line({wol_name, wol_mac, wol_add})}))}}},
        {"The System", {{"services", services}, {"boots", boots}, {"modules", modules}, {"jails", jails}, {"cron", cron}, {"sshkeys", keys},
                        {"env", env}, {"", choice("Set a variable", line({env_name, env_value, env_add}))}}},
        {"Looking for Problems", {{"log", log}, {"crashes", crashes}, {"logins", logins}, {"sessions", sessions}, {"drives", drives}, {"heat", heat}, {"connections", connections}}},
    }};
}

// Its switches. Each says what's known (…_now_): a press changes that at once, and the desktop
// tells how it is after every change, made or refused.

W Advanced::firewall() {
    const auto& s = firewall_now_;
    return tile("Firewall", s.block_all_ ? "On: nothing coming in is let through" : s.enabled_ ? "On, with the rules in /etc/pf.conf" : s.unknown_ ? "It can't be told whether it's on" : "Off",
                std::make_shared<SwitchWidget>(s.enabled_ != 0, [this](bool on) {
        firewall_now_.enabled_ = on;
        firewall_now_.block_all_ = 0;                         // (either way that's undone)
        firewall_row_->rebuild();
        call("Firewall", FirewallOpcode::SetEnabled, FirewallEnableRequest{on ? 1u : 0u, {}});
    }));
}

W Advanced::adblock() {
    const auto& s = adblock_now_;
    auto on = std::make_shared<SwitchWidget>(s.enabled_ != 0, [this](bool v) {
        adblock_now_.enabled_ = v;
        adblock_row_->rebuild();
        call("AdBlock", AdBlockOpcode::SetEnabled, AdBlockEnableRequest{v ? 1u : 0u, {}});
    });
    on->setAccessibilityLabel(fbx::xkit::tr("Block advertising"));
    return tile("Block advertising", s.updating_ ? "Getting the list…" : s.domain_count_ ? trFormat("{} places on the list, from {}", s.domain_count_, str(s.list_updated_)) : "It needs a list first: Update List gets one",
                line({button("Update List", [] { call("AdBlock", AdBlockOpcode::UpdateList); }), on}));
}

W Advanced::clock() {
    const auto& s = ntp_now_;
    return tile("Set the clock from the internet", !s.enabled_ ? "Off: the clock may go wrong by and by" : joined({fbx::xkit::tr(s.synced_ ? "The clock is right" : "Asking…"), str(s.server_)}),
                std::make_shared<SwitchWidget>(s.enabled_ != 0, [this](bool on) {
        ntp_now_.enabled_ = on;
        ntp_now_.synced_ = 0;
        ntp_row_->rebuild();
        call("NTP", NtpOpcode::SetEnabled, NtpRequest{on ? 1u : 0u, {}});
    }));
}

W Advanced::login() {
    const auto& s = login_now_;
    return tile("Remote login", !s.enabled_ ? "Off: nobody can log in from another computer" : trFormat("On, at port {}. Logged in from elsewhere: {}", s.port_, s.sessions_),
                std::make_shared<SwitchWidget>(s.enabled_ != 0, [this](bool on) {
        const auto go = [](bool v) { call("RemoteLogin", RemoteLoginOpcode::SetEnabled, RemoteLoginRequest{v ? 1u : 0u, {}}); };
        login_row_->rebuild();                                // (on only once the desktop says so)
        if (!on) return go(false);
        Dialog::confirm("Turn on remote login?", "Anyone who can reach this computer and knows a password or has a key can then log in, with ssh.", "Turn On", [go] { go(true); });
    }));
}

// ── On the other pages ──────────────────────────────────────────────────────────

std::vector<Section> Advanced::network() {
    list("savedwifi", "None yet.", [this] {
        pages<SavedWifiPage>("savedwifi", "SavedWifi", SavedWifiOpcode::ListSaved, [](const SavedWifiPage& p, List& l) {
            if (!p.valid_) return;
            const std::string name = str(p.ssid_);
            auto on = std::make_shared<SwitchWidget>(p.auto_connect_ != 0, [name](bool v) {
                SavedWifiAutoConnectRequest r{};
                put(r.ssid_, name);
                r.auto_connect_ = v;
                call("SavedWifi", SavedWifiOpcode::SetAutoConnect, r);
            });
            on->setAccessibilityLabel(fbx::xkit::trf("Join {0} by itself", {name}));
            add(l, name, tile(name, joined({fbx::xkit::tr(p.security_type_ ? "With a password" : "Open to all"), p.last_connected_ ? fbx::xkit::trf("Last used {0}", {when(p.last_connected_)}) : ""}),
                        line({button("Forget", asks(fbx::xkit::trf("Forget {0}?", {name}), "Its password has to be typed again to join it.", "Forget",
                                                    [name] { SavedWifiForgetRequest r{}; put(r.ssid_, name); call("SavedWifi", SavedWifiOpcode::ForgetNetwork, r); }), fbx::xkit::trf("Forget {0}", {name})), on})));
        });
    }, true);
    auto host = field("Computer, as nas.local", 190), share = field("Folder on it", 170), at = field("Where to show it, as /mnt/nas", 220);
    auto mount = button("Connect", [=] {
        if (host->text().empty() || share->text().empty() || at->text().empty()) { Dialog::alert("It isn't connected", "It needs the computer, the folder on it, and where to show it."); return; }
        NetworkShareMountRequest r{};
        if (!fits(r.host_, host->text()) || !fits(r.share_, share->text()) || !fits(r.mountpoint_, at->text())) return;
        r.protocol_ = 1;                                       // (NFS. Windows's are opened in Files, and not with SMB1.)
        call("NetworkShare", NetworkShareMountOpcode::Mount, r);
    }, "Connect the shared folder");
    auto shares = listed("shares", "Shared folders", "Folders of other computers, connected to this one", "None.", [this] {
        pages<NetworkShareMountPage>("shares", "NetworkShare", NetworkShareMountOpcode::ListShares, [](const NetworkShareMountPage& p, List& l) {
            if (!p.valid_) return;
            NetworkShareRequest r{};
            r.share_id_ = p.share_id_;
            const std::string name = fbx::xkit::trf("{0} on {1}", {str(p.share_), str(p.host_)});
            add(l, std::to_string(p.share_id_), tile(name, joined({str(p.mountpoint_), p.mounted_ ? fbx::xkit::tr("Connected") : fbx::xkit::tr("Not connected")}),
                        p.mounted_ ? button("Disconnect", [r] { call("NetworkShare", NetworkShareMountOpcode::Unmount, r); }, fbx::xkit::trf("Disconnect {0}", {name})) : nullptr));
        });
    });
    auto sync = listed("sync", "Folders kept the same (Syncthing)", "On this computer and others", "Syncthing isn't set up.", [this] {
        entries<FileSyncPage>("sync", "FileSync", FileSyncOpcode::ListJobs, [](const FileSyncEntry& e, List& l) {
            FileSyncActionRequest r{};
            put(r.name_, str(e.name_));
            const bool paused = e.state_ == 2;
            add(l, str(e.name_), tile(str(e.name_), joined({str(e.path_), paused ? fbx::xkit::tr("Paused") : e.state_ == 1 ? trFormat("{}% done", e.progress_) : e.state_ == 3 ? fbx::xkit::tr("It has a problem") : fbx::xkit::tr("Up to date")}),
                        button(paused ? "Go On" : "Pause", [r, paused] { call("FileSync", paused ? FileSyncOpcode::ResumeJob : FileSyncOpcode::PauseJob, r); }, fbx::xkit::trf(paused ? "Go on with {0}" : "Pause {0}", {str(e.name_)}))));
        });
    });
    auto nfs = text("This is for NFS. Folders shared by Windows or a network disk are opened in Files, with \"Shared folder…\" at the side.", textSize(TextRole::Body));
    nfs->setWrap(true);                          // (a long sentence, in a column: it has the card's width)
    return {{"Networks It Knows", {{"savedwifi", lists_["savedwifi"].rows}}},
            {"Other Computers", {{"shares", shares}, {"", choice("Connect a shared folder", column({nfs,
                                                                                                            line({host, share}), line({at}), line({mount})}))}, {"sync", sync}}}};
}

Section Advanced::display() {
    colours_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("Normal (sRGB)"), fbx::xkit::tr("Display P3"), fbx::xkit::tr("Adobe RGB")}, 0,
                                                        [](int i) { if (i >= 0) call("ColorProfile", ColorProfileOpcode::SetProfile, ColorProfileRequest{static_cast<uint32_t>(i), {}}); }, 130.0f);
    return {"Colours", {{"colourprofile", choice("What this screen can show", column({text("Choose another than Normal only if the screen's maker says so", textSize(TextRole::Body)), colours_}))}}};
}

void Advanced::sendRotation() {
    const int i = std::clamp(rotate_every_->selected(), 0, static_cast<int>(std::size(kEvery)) - 1);
    config("shell.rotate", std::format("{}|{}|{}", rotate_->value() ? 1 : 0, kEvery[i], rotate_folder_));
    rotate_says_->setText(rotate_folder_.empty() ? fbx::xkit::tr("Choose a folder of pictures first") : rotate_folder_);
    XApplication::requestFrame();
}

Section Advanced::rotation() {
    rotate_says_ = text("", textSize(TextRole::Body));
    rotate_ = std::make_shared<SwitchWidget>(false, [this](bool on) {
        if (on && rotate_folder_.empty()) { rotate_->setValue(false); Dialog::alert("Choose a folder first", "The wallpaper changes to the next picture in it."); return; }
        sendRotation();
    });
    rotate_->setAccessibilityLabel(fbx::xkit::tr("Another wallpaper now and then"));
    rotate_every_ = std::make_shared<DropdownWidget>(std::vector<std::string>{fbx::xkit::tr("Every 5 minutes"), fbx::xkit::tr("Every 15 minutes"), fbx::xkit::tr("Every 30 minutes"), fbx::xkit::tr("Every hour"), fbx::xkit::tr("Every day")}, 2, [this](int) { sendRotation(); });
    rotate_every_->setAccessibilityLabel(fbx::xkit::tr("How often"));
    auto pick = button("Choose a Folder…", [this] {
        FileChooserRequest r{};
        r.opcode_ = static_cast<uint32_t>(FileChooserOpcode::OpenFile);
        put(r.title_, "Choose a picture in the folder");
        put(r.filter_mime_, "image/*");
        // (The desktop numbers it, and says the number at once: the answer has that one.)
        folder_asked_ = 0;
        call("FileChooser", FileChooserOpcode::OpenFile, r, [this](const XBusMessage& m) { folder_asked_ = as<FileChooserResponse>(m).request_id_; });
    });
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text("Another wallpaper now and then", textSize(TextRole::Subtitle))).setSubtitle(rotate_says_).setTrailing(rotate_);
    return {"Changing by Itself", {{"rotate", t}, {"", line({rotate_every_, pick})}}};
}

void Advanced::sendEq() {
    AudioEqConfig c{};
    c.preset_ = 4;
    for (int i = 0; i < 5; ++i) c.gains_[i] = static_cast<int8_t>(std::lround(bands_[i]->value()));
    for (uint8_t p = 0; p < 4; ++p) if (std::equal(std::begin(kEq[p]), std::end(kEq[p]), c.gains_)) c.preset_ = p;
    eq_->setSelected(c.preset_);
    call("AudioEq", AudioEqOpcode::SetEq, c);
}

std::vector<Section> Advanced::sound() {
    eq_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("Flat"), fbx::xkit::tr("Bass"), fbx::xkit::tr("Voices"), fbx::xkit::tr("Games"), fbx::xkit::tr("My own")}, 0, [this](int p) {
        if (p < 0 || p > 3) return;
        for (int i = 0; i < 5; ++i) bands_[i]->setValue(kEq[p][i]);
        sendEq();
    }, 84.0f);
    auto all = column({eq_, space(1, 4)});
    for (int i = 0; i < 5; ++i) {
        bands_[i] = std::make_shared<SliderWidget>(0.0f, -12.0f, 12.0f, [this](float) { sendEq(); });
        bands_[i]->setAccessibilityLabel(kBands[i]);
        bands_[i]->setFixedSize(260, 24);
        auto name = text(kBands[i], textSize(TextRole::Body));
        name->setFixedSize(100, 0);
        all->addChild(line({name, bands_[i]}));
    }
    const auto send = [this] {
        SystemSoundsRequest r{};
        r.enabled_ = sounds_->value();
        r.volume_pct_ = static_cast<uint32_t>(std::lround(sounds_loud_->value()));
        call("SystemSounds", SystemSoundsOpcode::SetState, r);
    };
    sounds_ = std::make_shared<SwitchWidget>(true, [send](bool) { send(); });
    sounds_loud_ = std::make_shared<SliderWidget>(70.0f, 0.0f, 100.0f, [send](float) { send(); });
    sounds_loud_->setAccessibilityLabel(fbx::xkit::tr("How loud the desktop's sounds are"));
    sounds_loud_->setFixedSize(260, 24);
    const auto send_mono = [this] { call("MonoAudio", MonoAudioOpcode::SetState, MonoAudioRequest{mono_->value() ? 1u : 0u, static_cast<uint32_t>(std::lround(balance_->value())), {}}); };
    mono_ = std::make_shared<SwitchWidget>(false, [send_mono](bool) { send_mono(); });
    balance_ = std::make_shared<SliderWidget>(50.0f, 0.0f, 100.0f, [send_mono](float) { send_mono(); });
    balance_->setAccessibilityLabel(fbx::xkit::tr("Balance, left to right"));
    balance_->setFixedSize(220, 24);
    return {{"Left and Right", {{"mono", tile("The same on both sides", "For one ear, or one loudspeaker", mono_)}, {"", choice("Balance", line({text("Left"), balance_, text("Right")}))}}},
            {"Equalizer", {{"equalizer", choice("Make some tones louder", all)}}},
            {"The Desktop's Sounds", {{"systemsounds", tile("Play sounds", "For a notification, an alarm and the like", sounds_)}, {"", choice("How loud", sounds_loud_)}}}};
}

Section Advanced::battery() {
    health_says_ = text("", textSize(TextRole::Body));
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text("Battery health", textSize(TextRole::Subtitle))).setSubtitle(health_says_);
    return {"What Uses It", {{"batteryhealth", t}, {"energy", listed("energy", "Energy by app", "Over the last half minute", "Nothing uses much.", [this] {
        entries<EnergyPage>("energy", "Energy", EnergyOpcode::ListUsage, [](const EnergyEntry& e, List& l) {
            constexpr const char* kHow[] = {"Little", "Some", "Much", "Very much"};
            add(l, str(e.app_name_), tile(str(e.app_name_), joined({fbx::xkit::tr(kHow[std::min(e.impact_, 3u)]), trFormat("{}% of the processor", e.cpu_avg_pct_)})));
        }, 7);
    })}}};
}

Section Advanced::gestures() {
    const auto send = [this] { if (gestures_known_) call("Gesture", GestureOpcode::SetConfig, gestures_now_); };
    gestures_ = std::make_shared<SwitchWidget>(true, [this, send](bool on) { gestures_now_.enabled_ = on; send(); });
    const auto step = [this, send](uint32_t GestureConfig::* of, const char* says) {
        auto s = std::make_shared<StepperWidget>(50.0f, 0.0f, 100.0f, 10.0f, [this, send, of](float v) { gestures_now_.*of = static_cast<uint32_t>(std::lround(v)); send(); });
        s->setWidth(150.0f);
        s->setAccessibilityLabel(fbx::xkit::tr(says));
        return s;
    };
    three_ = step(&GestureConfig::swipe3_sensitivity_, "How easily three fingers swipe");
    four_ = step(&GestureConfig::swipe4_sensitivity_, "How easily four fingers swipe");
    pinch_ = step(&GestureConfig::pinch_sensitivity_, "How easily two fingers pinch");
    return {"Gestures", {{"gestures", tile("Swipe and pinch", "With more than one finger on the touchpad", gestures_)},
                         {"swipe3", tile("Three fingers", "A higher number: a shorter swipe is enough", three_)}, {"swipe4", tile("Four fingers", "", four_)}, {"pinch", tile("Pinch", "", pinch_)}}};
}

Section Advanced::replacements() {
    auto from = field("Typed, as “omw”", 150), to = field("Becomes, as “on my way”", 260);
    auto put_in = button("Add", [this, from, to] {
        if (from->text().empty() || to->text().empty()) return;
        TextReplacementAddRequest r{};
        if (!fits(r.shortcut_, from->text()) || !fits(r.phrase_, to->text())) return;
        sent("TextReplacement", {from, to});
        call("TextReplacement", TextReplacementOpcode::AddShortcut, r);
    }, "Add a text to replace");
    list("replace", "None yet.", [this] {
        pages<TextReplacementPage>("replace", "TextReplacement", TextReplacementOpcode::ListShortcuts, [](const TextReplacementPage& p, List& l) {
            if (!p.valid_) return;
            TextReplacementDeleteRequest r{};
            r.entry_id_ = p.entry_id_;
            add(l, str(p.shortcut_), tile(str(p.shortcut_), str(p.phrase_), button("Remove", [r] { call("TextReplacement", TextReplacementOpcode::DeleteShortcut, r); }, fbx::xkit::trf("Remove {0}", {str(p.shortcut_)}))));
        });
    }, true);
    return {"Text That Becomes Another", {{"replace", lists_["replace"].rows}, {"", line({from, to, put_in})}}};
}

std::vector<Section> Advanced::apps() {
    restore_ = std::make_shared<SwitchWidget>(false, [](bool on) { config("shell.restore", on ? "1" : "0"); });
    auto app = field("App, as Browser", 180), most = field("Minutes a day", 120);
    auto set = button("Set", [this, app, most] {
        const int m = std::atoi(most->text().c_str());
        if (app->text().empty() || m < 1 || m > 1440) { Dialog::alert("No limit is set", "It needs the name of an app, and 1 to 1440 minutes."); return; }
        AppTimeLimitSetRequest r{};
        if (!fits(r.app_name_, app->text())) return;
        r.limit_minutes_ = static_cast<uint32_t>(m);
        sent("AppTimeLimit", {app, most});
        call("AppTimeLimit", AppTimeLimitOpcode::SetLimit, r);
    }, "Set a time limit");
    list("limits", "No app has a limit.", [this] {
        pages<AppTimeLimitPage>("limits", "AppTimeLimit", AppTimeLimitOpcode::ListLimits, [](const AppTimeLimitPage& p, List& l) {
            if (!p.valid_) return;
            AppTimeLimitRemoveRequest r{};
            put(r.app_name_, str(p.app_name_));
            add(l, str(p.app_name_), tile(str(p.app_name_), fbx::xkit::trf("{0} of {1} today", {minutes(p.used_minutes_today_), minutes(p.limit_minutes_)}),
                        button("Remove", [r] { call("AppTimeLimit", AppTimeLimitOpcode::RemoveLimit, r); }, fbx::xkit::trf("Remove the limit of {0}", {str(p.app_name_)}))));
        });
    }, true);
    auto time = listed("screentime", "Today, by app", "How long each was in use", "Nothing yet.", [this] {
        pages<AppTimeLimitPage>("screentime", "AppTimeLimit", AppTimeLimitOpcode::ListUsage, [](const AppTimeLimitPage& p, List& l) {
            if (p.valid_) add(l, str(p.app_name_), tile(str(p.app_name_), p.used_minutes_today_ ? minutes(p.used_minutes_today_) : "Less than a minute"));
        });
    });
    update_says_ = text("", textSize(TextRole::Body));
    install_ = button("Install", asks("Install the new version?", "The desktop goes on as it is. The new version starts when the desktop or the computer is restarted.", "Install", [] { call("PkgUpdates", PkgOpcode::InstallDesktop); }));
    install_->setVisibility(false);
    auto desktop = std::make_shared<ListTileWidget>();
    desktop->setTitle(text("FreeBSD-X", textSize(TextRole::Subtitle))).setSubtitle(update_says_).setTrailing(line({install_, button("Check Now", [] { call("PkgUpdates", PkgOpcode::CheckNow); })}));
    look_daily_ = std::make_shared<SwitchWidget>(true, [](bool on) { config("shell.updates", on ? "1" : "0"); });
    auto packages = listed("packages", "Newer versions of other software", "They're installed with pkg upgrade, in the Terminal", "Everything is the newest there is.", [this] {
        entries<PkgUpdatePage>("packages", "PkgUpdates", PkgOpcode::ListUpdates, [](const PkgUpdateEntry& e, List& l) { add(l, str(e.name_), tile(str(e.name_), str(e.old_ver_) + "  " ICON_ARROW_RIGHT "  " + str(e.new_ver_))); }, 100);
    });
    return {{"", {{"restore", tile("Open the apps from last time", "When the desktop starts", restore_)}}},
            {"Time", {{"screentime", time}, {"limits", lists_["limits"].rows}, {"", choice("A limit for an app", line({app, most, set}))}}},
            {"Updates", {{"updates", desktop}, {"lookdaily", tile("Look for updates every day", "Security updates for FreeBSD too. It tells you, and installs nothing by itself", look_daily_)}, {"packages", packages}}}};
}

std::vector<Section> Advanced::privacy() {
    location_ = std::make_shared<SwitchWidget>(true, [](bool on) { call("LocationServices", LocationOpcode::SetEnabled, LocationEnableRequest{on ? 1u : 0u, {}}); });
    keychain_says_ = text("Locked. Your password for it shows what's in it, never the passwords themselves.", textSize(TextRole::Body));
    auto password = field("Password for it", 180);
    password->setPasswordMode(true);
    auto open = button("Unlock", [this, password] {
        KeychainUnlockRequest r{};
        if (!fits(r.master_password_, password->text())) return;
        password->setText(fbx::xkit::tr(""));
        call("Keychain", KeychainOpcode::Unlock, r, [this](const XBusMessage& m) {
            const auto a = as<KeychainStatusResponse>(m);
            keychain_says_->setText(a.success_ ? trFormat("Unlocked: {} saved", a.item_count_) : "That isn't the password for it.");
            lists_["keychain"].open = a.success_ != 0;
            reload("keychain");
            XApplication::requestFrame();
        });
        ::explicit_bzero(&r, sizeof(r));
    }, "Unlock the saved passwords");
    auto lock = button("Lock", [this] {
        call("Keychain", KeychainOpcode::Lock);
        keychain_says_->setText(fbx::xkit::tr("Locked"));
        List& l = lists_["keychain"];
        l.open = false;
        clear(l);
    }, "Lock the saved passwords");
    list("keychain", "None.", [this] {
        pages<KeychainListPage>("keychain", "Keychain", KeychainOpcode::List, [this](const KeychainListPage& p, List& l) {
            if (!p.valid_) return;
            KeychainLookupRequest r{};
            put(r.service_, str(p.entry_.service_));
            put(r.account_, str(p.entry_.account_));
            add(l, str(p.entry_.service_) + "\n" + str(p.entry_.account_), tile(str(p.entry_.account_), str(p.entry_.service_), button("Delete", asks("Delete this password?", "The app that saved it asks for it again.", "Delete", [this, r] {
                call("Keychain", KeychainOpcode::Delete, r, [this](const XBusMessage&) { reload("keychain"); });
            }), fbx::xkit::trf("Delete the password of {0}", {str(p.entry_.account_)}))));
        }, 200);
    }, false);
    auto codes = listed("codes", "One-time codes", "The six numbers some sites ask for besides a password", "None are set up.", [this] {
        pages<TotpAccountPage>("codes", "Totp", TotpOpcode::ListAccounts, [](const TotpAccountPage& p, List& l) {
            if (!p.valid_) return;
            auto code = text("", textSize(TextRole::Title));
            TotpCodeRequest r{};
            put(r.id_, str(p.id_));
            add(l, str(p.id_), tile(str(p.issuer_), str(p.account_), line({code, button("Show Code", [r, code] {
                call("Totp", TotpOpcode::GetCode, r, [code](const XBusMessage& m) {
                    const auto c = as<TotpCodeResponse>(m);
                    code->setText(c.code_[0] ? std::format("{}  ({} s)", str(c.code_), c.seconds_remaining_) : fbx::xkit::tr("It has none"));
                    XApplication::requestFrame();
                });
            }, fbx::xkit::trf("Show the code for {0}", {str(p.issuer_)}))})));
        });
    });
    auto keys = listed("securitykeys", "Security keys", "Small keys that plug in and stand for you on websites", "None is plugged in.", [this] {
        pages<SecurityKeyPage>("securitykeys", "SecurityKey", SecurityKeyOpcode::ListKeys, [](const SecurityKeyPage& p, List& l) { if (p.valid_) add(l, str(p.label_), tile(str(p.label_), "Plugged in")); });
    });
    return {{"Where You Are", {{"location", tile("Location", "When off, no app is told where this computer is", location_)}}},
            {"Passwords and Keys", {{"keychain", choice("Saved passwords", column({keychain_says_, line({password, open, lock}), lists_["keychain"].rows}))}, {"codes", codes}, {"securitykeys", keys}}}};
}

std::vector<Section> Advanced::system() {
    auto backups = listed("backups", "Backups", "The copies you set up, and when each was last made", "None is set up.", [this] {
        pages<BackupJobPage>("backups", "Backup", BackupOpcode::ListJobs, [](const BackupJobPage& p, List& l) {
            if (!p.valid_) return;
            BackupJobRequest r{};
            put(r.id_, str(p.id_));
            const std::string last = str(p.last_run_);
            add(l, str(p.id_), tile(str(p.name_), joined({fbx::xkit::tr(p.status_ == 1 ? "Being made now" : p.status_ == 2 ? "The last one failed" : ""), last.empty() ? fbx::xkit::tr("Never made") : fbx::xkit::trf("Last made {0}", {last})}),
                        p.status_ == 1 ? nullptr : button("Back Up Now", [r] { call("Backup", BackupOpcode::RunJob, r); }, fbx::xkit::trf("Back up {0} now", {str(p.name_)}))));
        });
    });
    auto usb = listed("usb", "USB devices", "What's plugged in", "None.", [this] {
        pages<UsbDeviceDetailPage>("usb", "UsbDevice", UsbDeviceOpcode::ListDevices, [](const UsbDeviceDetailPage& p, List& l) {
            if (p.valid_) add(l, std::to_string(p.device_id_), tile(p.product_[0] ? str(p.product_) : fbx::xkit::trf("Device {0}", {std::format("{:04x}:{:04x}", p.vendor_id_, p.product_id_)}), str(p.manufacturer_)));
        });
    });
    auto inputs = listed("inputs", "Keyboards, mice and touchpads", "As the system sees them", "None.", [this] {
        pages<InputDevicePage>("inputs", "InputDevice", InputDeviceOpcode::ListDevices, [](const InputDevicePage& p, List& l) {
            constexpr const char* kKind[] = {"Keyboard", "Pointer", "Touch", "Tablet"};
            if (p.valid_) add(l, std::to_string(p.device_id_), tile(str(p.name_), joined({fbx::xkit::tr(kKind[std::min(p.type_, 3u)]), str(p.vendor_)})));
        });
    });
    auto pads = listed("gamepads", "Game controllers", "With a cable or Bluetooth", "None is connected.", [this] {
        pages<GameControllerPage>("gamepads", "GameController", GameControllerOpcode::ListControllers, [](const GameControllerPage& p, List& l) {
            if (p.valid_) add(l, std::to_string(p.controller_id_), tile(str(p.name_), p.connection_ ? "Bluetooth" : "USB"));
        });
    });
    return {{"Backups", {{"backups", backups}}}, {"Connected", {{"usb", usb}, {"inputs", inputs}, {"gamepads", pads}}}};
}

std::vector<Section> Advanced::seeing() {
    filter_ = std::make_shared<SwitchWidget>(false, [](bool on) { call("ColorFilter", ColorFilterOpcode::SetEnabled, ColorFilterEnableRequest{on ? 1u : 0u, {}}); });
    filter_kind_ = std::make_shared<SegmentedControlWidget>(std::vector<std::string>{fbx::xkit::tr("None"), fbx::xkit::tr("Green weak"), fbx::xkit::tr("Red weak"), fbx::xkit::tr("Blue weak")}, 0,
                                                            [](int i) { if (i >= 0) call("ColorFilter", ColorFilterOpcode::SetType, ColorFilterTypeRequest{static_cast<uint32_t>(i), {}}); }, 104.0f);
    filter_much_ = std::make_shared<SliderWidget>(100.0f, 0.0f, 100.0f, [](float v) { call("ColorFilter", ColorFilterOpcode::SetIntensity, ColorFilterIntensityRequest{static_cast<uint32_t>(std::lround(v)), {}}); });
    filter_much_->setAccessibilityLabel(fbx::xkit::tr("How strong the colour filter is"));
    filter_much_->setFixedSize(260, 24);
    grey_ = std::make_shared<SwitchWidget>(false, [](bool on) { call("ColorFilter", ColorFilterOpcode::SetMonochrome, ColorFilterToggleRequest{on ? 1u : 0u, {}}); });
    return {{"Telling Colours Apart", {{"colourfilter", tile("Colour filter", "Changes the whole screen's colours", filter_)}, {"", choice("For whom", filter_kind_)},
                                       {"", choice("How strong", filter_much_)}, {"", tile("Grey only", "With the filter on: no colours at all", grey_)}}}};
}

std::vector<Section> Advanced::remote() {
    remote_says_ = text("", textSize(TextRole::Body));
    remote_ = std::make_shared<SwitchWidget>(false, [this](bool on) {
        if (!on) { call("RemoteDesktop", RemoteDesktopOpcode::Disable); return; }
        if (!remote_password_) { remote_->setValue(false); Dialog::alert("Set a password first", "Without one, anyone on the network could see and use this computer."); return; }
        call("RemoteDesktop", RemoteDesktopOpcode::Enable);
    });
    remote_->setAccessibilityLabel(fbx::xkit::tr("Remote desktop"));
    auto password = field("A new password", 200);
    password->setPasswordMode(true);
    auto set = button("Set", [password] {
        if (password->text().empty()) return;
        RemoteDesktopPasswordRequest r{};
        if (!fits(r.password_, password->text())) return;
        password->setText(fbx::xkit::tr(""));
        call("RemoteDesktop", RemoteDesktopOpcode::SetPassword, r, [](const XBusMessage&) { call("RemoteDesktop", RemoteDesktopOpcode::GetStatus); });
        ::explicit_bzero(&r, sizeof(r));
    }, "Set the password for remote desktop");
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text("Use this computer from another (VNC)", textSize(TextRole::Subtitle))).setSubtitle(remote_says_).setTrailing(remote_);
    remote_encrypt_ = std::make_shared<SwitchWidget>(false, [](bool on) { call("RemoteDesktop", RemoteDesktopOpcode::SetEncrypted, on ? 1u : 0u); });
    remote_encrypt_->setAccessibilityLabel(fbx::xkit::tr("Require encryption"));
    auto e = std::make_shared<ListTileWidget>();
    e->setTitle(text("Require encryption", textSize(TextRole::Subtitle))).setSubtitle(text("When on, only apps that encrypt the connection can connect", textSize(TextRole::Body))).setTrailing(remote_encrypt_);
    remote_print_a_ = text("", textSize(TextRole::Body));
    remote_print_b_ = text("", textSize(TextRole::Body));
    return {{"", {{"remotedesktop", t}, {"remotepassword", choice("Password", column({text("Only its first 8 letters count: that's how VNC is", textSize(TextRole::Body)), line({password, set})}))},
                  {"remoteencrypt", e},
                  {"remoteprint", choice("Certificate fingerprint", column({text("An app that encrypts shows this the first time it connects. Check that it is the same.", textSize(TextRole::Body)), remote_print_a_, remote_print_b_}))}}}};
}

Section Advanced::keyLight() {
    const auto level = [](float v) { call("KeyboardBacklight", KeyboardBacklightOpcode::SetBrightness, KeyboardBacklightBrightnessRequest{static_cast<uint32_t>(std::lround(v)), {}}); };
    key_light_ = std::make_shared<SwitchWidget>(false, [](bool on) { call("KeyboardBacklight", KeyboardBacklightOpcode::SetEnabled, KeyboardBacklightEnableRequest{on ? 1u : 0u, {}}); });
    key_light_much_ = std::make_shared<SliderWidget>(50.0f, 0.0f, 100.0f, level);
    key_light_much_->setAccessibilityLabel(fbx::xkit::tr("How bright the keys are"));
    key_light_much_->setFixedSize(260, 24);
    return {"The Keys' Light", {{"keylight", tile("Light the keys", "", key_light_)}, {"keylightmuch", choice("How bright", key_light_much_)}}};
}

Section Advanced::clearing() {
    const auto send = [this] { call("OptStorage", OptStorageOpcode::SetState, OptStorageRequest{clear_->value() ? 1u : 0u, static_cast<uint32_t>(std::lround(clear_under_->value())), {}}); };
    clear_says_ = text("", textSize(TextRole::Body));
    clear_ = std::make_shared<SwitchWidget>(false, [send](bool) { send(); });
    clear_->setAccessibilityLabel(fbx::xkit::tr("Clear up by itself"));
    clear_under_ = std::make_shared<StepperWidget>(15.0f, 5.0f, 50.0f, 5.0f, [send](float) { send(); });
    clear_under_->setWidth(150.0f);
    clear_under_->setAccessibilityLabel(fbx::xkit::tr("When less than this many percent are free"));
    auto t = std::make_shared<ListTileWidget>();
    t->setTitle(text("Clear up by itself", textSize(TextRole::Subtitle))).setSubtitle(clear_says_).setTrailing(clear_);
    return {"Making Room", {{"clearing", t}, {"", tile("When less than this is free", "In percent of the disk", clear_under_)}}};
}

// ── All of it ───────────────────────────────────────────────────────────────────

void Advanced::start(Frame& frame) {
    frame_ = &frame;
    const auto hear = [this](const XBusMessage& m) { heard(m); };
    call("Firewall", FirewallOpcode::GetStatus, 0u, hear);
    call("DnsConfig", DnsConfigOpcode::GetConfig, 0u, hear);
    call("AdBlock", AdBlockOpcode::GetStatus, 0u, hear);
    call("Proxy", ProxyOpcode::GetConfig, 0u, hear);
    call("NTP", NtpOpcode::GetState, 0u, hear);
    call("RemoteLogin", RemoteLoginOpcode::GetState, 0u, hear);
    call("ColorProfile", ColorProfileOpcode::GetProfile, 0u, hear);
    call("AudioEq", AudioEqOpcode::GetEq, 0u, hear);
    call("SystemSounds", SystemSoundsOpcode::GetState, 0u, hear);
    call("BatteryHealth", BatteryHealthOpcode::GetState, 0u, hear);
    call("Gesture", GestureOpcode::GetConfig, 0u, hear);
    call("LocationServices", LocationOpcode::GetState, 0u, hear);
    call("PkgUpdates", PkgOpcode::GetDesktop, 0u, hear);
    call("ColorFilter", ColorFilterOpcode::GetState, 0u, hear);
    call("MonoAudio", MonoAudioOpcode::GetState, 0u, hear);
    call("RemoteDesktop", RemoteDesktopOpcode::GetStatus, 0u, hear);
    call("KeyboardBacklight", KeyboardBacklightOpcode::GetState, 0u, hear);
    call("OptStorage", OptStorageOpcode::GetState, 0u, hear);
    configured("shell.updates", [this](const std::string& v) { look_daily_->setValue(v != "0"); });
    configured("shell.restore", [this](const std::string& v) { restore_->setValue(v == "1"); });
    configured("shell.rotate", [this](const std::string& v) {
        const size_t a = v.find('|'), b = a == v.npos ? a : v.find('|', a + 1);
        if (b != v.npos) {
            rotate_->setValue(v[0] == '1');
            const int every = std::atoi(v.c_str() + a + 1);
            for (size_t i = 0; i < std::size(kEvery); ++i) if (kEvery[i] == every) rotate_every_->setSelected(static_cast<int>(i));
            rotate_folder_ = v.substr(b + 1);
        }
        rotate_says_->setText(rotate_folder_.empty() ? fbx::xkit::tr("Choose a folder of pictures first") : rotate_folder_);
    });
    for (const char* id : {"wake", "savedwifi", "replace", "limits"}) reload(id);
}

void Advanced::heard(const XBusMessage& m) {
    const std::string from = str(m.service_name_).substr(std::min<size_t>(13, str(m.service_name_).size()));
    const auto op = [&m](auto o) { return m.opcode_ == static_cast<uint32_t>(o); };
    if (from == "Firewall") {
        firewall_now_ = as<FirewallStatus>(m);
        firewall_row_->rebuild();
    } else if (from == "DnsConfig" && (op(DnsConfigOpcode::GetConfig) || op(DnsConfigOpcode::ConfigChanged))) {
        dns_now_ = as<DnsResolverConfig>(m);
        fill(dns_given_, {{dns_, str(dns_now_.primary_)}, {dns2_, str(dns_now_.secondary_)}});
    } else if (from == "AdBlock" && (op(AdBlockOpcode::GetStatus) || op(AdBlockOpcode::StatusChanged))) {
        adblock_now_ = as<AdBlockStatus>(m);
        adblock_row_->rebuild();
    } else if (from == "Proxy") {
        proxy_now_ = as<ProxyConfig>(m);
        const int on = proxy_now_.mode_ == 2 ? 1 : 0;
        const bool chosen = proxy_->selected() != std::exchange(proxy_given_on_, on);
        if (fill(proxy_given_, {{proxy_host_, str(proxy_now_.http_host_)}, {proxy_port_, proxy_now_.http_port_ ? std::to_string(proxy_now_.http_port_) : ""}, {proxy_not_, str(proxy_now_.no_proxy_)}}, chosen && proxy_->selected() != on))
            proxy_->setSelected(on);
    } else if (from == "NTP" && (op(NtpOpcode::GetState) || op(NtpOpcode::StateChanged))) {
        ntp_now_ = as<NtpState>(m);
        ntp_row_->rebuild();
    } else if (from == "RemoteLogin" && (op(RemoteLoginOpcode::GetState) || op(RemoteLoginOpcode::StateChanged))) {
        login_now_ = as<RemoteLoginState>(m);
        login_row_->rebuild();
    } else if (from == "ColorProfile") colours_->setSelected(static_cast<int>(std::min(as<ColorProfileState>(m).profile_, 2u)));
    else if (from == "AudioEq" && (op(AudioEqOpcode::GetEq) || op(AudioEqOpcode::EqChanged))) {
        const auto c = as<AudioEqConfig>(m);
        eq_->setSelected(std::min<int>(c.preset_, 4));
        for (int i = 0; i < 5; ++i) bands_[i]->setValue(c.gains_[i]);
    } else if (from == "SystemSounds" && (op(SystemSoundsOpcode::GetState) || op(SystemSoundsOpcode::StateChanged))) {
        const auto s = as<SystemSoundsState>(m);
        sounds_->setValue(s.enabled_ != 0);
        sounds_loud_->setValue(static_cast<float>(std::min(s.volume_pct_, 100u)));
    } else if (from == "BatteryHealth") {
        const auto s = as<BatteryHealthState>(m);
        health_says_->setText(s.health_pct_ ? joined({trFormat("It still holds {}% of what it did when new", s.health_pct_), s.cycle_count_ ? trFormat("Charged {} times", s.cycle_count_) : ""})
                                            : fbx::xkit::tr("There's no battery, or it doesn't say."));
    } else if (from == "Gesture" && (op(GestureOpcode::GetConfig) || op(GestureOpcode::ConfigChanged))) {
        gestures_now_ = as<GestureConfig>(m);
        gestures_known_ = true;
        gestures_->setValue(gestures_now_.enabled_ != 0);
        three_->setValue(static_cast<float>(gestures_now_.swipe3_sensitivity_));
        four_->setValue(static_cast<float>(gestures_now_.swipe4_sensitivity_));
        pinch_->setValue(static_cast<float>(gestures_now_.pinch_sensitivity_));
    } else if (from == "LocationServices" && (op(LocationOpcode::GetState) || op(LocationOpcode::StateChanged))) location_->setValue(as<LocationState>(m).enabled_ != 0);
    else if (from == "PkgUpdates") {
        if (op(PkgOpcode::UpdatesChanged)) return reload("packages");
        if (!op(PkgOpcode::GetDesktop) && !op(PkgOpcode::DesktopChanged)) return;
        const auto s = as<DesktopUpdateState>(m);
        const std::string now = str(s.installed_);
        install_->setVisibility(s.state_ == DesktopUpdate::Available);
        switch (s.state_) {
            // (With a note: FreeBSD's own updates, or new drivers. It says what the version alone doesn't.)
            case DesktopUpdate::Available:  update_says_->setText(s.available_[0] == 0 && s.note_[0] != 0 ? fbx::xkit::tr(str(s.note_)) : fbx::xkit::trf("{0} can be installed. This is {1}.", {str(s.available_), now})); break;
            case DesktopUpdate::Checking:   update_says_->setText(fbx::xkit::tr("Looking for a new version…")); break;
            case DesktopUpdate::Installing: update_says_->setText(fbx::xkit::trf("Installing {0}…", {str(s.available_)})); break;
            case DesktopUpdate::Restart:    update_says_->setText(s.note_[0] != 0 ? fbx::xkit::tr(str(s.note_)) : fbx::xkit::trf("{0} is installed. It starts when the desktop is restarted.", {now})); break;
            case DesktopUpdate::Failed:     update_says_->setText(fbx::xkit::tr(str(s.note_))); break;
            case DesktopUpdate::UpToDate:   update_says_->setText(joined({fbx::xkit::tr("The newest there is"), now})); break;
            default:                        update_says_->setText(now.empty() ? fbx::xkit::tr("Not looked for a new version yet") : now); break;
        }
    } else if (from == "ColorFilter" && (op(ColorFilterOpcode::GetState) || op(ColorFilterOpcode::StateChanged))) {
        const auto s = as<ColorFilterState>(m);
        filter_->setValue(s.enabled_ != 0);
        filter_kind_->setSelected(static_cast<int>(std::min(s.type_, 3u)));
        filter_much_->setValue(static_cast<float>(std::min(s.intensity_, 100u)));
        grey_->setValue(s.monochrome_ != 0);
    } else if (from == "MonoAudio" && (op(MonoAudioOpcode::GetState) || op(MonoAudioOpcode::StateChanged))) {
        const auto s = as<MonoAudioState>(m);
        mono_->setValue(s.enabled_ != 0);
        balance_->setValue(static_cast<float>(std::min(s.balance_, 100u)));
    } else if (from == "RemoteDesktop" && (op(RemoteDesktopOpcode::GetStatus) || op(RemoteDesktopOpcode::StatusChanged))) {
        const auto s = as<RemoteDesktopStatus>(m);
        remote_password_ = s.password_set_ != 0;
        remote_->setValue(s.running_ != 0);
        remote_encrypt_->setValue(s.encrypted_only_ != 0);
        // (Sixteen of its thirty-two bytes a line.)
        const std::string print(s.fingerprint_, ::strnlen(s.fingerprint_, sizeof(s.fingerprint_)));
        if (print.size() == 95) {
            remote_print_a_->setText(print.substr(0, 47));
            remote_print_b_->setText(print.substr(48));
        } else {
            remote_print_a_->setText(fbx::xkit::tr("Shown once Remote Desktop is turned on"));
            remote_print_b_->setText("");
        }
        remote_says_->setText(s.running_ ? trFormat("On, at port {}. Connected now: {}", s.port_, s.client_count_) : fbx::xkit::tr(remote_password_ ? "Off" : "Off. It needs a password first"));
    } else if (from == "KeyboardBacklight" && (op(KeyboardBacklightOpcode::GetState) || op(KeyboardBacklightOpcode::StateChanged))) {
        const auto s = as<KeyboardBacklightState>(m);
        key_light_->setValue(s.enabled_ != 0);
        key_light_much_->setValue(static_cast<float>(std::min(s.brightness_, 100u)));
        if (frame_) for (const char* r : {"keylight", "keylightmuch"}) frame_->hide(r, !s.available_);
    } else if (from == "OptStorage" && (op(OptStorageOpcode::GetState) || op(OptStorageOpcode::StateChanged))) {
        const auto s = as<OptStorageState>(m);
        clear_->setValue(s.enabled_ != 0);
        clear_under_->setValue(static_cast<float>(s.target_pct_));
        clear_says_->setText(trFormat("Deletes what apps can get again. That would free {} now.", s.reclaimable_mb_ >= 1024 ? std::format("{:.1f} GB", s.reclaimable_mb_ / 1024.0) : std::format("{} MB", s.reclaimable_mb_)));
    } else if (from == "FileChooser") {
        const auto r = as<FileChooserResponse>(m);
        if (!folder_asked_ || r.request_id_ != folder_asked_) return;
        folder_asked_ = 0;
        if (r.cancelled_) return;
        const std::string path = str(r.path_);
        const std::string folder = path.substr(0, path.rfind('/'));
        fbx::shared::ConfigValue kept{};                     // (how it's kept: sendRotation)
        if (!fits(kept.value_, std::format("1|{}|{}", kEvery[std::size(kEvery) - 1], folder))) return;
        rotate_folder_ = folder;
        rotate_->setValue(!rotate_folder_.empty());
        sendRotation();
    }
    // What changed is asked for again, where it's shown.
    else if (from == "Services" && op(ServiceOpcode::ServiceChanged)) reload("services");
    else if (from == "BootEnv" && op(BeOpcode::BEChanged)) reload("boots");
    else if (from == "KernelModules" && op(KmodOpcode::ModulesChanged)) reload("modules");
    else if (from == "Jails" && op(JailOpcode::JailsChanged)) reload("jails");
    else if (from == "CronJobs" && op(CronOpcode::JobChanged)) reload("cron");
    else if (from == "SshKeys" && op(SshKeyOpcode::KeysChanged)) reload("sshkeys");
    else if (from == "EnvVars" && op(EnvVarOpcode::EnvChanged)) {
        taken("EnvVars");
        reload("env");
    }
    else if (from == "CrashReporter" && op(CrashOpcode::ReportAdded)) reload("crashes");
    else if (from == "Security" && op(SecurityOpcode::EventAdded)) reload("logins");
    else if (from == "Sessions" && op(SessionOpcode::SessionChanged)) reload("sessions");
    else if (from == "SavedWifi" && op(SavedWifiOpcode::SavedListChanged)) reload("savedwifi");
    else if (from == "NetworkShare" && op(NetworkShareMountOpcode::ShareChanged)) reload("shares");
    else if (from == "FileSync" && op(FileSyncOpcode::JobsChanged)) reload("sync");
    else if (from == "TextReplacement" && op(TextReplacementOpcode::ShortcutsChanged)) { taken("TextReplacement"); reload("replace"); }
    else if (from == "AppTimeLimit" && op(AppTimeLimitOpcode::LimitsChanged)) { taken("AppTimeLimit"); reload("limits"); reload("screentime"); }
    else if (from == "Backup" && op(BackupOpcode::JobStateChanged)) reload("backups");
    else if (from == "UsbDevice" && op(UsbDeviceOpcode::DeviceChanged)) reload("usb");
    else if (from == "InputDevice" && op(InputDeviceOpcode::DeviceChanged)) reload("inputs");
    else if (from == "GameController" && op(GameControllerOpcode::ControllerChanged)) reload("gamepads");
    else return;
    XApplication::requestFrame();
}

}  // namespace settings
