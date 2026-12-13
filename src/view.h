#ifndef VIEW_H
#define VIEW_H

#include <string>
#include <vector>
#include "ui.h"

// Layout choices the View panel edits. Zero means "let the theme decide"; the
// panel is always seeded with the concrete numbers the layout is actually using,
// so opening it never changes anything by itself. The panel also carries the
// emulator core a rom list launches with, when the system has a choice, and the
// SHOW filter that decides whether a rom list lists every title or only the ones
// marked as favourites with SELECT + D.
struct ViewSettings {
    int mode = 0;     // 0 = horizontal strip, 1 = grid, 2 = list, 3 = cover flow
    int tiles = 0;    // tiles in the strip
    int cols = 0;     // grid columns
    int rows = 0;     // grid rows
    int lines = 0;    // rom lines shown in the list view
    int maxLines = 0; // how many lines actually fit in the current list layout
    int sides = 0;    // cover flow: covers fanned out on each side (0 = auto)
    int flowStyle = 0; // cover flow: 0 = classic fan, 1 = diagonal carousel
    int wrap = -1;    // -1 = theme default, 0 = off, 1 = cyclic strip
    int art = -1;     // selected art kind (index into artNames), -1 = auto
    std::vector<std::string> artNames;  // art kinds this screen has art for
    int fav = 0;      // 0 = every title, 1 = only the ones marked as favourites
    int favCount = 0; // marked titles in this system, for the SHOW row
    int core = -1;    // selected emulator core (index into coreNames), -1 = default
    std::vector<std::string> coreNames; // cores this system can run
    std::vector<std::string> coreLabels;// display names for those cores
    // Set only by the View panel (or a menu card). The map also holds entries
    // created while measuring a layout, and those must not override config.ini.
    bool set = false;
};

// The View panel is a full-height card flush with the RIGHT edge of the screen:
// the mirror image of the left menu. Select slides it in from the right, and it
// lists the view types available for the screen in front of the player (strip /
// grid on the systems screen, horizontal / grid / list in a rom list) plus how
// many elements that view shows: tiles in the strip, columns x rows in the grid,
// lines in the list. The layout behind the panel updates live, so the tiles
// resize while the rows are being adjusted.
class ViewMenu {
public:
    enum class Screen { Systems, Roms };

    ViewMenu();

    // Seed the panel with the layout currently in effect.
    void open(const ViewSettings& s, Screen screen);
    void close();
    void toggle(const ViewSettings& s, Screen screen);
    // Same seeding, but without resetting which row is selected: used when the
    // values behind the panel change while it is open (a title gets marked).
    void refresh(const ViewSettings& s);

    // Advance the slide animation. Called once per frame before render().
    void update(double dt);

    // Type scale for the card, from config.ini / the USER INTERFACE menu card.
    void setScale(float s) { scale = (float)clampd(s, 0.6, 2.0); }
    // UI accent/highlight colour, shared with the menu card.
    void setHighlightColor(uint32_t c) { highlightColor = c; }

    void render(UI& ui, int logicalW, int logicalH);

    // 0 = up, 1 = down, 2 = A, 3 = left, 4 = right.
    // Returns true when a setting changed, so the caller can re-center the view.
    bool handleInput(int key);
    void back() { close(); }

    bool isVisible() const { return visible; }
    bool isOpen() const { return visible && slide >= 0.999f; }
    const ViewSettings& settings() const { return s; }

private:
    enum class Kind { View, Show, Tiles, Cols, Rows, Lines, Sides, FlowStyle, Wrap, Art, Core };

    struct Row {
        std::string label;
        std::string value;
        Kind kind;
        int lo = 1;
        int hi = 6;
    };

    void buildRows();
    std::string modeName(int mode) const;
    int cycleMode(int mode, int dir) const;

    ViewSettings s;
    Screen screen = Screen::Systems;
    std::vector<Row> rows;
    int selected = 0;
    bool visible = false;
    float slide = 0.0f;
    float scale = 1.0f;   // card type scale (menuScale)
    uint32_t highlightColor = 0xF7D647;
};

#endif  // VIEW_H
