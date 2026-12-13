#ifndef BLUETOOTH_H
#define BLUETOOTH_H

// knulli's Bluetooth stack: /usr/bin/knulli-bluetooth wraps bluez (bluetoothctl)
// and the knulli bluetooth agent, and is the same tool the official front-ends
// drive. The launcher shells out to it so the BLUETOOTH menu behaves exactly
// like the rest of the system: enable/disable is the script's own service +
// settings-key dance, pairing is the agent's discover-and-auto-pair flow, and
// the device list is the trusted-device list bluez keeps.
//
// Same job model as wifi.h: every command runs in a forked child, the launcher
// never blocks, stdout goes to a temp file which is parsed when the child
// exits. The on/off state itself comes from controllers.bluetooth.enabled in
// knu's settings (the key the script toggles) - the a133 images have no
// /sys/class/bluetooth to read.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

struct BtDevice {
    std::string id;          // MAC address (XX:XX:XX:XX:XX:XX)
    std::string name;        // friendly name, may be empty
    std::string type;        // joystick / audio / unknown (knulli's classification)
    bool connected = false;
};

class Bluetooth {
public:
    // LAUNCHER_BT_TOOL overrides the script path (testing on machines without
    // the knulli stack); LAUNCHER_BT_CONF points readEnabled() at a single
    // settings file instead of the system ones.
    static const char* tool() {
        const char* e = getenv("LAUNCHER_BT_TOOL");
        return (e && *e) ? e : "/usr/bin/knulli-bluetooth";
    }

    bool available() const { return access(tool(), X_OK) == 0; }

    // Called once per frame: reaps a finished command and updates the state.
    void update() {
        if (job.pid <= 0) return;
        int st = 0;
        if (waitpid(job.pid, &st, WNOHANG) != job.pid) return;   // still running

        std::string out = readFile(job.file);
        bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        const std::string kind = job.kind;
        std::string tail = lastLine(out);
        job.pid = -1;

        if (kind == "list") {
            parseDevices(out);
        } else {
            // enable/disable, trust input, connect/disconnect/remove: refresh
            // the settings-key state, then re-list so the card shows the new
            // situation right away.
            lastResult = ok ? tail : "FAILED";
            poll();
            list();
        }

        actionText.clear();
        if (debug())
            std::fprintf(stderr, "bt %s -> %s (%d devices)\n", kind.c_str(),
                         ok ? "ok" : "failed", (int)devs.size());
    }

    bool busy() const { return job.pid > 0 || !actionText.empty(); }
    const std::string& action() const { return actionText; }
    const std::string& result() const { return lastResult; }   // last line of the job, or "FAILED"

    // The trusted-device list (knulli-bluetooth list): one
    //   <device id=".." name=".." type=".." connected="yes|no" />
    // line per paired device.
    void list() {
        if (job.pid > 0) return;
        actionText = "LOADING";
        start({tool(), "list"}, "list");
    }

    // knulli-bluetooth enable/disable: stops/starts the bluetooth + sixad
    // services and writes controllers.bluetooth.enabled.
    void setEnabled(bool on) {
        if (job.pid > 0) return;
        actionText = on ? "TURNING ON" : "TURNING OFF";
        enabled_ = on;
        start({tool(), on ? "enable" : "disable"}, "power");
    }

    // Pair a new device: the agent discovers, pairs, trusts and connects
    // automatically (knulli's own input-device flow). The script reports
    // progress on stdout and can take up to a minute; it needs the agent, so
    // it only runs while Bluetooth is enabled.
    void pair() {
        if (job.pid > 0 || !enabled_) return;
        actionText = "PAIRING";
        start({tool(), "trust", "input"}, "pair");
    }

    void connect(const std::string& addr) {
        if (job.pid > 0 || addr.empty()) return;
        actionText = "CONNECTING";
        start({tool(), "connect", addr}, "connect");
    }

    void disconnect(const std::string& addr) {
        if (job.pid > 0 || addr.empty()) return;
        actionText = "DISCONNECTING";
        start({tool(), "disconnect", addr}, "disconnect");
    }

    void remove(const std::string& addr) {
        if (job.pid > 0 || addr.empty()) return;
        actionText = "REMOVING";
        start({tool(), "remove", addr}, "remove");
    }

    const std::vector<BtDevice>& devices() const { return devs; }
    bool enabled() const { return enabled_; }

    // Name of the first connected device, "" when none is connected.
    std::string connectedName() const {
        for (const auto& d : devs)
            if (d.connected && !d.name.empty()) return d.name;
        return "";
    }

    int connectedCount() const {
        int n = 0;
        for (const auto& d : devs)
            if (d.connected) ++n;
        return n;
    }

    // Refresh the enabled flag without running anything heavy.
    void poll() { enabled_ = readEnabled(); }

private:
    struct Job {
        pid_t pid = -1;
        std::string file;
        std::string kind;
    };

    Job job;
    std::vector<BtDevice> devs;
    std::string actionText;
    std::string lastResult;
    bool enabled_ = false;

    static bool debug() { return getenv("LAUNCHER_DEBUG") != nullptr; }

    static std::string readFile(const std::string& path) {
        std::ifstream f(path);
        std::ostringstream s;
        s << f.rdbuf();
        return s.str();
    }

    // The last non-empty line of a job's output: the scripts report progress
    // ("Pairing ...", "Connected successfully ..."), the last line is the one
    // worth showing on the card.
    static std::string lastLine(const std::string& text) {
        std::string last;
        for (const std::string& raw : splitLines(text)) {
            std::string l = trim(raw);
            if (!l.empty()) last = l;
        }
        return last;
    }

    // knulli keeps its settings in /userdata/system/knulli.conf as key=value.
    static bool readEnabled() {
        const char* envConf = getenv("LAUNCHER_BT_CONF");
        std::vector<std::string> paths;
        if (envConf && *envConf) paths.push_back(envConf);
        else {
            paths.push_back("/userdata/system/knulli.conf");
            paths.push_back("/boot/knulli-boot.conf");
        }
        for (const auto& path : paths) {
            std::ifstream f(path);
            if (!f) continue;
            std::string line;
            while (std::getline(f, line)) {
                std::string l = trim(line);
                if (l.empty() || l.front() == '#') continue;
                size_t eq = l.find('=');
                if (eq == std::string::npos) continue;
                if (trim(l.substr(0, eq)) != "controllers.bluetooth.enabled") continue;
                return trim(l.substr(eq + 1)) != "0";
            }
        }
        return false;
    }

    void start(const std::vector<std::string>& argv, const std::string& kind) {
        std::vector<char*> args;
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);

        std::string file = "/tmp/launcher_bt_" + kind + ".txt";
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

    // knulli-bluetooth list prints one device per line:
    //   <device id="C8:2E:11:..." name="8BitDo" type="joystick" connected="no" />
    void parseDevices(const std::string& text) {
        std::vector<BtDevice> found;
        for (const std::string& raw : splitLines(text)) {
            std::string l = trim(raw);
            if (l.find("<device") == std::string::npos) continue;
            BtDevice d;
            d.id = attr(l, "id");
            d.name = attr(l, "name");
            d.type = attr(l, "type");
            d.connected = attr(l, "connected") == "yes";
            if (d.id.empty()) continue;
            found.push_back(d);
        }
        devs = found;
    }

    static std::string attr(const std::string& line, const std::string& key) {
        std::string pat = key + "=\"";
        size_t p = line.find(pat);
        if (p == std::string::npos) return "";
        p += pat.size();
        size_t q = line.find('"', p);
        if (q == std::string::npos) return "";
        return trim(line.substr(p, q - p));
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
};

#endif  // BLUETOOTH_H