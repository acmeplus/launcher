#ifndef WIFI_H
#define WIFI_H

// knulli's wireless stack is connman: /usr/bin/knulli-wifi wraps connmanctl
// and is the only way the handhelds' wireless drivers scan (iwlist answers
// "Interface doesn't support scanning" on them). The launcher shells out to
// those tools so the NETWORK menu behaves exactly like the rest of the system -
// the saved network is the one connman will autoconnect to, and the scan shows
// the networks connman itself sees.
//
// Every command runs in a forked child. The launcher never blocks: it keeps
// drawing while the child works and picks the result up on the next frame.
// stdout goes to a temp file which is parsed when the child exits.

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <arpa/inet.h>

struct WifiNetwork {
    std::string ssid;
    int bars = 0;          // 0..4 signal bars
    int strength = 0;      // connman signal strength 0..100
    bool secured = true;   // needs a passphrase
    bool saved = false;    // knulli already has a key for it
};

class Wifi {
public:
    static const char* tool() { return "/usr/bin/knulli-wifi"; }

    bool available() const { return access(tool(), X_OK) == 0; }

    // Called once per frame: reaps a finished command and updates the state.
    void update() {
        // Keep the IP reasonably fresh without running a command: it is read
        // directly from the kernel's interface table once per second.
        static time_t lastIpSecond = 0;
        time_t now = time(nullptr);
        if (connected_ && (ip_.empty() || now != lastIpSecond)) {
            lastIpSecond = now;
            refreshIp();
        } else if (!connected_ && !ip_.empty()) {
            ip_.clear();
        }

        if (job.pid <= 0) return;
        int st = 0;
        if (waitpid(job.pid, &st, WNOHANG) != job.pid) return;   // still running

        std::string out = readFile(job.file);
        bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        const std::string kind = job.kind;
        job.pid = -1;

        if (kind == "scan") {
            parseScan(out);
        } else if (kind == "link") {
            parseLink(out);
            if (connected_) refreshIp();
        } else {
            // knulli-wifi enable/disable: check what the interface ended up doing.
            lastResult = ok ? "" : "FAILED";
            poll();
        }

        actionText.clear();
        if (debug())
            std::fprintf(stderr, "wifi %s -> %s (%d networks)\n", kind.c_str(),
                         ok ? "ok" : "failed", (int)nets.size());
    }

    bool busy() const { return job.pid > 0 || !actionText.empty(); }
    const std::string& action() const { return actionText; }
    const std::string& result() const { return lastResult; }   // "FAILED" after a bad command

    void scan() {
        if (job.pid > 0) return;
        actionText = "SCANNING";
        // The scan job is one forked sh: knulli-wifi scanlist triggers the
        // connman scan the official front-ends trigger, then connmanctl
        // services <id> reports the strength and security of each network -
        // the two things scanlist's plain SSID list does not carry.
        start({"/bin/sh", "-c", scanScript()}, "scan");
    }

    void setEnabled(bool on) {
        if (job.pid > 0) return;
        actionText = on ? "TURNING ON" : "TURNING OFF";
        enabledSet(on);
        start({tool(), on ? "enable" : "disable"}, "power");
    }

    // knulli stores the network in its settings and lets connman autoconnect to
    // it, which is exactly what the official front-ends do.
    void connect(const std::string& ssid, const std::string& key) {
        if (job.pid > 0 || ssid.empty()) return;
        actionText = "CONNECTING";
        rememberKey(ssid, key);
        start({tool(), "enable", ssid, key}, "connect");
    }

    const std::vector<WifiNetwork>& networks() const { return nets; }
    bool enabled() const { return enabled_; }
    bool connected() const { return connected_; }
    const std::string& connectedSsid() const { return connectedSsid_; }
    // The SSID knulli is configured to connect to (wifi.ssid in its settings
    // file), empty when nothing is set up. This is what the NETWORK field of
    // the card may show - a scan result alone is not "configured".
    const std::string& configuredSsid() const { return configuredSsid_; }
    const std::string& ip() const { return ip_; }
    void refreshIp() { ip_ = currentIp(); }

    // The key knulli already has stored for a network, "" when there is none.
    std::string savedKey(const std::string& ssid) const {
        for (const auto& n : saved)
            if (n.first == ssid) return n.second;
        return "";
    }

    void rememberKey(const std::string& ssid, const std::string& key) {
        for (auto& n : saved)
            if (n.first == ssid) { n.second = key; return; }
        saved.push_back({ssid, key});
    }

    // Refresh enabled/connected without running anything heavy.
    void poll() {
        enabled_ = readEnabled();
        loadSaved();   // cheap file reads; the NETWORK field needs them at once
        if (job.pid > 0) return;
        start({"iw", "dev", iface(), "link"}, "link");
    }

private:
    struct Job {
        pid_t pid = -1;
        std::string file;
        std::string kind;
    };

    Job job;
    std::vector<WifiNetwork> nets;
    std::vector<std::pair<std::string, std::string>> saved;
    std::string actionText;
    std::string lastResult;
    bool enabled_ = true;
    bool connected_ = false;
    std::string connectedSsid_;
    std::string configuredSsid_;
    std::string ip_;

    static bool debug() { return getenv("LAUNCHER_DEBUG") != nullptr; }

    static std::string readFile(const std::string& path) {
        std::ifstream f(path);
        std::ostringstream s;
        s << f.rdbuf();
        return s.str();
    }

    static std::string iface() {
        // The wireless interface knulli uses (wlan0 on almost every board).
        for (const auto& dir : listDir("/sys/class/net"))
            if (dir.find("wlan") != std::string::npos || dir.find("wifi") != std::string::npos)
                return dir;
        return "wlan0";
    }

    static std::string currentIp() {
        struct ifaddrs* ifaddr = nullptr;
        if (getifaddrs(&ifaddr) != 0) return "";

        const std::string wanted = iface();
        std::string ip;
        for (struct ifaddrs* ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_name || !ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;

            std::string name = ifa->ifa_name;
            if (name != wanted && name.find("wlan") == std::string::npos &&
                name.find("wifi") == std::string::npos) continue;

            struct sockaddr_in* addr = reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr);
            char buf[INET_ADDRSTRLEN] = "";
            if (inet_ntop(AF_INET, &addr->sin_addr, buf, sizeof(buf))) {
                std::string candidate(buf);
                if (candidate != "0.0.0.0") {
                    ip = candidate;
                    break;
                }
            }
        }
        freeifaddrs(ifaddr);
        return ip;
    }

    static std::vector<std::string> listDir(const std::string& path) {
        std::vector<std::string> out;
        DIR* d = opendir(path.c_str());
        if (!d) return out;
        while (struct dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            out.push_back(e->d_name);
        }
        closedir(d);
        return out;
    }

    // knulli keeps its settings in /userdata/system/knulli.conf as key=value.
    static bool readEnabled() {
        for (const char* path : {"/userdata/system/knulli.conf", "/boot/knulli-boot.conf"}) {
            std::ifstream f(path);
            if (!f) continue;
            std::string line;
            while (std::getline(f, line)) {
                if (line.size() > 12 && line.compare(0, 12, "wifi.enabled") == 0) {
                    std::string v = line.substr(12);
                    while (!v.empty() && v.front() == '=') v.erase(0, 1);
                    return v != "0";
                }
            }
        }
        return access("/sys/class/net/wlan0", F_OK) == 0;
    }

    // connman reports a 0..100 strength per service; map it to the four bars
    // the UI draws.
    static int barsFromStrength(int strength) {
        if (strength >= 70) return 4;
        if (strength >= 45) return 3;
        if (strength >= 20) return 2;
        if (strength >= 1) return 1;
        return 0;
    }

    // The scan job, run as sh -c. knulli-wifi scanlist (= connmanctl scan wifi
    // + the service list) triggers the scan; the loop then asks connmanctl for
    // each wifi service's Strength and Security and prints one
    // "SSID|strength|secured" line per network. Hidden services carry no name
    // in the service list and are skipped, like they are everywhere else in
    // knulli. Verified on a TrimUI Brick: iwlist cannot scan its driver at all,
    // this returns the same networks knulli-wifi scanlist does, plus signal.
    static const char* scanScript() {
        return R"WIFISCRIPT(
PATH=/usr/sbin:/usr/bin:/sbin:/bin:$PATH
timeout 20 /usr/bin/knulli-wifi scanlist >/dev/null 2>&1
connmanctl services 2>/dev/null | while IFS= read -r line; do
    id="${line##* }"
    case "$id" in wifi_*) ;; *) continue ;; esac
    name="${line%$id}"
    name="$(printf '%s' "$name" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')"
    [ -n "$name" ] || continue
    connmanctl services "$id" 2>/dev/null | awk -v n="$name" '
        $1 == "Strength" { s = $3 }
        $1 == "Security" { sec = ($0 ~ /psk|wep|8021/) ? 1 : 0 }
        END { printf "%s|%s|%s\n", n, s, sec }'
done
)WIFISCRIPT";
    }

    void start(const std::vector<std::string>& argv, const std::string& kind) {
        std::vector<char*> args;
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);

        std::string file = "/tmp/launcher_wifi_" + kind + ".txt";
        pid_t pid = fork();
        if (pid < 0) return;
        if (pid == 0) {
            int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) dup2(fd, 1);
            int null = open("/dev/null", O_WRONLY);
            if (null >= 0) dup2(null, 2);
            execvp(argv[0].c_str(), args.data());
            _exit(127);
        }
        job.pid = pid;
        job.file = file;
        job.kind = kind;
    }

    // The scan job prints one network per line:
    //   G35R9|86|1      SSID | connman strength 0..100 | secured (1) / open (0)
    void parseScan(const std::string& text) {
        std::vector<WifiNetwork> found;
        for (const std::string& raw : splitLines(text)) {
            std::string l = trim(raw);
            if (l.empty()) continue;
            size_t p1 = l.find('|');
            if (p1 == std::string::npos) continue;
            size_t p2 = l.find('|', p1 + 1);
            std::string ssid = trim(l.substr(0, p1));
            if (ssid.empty()) continue;
            int strength = 0;
            bool secured = true;
            if (p2 != std::string::npos) {
                strength = std::atoi(l.substr(p1 + 1, p2 - p1 - 1).c_str());
                secured = l.substr(p2 + 1).find('1') != std::string::npos;
            }
            found.push_back({ssid, barsFromStrength(strength), strength, secured, false});
        }

        // A network shows up once per radio/antenna; keep the strongest cell.
        std::sort(found.begin(), found.end(), [](const WifiNetwork& a, const WifiNetwork& b) {
            return a.strength > b.strength;
        });
        std::vector<WifiNetwork> unique;
        for (const auto& n : found) {
            bool seen = false;
            for (const auto& u : unique)
                if (u.ssid == n.ssid) { seen = true; break; }
            if (!seen) unique.push_back(n);
        }

        loadSaved();
        for (auto& n : unique) n.saved = !savedKey(n.ssid).empty();
        nets = unique;
    }

    // iw dev <iface> link:
    //   Connected to 38:94:ed:19:ba:b0 (on wlan0)
    //       SSID: P35Q9
    //       signal: -33 dBm
    void parseLink(const std::string& text) {
        connected_ = false;
        connectedSsid_.clear();
        for (const std::string& raw : splitLines(text)) {
            std::string l = trim(raw);
            size_t q = l.find("SSID:");
            if (q != std::string::npos) {
                connectedSsid_ = trim(l.substr(q + 5));
                connected_ = !connectedSsid_.empty();
            }
        }
        enabled_ = readEnabled();
    }

    // knulli stores the networks it is supposed to connect to in its settings
    // file: wifi.ssid/key, wifi2.ssid/key, wifi.hidden.ssid/key, etc. connman's
    // *.config files are only a mirror, so the settings file is the authoritative
    // source for "does knulli already know the key for this SSID?".
    void loadSaved() {
        saved.clear();
        configuredSsid_.clear();
        loadSettings();
        loadConnman();
    }

    void loadSettings() {
        struct Entry {
            std::string ssid;
            std::string key;
        };
        std::vector<std::pair<std::string, Entry>> entries;

        auto entry = [&](const std::string& prefix) -> Entry& {
            for (auto& e : entries)
                if (e.first == prefix) return e.second;
            entries.push_back({prefix, Entry{}});
            return entries.back().second;
        };

        for (const char* path : {"/userdata/system/knulli.conf", "/boot/knulli-boot.conf"}) {
            std::ifstream f(path);
            if (!f) continue;

            std::string line;
            while (std::getline(f, line)) {
                std::string l = trim(line);
                if (l.empty() || l.front() == '#') continue;

                size_t eq = l.find('=');
                if (eq == std::string::npos) continue;

                std::string key = trim(l.substr(0, eq));
                std::string val = trim(l.substr(eq + 1));
                if (key.size() < 5 || key.compare(0, 5, "wifi.") != 0) continue;

                std::string field = key.substr(5);
                std::string prefix;
                bool isSsid = false;

                if (field == "ssid") {
                    isSsid = true;
                } else if (field == "key") {
                    isSsid = false;
                } else if (field.size() >= 5 && field.compare(field.size() - 5, 5, ".ssid") == 0) {
                    prefix = field.substr(0, field.size() - 5);
                    isSsid = true;
                } else if (field.size() >= 4 && field.compare(field.size() - 4, 4, ".key") == 0) {
                    prefix = field.substr(0, field.size() - 4);
                    isSsid = false;
                } else {
                    continue;
                }

                Entry& e = entry(prefix);
                if (isSsid) e.ssid = val;
                else e.key = val;
            }
        }

        for (const auto& e : entries) {
            if (!e.second.ssid.empty()) addSaved(e.second.ssid, e.second.key);
            // The un-prefixed wifi.ssid is the network knulli connects to by
            // default - the one the NETWORK field may show as configured.
            if (e.first.empty() && !e.second.ssid.empty()) configuredSsid_ = e.second.ssid;
        }
    }

    // connman can also hold saved services, which is useful if the settings file
    // was edited by something else or has a key connman already knows.
    void loadConnman() {
        for (const auto& name : listDir("/var/lib/connman")) {
            if (name.find(".config") == std::string::npos) continue;
            std::ifstream f("/var/lib/connman/" + name);
            std::string line, ssid, key;
            while (std::getline(f, line)) {
                std::string l = trim(line);
                if (l.compare(0, 5, "Name=") == 0) ssid = trim(l.substr(5));
                else if (l.compare(0, 11, "Passphrase=") == 0) key = trim(l.substr(11));
                else if (l.compare(0, 5, "Type=") == 0) {
                    if (!ssid.empty()) addSaved(ssid, key);
                    ssid.clear();
                    key.clear();
                }
            }
            if (!ssid.empty()) addSaved(ssid, key);
        }
    }

    void addSaved(const std::string& ssid, const std::string& key) {
        if (ssid.empty()) return;
        for (auto& s : saved) {
            if (s.first == ssid) {
                if (!key.empty()) s.second = key;
                return;
            }
        }
        saved.push_back({ssid, key});
    }

    static std::vector<std::string> splitLines(const std::string& s) {
        std::vector<std::string> out;
        std::istringstream f(s);
        std::string line;
        while (std::getline(f, line)) out.push_back(line);
        return out;
    }

    static std::string trim(std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
        return s;
    }

    void enabledSet(bool on) { enabled_ = on; }

    friend class Nothing;   // keeps some compilers from pruning the class
};

#endif  // WIFI_H
