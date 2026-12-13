#ifndef MENU_H
#define MENU_H

#include <string>
#include <vector>
#include "ui.h"
#include "wifi.h"
#include "bluetooth.h"

// The backlight dial is a percentage of the panel's PWM range. The gl5201 node
// accepts 0..max_brightness (160 on this board), but the PWM flickers below about
// 24 counts, so 15% is as dim as the UI goes. main.cpp uses the same floor when it
// writes the raw value.
static const int kBrightnessFloor = 15;

// A row in a data-driven menu card. These are the rows that can live in the
// external menus.json file: simple commands, toggles, cycles and sliders.
struct MenuOption {
    std::string label;
    std::string type = "command";     // command, toggle, cycle, slider
    std::string value;                // current value (lower-case for actions)
    std::string unit;                 // display suffix, e.g. "%"
    std::string getCommand;           // shell command used to read the state
    std::string setCommand;           // shell command used to write the state
    std::string availabilityCommand;  // optional support check: unsupported if empty
    std::vector<std::string> choices;
    int min = 0;
    int max = 100;
    int step = 10;
    int valueInt = 0;
};

// A menu entry loaded from menus.json. Special entries (wifi, ui, power) are
// handled by the launcher itself; generic entries use children/options.
struct MenuEntry {
    std::string label;
    std::string title;
    std::string type = "menu";        // menu, command, ui, wifi, power
    std::string hint;
    std::vector<MenuEntry> children;
    std::vector<MenuOption> options;
    int selected = 0;
};

// The menu is a panel that slides in from the left edge of the screen: it is
// flush with the left border and spans the full height of the panel. Choosing an
// entry that has a sub-menu slides a second card in to the right of it, so the
// parent panel stays visible behind - the card appears to slide out from behind
// the menu. `slide` and `subSlide` are easing factors (0 = off screen, 1 = fully
// in) advanced every frame by update(dt), so both opening and closing animate.
class Menu {
public:
    enum class Mode { Main, Power };

    Menu();

    // Load the menu tree from <baseDir>/menus.json. If the file is missing or
    // malformed, the built-in fallback menu is used.
    bool loadMenus(const std::string& baseDir);

    // Advance the slide animations. Called once per frame before render().
    void update(double dt);

    // logicalW/logicalH are the UI's logical resolution so the panel scales with
    // the panel mode (640x480, 960x544, ...).
    void render(UI& ui, int logicalW, int logicalH);

    // 0 = up, 1 = down, 2 = select, 3 = left, 4 = right.
    void handleInput(int key);
    // B / back: closes the sub-menu first, then the menu itself.
    void back();

    int getSelection() const { return mainPanel.selected; }

    bool isVisible() const { return visible; }
    bool isOpen() const { return visible && slide >= 0.999f; }
    bool submenuOpen() const { return submenuIndex >= 0; }
    void toggle();
    void open();
    void close();

    // Real Wi-Fi state, read through knulli's own tools (connman + iwlist).
    const Wifi& wifiState() const { return wifi; }

    // Real Bluetooth state, read through knulli's own tools (knulli-bluetooth).
    const Bluetooth& btState() const { return bt; }

    // Set when QUIT -> a power entry is chosen; the main loop uses it to leave the
    // launcher.
    bool quitRequested() const { return exitRequested; }

    // Set when the GAME menu's RESCAN ROMS action is triggered; the main loop
    // consumes it to re-read the rom folders from disk.
    bool consumeRescan() {
        bool r = rescanRequested;
        rescanRequested = false;
        return r;
    }

    // USER INTERFACE card. These are the launcher's own settings - the three text
    // scales, the four switches (hint bar, status, descriptions, strip labels) and
    // the menu highlight colour - and the main loop copies them back into the
    // config every frame.
    float uiTitleScale() const { return titleScale; }
    float uiChromeScale() const { return chromeScale; }
    float uiMenuScale() const { return menuScale; }
    bool uiHintsOn() const { return uiHints; }
    bool uiStatusOn() const { return uiStatus; }
    bool uiDescriptionsOn() const { return uiDescriptions; }
    bool uiStripLabelsSelected() const { return uiStripSelectedOnly; }
    uint32_t uiHighlightColor() const { return highlightColor; }
    void setUiSettings(float title, float chrome, float menu, bool hints, bool status,
                       uint32_t highlight = 0xF7D647, bool descriptions = true,
                       bool stripSelectedOnly = false) {
        titleScale = (float)clampd(title, 0.6, 2.0);
        chromeScale = (float)clampd(chrome, 0.6, 2.0);
        menuScale = (float)clampd(menu, 0.6, 2.0);
        uiHints = hints;
        uiStatus = status;
        uiDescriptions = descriptions;
        uiStripSelectedOnly = stripSelectedOnly;
        setHighlightColor(highlight);
        if (submenuIndex >= 0 && mainPanel.rows[submenuIndex].label == "USER INTERFACE")
            refreshUiCard();
    }

    // SOUND card: the global mixer level. It is the same state the launcher keeps
    // in cfg.volume / cfg.volumeMuted and mirrors into volume.ini for the RetroArch
    // OSS driver, which re-reads that file while a game is running. The card's
    // MUSIC row is the background-music toggle (cfg.musicEnabled, remembered in
    // volume.ini like the level); the player itself lives in main.cpp.
    int soundVolume() const { return volumePercent; }
    bool soundMuted() const { return muteOutput; }
    bool musicEnabled() const { return musicOn; }
    void setMusicEnabled(bool on) {
        musicOn = on;
        if (submenuIndex >= 0 && mainPanel.rows[submenuIndex].label == "SOUND")
            refreshSoundCard();
    }
    void setSoundSettings(int vol, bool mute) {
        volumePercent = vol < 0 ? 0 : (vol > 100 ? 100 : vol);
        muteOutput = mute;
        if (submenuIndex >= 0 && mainPanel.rows[submenuIndex].label == "SOUND")
            refreshSoundCard();
    }

    // BRIGHTNESS card: the LCD backlight, a percentage of the panel's PWM range.
    // The launcher writes it straight to the gl5201 sysfs node, so the level is
    // global - it applies to the front end and to whatever emulator is running.
    int brightnessValue() const { return brightnessPercent; }
    void setBrightness(int p) {
        brightnessPercent = p < kBrightnessFloor ? kBrightnessFloor
                                                : (p > 100 ? 100 : p);
        if (submenuIndex >= 0 && mainPanel.rows[submenuIndex].label == "BRIGHTNESS")
            refreshBrightnessCard();
    }

private:
    void setHighlightColor(uint32_t c);
    std::string highlightName() const { return highlightLabel; }

    struct Row {
        std::string label;
        std::string value;
        int signal = -1;      // -1 = none, 0..4 = Wi-Fi strength bars
        int num = -1;         // numeric value for rows adjustable with < >
        bool toggleable = false;
        bool actionable = false;  // "A" does something on this row
    };

    struct Panel {
        std::string title;
        std::vector<Row> rows;
        int selected = 0;
        float slide = 0.0f;
        float width = 0.34f;         // fraction of the screen the card takes
        std::string subtitle;        // small line under the title
        bool keyboard = false;       // drawn with renderKeyboard() instead of rows
        std::string hint;
    };

    void openSubmenu(int entry);
    void closeSubmenu();
    void buildSubmenu(int entry);
    void refreshNetworkCard();
    void refreshBluetoothCard();
    void refreshUiCard();
    void refreshSoundCard();
    void refreshBrightnessCard();
    void refreshGenericCard();
    void openEntry(MenuEntry* entry);
    void handleGenericInput(int key);
    void applyOption(MenuOption& opt, const std::string& value);
    void refreshOptionValue(MenuOption& opt);
    std::string displayValue(const MenuOption& opt) const;

    // Takes the action BY VALUE: callers pass pendingPowerAction, and the
    // first thing this does is clear that member - a reference parameter
    // would alias it and see an empty string (the old "no effect" bug).
    void runPowerAction(std::string action);

    void renderPanel(UI& ui, int x, int w, int h, const Panel& p, bool card, bool drawHint = true);
    void renderKeyboard(UI& ui, int x, int w, int h, const Panel& p);
    void handleMainInput(int key);
    void handleSubInput(int key);
    void handleNetworkInput(int key);
    void handleBluetoothInput(int key);

    Panel mainPanel;
    Panel subPanel;

    int submenuIndex = -1;
    bool visible = false;
    bool exitRequested = false;
    bool rescanRequested = false;   // GAME -> RESCAN ROMS triggered
    // QUIT -> REBOOT/SUSPEND/SHUTDOWN confirmation state. Empty means the normal
    // power options list is showing; otherwise the sub-panel is confirming this
    // action.
    std::string pendingPowerAction;
    float slide = 0.0f;
    float subSlide = 0.0f;
    Mode mode = Mode::Main;

    // Wi-Fi state. netLevel: 0 = the summary card, 1 = the list of networks,
    // 2 = the on-screen keyboard for the selected network's passphrase.
    Wifi wifi;
    int netLevel = 0;
    int netIndex = 0;
    std::string typedKey;
    std::string targetSsid;     // the network the keyboard/CONNECT applies to
    bool caps = false;
    int kbRow = 0, kbCol = 0;
    std::string netSignature;   // last Wi-Fi state the card was built from

    // Bluetooth state. btLevel: 0 = the summary card, 1 = the device list.
    Bluetooth bt;
    int btLevel = 0;
    int btIndex = 0;
    std::string btSignature;    // last Bluetooth state the card was built from

    // USER INTERFACE card state.
    float titleScale = 1.0f;
    float chromeScale = 1.0f;
    float menuScale = 1.0f;
    bool uiHints = true;
    bool uiStatus = true;
    bool uiDescriptions = true;
    bool uiStripSelectedOnly = false;
    uint32_t highlightColor = 0xF7D647;
    int highlightIndex = 0;
    std::string highlightLabel = "YELLOW";

    // SOUND card state: the global output level, the mute switch and the
    // background-music toggle.
    int volumePercent = 100;
    bool muteOutput = false;
    bool musicOn = true;

    // BRIGHTNESS card state: the LCD backlight level in percent of the PWM range.
    int brightnessPercent = 100;

    std::vector<MenuEntry> menuEntries;
    std::vector<MenuEntry*> menuStack;
    MenuEntry* currentEntry = nullptr;
    std::string menuPath;
};

#endif  // MENU_H
