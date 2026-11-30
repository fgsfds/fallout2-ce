#include "ce_settings_menu.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "art.h"
#include "draw.h"
#include "game.h"
#include "game_sound.h"
#include "input.h"
#include "kb.h"
#include "options_settings_model.h"
#include "scheduler.h"
#include "svga.h"
#include "window_manager.h"
#include "text_font.h"

namespace fallout {

namespace {

struct MenuRow {
    const char* id;
    const char* label;
    const char* help;
    int min = 0;
    int max = 0;
};

constexpr MenuRow rows[] = {
    { "screen.resolution_x", "Width", "Physical width in pixels (640-7680).", 640, 7680 },
    { "screen.resolution_y", "Height", "Physical height in pixels (480-4320).", 480, 4320 },
    { "screen.windowed", "Display mode", "Choose fullscreen, windowed, or borderless fullscreen." },
    { "screen.scale", "Pixel scale", "Enlarge each logical pixel by this factor (1-4).", 1, 4 },
    { "ui.scale_percent", "UI scale (%)", "Interface size (100-300%). Panels stop growing when they fill the screen.", 100, 300 },
    { "screen.mouse_lock", "Confine cursor", "Keep the cursor inside the game window. Fullscreen always locks it." },
    { "qol.use_walk_distance", "Walk to nearby objects", "Walk when using objects within this many empty tiles. 0 disables walking.", 0, 100 },
    { "qol.walk_when_sneaking", "Keep sneaking when running", "Walk instead of dropping Sneak when you lack Silent Running." },
    { "qol.auto_open_doors", "Automatically open doors", "Open unlocked, unscripted doors automatically." },
    { "qol.party_trade_from_menu", "Companion inventory shortcut", "Open a companion's inventory from the long-press menu." },
    { "qol.party_loot_and_barter", "Switch companions while looting", "Switch between companions' inventories on the loot screen." },
    { "qol.fast_ammo_load", "Fast ammo loading", "Skip quantity prompts and swap compatible ammo when reloading." },
};

constexpr const char* displayModes[] = { "Fullscreen", "Windowed", "Borderless fullscreen" };
constexpr int width = 550;
constexpr int height = 360;
constexpr int firstRowEvent = 1000;
constexpr int decrementEvent = 1100;
constexpr int incrementEvent = 1200;
constexpr int rowCount = static_cast<int>(std::size(rows));

int rowY(int index)
{
    return 97 + (index % 6) * 25;
}

std::string valueLabel(const OptionsSettingEdit& edit)
{
    if (const auto* value = std::get_if<bool>(&edit.value)) return *value ? "On" : "Off";
    int value = *std::get_if<int>(&edit.value);
    if (edit.descriptor->id == "screen.windowed") return displayModes[value];
    return std::to_string(value);
}

// Preserve the original dialog frame, including its corners and bottom rail.
void drawPanel(const FrmImage& panel, Buffer2D dst)
{
    int sx[] = { 0, 22, panel.getWidth() - 22, panel.getWidth() };
    int sy[] = { 0, 23, panel.getHeight() - 41, panel.getHeight() };
    int dx[] = { 0, 22, width - 22, width };
    int dy[] = { 0, 23, height - 41, height };
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            blitBuffer2DScaled(panel.getBuffer(), sx[x], sy[y], sx[x + 1] - sx[x], sy[y + 1] - sy[y],
                dst, dx[x], dy[y], dx[x + 1] - dx[x], dy[y + 1] - dy[y]);
        }
    }
}

void actionButton(int win, int x, int key)
{
    int button = buttonCreateWithFrm(win, x, height - 29, -1, -1, -1, key,
        InterfaceFrameId::LittleRedButtonUp, InterfaceFrameId::LittleRedButtonDown, {}, BUTTON_FLAG_TRANSPARENT);
    if (button != -1) buttonSetCallbacks(button, _gsound_red_butt_press, _gsound_red_butt_release);
    int labelWidth = key == KEY_LOWERCASE_R ? 150 : 90;
    buttonCreate(win, x + 18, height - 33, labelWidth, 22, -1, -1, -1, key);
}

} // namespace

void showCeSettingsMenu()
{
    OptionsSettingsModel model;
    const OptionsSettingEdit* edits[rowCount] = {};
    for (int i = 0; i < rowCount; i++) {
        for (const auto& edit : model.edits()) {
            if (edit.descriptor->id == rows[i].id) edits[i] = &edit;
        }
        if (edits[i] == nullptr) return;
    }

    FrmImage panel, checked, unchecked, tabUp, tabDown;
    if (!tabUp.lock(InterfaceFrameId::OptionsButtonOff) || !tabDown.lock(InterfaceFrameId::OptionsButtonOn)
        || !panel.lock(InterfaceFrameId::LargeDialog)
        || !checked.lock(InterfaceFrameId::PreferencesXIn)
        || !unchecked.lock(InterfaceFrameId::PreferencesXOut)) return;
    int win = windowCreate((screenGetWidth() - width) / 2, (screenGetHeight() - height) / 2,
        width, height, COLOR_BLACK | DRAW_TEXT_FLAG_NONE, WINDOW_MODAL | WINDOW_MOVE_ON_TOP);
    if (win == -1) return;
    int oldFont = fontGetCurrent();
    auto text = [win](int left, int top, const char* label, Color color) {
        windowDrawText(win, label, width - left - 17, left, top, color | DRAW_TEXT_FLAG_NO_BG);
    };

    constexpr int pageSize = 6;
    static_assert(rowCount == 2 * pageSize);
    constexpr int tabEvent = 1300;
    int page = 0;
    auto tabX = [&](int n) { return width / 2 + (n - 1) * (tabUp.getWidth() + 4); };
    for (int n = 0; n < 2; ++n) {
        buttonCreate(win, tabX(n), 49, tabUp.getWidth(), tabUp.getHeight(), -1, -1, -1, tabEvent + n);
    }
    std::vector<int> controls;
    auto rebuildRows = [&]() {
        for (int id : controls) if (id != -1) buttonDestroy(id);
        controls.clear();
        for (int i = page * pageSize; i < (page + 1) * pageSize; ++i) {
            controls.push_back(buttonCreate(win, 29, rowY(i) - 1, rows[i].max ? 419 : width - 58, 23, -1, -1, -1, firstRowEvent + i));
            if (!rows[i].max || edits[i]->descriptor->commandLineOverride) continue;
            auto stepButton = [&](int x, int event, InterfaceFrameId normal, InterfaceFrameId pressed) {
                int id = buttonCreateWithFrm(win, x, rowY(i), -1, -1, -1, event + i, normal, pressed, {}, BUTTON_FLAG_TRANSPARENT);
                if (id != -1) buttonSetCallbacks(id, _gsound_red_butt_press, _gsound_red_butt_release);
                controls.push_back(id);
            };
            stepButton(450, decrementEvent, InterfaceFrameId::CharacterEditorSpecialNegativeOff, InterfaceFrameId::CharacterEditorSpecialNegativeOn);
            stepButton(482, incrementEvent, InterfaceFrameId::CharacterEditorSpecialPositiveOff, InterfaceFrameId::CharacterEditorSpecialPositiveOn);
        }
    };
    rebuildRows();
    actionButton(win, 42, KEY_LOWERCASE_R);
    actionButton(win, 267, KEY_LOWERCASE_A);
    actionButton(win, 394, KEY_ESCAPE);

    int selected = 0;
    bool typing = false;
    std::string digits, status;
    auto finishNumber = [&]() {
        if (!typing) return true;
        if (digits.empty() || !model.setValue(rows[selected].id, std::atoi(digits.c_str()), &status)) {
            status = rows[selected].help;
            return false;
        }
        typing = false;
        return true;
    };
    bool redraw = true;
    while (_game_user_wants_to_quit == GAME_QUIT_REQUEST_NONE) {
        if (redraw) {
            drawPanel(panel, windowGetBuffer2D(win));
            fontSetCurrent(104);
            text(37, 20, "CE Settings", COLOR_DARK_YELLOW);
            fontSetCurrent(103);
            for (int n = 0; n < 2; ++n) {
                const auto& face = n == page ? tabDown : tabUp;
                const char* label = n == 0 ? "Screen" : "Quality of Life";
                blitBuffer2DScaledTrans(face.getBuffer(), windowGetBuffer2D(win), tabX(n), 49, face.getWidth(), face.getHeight());
                text(tabX(n) + (face.getWidth() - fontGetStringWidth(label)) / 2,
                    49 + (face.getHeight() - fontGetLineHeight()) / 2 + (n == page), label,
                    n == page ? COLOR_LIGHT_YELLOW : COLOR_DARK_YELLOW);
            }
            text(63, height - 31, "Reset selected", COLOR_DARK_YELLOW);
            text(288, height - 31, "Apply", COLOR_DARK_YELLOW);
            text(415, height - 31, "Cancel", COLOR_DARK_YELLOW);
            fontSetCurrent(101);
            for (int i = page * pageSize; i < (page + 1) * pageSize; ++i) {
                const auto& edit = *edits[i];
                Color color = i == selected ? COLOR_GREEN : COLOR_DARK_YELLOW;
                if (i == selected) text(31, rowY(i), ">", color);
                text(47, rowY(i), rows[i].label, color);
                if (const auto* toggle = std::get_if<bool>(&edit.value)) {
                    const auto& image = *toggle ? checked : unchecked;
                    blitBufferToBufferTrans(image.getData(), image.getWidth(), image.getHeight(), image.getWidth(),
                        windowGetBuffer(win) + rowY(i) * width + 327, width);
                }
                std::string value = typing && selected == i ? digits + "_" : valueLabel(edit);
                if (edit.descriptor->commandLineOverride) value += " (locked)";
                else if (edit.value != edit.originalValue) value += " *";
                text(353, rowY(i), value.c_str(), color);
            }
            text(36, 253, rows[selected].help, COLOR_DARK_YELLOW);
            text(36, 280, status.empty() ? (typing ? "Type a value. Enter accepts it. Esc cancels the edit."
                                                  : "Tab switches pages. Enter edits. A applies both pages.")
                                        : status.c_str(), COLOR_GREEN);
            windowRefresh(win);
            redraw = false;
        }

        int key = inputGetInput();
        if (key == KEY_TAB || key == tabEvent || key == tabEvent + 1) {
            redraw = true;
            if (!finishNumber()) continue;
            int next = key == KEY_TAB ? 1 - page : key - tabEvent;
            if (next != page) {
                page = next;
                selected = page * pageSize;
                rebuildRows();
            }
            status.clear();
        } else if (key == KEY_ESCAPE) {
            if (!typing) break;
            typing = false;
            status.clear();
            redraw = true;
        } else if ((key >= decrementEvent && key < decrementEvent + rowCount)
            || (key >= incrementEvent && key < incrementEvent + rowCount)) {
            redraw = true;
            if (typing && !digits.empty() && !finishNumber()) continue;
            typing = false;
            bool increase = key >= incrementEvent;
            selected = key - (increase ? incrementEvent : decrementEvent);
            int value = *std::get_if<int>(&edits[selected]->value);
            status.clear();
            int step = edits[selected]->descriptor->id == "ui.scale_percent" ? 25 : 1;
            model.setValue(rows[selected].id, std::clamp(value + (increase ? step : -step), rows[selected].min, rows[selected].max), &status);
        } else if (typing && key >= KEY_0 && key <= KEY_9) {
            if (digits.size() < 4) digits += static_cast<char>(key);
            status.clear();
            redraw = true;
        } else if (typing && key == KEY_BACKSPACE) {
            if (!digits.empty()) digits.pop_back();
            redraw = true;
        } else if (key == KEY_LOWERCASE_A || key == KEY_UPPERCASE_A) {
            if (finishNumber() && (!model.isDirty() || model.commit(&status))) break;
            redraw = true;
        } else if (key == KEY_LOWERCASE_R || key == KEY_UPPERCASE_R) {
            typing = false;
            status.clear();
            model.resetToDefault(rows[selected].id, &status);
            redraw = true;
        } else if (key == KEY_ARROW_UP || key == KEY_ARROW_DOWN) {
            if (finishNumber()) {
                selected = page * pageSize + (selected + (key == KEY_ARROW_UP ? pageSize - 1 : 1)) % pageSize;
                status.clear();
            }
            redraw = true;
        } else if (key == KEY_RETURN || key == KEY_SPACE || (key >= firstRowEvent && key < firstRowEvent + rowCount)) {
            bool wasTyping = typing;
            status.clear();
            redraw = true;
            if (!finishNumber()) continue;
            if (key >= firstRowEvent) selected = key - firstRowEvent;
            else if (wasTyping) continue;
            const auto& edit = *edits[selected];
            if (edit.descriptor->commandLineOverride) {
                status = "Locked by a command-line override.";
            } else if (auto* value = std::get_if<bool>(&edit.value)) {
                model.setValue(rows[selected].id, !*value, &status);
            } else if (edit.descriptor->id == "screen.windowed") {
                model.setValue(rows[selected].id, (*std::get_if<int>(&edit.value) + 1) % 3, &status);
            } else {
                digits.clear();
                typing = true;
            }
        }
        scheduler.finishUpdate();
    }
    windowDestroy(win);
    fontSetCurrent(oldFont);
}

} // namespace fallout
