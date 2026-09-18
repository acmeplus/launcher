#include "menu.h"

Menu::Menu() : selectedIndex(0), visible(false), showingPower(false), mode(Mode::Main) {
    entries = {
        "CONTROLLER",
        "GAME",
        "USER INTERFACE",
        "SOUND",
        "NETWORK",
        "DEVICE",
        "ADVANCED",
        "QUIT"
    };
    powerEntries = {
        "REBOOT",
        "SUSPEND",
        "SHUTDOWN"
    };
}

void Menu::toggle() {
    visible = !visible;
}

void Menu::render(UI& ui) {
    if (!visible) return;

    if (showingPower) {
        renderPowerMenu(ui);
        return;
    }

    // Menu dimensions and position (can be made configurable)
    int menuX = 180;
    int menuY = 60;
    int menuW = 280;
    int menuH = 360;

    Col borderCol = {255, 255, 0, 255}; // Yellow
    Col bgCol = {30, 30, 30, 255};     // Dark grey background

    // Draw background rectangle
    ui.rect(menuX, menuY, menuW, menuH, bgCol);
    
    // Draw border
    ui.frame(menuX, menuY, menuW, menuH, borderCol, 2);
    
    // Draw Title
    ui.text(menuX + 10, menuY + 10, "SYSTEM SETTINGS", 24, borderCol, Face::DISPLAY);
    
    // Draw entries
    int entryStartY = menuY + 50;
    int entryHeight = 35;
    int spacing = 5;

    for (size_t i = 0; i < entries.size(); ++i) {
        int entryY = entryStartY + (int)i * (entryHeight + spacing);
        
        // Highlight selection
        if ((int)i == selectedIndex) {
            ui.text(menuX + 10, entryY, ">", 24, borderCol, Face::DISPLAY);
            // Draw a slight highlight bar for the selected item
            ui.rect(menuX + 40, entryY, menuW - 50, entryHeight, {50, 50, 50, 255});
            
            // Render text slightly offset to account for ">"
            ui.text(menuX + 40, entryY, entries[i], 20, borderCol, Face::BODY);
        } else {
            ui.text(menuX + 40, entryY, entries[i], 20, {200, 200, 200, 255}, Face::BODY);
        }
    }
}

void Menu::renderPowerMenu(UI& ui) {
    int menuX = 180;
    int menuY = 60;
    int menuW = 280;
    int menuH = 180;

    Col borderCol = {255, 255, 0, 255}; // Yellow
    Col bgCol = {30, 30, 30, 255};     // Dark grey background

    // Draw background rectangle
    ui.rect(menuX, menuY, menuW, menuH, bgCol);
    
    // Draw border
    ui.frame(menuX, menuY, menuW, menuH, borderCol, 2);
    
    // Draw Title
    ui.text(menuX + 10, menuY + 10, "POWER OPTIONS", 24, borderCol, Face::DISPLAY);
    
    // Draw entries
    int entryStartY = menuY + 50;
    int entryHeight = 35;
    int spacing = 5;

    for (size_t i = 0; i < powerEntries.size(); ++i) {
        int entryY = entryStartY + (int)i * (entryHeight + spacing);
        
        // Highlight selection
        if ((int)i == selectedIndex) {
            ui.text(menuX + 10, entryY, ">", 24, borderCol, Face::DISPLAY);
            ui.rect(menuX + 40, entryY, menuW - 50, entryHeight, {50, 50, 50, 255});
            ui.text(menuX + 40, entryY, powerEntries[i], 20, borderCol, Face::BODY);
        } else {
            ui.text(menuX + 40, entryY, powerEntries[i], 20, {200, 200, 200, 255}, Face::BODY);
        }
    }
}

void Menu::handleInput(int key) {
    if (!visible) return;

    if (showingPower) {
        handlePowerInput(key);
        return;
    }

    // 0 for up, 1 for down, 2 for select
    if (key == 0) { // Up
        if (selectedIndex > 0) {
            selectedIndex--;
        }
    } else if (key == 1) { // Down
        if (selectedIndex < (int)entries.size() - 1) {
            selectedIndex++;
        }
    } else if (key == 2) { // Select
        if (selectedIndex == (int)entries.size() - 1) {
            // QUIT selected -> open power menu
            showingPower = true;
            mode = Mode::Power;
            selectedIndex = 0;
        }
    }
}

void Menu::handlePowerInput(int key) {
    if (key == 0) { // Up
        if (selectedIndex > 0) {
            selectedIndex--;
        }
    } else if (key == 1) { // Down
        if (selectedIndex < (int)powerEntries.size() - 1) {
            selectedIndex++;
        }
    } else if (key == 2) { // Select
        // Power action selected
        showingPower = false;
        visible = false;
        mode = Mode::Main;
        selectedIndex = 0;
    }
}

bool Menu::showPowerMenu() const {
    return showingPower;
}

void Menu::clearPowerMenu() {
    showingPower = false;
    visible = false;
    mode = Mode::Main;
    selectedIndex = 0;
}
