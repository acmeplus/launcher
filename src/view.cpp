#include "view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
// Same palette as the left menu (menu.cpp): the panel is the opaque dark slate
// card with the yellow accent the tiles use for the current selection.
const Col kBg     = {20, 26, 33, 255};
const Col kAccent = {247, 214, 71, 255};
const Col kText   = {205, 213, 221, 235};
const Col kDim    = {122, 134, 145, 190};
const Col kSelBg  = {40, 49, 59, 255};

// Bounds the panel steps through. The automatic layouts clamp to the same
// ranges (see autoTileCount / gridGeom), so a manual number never disagrees
// with what the theme can compute.
const int kTilesMin = 1, kTilesMax = 6;
const int kColsMin  = 1, kColsMax  = 6;
const int kGridRowsMin = 1, kGridRowsMax = 4;
const int kListRowsMin = 1, kListRowsMax = 24;
const int kSidesMin = 1, kSidesMax = 4;

bool debug() { return getenv("LAUNCHER_DEBUG") != nullptr; }
}

ViewMenu::ViewMenu() {}

std::string ViewMenu::modeName(int mode) const {
    if (screen == Screen::Systems) return mode == 1 ? "GRID" : "STRIP";
    if (mode == 1) return "GRID";
    if (mode == 2) return "LIST";
    if (mode == 3) return "COVERFLOW";
    return "HORIZONTAL";
}

// Systems only have two views; rom lists have four.
int ViewMenu::cycleMode(int mode, int dir) const {
    int n = screen == Screen::Systems ? 2 : 4;
    return wrapIndex(mode + dir, n);
}

void ViewMenu::buildRows() {
    rows.clear();
    rows.push_back({"VIEW", modeName(s.mode), Kind::View, 0, 2});
    // Which titles the list holds. Only rom lists have favourites; the systems
    // screen is a list of systems, not of games.
    if (screen == Screen::Roms) {
        std::string v = s.fav > 0 ? "FAVOURITES" : "ALL";
        if (s.fav > 0 && s.favCount > 0) v += " (" + std::to_string(s.favCount) + ")";
        rows.push_back({"SHOW", v, Kind::Show, 0, 1});
    }
    if (s.mode == 0) {
        rows.push_back({"TILES", s.tiles > 0 ? std::to_string(s.tiles) : "AUTO",
                        Kind::Tiles, kTilesMin, kTilesMax});
    } else if (s.mode == 1) {
        rows.push_back({"COLUMNS", s.cols > 0 ? std::to_string(s.cols) : "AUTO",
                        Kind::Cols, kColsMin, kColsMax});
        rows.push_back({"ROWS", s.rows > 0 ? std::to_string(s.rows) : "AUTO",
                       Kind::Rows, kGridRowsMin, kGridRowsMax});
    } else if (s.mode == 3) {
        // Cover flow: one cover in the middle, this many fanned out on each side.
        int sides = s.sides > 0 ? std::min(s.sides, kSidesMax) : 2;
        rows.push_back({"SIDES", std::to_string(sides), Kind::Sides, kSidesMin, kSidesMax});
        // How the fan moves: the classic cover flow slide, or the diagonal
        // carousel where covers travel up the slope and the deck trails below.
        rows.push_back({"STYLE", s.flowStyle > 0 ? "CAROUSEL" : "FLOW",
                        Kind::FlowStyle, 0, 1});
    } else {
        int maxLines = s.maxLines > 0 ? s.maxLines : kListRowsMax;
        int lines = s.lines > 0 ? std::min(s.lines, maxLines) : maxLines;
        rows.push_back({"LINES", std::to_string(lines), Kind::Lines, 1, maxLines});
    }
    if (s.mode == 0 || s.mode == 3)
        rows.push_back({"WRAP", s.wrap >= 0 ? (s.wrap ? "ON" : "OFF") : "AUTO",
                       Kind::Wrap, 0, 1});
    // Only offer a choice when the system actually has more than one art kind.
    if (s.artNames.size() > 1) {
        int idx = (s.art >= 0 && s.art < (int)s.artNames.size()) ? s.art : 0;
        std::string name = s.artNames[idx];
        for (char& c : name) c = (char)std::toupper((unsigned char)c);
        rows.push_back({"ART", name, Kind::Art, 0, (int)s.artNames.size() - 1});
    }
    // Same for the emulator core: the row appears when the system has more than
    // one core installed, and cycles through them.
    if (s.coreNames.size() > 1) {
        int n = (int)s.coreNames.size();
        int idx = (s.core >= 0 && s.core < n) ? s.core : 0;
        std::string label = s.coreLabels.empty() ? s.coreNames[idx] : s.coreLabels[idx];
        for (char& c : label) c = (char)std::toupper((unsigned char)c);
        rows.push_back({"CORE", label, Kind::Core, 0, n - 1});
    }
    if (selected >= (int)rows.size()) selected = (int)rows.size() - 1;
    if (selected < 0) selected = 0;
}

void ViewMenu::open(const ViewSettings& s_, Screen scr) {
    s = s_;
    screen = scr;
    if (s.mode < 0) s.mode = 0;
    visible = true;
    selected = 0;
    buildRows();
    if (debug()) std::fprintf(stderr, "view panel: %s\n", modeName(s.mode).c_str());
}

void ViewMenu::toggle(const ViewSettings& s_, Screen scr) {
    if (visible) close();
    else open(s_, scr);
}

void ViewMenu::refresh(const ViewSettings& s_) {
    if (!visible) return;
    s = s_;
    buildRows();
}

void ViewMenu::close() {
    visible = false;
    rows.clear();
}

void ViewMenu::update(double dt) {
    const float target = visible ? 1.0f : 0.0f;
    if (slide != target) {
        slide = (float)damp(slide, target, 9.0, dt);
        if (std::fabs(slide - target) < 0.004f) slide = target;
    }
}

bool ViewMenu::handleInput(int key) {
    if (!visible || rows.empty()) return false;

    if (key == 0) {  // up
        if (selected > 0) --selected;
        if (debug()) std::fprintf(stderr, "view: row %d (%s)\n", selected, rows[selected].label.c_str());
        return false;
    }
    if (key == 1) {  // down
        if (selected < (int)rows.size() - 1) ++selected;
        if (debug()) std::fprintf(stderr, "view: row %d (%s)\n", selected, rows[selected].label.c_str());
        return false;
    }

    const Row& r = rows[selected];

    if (r.kind == Kind::View) {
        int dir = (key == 3) ? -1 : 1;   // < = previous view, > / A = next view
        int m = cycleMode(s.mode, dir);
        if (m == s.mode) return false;
        s.mode = m;
        buildRows();
        return true;
    }

    if (r.kind == Kind::Show) {
        int on;
        if (key == 3) on = 0;          // < = every title
        else if (key == 4) on = 1;     // > = only favourites
        else on = s.fav ? 0 : 1;       // A toggles
        if (s.fav == on) return false;
        s.fav = on;
        buildRows();
        if (debug()) std::fprintf(stderr, "view: show = %s\n", on ? "favourites" : "all");
        return true;
    }

    if (r.kind == Kind::Wrap) {
        int on;
        if (key == 3) on = 0;
        else if (key == 4) on = 1;
        else on = (s.wrap >= 0) ? (s.wrap ? 0 : 1) : 1;   // A toggles
        if (s.wrap == on) return false;
        s.wrap = on;
        buildRows();
        return true;
    }

    if (r.kind == Kind::FlowStyle) {
        int on;
        if (key == 3) on = 0;          // < = classic flow
        else if (key == 4) on = 1;     // > = carousel
        else on = s.flowStyle > 0 ? 0 : 1;   // A toggles
        if (s.flowStyle == on) return false;
        s.flowStyle = on;
        buildRows();
        if (debug()) std::fprintf(stderr, "view: style = %s\n", on ? "carousel" : "flow");
        return true;
    }

    if (r.kind == Kind::Art) {
        int n = (int)s.artNames.size();
        if (n <= 1) return false;
        int dir = (key == 3) ? -1 : 1;   // < = previous kind, > / A = next kind
        int cur = (s.art >= 0 && s.art < n) ? s.art : 0;
        int v = wrapIndex(cur + dir, n);
        if (v == cur) return false;
        s.art = v;
        buildRows();
        if (debug()) std::fprintf(stderr, "view: art = %s\n", s.artNames[v].c_str());
        return true;
    }

    if (r.kind == Kind::Core) {
        int n = (int)s.coreNames.size();
        if (n <= 1) return false;
        int dir = (key == 3) ? -1 : 1;   // < = previous core, > / A = next core
        int cur = (s.core >= 0 && s.core < n) ? s.core : 0;
        int v = wrapIndex(cur + dir, n);
        if (v == cur) return false;
        s.core = v;
        buildRows();
        if (debug()) std::fprintf(stderr, "view: core = %s\n", s.coreNames[v].c_str());
        return true;
    }

    // Numeric rows: A and > increase, < decreases.
    int dir = (key == 3) ? -1 : 1;
    int& field = r.kind == Kind::Rows ? s.rows : (r.kind == Kind::Cols ? s.cols
                       : r.kind == Kind::Lines ? s.lines
                       : r.kind == Kind::Sides ? s.sides : s.tiles);
    int cur = field > 0 ? field : (dir > 0 ? r.lo : r.hi);   // AUTO: first step picks a number
    int v = clampi(cur + dir, r.lo, r.hi);
    if (v == cur) return false;
    field = v;
    buildRows();
    if (debug()) std::fprintf(stderr, "view: %s = %d\n", r.label.c_str(), v);
    return true;
}

void ViewMenu::render(UI& ui, int logicalW, int logicalH) {
    if (slide <= 0.0f) return;

    const Col accent = {
        (Uint8)((highlightColor >> 16) & 0xff),
        (Uint8)((highlightColor >> 8) & 0xff),
        (Uint8)(highlightColor & 0xff),
        255
    };
    int panelW = clampi((int)(logicalW * 0.32f), 180, logicalW);
    int panelH = logicalH;
    // Flush with the right border when fully in, parked off-screen when out.
    int x = logicalW - (int)(slide * (float)panelW);

    // The dim behind the panel fades with the slide: as the panel leaves, the
    // backdrop behind it has to come back progressively. Dimming at full strength
    // until slide hits exactly 0 leaves the screen dark for the last frames while
    // the panel's accent edge is already gone.
    float dimK = (float)clampd(slide, 0.0, 1.0);
    Uint8 dimA = (Uint8)(90 * dimK);
    if (x > 0 && dimA > 0) ui.dim(0, 0, x, panelH, dimA);

    ui.rect(x, 0, panelW, panelH, kBg);
    ui.rect(x, 0, 3, panelH, accent);   // accent edge facing the content

    const int pad = clampi((int)(panelH * 0.05f), 10, 40);

    int titleFont = clampi((int)(panelH * 0.052f * scale), 14, 34);
    int titleH = ui.textH(titleFont, Face::DISPLAY);
    ui.text(x + pad, pad, "VIEW", titleFont, accent, Face::DISPLAY);
    int ruleY = pad + titleH + clampi((int)(panelH * 0.012f), 4, 12);
    ui.line(x + pad, ruleY, x + panelW - pad, ruleY, kDim);

    int bodyTop = ruleY + clampi((int)(panelH * 0.022f), 6, 20);
    int footerH = clampi((int)(panelH * 0.055f), 16, 30);
    int n = (int)rows.size();
    int avail = panelH - bodyTop - footerH;
    int rowPad = clampi((int)(panelH * 0.012f), 6, 14);

    // The row font is the defined menu size (panelH * 0.033 * scale) and stays
    // it: it never shrinks to fit the text. It used to shrink until the widest
    // row shared one line, and shrink further with many rows, so the size jump
    // around with the panel's content. Overflowing text is ellipsized instead
    // (see the row painter below); many rows tighten the row gap, not the type.
    int textFont = clampi((int)(panelH * 0.033f * scale), 12, 26);
    int inner = panelW - 2 * pad;
    int rowH = 0;
    if (n > 0) {
        int fit = avail / n;
        int th = ui.textH(textFont, Face::BODY);
        // Rows are as tall as their text plus a small gap; the panel is not
        // stretched, the spare height is left below the list.
        rowH = std::max(th + 4, std::min(th + 2 * rowPad, fit));
    }
    int textH = ui.textH(textFont, Face::BODY);

    if (debug()) {
        // Once per row-set/mode change, not every frame: the geometry is what
        // the fixed font is supposed to keep stable across panel states.
        static int lastRows = -1, lastMode = -1;
        if (lastRows != n || lastMode != s.mode) {
            lastRows = n;
            lastMode = s.mode;
            std::fprintf(stderr,
                         "view panel geometry: rows=%d font=%d rowH=%d bodyTop=%d mode=%s\n",
                         n, textFont, rowH, bodyTop, modeName(s.mode).c_str());
        }
    }

    for (int i = 0; i < n; i++) {
        int y = bodyTop + i * rowH;
        const Row& r = rows[i];
        bool sel = (i == selected);

        if (sel) {
            ui.rect(x + pad, y + 2, panelW - 2 * pad, rowH - 4, kSelBg);
            ui.rect(x + panelW - pad - 4, y + 2, 4, rowH - 4, accent);
        }

        // Fixed font: the label identifies the row, so it keeps its full width
        // (ellipsized only if it alone overflows); the value takes what is left
        // and is ellipsized when it does not fit.
        int fullLabelW = ui.textW(r.label, textFont, Face::BODY);
        int labelW = std::min(fullLabelW, inner);
        int valueW = r.value.empty() ? 0 : std::max(0, inner - 8 - fullLabelW);
        int ty = y + (rowH - textH) / 2;
        ui.textFit(x + pad, ty, labelW, r.label, textFont,
                   sel ? accent : kDim, Face::BODY, Align::LEFT);
        if (valueW > 0)
            ui.textFit(x + panelW - pad - 8, ty, valueW, r.value, textFont,
                       sel ? accent : kText, Face::BODY, Align::RIGHT);
    }

    // Footer hint: shrink the font until it fits the panel, and fall back to the
    // shorter wording on narrow panels (640x480) before ellipsizing.
    static const char* kHintLong  = "DPAD NAVIGATE  A CHANGE  < > COUNT  B CLOSE";
    static const char* kHintShort = "A CHANGE  < > COUNT  B CLOSE";
    int maxHintW = panelW - 2 * pad;
    const char* hint = kHintLong;
    int hintFont = clampi((int)(panelH * 0.024f * scale), 9, 20);
    if (ui.textW(hint, hintFont, Face::BODY) > maxHintW) {
        hint = kHintShort;
        while (hintFont > 9 && ui.textW(hint, hintFont, Face::BODY) > maxHintW) --hintFont;
    }
    ui.textFit(x + pad, panelH - footerH, maxHintW, hint, hintFont, kDim, Face::BODY, Align::LEFT);

    // Soft shadow falling to the left of the panel, fading with the slide like the
    // dim behind it.
    for (int i = 0; i < 8; i++)
        ui.dim(x - 1 - i, 0, 1, panelH, (Uint8)((70 - i * 8) * dimK));
}
