#include "menu.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {
// Panel palette: opaque dark slate body with the same yellow accent the tiles use
// for the current selection, so nothing behind the panel bleeds through.
const Col kBg     = {20, 26, 33, 255};
const Col kCard   = {26, 33, 41, 255};
const Col kAccent = {247, 214, 71, 255};
const Col kText   = {205, 213, 221, 235};
const Col kDim    = {122, 134, 145, 190};
const Col kSelBg  = {40, 49, 59, 255};
const Col kKeyBg  = {34, 43, 51, 255};
const Col kKeyTxt = {18, 24, 30, 255};

// The passphrase keyboard. Eight keys a row keeps the cells wide enough to read
// on a 640x480 panel; the last row is the control keys.
const std::vector<std::vector<std::string>> kKeyboard = {
    {"a", "b", "c", "d", "e", "f", "g", "h"},
    {"i", "j", "k", "l", "m", "n", "o", "p"},
    {"q", "r", "s", "t", "u", "v", "w", "x"},
    {"y", "z", "0", "1", "2", "3", "4", "5"},
    {"6", "7", "8", "9", "-", ".", "_", "@"},
    {"!", "#", "$", "%", "&", "+", "*", "/"},
    {"SPACE", "BACK", "CAPS", "DONE"},
};

struct HighlightChoice {
    const char* name;
    uint32_t rgb;
};

// The USER INTERFACE card cycles through these presets. The first one is the
// menu's original yellow.
const HighlightChoice kHighlightChoices[] = {
    {"YELLOW",  0xF7D647},
    {"GOLD",    0xE9C467},
    {"ORANGE",  0xE68947},
    {"RED",     0xD9555C},
    {"GREEN",   0x6BC97A},
    {"CYAN",    0x4EC9C9},
    {"BLUE",    0x5B9DF0},
    {"PURPLE",  0xB073D6},
    {"WHITE",   0xE8E8E8},
};

int highlightChoiceIndex(uint32_t rgb) {
    int n = (int)(sizeof(kHighlightChoices) / sizeof(kHighlightChoices[0]));
    for (int i = 0; i < n; ++i) {
        if (kHighlightChoices[i].rgb == rgb) return i;
    }
    return -1;
}

Col accentColor(uint32_t rgb) {
    return Col{
        (Uint8)((rgb >> 16) & 0xff),
        (Uint8)((rgb >> 8) & 0xff),
        (Uint8)(rgb & 0xff),
        255
    };
}

bool debug() { return getenv("LAUNCHER_DEBUG") != nullptr; }

// -- tiny JSON reader ----------------------------------------------------------
// menus.json is intentionally simple: objects, arrays, strings, numbers and
// booleans. This keeps the menu tree external without pulling in a JSON library.
struct JsonVal {
    enum Type { Null, Object, Array, String, Number, Bool };
    Type type = Null;
    std::string value;
    std::vector<std::pair<std::string, JsonVal>> obj;
    std::vector<JsonVal> arr;
};

void skipJsonWs(const std::string& s, size_t& i) {
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
}

bool parseJsonString(const std::string& s, size_t& i, JsonVal& out) {
    if (i >= s.size() || s[i] != '"') return false;
    out.type = JsonVal::String;
    out.value.clear();
    ++i;
    while (i < s.size()) {
        char ch = s[i++];
        if (ch == '"') return true;
        if (ch == '\\' && i < s.size()) {
            char esc = s[i++];
            if (esc == 'n') out.value += '\n';
            else if (esc == 't') out.value += '\t';
            else if (esc == 'r') out.value += '\r';
            else out.value += esc;
        } else {
            out.value += ch;
        }
    }
    return false;
}

bool parseJsonValue(const std::string& s, size_t& i, JsonVal& out);

bool parseJsonObject(const std::string& s, size_t& i, JsonVal& out) {
    out.type = JsonVal::Object;
    out.obj.clear();
    ++i;  // '{'
    skipJsonWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }

    while (true) {
        std::string key;
        JsonVal keyVal;
        if (!parseJsonString(s, i, keyVal)) return false;
        key = keyVal.value;

        skipJsonWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;

        JsonVal val;
        if (!parseJsonValue(s, i, val)) return false;
        out.obj.emplace_back(key, val);

        skipJsonWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            skipJsonWs(s, i);
            continue;
        }
        if (i < s.size() && s[i] == '}') {
            ++i;
            return true;
        }
        return false;
    }
}

bool parseJsonArray(const std::string& s, size_t& i, JsonVal& out) {
    out.type = JsonVal::Array;
    out.arr.clear();
    ++i;  // '['
    skipJsonWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }

    while (true) {
        JsonVal val;
        if (!parseJsonValue(s, i, val)) return false;
        out.arr.push_back(val);

        skipJsonWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            skipJsonWs(s, i);
            continue;
        }
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        return false;
    }
}

bool parseJsonValue(const std::string& s, size_t& i, JsonVal& out) {
    skipJsonWs(s, i);
    if (i >= s.size()) return false;

    if (s[i] == '{') return parseJsonObject(s, i, out);
    if (s[i] == '[') return parseJsonArray(s, i, out);
    if (s[i] == '"') return parseJsonString(s, i, out);

    if (s.compare(i, 4, "true") == 0) {
        i += 4;
        out.type = JsonVal::Bool;
        out.value = "true";
        return true;
    }
    if (s.compare(i, 5, "false") == 0) {
        i += 5;
        out.type = JsonVal::Bool;
        out.value = "false";
        return true;
    }
    if (s.compare(i, 4, "null") == 0) {
        i += 4;
        out.type = JsonVal::Null;
        out.value = "null";
        return true;
    }

    if (std::isdigit((unsigned char)s[i]) || s[i] == '-' || s[i] == '+' || s[i] == '.') {
        size_t start = i;
        while (i < s.size() &&
               (std::isdigit((unsigned char)s[i]) || s[i] == '-' || s[i] == '+' || s[i] == '.')) {
            ++i;
        }
        out.type = JsonVal::Number;
        out.value = s.substr(start, i - start);
        return true;
    }

    return false;
}

bool parseJson(const std::string& s, JsonVal& out) {
    size_t i = 0;
    return parseJsonValue(s, i, out);
}

const JsonVal* objGet(const JsonVal& v, const std::string& key) {
    if (v.type != JsonVal::Object) return nullptr;
    for (const auto& p : v.obj) {
        if (p.first == key) return &p.second;
    }
    return nullptr;
}

std::string jsonValue(const JsonVal* v) {
    if (!v) return "";
    if (v->type == JsonVal::Null) return "";
    return v->value;
}

int jsonInt(const JsonVal* v) {
    return std::atoi(jsonValue(v).c_str());
}

std::string upper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char)s[a])) ++a;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string replaceAll(std::string s, const std::string& needle, const std::string& value) {
    if (needle.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(needle, pos)) != std::string::npos) {
        s.replace(pos, needle.size(), value);
        pos += value.size();
    }
    return s;
}

std::string formatCommand(const std::string& cmd, const std::string& value) {
    return replaceAll(replaceAll(cmd, "%s", lower(value)), "%d", lower(value));
}

std::string runCapture(const std::string& cmd) {
    if (cmd.empty()) return "";
    FILE* f = popen(cmd.c_str(), "r");
    if (!f) return "";

    std::string out;
    char buf[128];
    while (fgets(buf, sizeof(buf), f)) out += buf;
    pclose(f);

    return trim(out);
}

void runCommand(const std::string& cmd) {
    if (cmd.empty()) return;
    int rc = system(cmd.c_str());
    if (debug()) std::fprintf(stderr, "menu command: %s -> %d\n", cmd.c_str(), rc);
}

int clampInt(int v, int lo, int hi) {
    if (hi < lo) hi = lo;
    return std::max(lo, std::min(hi, v));
}

int choiceIndex(const MenuOption& opt, const std::string& value) {
    const std::string v = lower(value);
    for (int i = 0; i < (int)opt.choices.size(); ++i) {
        if (lower(opt.choices[i]) == v) return i;
    }
    return -1;
}

bool optionSupported(const MenuOption& opt) {
    if (opt.availabilityCommand.empty()) return true;
    const std::string v = lower(trim(runCapture(opt.availabilityCommand)));
    return !v.empty() && v != "false" && v != "no" && v != "none" &&
           v != "unsupported" && v != "not_supported";
}

MenuOption parseMenuOption(const JsonVal& v) {
    MenuOption o;
    o.label = jsonValue(objGet(v, "label"));
    o.type = jsonValue(objGet(v, "type"));
    if (o.type.empty()) o.type = "command";
    o.value = jsonValue(objGet(v, "value"));
    o.unit = jsonValue(objGet(v, "unit"));
    o.getCommand = jsonValue(objGet(v, "get_command"));
    o.setCommand = jsonValue(objGet(v, "set_command"));
    o.availabilityCommand = jsonValue(objGet(v, "availability_command"));
    o.min = objGet(v, "min") ? jsonInt(objGet(v, "min")) : 0;
    o.max = objGet(v, "max") ? jsonInt(objGet(v, "max")) : 100;
    o.step = objGet(v, "step") ? jsonInt(objGet(v, "step")) : 10;
    if (o.step <= 0) o.step = 1;
    if (o.max < o.min) o.max = o.min;

    const JsonVal* choices = objGet(v, "choices");
    if (choices && choices->type == JsonVal::Array) {
        for (const auto& c : choices->arr) {
            const std::string value = jsonValue(&c);
            if (!value.empty()) o.choices.push_back(value);
        }
    }

    if (o.type == "slider") {
        const std::string fallback = o.value.empty() ? std::to_string((o.min + o.max) / 2) : o.value;
        o.valueInt = clampInt(std::atoi(fallback.c_str()), o.min, o.max);
        o.value = std::to_string(o.valueInt);
    }

    return o;
}

MenuEntry parseMenuEntry(const JsonVal& v) {
    MenuEntry e;
    e.label = jsonValue(objGet(v, "label"));
    e.title = jsonValue(objGet(v, "title"));
    if (e.title.empty()) e.title = e.label;
    e.type = jsonValue(objGet(v, "type"));
    if (e.type.empty()) e.type = "menu";
    e.hint = jsonValue(objGet(v, "hint"));
    if (e.hint.empty()) e.hint = "DPAD NAVIGATE  A CHANGE  B BACK";

    const JsonVal* children = objGet(v, "children");
    if (children && children->type == JsonVal::Array) {
        for (const auto& c : children->arr) {
            MenuEntry child = parseMenuEntry(c);
            if (!child.label.empty()) e.children.push_back(child);
        }
    }

    const JsonVal* options = objGet(v, "options");
    if (options && options->type == JsonVal::Array) {
        for (const auto& o : options->arr) {
            MenuOption option = parseMenuOption(o);
            if (!option.label.empty()) e.options.push_back(option);
        }
    }

    return e;
}

std::vector<MenuEntry> parseMenuEntries(const JsonVal& root) {
    std::vector<MenuEntry> out;
    const JsonVal* entries = objGet(root, "entries");
    if (!entries || entries->type != JsonVal::Array) return out;

    for (const auto& entry : entries->arr) {
        MenuEntry e = parseMenuEntry(entry);
        if (!e.label.empty()) out.push_back(e);
    }

    return out;
}

std::vector<MenuEntry> fallbackMenuEntries() {
    static const char* kFallbackMenus = R"({
  "title": "SYSTEM SETTINGS",
  "hint": "DPAD NAVIGATE  A OPEN  B CLOSE",
  "entries": [
    {"label":"GAME","type":"menu","hint":"DPAD NAVIGATE  A SELECT  B BACK","options":[{"label":"RESCAN ROMS","type":"action","value":"rescan"}]},
    {"label":"USER INTERFACE","type":"ui","hint":"DPAD  < > ADJUST  A CHANGE  B BACK"},
    {"label":"SOUND","type":"sound","hint":"< > ADJUST  A MUTE/MUSIC"},
    {"label":"BRIGHTNESS","type":"brightness","hint":"< > ADJUST  A MAX"},
    {"label":"NETWORK","type":"wifi","hint":"DPAD NAVIGATE  A CHANGE  B BACK"},
    {"label":"BLUETOOTH","type":"bluetooth","hint":"DPAD NAVIGATE  A CHANGE  B BACK"},
    {"label":"QUIT","type":"power","hint":"A SELECT  B BACK"}
  ]
})";

    JsonVal root;
    if (!parseJson(kFallbackMenus, root)) return {};
    return parseMenuEntries(root);
}

std::string menuFileFor(const std::string& baseDir) {
    if (baseDir.empty()) return "menus.json";
    if (baseDir.back() == '/') return baseDir + "menus.json";
    return baseDir + "/menus.json";
}

}

Menu::Menu() {
    mainPanel.title = "SYSTEM SETTINGS";
    mainPanel.hint = "DPAD NAVIGATE  A OPEN  B CLOSE";
    // The knulli menu also has CONTROLLER, DEVICE and ADVANCED cards, but every
    // one of them drives /usr/bin/knulli-* tools that this board does not have, so
    // they are left out of the list rather than shown as dead entries.
    for (const char* e : {"GAME", "USER INTERFACE", "SOUND", "BRIGHTNESS",
                          "NETWORK", "BLUETOOTH", "QUIT"})
        mainPanel.rows.push_back({e, "", -1, -1, false, true});

    if (wifi.available()) wifi.poll();
    if (bt.available()) bt.poll();
}

bool Menu::loadMenus(const std::string& baseDir) {
    menuPath = menuFileFor(baseDir);

    std::ifstream f(menuPath);
    if (f) {
        std::string content((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());
        JsonVal root;
        if (parseJson(content, root)) {
            std::vector<MenuEntry> entries = parseMenuEntries(root);
            if (!entries.empty()) {
                menuEntries = entries;
                mainPanel.title = jsonValue(objGet(root, "title"));
                if (mainPanel.title.empty()) mainPanel.title = "SYSTEM SETTINGS";
                mainPanel.hint = jsonValue(objGet(root, "hint"));
                if (mainPanel.hint.empty()) mainPanel.hint = "DPAD NAVIGATE  A OPEN  B CLOSE";
                mainPanel.rows.clear();
                for (const auto& e : menuEntries) {
                    Row r;
                    r.label = e.label;
                    r.actionable = true;
                    mainPanel.rows.push_back(r);
                }
                if (mainPanel.selected >= (int)mainPanel.rows.size()) mainPanel.selected = 0;
                if (debug()) std::fprintf(stderr, "menus: %s\n", menuPath.c_str());
                return true;
            }
        }
    }

    menuEntries = fallbackMenuEntries();
    if (!menuEntries.empty()) {
        mainPanel.rows.clear();
        for (const auto& e : menuEntries) {
            Row r;
            r.label = e.label;
            r.actionable = true;
            mainPanel.rows.push_back(r);
        }
        if (mainPanel.selected >= (int)mainPanel.rows.size()) mainPanel.selected = 0;
    }
    return false;
}

void Menu::setHighlightColor(uint32_t rgb) {
    highlightColor = rgb;
    highlightIndex = highlightChoiceIndex(rgb);
    highlightLabel = highlightIndex >= 0 ? kHighlightChoices[highlightIndex].name : "CUSTOM";
}

void Menu::toggle() {
    if (visible) back();
    else open();
}

void Menu::open() {
    visible = true;
    mainPanel.selected = 0;
}

void Menu::close() {
    visible = false;
    submenuIndex = -1;
    subPanel.rows.clear();
    netLevel = 0;
    btLevel = 0;
    if (debug()) std::fprintf(stderr, "menu closed\n");
}

void Menu::back() {
    if (submenuIndex >= 0) {
        if (currentEntry && currentEntry->type == "power" && !pendingPowerAction.empty()) {
            pendingPowerAction.clear();
            buildSubmenu(submenuIndex);
            return;
        }
        if (currentEntry && currentEntry->type == "wifi" && netLevel > 0) {
            netLevel--;
            if (netLevel == 0) refreshNetworkCard();
            return;
        }
        if (currentEntry && currentEntry->type == "bluetooth" && btLevel > 0) {
            btLevel--;
            if (btLevel == 0) refreshBluetoothCard();
            return;
        }
        if (currentEntry && currentEntry->type != "ui" && currentEntry->type != "wifi" &&
            currentEntry->type != "bluetooth" && currentEntry->type != "power" &&
            menuStack.size() > 1) {
            menuStack.pop_back();
            currentEntry = menuStack.back();
            refreshGenericCard();
            return;
        }
        closeSubmenu();
    } else {
        close();
    }
}

// Ease the panel and the sub-menu card in/out.
void Menu::update(double dt) {
    wifi.update();                       // reap the wireless command, if any
    bt.update();                         // reap the bluetooth command, if any
    if (submenuIndex >= 0 && currentEntry && currentEntry->type == "wifi") {
        std::string sig = std::string(wifi.enabled() ? "1" : "0") +
                          (wifi.connected() ? wifi.connectedSsid() : "") +
                          (wifi.ip().empty() ? "" : "|ip=" + wifi.ip()) +
                          (wifi.busy() ? " busy" : "") + wifi.action() +
                          ":" + std::to_string(wifi.networks().size());
        if (sig != netSignature) {
            netSignature = sig;
            refreshNetworkCard();
        }
    }
    if (submenuIndex >= 0 && currentEntry && currentEntry->type == "bluetooth") {
        std::string sig = std::string(bt.enabled() ? "1" : "0") +
                          (bt.busy() ? " busy" : "") + bt.action() +
                          ":" + std::to_string(bt.devices().size()) +
                          ":" + bt.connectedName() + ":" + bt.result();
        if (sig != btSignature) {
            btSignature = sig;
            refreshBluetoothCard();
        }
    }
    const float target = visible ? 1.0f : 0.0f;
    if (slide != target) {
        slide = (float)damp(slide, target, 9.0, dt);
        if (std::fabs(slide - target) < 0.004f) slide = target;
    }
    const float subTarget = submenuIndex >= 0 ? 1.0f : 0.0f;
    if (subSlide != subTarget) {
        subSlide = (float)damp(subSlide, subTarget, 9.0, dt);
        if (std::fabs(subSlide - subTarget) < 0.004f) subSlide = subTarget;
    }
}

void Menu::openSubmenu(int entry) {
    submenuIndex = entry;
    menuStack.clear();
    currentEntry = nullptr;

    if (entry >= 0 && entry < (int)menuEntries.size()) {
        currentEntry = &menuEntries[entry];
        menuStack.push_back(currentEntry);
    }

    buildSubmenu(entry);
    if (debug()) std::fprintf(stderr, "submenu: %s\n", subPanel.title.c_str());
}

void Menu::closeSubmenu() {
    submenuIndex = -1;
    subPanel.rows.clear();
    subPanel.subtitle.clear();
    pendingPowerAction.clear();
    netLevel = 0;
    currentEntry = nullptr;
    menuStack.clear();
    if (debug()) std::fprintf(stderr, "submenu closed\n");
}

void Menu::openEntry(MenuEntry* entry) {
    if (!entry) return;
    entry->selected = 0;
    menuStack.push_back(entry);
    currentEntry = entry;
    refreshGenericCard();
    if (debug()) std::fprintf(stderr, "menu entry: %s\n", entry->label.c_str());
}

void Menu::refreshOptionValue(MenuOption& opt) {
    if (opt.type == "cycle") {
        std::string val = opt.getCommand.empty() ? opt.value : runCapture(opt.getCommand);
        if (val.empty()) val = opt.value;
        if (val.empty() && !opt.choices.empty()) val = opt.choices[0];
        opt.value = lower(val);
    } else if (opt.type == "toggle") {
        std::string val = opt.getCommand.empty() ? opt.value : runCapture(opt.getCommand);
        if (val.empty()) val = opt.value;
        const std::string v = lower(val);
        opt.value = (v == "1" || v == "on" || v == "true") ? "on" : "off";
    } else if (opt.type == "slider") {
        std::string val = opt.getCommand.empty() ? opt.value : runCapture(opt.getCommand);
        if (!val.empty()) {
            opt.valueInt = clampInt(std::atoi(val.c_str()), opt.min, opt.max);
        } else if (!opt.value.empty()) {
            opt.valueInt = clampInt(std::atoi(opt.value.c_str()), opt.min, opt.max);
        }
        opt.value = std::to_string(opt.valueInt);
    }
}

std::string Menu::displayValue(const MenuOption& opt) const {
    if (opt.value == "unsupported") return "NOT SUPPORTED";
    if (opt.type == "slider") {
        return std::to_string(opt.valueInt) + opt.unit;
    }
    if (opt.type == "toggle") {
        return lower(opt.value) == "on" ? "ON" : "OFF";
    }
    if (opt.type == "cycle") {
        if (opt.value.empty()) return "(none)";
        return upper(opt.value);
    }
    if (opt.type == "action")
        return "";   // a one-shot action has no state to show; the label says it all
    if (!opt.value.empty()) return opt.value;
    return opt.label.empty() ? "" : "COMING SOON";
}

void Menu::refreshGenericCard() {
    subPanel.rows.clear();
    subPanel.subtitle.clear();
    subPanel.keyboard = false;

    if (!currentEntry) {
        subPanel.title = "MENU";
        subPanel.hint = "B BACK";
        subPanel.width = 0.34f;
        Row r;
        r.label = "NOT IMPLEMENTED YET";
        r.value = "COMING SOON";
        subPanel.rows.push_back(r);
        return;
    }

    if (currentEntry->children.empty()) {
        if (currentEntry->selected < 0) currentEntry->selected = 0;
        if (!currentEntry->options.empty() &&
            currentEntry->selected >= (int)currentEntry->options.size())
            currentEntry->selected = (int)currentEntry->options.size() - 1;
    } else {
        if (currentEntry->selected < 0) currentEntry->selected = 0;
        if (currentEntry->selected >= (int)currentEntry->children.size())
            currentEntry->selected = (int)currentEntry->children.size() - 1;
    }

    subPanel.selected = currentEntry->selected;
    subPanel.title = currentEntry->title;
    subPanel.subtitle = currentEntry->title == currentEntry->label ? "" : currentEntry->label;
    subPanel.hint = currentEntry->hint;
    subPanel.width = currentEntry->children.size() > 1 ? 0.36f : 0.38f;

    if (!currentEntry->children.empty()) {
        for (const auto& child : currentEntry->children) {
            Row r;
            r.label = child.label;
            r.actionable = true;
            subPanel.rows.push_back(r);
        }
        return;
    }

    if (!currentEntry->options.empty()) {
        for (auto& opt : currentEntry->options) {
            Row r;
            r.label = opt.label;
            if (!optionSupported(opt)) {
                opt.value = "unsupported";
                r.value = "NOT SUPPORTED";
            } else {
                refreshOptionValue(opt);
                r.value = displayValue(opt);
            }
            r.actionable = opt.value != "unsupported";
            subPanel.rows.push_back(r);
        }
        return;
    }

    Row r;
    r.label = "NOT IMPLEMENTED YET";
    r.value = "COMING SOON";
    subPanel.rows.push_back(r);
}

void Menu::applyOption(MenuOption& opt, const std::string& value) {
    if (opt.value == "unsupported") return;
    if (opt.type == "slider") {
        opt.valueInt = clampInt(std::atoi(value.c_str()), opt.min, opt.max);
        opt.value = std::to_string(opt.valueInt);
    } else if (opt.type == "toggle") {
        const std::string v = lower(value);
        opt.value = (v == "1" || v == "on" || v == "true") ? "on" : "off";
    } else {
        opt.value = lower(value);
    }

    runCommand(formatCommand(opt.setCommand, opt.value));
    refreshGenericCard();
}

void Menu::handleGenericInput(int key) {
    if (!currentEntry) return;

    const int rowN = (int)(currentEntry->children.empty() ? currentEntry->options.size()
                                                          : currentEntry->children.size());
    if (rowN == 0) return;

    if (key == 0) {
        if (currentEntry->selected > 0) --currentEntry->selected;
        subPanel.selected = currentEntry->selected;
        return;
    }
    if (key == 1) {
        if (currentEntry->selected < rowN - 1) ++currentEntry->selected;
        subPanel.selected = currentEntry->selected;
        return;
    }

    if (!currentEntry->children.empty()) {
        if (key == 2 && currentEntry->selected < (int)currentEntry->children.size()) {
            openEntry(&currentEntry->children[currentEntry->selected]);
        }
        return;
    }

    if (currentEntry->options.empty()) return;
    if (currentEntry->selected < 0) currentEntry->selected = 0;
    if (currentEntry->selected >= (int)currentEntry->options.size())
        currentEntry->selected = (int)currentEntry->options.size() - 1;

    MenuOption& opt = currentEntry->options[currentEntry->selected];

    if (key == 2) {
        if (opt.type == "cycle") {
            if (opt.choices.empty()) return;
            int idx = choiceIndex(opt, opt.value);
            if (idx < 0) idx = 0;
            idx = (idx + 1) % (int)opt.choices.size();
            applyOption(opt, opt.choices[idx]);
        } else if (opt.type == "toggle") {
            applyOption(opt, lower(opt.value) == "on" ? "off" : "on");
        } else if (opt.type == "slider") {
            applyOption(opt, std::to_string(opt.valueInt));
        } else if (opt.type == "action") {
            // One-shot in-app actions. The main loop consumes the request and
            // does the work; the menu closes so the result is on screen at once.
            if (opt.value == "rescan") {
                rescanRequested = true;
                if (debug()) std::fprintf(stderr, "menu: rescan requested\n");
                close();
            }
        } else {
            applyOption(opt, opt.value.empty() ? opt.label : opt.value);
        }
        return;
    }

    if (key == 3 || key == 4) {
        int dir = (key == 4) ? 1 : -1;

        if (opt.type == "slider") {
            int next = clampInt(opt.valueInt + dir * opt.step, opt.min, opt.max);
            applyOption(opt, std::to_string(next));
        } else if (opt.type == "cycle" && !opt.choices.empty()) {
            int idx = choiceIndex(opt, opt.value);
            if (idx < 0) idx = 0;
            idx = (idx + dir + (int)opt.choices.size()) % (int)opt.choices.size();
            applyOption(opt, opt.choices[idx]);
        } else if (opt.type == "toggle") {
            applyOption(opt, lower(opt.value) == "on" ? "off" : "on");
        }
    }
}

// Build the sub-card for the chosen entry. Wi-Fi, USER INTERFACE and QUIT remain
// launcher-specific; everything else comes from the external menu tree.
void Menu::buildSubmenu(int entry) {
    const std::string name = mainPanel.rows[entry].label;
    const std::string type = currentEntry ? currentEntry->type : "menu";

    subPanel.selected = 0;
    subPanel.title = name;
    subPanel.rows.clear();
    subPanel.subtitle.clear();

    if (currentEntry) {
        if (currentEntry->selected >= 0)
            subPanel.selected = currentEntry->selected;
    }

    if (type == "wifi" || name == "NETWORK") {
        netLevel = 0;
        if (wifi.available()) wifi.scan();     // the list is fresh every time
        refreshNetworkCard();
        return;
    }

    if (type == "bluetooth" || name == "BLUETOOTH") {
        btLevel = 0;
        if (bt.available()) bt.list();         // the list is fresh every time
        refreshBluetoothCard();
        return;
    }

    if (type == "ui" || name == "USER INTERFACE") {
        subPanel.hint = currentEntry && !currentEntry->hint.empty()
                        ? currentEntry->hint
                        : "DPAD  < > ADJUST  A CHANGE  B BACK";
        refreshUiCard();
        return;
    }

    if (type == "sound" || name == "SOUND") {
        subPanel.hint = currentEntry && !currentEntry->hint.empty()
                        ? currentEntry->hint
                        : "< > ADJUST  A MUTE";
        refreshSoundCard();
        return;
    }

    if (type == "brightness" || name == "BRIGHTNESS") {
        subPanel.hint = currentEntry && !currentEntry->hint.empty()
                        ? currentEntry->hint
                        : "< > ADJUST  A MAX";
        refreshBrightnessCard();
        return;
    }

    if (type == "power" || name == "QUIT") {
        mode = Mode::Power;

        if (pendingPowerAction.empty()) {
            subPanel.title = "POWER OPTIONS";
            subPanel.subtitle.clear();
            subPanel.hint = "A SELECT  B BACK";
            subPanel.rows.push_back({"REBOOT", "", -1, -1, false, true});
            subPanel.rows.push_back({"SUSPEND", "", -1, -1, false, true});
            subPanel.rows.push_back({"SHUTDOWN", "", -1, -1, false, true});
        } else {
            std::string verb = pendingPowerAction == "SUSPEND" ? "suspend"
                             : pendingPowerAction == "SHUTDOWN" ? "shut down"
                             : "reboot";
            subPanel.title = pendingPowerAction;
            subPanel.subtitle = "This will " + verb + " the system";
            subPanel.hint = "A CONFIRM  B CANCEL";
            subPanel.selected = 0;
            subPanel.rows.push_back({"CONFIRM", "", -1, -1, false, true});
            subPanel.rows.push_back({"CANCEL", "", -1, -1, false, true});
        }
        return;
    }

    if (type == "menu" || type == "command" || !currentEntry) {
        refreshGenericCard();
        return;
    }

    // Unknown/legacy entries: use the old placeholder card.
    subPanel.hint = "B BACK";
    subPanel.rows.push_back({"NOT IMPLEMENTED YET", "COMING SOON", -1, -1, false, false});
}

// Re-build the NETWORK card from the wireless driver's state. The card has three
// levels: the summary, the list of networks found by the scan, and the keyboard
// for the selected network's passphrase.
void Menu::refreshNetworkCard() {
    subPanel.rows.clear();
    subPanel.subtitle.clear();
    subPanel.keyboard = false;
    subPanel.width = 0.34f;

    if (!wifi.available()) {
        subPanel.hint = "B BACK";
        subPanel.rows.push_back({"NO WI-FI", "knulli-wifi missing", -1, -1, false, false});
        return;
    }

    const auto& nets = wifi.networks();
    if (netIndex >= (int)nets.size()) netIndex = nets.empty() ? 0 : (int)nets.size() - 1;

    // Keep the card on the network the user has actually picked; if nothing has
    // been picked yet, use the one the device is currently connected to.
    if (targetSsid.empty() && wifi.connected()) {
        for (size_t i = 0; i < nets.size(); ++i) {
            if (nets[i].ssid == wifi.connectedSsid()) {
                netIndex = (int)i;
                targetSsid = nets[i].ssid;
                break;
            }
        }
    }
    if (!targetSsid.empty()) {
        for (size_t i = 0; i < nets.size(); ++i) {
            if (nets[i].ssid == targetSsid) {
                netIndex = (int)i;
                break;
            }
        }
    }

    if (netLevel == 2) {
        // The keyboard is drawn by renderKeyboard(), it has no rows.
        subPanel.title = "PASSWORD";
        subPanel.subtitle = nets.empty() ? "" : nets[netIndex].ssid;
        subPanel.keyboard = true;
        subPanel.width = 0.52f;
        subPanel.hint = "DPAD KEY  A TYPE  Y DEL  X SHIFT  B DONE";
        return;
    }

    if (netLevel == 1) {
        subPanel.title = "NETWORKS";
        subPanel.width = 0.5f;
        subPanel.hint = "DPAD PICK  A CONNECT  B BACK";
        if (nets.empty()) {
            Row none;
            none.label = "NO NETWORKS";
            none.value = wifi.busy() ? wifi.action() : "A SCAN";
            none.actionable = true;
            subPanel.rows.push_back(none);
            return;
        }
        for (const auto& n : nets) {
            Row r;
            r.label = n.ssid;
            r.signal = n.bars;
            if (wifi.connected() && wifi.connectedSsid() == n.ssid) r.value = "ON";
            else if (n.saved) r.value = "SAVED";
            else if (n.secured) r.value = "NEW";
            else r.value = "OPEN";
            r.actionable = true;
            subPanel.rows.push_back(r);
        }
        if (subPanel.selected >= (int)subPanel.rows.size())
            subPanel.selected = (int)subPanel.rows.size() - 1;
        return;
    }

    subPanel.title = "NETWORK";
    subPanel.hint = "DPAD NAVIGATE  A CHANGE  B BACK";

    Row wifiRow;
    wifiRow.label = "WIFI";
    wifiRow.value = wifi.enabled() ? "ON" : "OFF";
    wifiRow.toggleable = true;
    wifiRow.actionable = true;
    subPanel.rows.push_back(wifiRow);

    // The NETWORK field may only show a network that is actually targeted: the
    // one the user picked, the one connected, or the one knulli is configured
    // to connect to. A scan result is not "configured" - showing the first
    // network a scan found made it look like the device was set to it.
    std::string shownSsid = targetSsid;
    if (shownSsid.empty() && wifi.connected()) shownSsid = wifi.connectedSsid();
    if (shownSsid.empty()) shownSsid = wifi.configuredSsid();

    Row ssid;
    ssid.label = "NETWORK";
    ssid.value = shownSsid.empty() ? "NONE" : shownSsid;
    for (const auto& n : nets)
        if (n.ssid == shownSsid) { ssid.signal = n.bars; break; }
    ssid.actionable = true;
    subPanel.rows.push_back(ssid);

    Row pwd;
    pwd.label = "PASSWORD";
    std::string key = typedKey.empty() ? wifi.savedKey(shownSsid) : typedKey;
    if (key.empty()) pwd.value = "(none)";
    else pwd.value = std::string(std::min<size_t>(key.size(), 10), '*');
    pwd.actionable = true;
    subPanel.rows.push_back(pwd);

    Row scan;
    scan.label = "SCAN";
    scan.value = wifi.busy() ? wifi.action()
                             : (nets.empty() ? "0 FOUND" : std::to_string(nets.size()) + " FOUND");
    scan.actionable = true;
    subPanel.rows.push_back(scan);

    Row status;
    status.label = "STATUS";
    if (wifi.busy()) status.value = wifi.action();
    else if (wifi.connected()) status.value = "CONNECTED";
    else if (!wifi.result().empty()) status.value = wifi.result();
    else status.value = "TAP A";
    status.actionable = true;
    subPanel.rows.push_back(status);

    // The IP is only shown once the network has actually assigned one.
    if (!wifi.ip().empty()) {
        Row ip;
        ip.label = "IP";
        ip.value = wifi.ip();
        ip.actionable = false;
        subPanel.rows.push_back(ip);
    }
}

// Re-build the BLUETOOTH card from knulli-bluetooth's state. The card has two
// levels: the summary and the list of paired devices. Pairing itself runs
// through knulli's agent (discover + auto-pair + connect), so there is no
// keyboard level like the NETWORK card has.
void Menu::refreshBluetoothCard() {
    subPanel.rows.clear();
    subPanel.subtitle.clear();
    subPanel.keyboard = false;
    subPanel.width = 0.34f;

    if (!bt.available()) {
        subPanel.hint = "B BACK";
        subPanel.rows.push_back({"NO BLUETOOTH", "knulli-bluetooth missing", -1, -1, false, false});
        return;
    }

    const auto& devs = bt.devices();
    if (btIndex >= (int)devs.size()) btIndex = devs.empty() ? 0 : (int)devs.size() - 1;

    if (btLevel == 1) {
        subPanel.title = "DEVICES";
        subPanel.width = 0.5f;
        subPanel.hint = "DPAD PICK  A CONNECT  X REMOVE  B BACK";
        if (devs.empty()) {
            Row none;
            none.label = "NO DEVICES";
            none.value = bt.busy() ? bt.action() : (bt.enabled() ? "A PAIR" : "BT OFF");
            none.actionable = true;
            subPanel.rows.push_back(none);
            return;
        }
        for (const auto& d : devs) {
            Row r;
            r.label = d.name.empty() ? d.id : d.name;
            r.value = d.connected ? "ON" : "OFF";
            r.actionable = true;
            subPanel.rows.push_back(r);
        }
        if (subPanel.selected >= (int)subPanel.rows.size())
            subPanel.selected = (int)subPanel.rows.size() - 1;
        return;
    }

    subPanel.title = "BLUETOOTH";
    subPanel.hint = "DPAD NAVIGATE  A CHANGE  B BACK";

    Row btRow;
    btRow.label = "BLUETOOTH";
    btRow.value = bt.enabled() ? "ON" : "OFF";
    btRow.toggleable = true;
    btRow.actionable = true;
    subPanel.rows.push_back(btRow);

    Row pair;
    pair.label = "PAIR";
    if (bt.busy()) pair.value = bt.action();
    else if (!bt.enabled()) pair.value = "NEEDS BT ON";
    else pair.value = "NEW DEVICE";
    pair.actionable = true;
    subPanel.rows.push_back(pair);

    Row devices;
    devices.label = "DEVICES";
    if (bt.busy()) devices.value = bt.action();
    else if (!devs.empty()) devices.value = std::to_string(devs.size()) + " PAIRED";
    else devices.value = "NONE";
    devices.actionable = true;
    subPanel.rows.push_back(devices);

    Row status;
    status.label = "STATUS";
    if (bt.busy()) status.value = bt.action();
    else if (bt.connectedCount() > 0) {
        std::string name = bt.connectedName();
        status.value = name.empty() ? "CONNECTED" : "CONNECTED: " + name;
    }
    else if (!bt.result().empty()) status.value = bt.result();
    else status.value = bt.enabled() ? "TAP A" : "OFF";
    status.actionable = true;
    subPanel.rows.push_back(status);
}

// The USER INTERFACE card: three independent text scales - the titles in the
// views, the header/hint chrome, and the menu itself - plus the switches that
// hide the hint bar and the header status cluster. These are live settings, not
// mock state: the main loop reads them back into the config each frame.
void Menu::refreshUiCard() {
    subPanel.rows.clear();

    auto scaleRow = [&](const char* label, float v) {
        Row r;
        r.label = label;
        r.num = (int)(v * 100.0f + 0.5f);
        r.value = std::to_string(r.num) + "%";
        r.actionable = true;  // A puts it back to 100%
        subPanel.rows.push_back(r);
    };
    scaleRow("ROM TEXT", titleScale);
    scaleRow("HEADER/HINTS", chromeScale);
    scaleRow("MENU TEXT", menuScale);

    Row hints;
    hints.label = "HINT BAR";
    hints.value = uiHints ? "ON" : "OFF";
    hints.toggleable = true;
    hints.actionable = true;
    subPanel.rows.push_back(hints);

    Row status;
    status.label = "STATUS";
    status.value = uiStatus ? "ON" : "OFF";
    status.toggleable = true;
    status.actionable = true;
    subPanel.rows.push_back(status);

    Row desc;
    desc.label = "DESCRIPTIONS";
    desc.value = uiDescriptions ? "ON" : "OFF";
    desc.toggleable = true;
    desc.actionable = true;
    subPanel.rows.push_back(desc);

    Row strip;
    strip.label = "STRIP LABELS";
    strip.value = uiStripSelectedOnly ? "SELECTED" : "ALL";
    strip.toggleable = true;
    strip.actionable = true;
    subPanel.rows.push_back(strip);

    Row highlight;
    highlight.label = "HIGHLIGHT";
    highlight.value = highlightLabel;
    highlight.num = highlightIndex;
    highlight.actionable = true;
    subPanel.rows.push_back(highlight);
}

// The SOUND card: one level for the whole machine. RetroArch gets it through
// NGM_VOLUME and volume.ini; the gain stage in the OSS driver applies it, so the
// same number scales every core's output, and it is live during a game.
void Menu::refreshSoundCard() {
    subPanel.rows.clear();

    Row vol;
    vol.label = "VOLUME";
    vol.num = muteOutput ? 0 : volumePercent;
    vol.value = std::to_string(vol.num) + "%";
    vol.actionable = true;  // A puts it back to 100%
    subPanel.rows.push_back(vol);

    Row mute;
    mute.label = "MUTE";
    mute.value = muteOutput ? "ON" : "OFF";
    mute.toggleable = true;
    mute.actionable = true;
    subPanel.rows.push_back(mute);

    Row music;
    music.label = "MUSIC";
    music.value = musicOn ? "ON" : "OFF";
    music.toggleable = true;
    music.actionable = true;
    subPanel.rows.push_back(music);

    subPanel.subtitle = "select + dpad up/down";
}

// The BRIGHTNESS card: the panel's backlight. The launcher writes the level to
// /sys/class/backlight/gl5201_pwm_backlight/brightness (0..max_brightness, 160 on
// this board), so one number dims the front end and every emulator alike, and it
// survives a reboot through brightness.ini. The dial stops at 15% because the PWM
// flickers below about 24 counts.
void Menu::refreshBrightnessCard() {
    subPanel.rows.clear();

    Row lcd;
    lcd.label = "LCD";
    lcd.num = brightnessPercent;
    lcd.value = std::to_string(brightnessPercent) + "%";
    lcd.actionable = true;   // A puts it back to full
    subPanel.rows.push_back(lcd);

    subPanel.subtitle = "select + dpad left/right";
}

void Menu::runPowerAction(std::string action) {
    pendingPowerAction.clear();
    close();

    if (debug()) std::fprintf(stderr, "power: %s\n", action.c_str());

    if (action == "REBOOT") {
        // knulli-shutdown handles the knulli housekeeping: unpausing ES, muting
        // audio, turning the display off, and marking the boot flags.
        int rc = system("/usr/bin/knulli-shutdown -r");
        if (rc != 0) rc = system("/sbin/shutdown -r now");
        (void)rc;
        exitRequested = true;
    } else if (action == "SHUTDOWN") {
        int rc = system("/usr/bin/knulli-shutdown -s");
        if (rc != 0) rc = system("/sbin/poweroff");
        (void)rc;
        exitRequested = true;
    } else if (action == "SUSPEND") {
        // knulli-suspend sets up the wake alarm / idle state and then suspends.
        int rc = system("/usr/bin/knulli-suspend");
        if (rc != 0) rc = system("pm-suspend");
        (void)rc;
    }
}

void Menu::handleInput(int key) {
    if (!visible) return;
    if (submenuIndex >= 0) handleSubInput(key);
    else handleMainInput(key);
}

void Menu::handleMainInput(int key) {
    const int n = (int)mainPanel.rows.size();
    if (key == 0) {
        if (mainPanel.selected > 0) mainPanel.selected--;
    } else if (key == 1) {
        if (mainPanel.selected < n - 1) mainPanel.selected++;
    } else if (key == 2) {
        openSubmenu(mainPanel.selected);
    }
    if (debug() && n > 0)
        std::fprintf(stderr, "menu card: %s\n", mainPanel.rows[mainPanel.selected].label.c_str());
}

void Menu::handleSubInput(int key) {
    const std::string name = mainPanel.rows[submenuIndex].label;
    const std::string type = currentEntry ? currentEntry->type : "menu";

    if (type == "ui" || name == "USER INTERFACE") {
        const int n = (int)subPanel.rows.size();
        if (key == 0) {  // up
            if (subPanel.selected > 0) --subPanel.selected;
            return;
        }
        if (key == 1) {  // down
            if (subPanel.selected < n - 1) ++subPanel.selected;
            return;
        }

        const std::string row = subPanel.rows[subPanel.selected].label;
        if (row == "HIGHLIGHT") {
            if (key == 3 || key == 4 || key == 2) {
                int dir = (key == 3) ? -1 : 1;
                int n = (int)(sizeof(kHighlightChoices) / sizeof(kHighlightChoices[0]));
                highlightIndex = (highlightIndex + dir + n) % n;
                highlightColor = kHighlightChoices[highlightIndex].rgb;
                highlightLabel = kHighlightChoices[highlightIndex].name;
                if (debug()) std::fprintf(stderr, "highlight: %s\n", highlightLabel.c_str());
            }
            refreshUiCard();
            return;
        }

        float* target = row == "ROM TEXT" ? &titleScale
                    : row == "HEADER/HINTS" ? &chromeScale
                    : row == "MENU TEXT" ? &menuScale : nullptr;
        if ((key == 3 || key == 4) && target) {
            int dir = (key == 4) ? 1 : -1;
            *target = (float)clampd(*target + 0.05f * dir, 0.7f, 1.6f);
            if (debug()) std::fprintf(stderr, "%s: %.2f\n", row.c_str(), *target);
        } else if (key == 2) {
            if (row == "HINT BAR") uiHints = !uiHints;
            else if (row == "STATUS") uiStatus = !uiStatus;
            else if (row == "DESCRIPTIONS") uiDescriptions = !uiDescriptions;
            else if (row == "STRIP LABELS") uiStripSelectedOnly = !uiStripSelectedOnly;
            else if (target) *target = 1.0f;  // A resets a scale to 100%
        }
        refreshUiCard();
        return;
    }

    if (type == "sound" || name == "SOUND") {
        const int n = (int)subPanel.rows.size();
        if (key == 0) {  // up
            if (subPanel.selected > 0) --subPanel.selected;
            return;
        }
        if (key == 1) {  // down
            if (subPanel.selected < n - 1) ++subPanel.selected;
            return;
        }

        const std::string row = subPanel.rows[subPanel.selected].label;
        if ((key == 3 || key == 4) && row == "VOLUME") {
            int dir = (key == 4) ? 1 : -1;
            volumePercent = clampi(volumePercent + 5 * dir, 0, 100);
            muteOutput = false;
            if (debug()) std::fprintf(stderr, "volume: %d%%\n", volumePercent);
        } else if (key == 2) {
            if (row == "MUTE") muteOutput = !muteOutput;
            else if (row == "MUSIC") musicOn = !musicOn;
            else if (row == "VOLUME") { volumePercent = 100; muteOutput = false; }
            if (debug()) std::fprintf(stderr, "sound: %s %d%%\n", row.c_str(), muteOutput ? 0 : volumePercent);
        }
        refreshSoundCard();
        return;
    }

    if (type == "brightness" || name == "BRIGHTNESS") {
        const int n = (int)subPanel.rows.size();
        if (key == 0) {  // up
            if (subPanel.selected > 0) --subPanel.selected;
            return;
        }
        if (key == 1) {  // down
            if (subPanel.selected < n - 1) ++subPanel.selected;
            return;
        }

        const std::string row = subPanel.rows[subPanel.selected].label;
        if ((key == 3 || key == 4) && row == "LCD") {
            int dir = (key == 4) ? 1 : -1;
            brightnessPercent = clampi(brightnessPercent + 5 * dir, kBrightnessFloor, 100);
            if (debug()) std::fprintf(stderr, "brightness: %d%%\n", brightnessPercent);
        } else if (key == 2) {
            brightnessPercent = 100;
            if (debug()) std::fprintf(stderr, "brightness: max\n");
        }
        refreshBrightnessCard();
        return;
    }

    if (type == "power" || name == "QUIT") {
        int n = (int)subPanel.rows.size();
        if (key == 0 && subPanel.selected > 0) --subPanel.selected;
        else if (key == 1 && subPanel.selected < n - 1) ++subPanel.selected;

        if (key == 2) {
            const std::string row = subPanel.rows[subPanel.selected].label;
            if (!pendingPowerAction.empty()) {
                if (row == "CONFIRM") {
                    runPowerAction(pendingPowerAction);
                } else {
                    pendingPowerAction.clear();
                    buildSubmenu(submenuIndex);
                }
            } else if (row == "REBOOT" || row == "SUSPEND" || row == "SHUTDOWN") {
                pendingPowerAction = row;
                buildSubmenu(submenuIndex);
            }
        }
        return;
    }

    if (type == "wifi" || name == "NETWORK") {
        handleNetworkInput(key);
        return;
    }

    if (type == "bluetooth" || name == "BLUETOOTH") {
        handleBluetoothInput(key);
        return;
    }

    handleGenericInput(key);
}

// The NETWORK card: summary -> list of scanned networks -> passphrase keyboard.
// `A` always opens the next level; the d-pad never steps through the SSIDs.
void Menu::handleNetworkInput(int key) {
    const auto& nets = wifi.networks();

    auto selected = [&]() -> const WifiNetwork* {
        return netIndex < (int)nets.size() ? &nets[netIndex] : nullptr;
    };

    auto openKeyboard = [&]() {
        // The keyboard edits the key of the targeted network - picked, connected
        // or configured - never of whichever scan result happens to be first.
        std::string want = targetSsid;
        if (want.empty() && wifi.connected()) want = wifi.connectedSsid();
        if (want.empty()) want = wifi.configuredSsid();
        if (want.empty()) return;
        targetSsid = want;
        for (size_t i = 0; i < nets.size(); ++i)
            if (nets[i].ssid == want) { netIndex = (int)i; break; }
        typedKey = wifi.savedKey(targetSsid);
        caps = false;
        kbRow = 0;
        kbCol = 0;
        netLevel = 2;
        refreshNetworkCard();
        if (debug()) std::fprintf(stderr, "keyboard for %s\n", targetSsid.c_str());
    };

    if (netLevel == 2) {
        const auto& rows = kKeyboard;
        if (key == 0) { if (kbRow > 0) --kbRow; return; }
        if (key == 1) { if (kbRow < (int)rows.size() - 1) ++kbRow; return; }
        if (key == 3 || key == 4) {
            int cols = (int)rows[kbRow].size();
            int dir = (key == 4) ? 1 : -1;
            kbCol = (kbCol + dir + cols) % cols;
            return;
        }
        if (key == 2) {                       // A presses the highlighted key
            const std::string& k = rows[kbRow][kbCol];
            if (k == "SPACE") typedKey += ' ';
            else if (k == "BACK") { if (!typedKey.empty()) typedKey.pop_back(); }
            else if (k == "CAPS") caps = !caps;
            else if (k == "DONE") {
                if (!targetSsid.empty()) wifi.connect(targetSsid, typedKey);
                netLevel = 0;
                refreshNetworkCard();
                return;
            } else {
                char ch = k[0];
                if (caps && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
                typedKey += ch;
            }
            if (debug()) std::fprintf(stderr, "key %s -> \"%s\"\n", k.c_str(), typedKey.c_str());
        }
        if (key == 5) {   // X: shift - toggles the caps the grid displays
            caps = !caps;
            if (debug()) std::fprintf(stderr, "keyboard caps %s\n", caps ? "on" : "off");
        } else if (key == 6) {   // Y: delete the last character (repeats when held)
            if (!typedKey.empty()) typedKey.pop_back();
            if (debug()) std::fprintf(stderr, "keyboard del -> \"%s\"\n", typedKey.c_str());
        }
        return;
    }

    if (netLevel == 1) {
        int n = (int)subPanel.rows.size();
        if (key == 0 && subPanel.selected > 0) --subPanel.selected;
        if (key == 1 && subPanel.selected < n - 1) ++subPanel.selected;
        netIndex = subPanel.selected;

        if (key == 2) {
            const WifiNetwork* pick = selected();
            if (!pick) { wifi.scan(); refreshNetworkCard(); return; }
            targetSsid = pick->ssid;
            if (!pick->secured) {                    // open network: no key needed
                wifi.connect(pick->ssid, "");
                netLevel = 0;
                refreshNetworkCard();
                return;
            }
            openKeyboard();
        }
        return;
    }

    // Summary level.
    int n = (int)subPanel.rows.size();
    if (key == 0 && subPanel.selected > 0) --subPanel.selected;
    if (key == 1 && subPanel.selected < n - 1) ++subPanel.selected;

    if (key != 2) return;   // everything else is just navigation

    const std::string row = subPanel.rows[subPanel.selected].label;
    if (row == "WIFI") {
        wifi.setEnabled(!wifi.enabled());
    } else if (row == "NETWORK") {
        netLevel = 1;
        subPanel.selected = netIndex;
        wifi.scan();          // a fresh scan every time the list is opened
        refreshNetworkCard();
    } else if (row == "SCAN") {
        wifi.scan();
    } else if (row == "PASSWORD") {
        openKeyboard();
    } else if (row == "STATUS") {
        std::string ssid = targetSsid;
        if (ssid.empty() && wifi.connected()) ssid = wifi.connectedSsid();
        if (ssid.empty()) ssid = wifi.configuredSsid();
        if (!ssid.empty())
            wifi.connect(ssid, typedKey.empty() ? wifi.savedKey(ssid) : typedKey);
    }
    refreshNetworkCard();
}

// The BLUETOOTH card: summary -> device list. `A` toggles Bluetooth on the
// summary, connects/disconnects the picked device in the list (or starts
// pairing from the empty-list row); `X` forgets the picked device. Pairing
// runs through knulli's agent - discover, pair, trust, connect - and needs
// Bluetooth enabled.
void Menu::handleBluetoothInput(int key) {
    const auto& devs = bt.devices();

    auto selected = [&]() -> const BtDevice* {
        return btIndex < (int)devs.size() ? &devs[btIndex] : nullptr;
    };

    if (btLevel == 1) {
        int n = (int)subPanel.rows.size();
        if (key == 0 && subPanel.selected > 0) --subPanel.selected;
        if (key == 1 && subPanel.selected < n - 1) ++subPanel.selected;
        btIndex = subPanel.selected;

        const BtDevice* pick = selected();
        if (key == 2) {
            if (!pick) bt.pair();                    // "NO DEVICES" row: pair a new one
            else if (pick->connected) bt.disconnect(pick->id);
            else bt.connect(pick->id);
            refreshBluetoothCard();
        } else if (key == 5 && pick) {               // X: forget the device
            bt.remove(pick->id);
            refreshBluetoothCard();
        }
        return;
    }

    // Summary level.
    int n = (int)subPanel.rows.size();
    if (key == 0 && subPanel.selected > 0) --subPanel.selected;
    if (key == 1 && subPanel.selected < n - 1) ++subPanel.selected;

    if (key != 2) return;   // everything else is just navigation

    const std::string row = subPanel.rows[subPanel.selected].label;
    if (row == "BLUETOOTH") {
        bt.setEnabled(!bt.enabled());
    } else if (row == "PAIR") {
        bt.pair();
    } else if (row == "DEVICES") {
        btLevel = 1;
        subPanel.selected = btIndex;
        bt.list();          // a fresh list every time the list is opened
    }
    refreshBluetoothCard();
}

void Menu::renderPanel(UI& ui, int x, int w, int h, const Panel& p, bool card, bool drawHint) {
    const int pad = clampi((int)(h * 0.05f), 10, 40);
    const Col accent = accentColor(highlightColor);

    ui.rect(x, 0, w, h, card ? kCard : kBg);
    ui.rect(x + w - 3, 0, 3, h, accent);

    int titleFont = clampi((int)(h * 0.052f * menuScale), 14, 34);
    // A long card title (or a big card scale) must not run past the panel.
    while (titleFont > 10 && ui.textW(p.title, titleFont, Face::DISPLAY) > w - 2 * pad)
        --titleFont;
    int titleH = ui.textH(titleFont, Face::DISPLAY);
    ui.text(x + pad, pad, p.title, titleFont, accent, Face::DISPLAY);

    // A card can carry one dim line under its title: the shortcut reminder on the
    // SOUND card, the SSID on the network card, what a power entry will do. It is
    // shrunk to the card like the title is.
    int subH = 0;
    if (!p.subtitle.empty()) {
        int subFont = clampi((int)(h * 0.024f * menuScale), 9, 18);
        while (subFont > 8 && ui.textW(p.subtitle, subFont, Face::BODY) > w - 2 * pad)
            --subFont;
        subH = ui.textH(subFont, Face::BODY) + 3;
        ui.text(x + pad, pad + titleH + 3, p.subtitle, subFont, kDim, Face::BODY);
    }
    int ruleY = pad + titleH + subH + clampi((int)(h * 0.012f), 4, 12);
    ui.line(x + pad, ruleY, x + w - pad, ruleY, kDim);

    int bodyTop = ruleY + clampi((int)(h * 0.022f), 6, 20);
    int footerH = clampi((int)(h * 0.055f), 16, 30);
    int n = (int)p.rows.size();
    int avail = h - bodyTop - footerH;
    int rowPad = clampi((int)(h * 0.012f), 6, 14);

    // The row font is the defined menu size (h * 0.033 * menuScale) and stays
    // it: it never shrinks to fit the text. It used to shrink until the widest
    // row's label and value shared one line, and shrink further with many rows,
    // so the type jumped around with the panel's content. Overflowing text is
    // ellipsized instead (see the row painter); many rows tighten the row gap,
    // not the font.
    int textFont = clampi((int)(h * 0.033f * menuScale), 12, 26);
    int inner = w - 2 * pad;
    int rowH = 0;
    if (n > 0) {
        int fit = avail / n;                       // the most each row can take
        int textH = ui.textH(textFont, Face::BODY);
        // Rows are as tall as their text plus a small gap; whatever is left over is
        // not stuffed into the rows but left as space at the bottom of the panel.
        rowH = std::max(textH + 4, std::min(textH + 2 * rowPad, fit));
    }
    int textH = ui.textH(textFont, Face::BODY);
    // Rows start under the rule and stack downwards; any height the rows do not
    // use stays at the bottom of the panel.

    if (debug()) {
        // Once per panel/title change, not every frame: the geometry is what the
        // fixed font is supposed to keep stable across menu states. Card and
        // panel track their last key separately - they alternate every frame.
        static std::string lastCardKey, lastPanelKey;
        std::string key = std::string(p.title) + "|" + std::to_string(n) +
                          "|" + std::to_string(textFont);
        std::string& last = card ? lastCardKey : lastPanelKey;
        if (n == 0) last.clear();
        else if (key != last) {
            last = key;
            std::fprintf(stderr,
                         "menu panel geometry: title=%s rows=%d font=%d rowH=%d bodyTop=%d\n",
                         p.title.c_str(), n, textFont, rowH, bodyTop);
        }
    }

    for (int i = 0; i < n; i++) {
        int y = bodyTop + i * rowH;
        const Row& r = p.rows[i];
        bool selected = (i == p.selected);

        if (selected) {
            ui.rect(x + pad, y + 2, w - 2 * pad, rowH - 4, kSelBg);
            ui.rect(x + pad, y + 2, 4, rowH - 4, accent);
        }

        // Fixed font: the label (indented 12 px for the selection bar) keeps its
        // natural width and is ellipsized only when it alone overflows; the value
        // is right-aligned and takes what is left, ellipsized when it does not
        // fit. The signal bars follow the label where it actually ends.
        int bars = r.signal >= 0 ? 4 * 5 + 4 : 0;
        int labelX = x + pad + 12;
        int fullLabelW = ui.textW(r.label, textFont, Face::BODY);
        int labelW = std::min(fullLabelW, std::max(0, inner - 12 - bars - 8));
        int right = x + w - pad;
        int valueW = r.value.empty() ? 0
                                     : std::max(0, inner - 12 - labelW - bars - 16);

        ui.textFit(labelX, y + (rowH - textH) / 2, labelW, r.label, textFont,
                   selected ? accent : kDim, Face::BODY, Align::LEFT);

        if (valueW > 0) {
            // Anchor at the right padding edge and let Align::RIGHT place the
            // text: valueW is only the ellipsis budget, so anchoring at
            // right - valueW would float short values towards the middle.
            ui.textFit(right, y + (rowH - textH) / 2, valueW, r.value,
                       textFont, selected ? accent : kText, Face::BODY,
                       Align::RIGHT);
        }
        if (r.signal >= 0) {
            // Signal bars sit right after the label so they never collide with the
            // value on the right.
            int bx = labelX + labelW + 8;
            for (int b = 0; b < 4; b++) {
                int bh = 4 + b * 3;
                Col c = b < r.signal ? kAccent : Col{70, 80, 90, 160};
                ui.rect(bx + b * 5, y + rowH - 6 - bh, 4, bh, c);
            }
        }
    }

    // The footer hint is shrunk until it fits the card, so a card never loses its
    // key legend to the panel edge.
    if (drawHint) {
        int hintFont = clampi((int)(h * 0.024f * menuScale), 10, 20);
        while (hintFont > 8 && ui.textW(p.hint, hintFont, Face::BODY) > w - 2 * pad)
            --hintFont;
        ui.text(x + pad, h - footerH, p.hint, hintFont, kDim, Face::BODY);
    }
}

// The passphrase keyboard: a grid of keys, the cursor on the highlighted one.
// The d-pad moves between keys, A presses them, B closes the keyboard.
void Menu::renderKeyboard(UI& ui, int x, int w, int h, const Panel& p) {
    const int pad = clampi((int)(h * 0.05f), 10, 40);
    const Col accent = accentColor(highlightColor);

    ui.rect(x, 0, w, h, kCard);
    ui.rect(x + w - 3, 0, 3, h, accent);

    int titleFont = clampi((int)(h * 0.052f * menuScale), 14, 34);
    while (titleFont > 10 && ui.textW(p.title, titleFont, Face::DISPLAY) > w - 2 * pad)
        --titleFont;
    int titleH = ui.textH(titleFont, Face::DISPLAY);
    ui.text(x + pad, pad, p.title, titleFont, accent, Face::DISPLAY);

    int subFont = clampi((int)(h * 0.028f * menuScale), 10, 20);
    int subH = 0;
    if (!p.subtitle.empty()) {
        subH = ui.textH(subFont, Face::BODY);
        ui.text(x + pad, pad + titleH + 4, p.subtitle, subFont, kDim, Face::BODY);
    }
    int ruleY = pad + titleH + subH + clampi((int)(h * 0.012f), 4, 12);
    ui.line(x + pad, ruleY, x + w - pad, ruleY, kDim);

    int keyFont = clampi((int)(h * 0.030f * menuScale), 11, 24);
    int keyH = ui.textH(keyFont, Face::BODY);

    // The passphrase typed so far, in a box, with a cursor after the last char.
    int boxTop = ruleY + clampi((int)(h * 0.018f), 6, 14);
    std::string shown = typedKey;
    int textW = ui.textW(shown, keyFont, Face::BODY);
    int cursorW = 2;
    int inner = w - 2 * pad;
    if (textW + cursorW > inner - 8) {
        // Keep the tail of a long passphrase visible.
        size_t keep = 0;
        while (keep < shown.size() && ui.textW(shown.substr(shown.size() - keep - 1), keyFont, Face::BODY) + cursorW <= inner - 8)
            ++keep;
        shown = shown.substr(shown.size() - keep);
        textW = ui.textW(shown, keyFont, Face::BODY);
    }
    ui.rect(x + pad, boxTop, inner, keyH + 12, kBg);
    ui.text(x + pad + 6, boxTop + 6, shown, keyFont, kText, Face::BODY);
    ui.rect(x + pad + 6 + textW + 2, boxTop + 6, cursorW, keyH, accent);

    int footerH = clampi((int)(h * 0.055f), 16, 30);
    int top = boxTop + keyH + 12 + clampi((int)(h * 0.016f), 6, 14);
    int rows = (int)kKeyboard.size();
    int avail = h - top - footerH;
    int cellH = clampi(avail / rows, keyH + 6, clampi((int)(h * 0.06f), 20, 40));

    for (int r = 0; r < rows; r++) {
        const auto& keys = kKeyboard[r];
        int cols = (int)keys.size();
        int cw = inner / cols;
        int y = top + r * cellH;
        for (int c = 0; c < cols; c++) {
            bool sel = (r == kbRow && c == kbCol);
            int bx = x + pad + c * cw + 2;
            int bw = cw - 4;
            if (sel) ui.rect(bx, y + 2, bw, cellH - 4, accent);
            else if (keys[c] == "CAPS" && caps) ui.rect(bx, y + 2, bw, cellH - 4, kSelBg);
            else ui.rect(bx, y + 2, bw, cellH - 4, kKeyBg);

            // With shift on the keys display their uppercase face, so the grid
            // shows what typing actually produces.
            std::string label = keys[c];
            if (caps && label.size() == 1 && label[0] >= 'a' && label[0] <= 'z')
                label = std::string(1, (char)(label[0] - 'a' + 'A'));
            int tw = ui.textW(label, keyFont, Face::BODY);
            int tx = bx + (bw - tw) / 2;
            if (tx < bx) tx = bx;
            ui.text(tx, y + (cellH - keyH) / 2, label, keyFont,
                   sel ? kKeyTxt : (caps && keys[c] == "CAPS" ? accent : kText), Face::BODY);
        }
    }

    ui.text(x + pad, h - footerH, p.hint, clampi((int)(h * 0.024f * menuScale), 10, 20), kDim, Face::BODY);
}

void Menu::render(UI& ui, int logicalW, int logicalH) {
    if (slide <= 0.0f) return;

    int panelW = clampi((int)(logicalW * 0.32f), 180, logicalW);
    int panelH = logicalH;
    int x = -(int)((1.0f - slide) * (float)panelW);

    // The card starts fully hidden behind the panel and slides out to its right,
    // so the menu stays visible behind it. Cards that need more room (the network
    // list, the keyboard) take the rest of the screen.
    int cardW = clampi((int)(logicalW * subPanel.width), 200, logicalW - panelW);
    int cardX = panelW - (int)((1.0f - subSlide) * (float)cardW);

    int coveredRight = x + panelW;
    if (subSlide > 0.0f) coveredRight = std::max(coveredRight, cardX + cardW);
    // The backdrop dim has to fade with the panel's slide. Dimming everything to
    // the right of the panel at full strength until the panel is completely gone
    // keeps the launcher dark for the last frames of the close animation, and the
    // accent bar of the outgoing panel reads as a leftover on a still-dark screen.
    float dimK = (float)clampd(slide, 0.0, 1.0);
    Uint8 dimA = (Uint8)(90 * dimK);
    if (coveredRight < logicalW && dimA > 0)
        ui.dim(coveredRight, 0, logicalW - coveredRight, logicalH, dimA);

    if (subSlide > 0.0f) {
        if (subPanel.keyboard) renderKeyboard(ui, cardX, cardW, panelH, subPanel);
        else renderPanel(ui, cardX, cardW, panelH, subPanel, true, true);
    }
    // The card covers the menu's footer, so the parent panel's hint is only drawn
    // while no card is open.
    renderPanel(ui, x, panelW, panelH, mainPanel, false, subSlide <= 0.0f);

    // Soft shadow falling to the right of the last visible surface, fading with the
    // same factor so it does not outlive the panel that casts it.
    for (int i = 0; i < 8; i++)
        ui.dim(coveredRight + i, 0, 1, panelH, (Uint8)((70 - i * 8) * dimK));
}
