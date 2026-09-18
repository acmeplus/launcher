#ifndef MENU_H
#define MENU_H

#include <vector>
#include <string>
#include "ui.h"

class Menu {
public:
    enum class Mode { Main, Power };

    Menu();
    void render(UI& ui);
    void handleInput(int key); // 0 for up, 1 for down, 2 for select
    int getSelection() const { return selectedIndex; }
    bool isVisible() const { return visible; }
    void toggle();
    void resetSelection() { selectedIndex = 0; }

    bool showPowerMenu() const;
    Mode getCurrentMode() const { return mode; }
    void clearPowerMenu();

private:
    void renderPowerMenu(UI& ui);
    void handlePowerInput(int key);

    std::vector<std::string> entries;
    std::vector<std::string> powerEntries;
    int selectedIndex;
    bool visible = false;
    bool showingPower = false;
    Mode mode = Mode::Main;
};

#endif  // MENU_H

