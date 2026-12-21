// dv_menu_line.h -- one custom line of the plugin's menu (WUPS config API V2 item): a name on the left and a text on the
// right that is asked for again every frame, so it can show live things (a progress bar, a list loaded from the server).
// Used by every live line of this plugin's menu (status, pick a channel, call controls).
#pragma once

#include <wups.h>
#include <wups/config.h>
#include <wups/config/WUPSConfigCategory.h>
#include <wups/config_api.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <new>
#include <string>

#include "dv_text.h"

namespace dv {
namespace menu {

inline bool has(WUPS_CONFIG_SIMPLE_INPUT v, WUPS_CONFIG_SIMPLE_INPUT b) { return (((uint32_t)v) & ((uint32_t)b)) != 0; }

struct Line {
    std::function<std::string(bool highlighted)> text;                 // the right-hand text
    std::function<void(const WUPSConfigSimplePadData&)> input;         // called every frame while the line is highlighted
    std::function<void(bool)> selected;                                // the cursor arrived / left (optional)
    std::function<bool()> canMove;                                     // false: the cursor stays here and B does not leave (optional)
};

inline void fill(char* out, int32_t size, const std::string& s) {
    if (!out || size <= 0) return;
    const std::string c = text::clip(text::displayText(s), (size_t)size - 1);           // fits the buffer, never splits a character
    std::memcpy(out, c.data(), c.size());
    out[c.size()] = 0;
}

inline int32_t cbValue(void* ctx, char* out, int32_t size) { Line* l = (Line*)ctx; fill(out, size, l->text ? l->text(false) : std::string()); return 0; }
inline int32_t cbValueHighlighted(void* ctx, char* out, int32_t size) { Line* l = (Line*)ctx; fill(out, size, l->text ? l->text(true) : std::string()); return 0; }
inline void cbSelected(void* ctx, bool sel) { Line* l = (Line*)ctx; if (l->selected) l->selected(sel); }
inline void cbInput(void* ctx, WUPSConfigSimplePadData in) { Line* l = (Line*)ctx; if (l->input) l->input(in); }
inline bool cbMovement(void* ctx) { Line* l = (Line*)ctx; return l->canMove ? l->canMove() : true; }
inline void cbDelete(void* ctx) { delete (Line*)ctx; }

// Milliseconds on a steady clock: drives the scrolling of long texts.
inline int64_t nowMs() { return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

inline Line* newLine() { return new (std::nothrow) Line(); }

// Takes over `line` (freed with the menu, or at once when the call fails).
inline bool addLine(WUPSConfigCategoryHandle cat, const std::string& name, Line* line) {
    if (!line) return false;
    WUPSConfigAPIItemCallbacksV2 cb;
    std::memset(&cb, 0, sizeof(cb));
    cb.getCurrentValueDisplay = &cbValue;
    cb.getCurrentValueSelectedDisplay = &cbValueHighlighted;
    cb.onSelected = &cbSelected;
    cb.onInput = &cbInput;
    cb.isMovementAllowed = &cbMovement;
    cb.onDelete = &cbDelete;
    WUPSConfigAPIItemOptionsV2 opt;
    std::memset(&opt, 0, sizeof(opt));
    opt.displayName = name.c_str();      // the backend copies it
    opt.context = line;
    opt.callbacks = cb;
    WUPSConfigItemHandle handle;
    if (WUPSConfigAPI_Item_Create(opt, &handle) != WUPSCONFIG_API_RESULT_SUCCESS) { delete line; return false; }
    if (WUPSConfigAPI_Category_AddItem(cat, handle) != WUPSCONFIG_API_RESULT_SUCCESS) { WUPSConfigAPI_Item_Destroy(handle); return false; }   // destroying it frees `line`
    return true;
}

} // namespace menu
} // namespace dv
