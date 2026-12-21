// dv_ui.h -- the plugin's settings-menu entry ("DiiscordU Voice" in the Aroma plugin menu). Thin WUPS layer: all the logic it
// shows lives in dv_browser.h (pick a channel) and dv_session.h (the call), both host-tested.
#pragma once

namespace dv {
void initConfigMenu();   // INITIALIZE_PLUGIN: registers the menu; nothing is built until the user opens it
}
