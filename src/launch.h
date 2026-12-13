#pragma once
// Starting a game through knulli's configgen.
//
// emulatorlauncher is what EmulationStation uses: it resolves the system's
// emulator, core, bios, bezel and controller mapping, writes the retroarch
// custom configuration and runs the emulator. It is a thin stub that hands the
// session to configgend, a resident daemon that keeps configgen imported and
// warm. Going through the stub costs a python interpreter on every launch;
// sending the same request to the daemon's socket directly does the identical
// session without the interpreter, so the launcher does that when the daemon is
// there and execs the stub when it is not.
//
// The request is one sendmsg: a JSON header {"argv": [...], "cwd": ...,
// "env": {...}} followed by stdin/stdout/stderr passed with SCM_RIGHTS. The
// daemon answers "PID <n>" and, when the game is over, "EXIT <code>".

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "lib.h"

struct PadInfo {
    int index = -1;
    std::string guid;
    std::string name;
    std::string devicePath;
    int buttons = 0;
    int hats = 0;
    int axes = 0;
};

struct GameInfo {
    std::string system;      // rom directory, the name configgen knows: "neogeo"
    std::string systemName;  // friendly name, only used by the in-game HUD
    std::string rom;         // absolute path
    std::string name;        // gamelist label
    std::string thumbnail;   // cover image, "" when there is none
    std::string emulator;    // optional -emulator override
    std::string core;        // optional -core override
    std::string command;     // optional per-system shell command (see below)
    std::string appendConfig; // RetroArch --appendconfig file for this launch ("" = none)
};

struct LaunchSettings {
    std::string launcher = "/usr/bin/emulatorlauncher";
    std::string socket = "/run/configgend.sock";
    std::string gameinfo = "/tmp/launcher_game.xml";
    bool useDaemon = true;
    bool dryRun = false;     // print the command instead of running it
    // Devices without knulli's configgen (the ATM7013/NGM, for instance) run the
    // emulator straight from a shell command. `command` in [launch] is the global
    // template, `command` in [roms.<system>] overrides it per system. Placeholders:
    //   {rom} {core} {libretro} {system} {systemname} {name} {emulator} {thumbnail}
    // {libretro} expands to " --libretro <core>" when the system has a core set and
    // to nothing otherwise, so a launch without a configured core does not hand the
    // emulator a bogus core argument.
    std::string command;
    // Path of the RetroArch --appendconfig file the launcher writes from the
    // [core.<core>] and [system.<system>] sections of config.ini before each
    // launch. Empty = no factory defaults configured, nothing is appended.
    std::string overrideFile;
    bool execInPlace = false; // replace the launcher process instead of forking
};

// /dev/input/eventN of the pad SDL is holding, from the name udev gave it. SDL
// does not expose the device node; configgen only needs it for wheels and
// lightguns, so coming up empty is harmless.
inline std::string findInputDevicePath(const std::string& name) {
    if (name.empty()) return "";
    for (int i = 0; i < 32; ++i) {
        std::string node = "/dev/input/event" + std::to_string(i);
        std::string sysName = "/sys/class/input/event" + std::to_string(i) + "/device/name";
        FILE* f = std::fopen(sysName.c_str(), "r");
        if (!f) continue;
        char buf[256];
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
        if (n == 0) continue;
        buf[n] = 0;
        if (trim(std::string(buf)) == name) return node;
    }
    return "";
}

inline std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            default:  out += c;
        }
    }
    return out;
}

inline std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\t': out += "\\t";  break;
            case '\r': out += "\\r";  break;
            default:   out += c;
        }
    }
    return out;
}

// The command line ES builds for configgen. Player 1 is the pad the launcher
// itself is holding; without it configgen finds no controller and the emulator
// starts with nothing mapped.
inline std::vector<std::string> launchArgs(const LaunchSettings& s, const GameInfo& g,
                                           const PadInfo& p) {
    std::vector<std::string> a;
    if (p.index >= 0 && !p.name.empty()) {
        a.push_back("-p1index");      a.push_back(std::to_string(p.index));
        a.push_back("-p1guid");       a.push_back(p.guid);
        a.push_back("-p1name");       a.push_back(p.name);
        a.push_back("-p1nbbuttons");  a.push_back(std::to_string(p.buttons));
        a.push_back("-p1nbhats");     a.push_back(std::to_string(p.hats));
        a.push_back("-p1nbaxes");     a.push_back(std::to_string(p.axes));
        if (!p.devicePath.empty()) {
            a.push_back("-p1devicepath"); a.push_back(p.devicePath);
        }
    }
    a.push_back("-system");   a.push_back(g.system);
    a.push_back("-rom");      a.push_back(g.rom);
    if (!g.systemName.empty()) { a.push_back("-systemname"); a.push_back(g.systemName); }
    a.push_back("-gameinfoxml"); a.push_back(s.gameinfo);
    if (!g.emulator.empty()) { a.push_back("-emulator"); a.push_back(g.emulator); }
    if (!g.core.empty())     { a.push_back("-core");     a.push_back(g.core); }
    return a;
}

// The little xml configgen reads for the HUD's game name and thumbnail.
inline void writeGameInfoXml(const LaunchSettings& s, const GameInfo& g) {
    FILE* f = std::fopen(s.gameinfo.c_str(), "w");
    if (!f) return;
    std::fprintf(f, "<?xml version=\"1.0\"?>\n<game>\n");
    if (!g.name.empty())       std::fprintf(f, "  <name>%s</name>\n", xmlEscape(g.name).c_str());
    if (!g.thumbnail.empty())  std::fprintf(f, "  <thumbnail>%s</thumbnail>\n", xmlEscape(g.thumbnail).c_str());
    std::fprintf(f, "</game>\n");
    std::fclose(f);
}

// Fill in the placeholders of a `command` template from config.ini.
inline std::string expandCommand(const std::string& tmpl, const GameInfo& g) {
    std::string out;
    for (size_t i = 0; i < tmpl.size(); ) {
        if (tmpl[i] == '{') {
            size_t j = tmpl.find('}', i);
            if (j != std::string::npos) {
                std::string key = tmpl.substr(i + 1, j - i - 1);
                if (key == "rom")            out += g.rom;
                else if (key == "libretro") {
                    if (!g.core.empty()) out += " --libretro " + g.core;
                }
                else if (key == "core")      out += g.core;
                else if (key == "system")    out += g.system;
                else if (key == "systemname") out += g.systemName;
                else if (key == "name")      out += g.name;
                else if (key == "emulator")  out += g.emulator;
                else if (key == "thumbnail") out += g.thumbnail;
                else out += tmpl.substr(i, j - i + 1);   // unknown: leave it alone
                i = j + 1;
                continue;
            }
        }
        out += tmpl[i++];
    }
    return out;
}

inline std::string launchCommandLine(const LaunchSettings& s, const GameInfo& g, const PadInfo& p) {
    if (!g.command.empty() || !s.command.empty()) {
        std::string out = expandCommand(g.command.empty() ? s.command : g.command, g);
        if (!g.appendConfig.empty()) out += " --appendconfig " + g.appendConfig;
        return out;
    }
    std::string out = s.launcher;
    for (const auto& a : launchArgs(s, g, p)) out += " " + a;
    return out;
}

// Talks to configgend. True when the session ran (code holds its exit status),
// false when the daemon is not there or refused the request, in which case the
// caller execs the stub instead.
static bool daemonLaunch(const std::string& socketPath, const std::vector<std::string>& argv,
                         int& code) {
    int sock = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (sock < 0) return false;
    struct sockaddr_un sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof sa.sun_path) { ::close(sock); return false; }
    std::strncpy(sa.sun_path, socketPath.c_str(), sizeof(sa.sun_path) - 1);
    if (::connect(sock, (struct sockaddr*)&sa, sizeof sa) != 0) { ::close(sock); return false; }

    char cwd[512];
    std::string json = "{\"argv\":[";
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) json += ",";
        json += "\"" + jsonEscape(argv[i]) + "\"";
    }
    json += "],\"cwd\":\"";
    if (getcwd(cwd, sizeof cwd)) json += jsonEscape(cwd);
    json += "\",\"env\":{";
    extern char** environ;
    for (char** e = environ; e && *e; ++e) {
        const char* eq = std::strchr(*e, '=');
        if (!eq) continue;
        if (e != environ) json += ",";
        json += "\"" + jsonEscape(std::string(*e, static_cast<size_t>(eq - *e))) + "\":\""
             + jsonEscape(eq + 1) + "\"";
    }
    json += "}}\n";

    int fds[3] = {0, 1, 2};
    struct iovec iov = { static_cast<void*>(json.data()), json.size() };
    char cbuf[CMSG_SPACE(sizeof fds)];
    std::memset(cbuf, 0, sizeof cbuf);
    struct msghdr msg;
    std::memset(&msg, 0, sizeof msg);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof cbuf;
    struct cmsghdr* cm = CMSG_FIRSTHDR(&msg);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof fds);
    std::memcpy(CMSG_DATA(cm), fds, sizeof fds);
    if (::sendmsg(sock, &msg, 0) < 0) { ::close(sock); return false; }

    // One line at a time: "PID <n>", then "EXIT <code>" when the game ends. The
    // daemon kills the game if this connection disappears, so it stays open.
    std::string line;
    bool gotExit = false;
    for (;;) {
        char c;
        int r = ::recv(sock, &c, 1, 0);
        if (r <= 0) break;
        if (c != '\n') { line += c; continue; }
        if (line.compare(0, 4, "EXIT") == 0) {
            code = std::atoi(line.c_str() + 5);
            gotExit = true;
        }
        line.clear();
    }
    ::close(sock);
    return gotExit;
}

// Forks, runs the game, waits for it and returns its exit code. Blocks until the
// emulator finishes; the launcher resumes with the view where it left off.
static int launchGame(const LaunchSettings& s, const GameInfo& g, const PadInfo& p) {
    // Plain shell launch (no configgen on this device).
    std::string shellCmd = g.command.empty() ? s.command : g.command;
    if (!shellCmd.empty()) {
        shellCmd = expandCommand(shellCmd, g);
        // RetroArch factory settings for this core/system (see raOverrideFile).
        if (!g.appendConfig.empty())
            shellCmd += " --appendconfig " + g.appendConfig;
        if (s.dryRun) {
            std::printf("%s\n", shellCmd.c_str());
            return 0;
        }
        if (s.execInPlace) {
            execl("/bin/sh", "sh", "-c", shellCmd.c_str(), nullptr);
            std::fprintf(stderr, "launch: %s: %s\n", shellCmd.c_str(), std::strerror(errno));
            return 127;
        }
        pid_t child = fork();
        if (child < 0) {
            std::fprintf(stderr, "launch: fork failed: %s\n", std::strerror(errno));
            return -1;
        }
        if (child == 0) {
            execl("/bin/sh", "sh", "-c", shellCmd.c_str(), nullptr);
            std::fprintf(stderr, "launch: %s: %s\n", shellCmd.c_str(), std::strerror(errno));
            _exit(127);
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0) {
            if (errno != EINTR) return -1;
        }
        if (WIFEXITED(status)) return WEXITSTATUS(status);
        if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
        return -1;
    }

    std::vector<std::string> argv = launchArgs(s, g, p);
    if (s.dryRun) {
        std::printf("%s\n", launchCommandLine(s, g, p).c_str());
        return 0;
    }
    writeGameInfoXml(s, g);

    pid_t child = fork();
    if (child < 0) {
        std::fprintf(stderr, "launch: fork failed: %s\n", std::strerror(errno));
        return -1;
    }
    if (child == 0) {
        int code = 0;
        if (s.useDaemon && daemonLaunch(s.socket, argv, code)) _exit(code);
        std::vector<char*> args;
        args.reserve(argv.size() + 1);
        args.push_back(const_cast<char*>(s.launcher.c_str()));
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execv(s.launcher.c_str(), args.data());
        std::fprintf(stderr, "launch: %s: %s\n", s.launcher.c_str(), std::strerror(errno));
        _exit(127);
    }

    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}
