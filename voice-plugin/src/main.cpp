// main.cpp -- DiiscordU Voice: a WUPS plugin that is a voice-chat client for the Discord account DiiscordU is signed in to,
// working inside any game through the AudioBridge module. See README.md (repository root) for installation and use.
#include <wups.h>

#include <coreinit/title.h>

#include <string>

#include "dv_config.h"
#include "dv_library.h"
#include "dv_log.h"
#include "dv_notify.h"
#include "dv_paths.h"
#include "dv_session.h"
#include "dv_ui.h"
#include "dv_version.h"

WUPS_PLUGIN_NAME("DiiscordU Voice");
WUPS_PLUGIN_DESCRIPTION("Discord voice chat inside any game: join your servers' voice channels and DM calls. Needs DiiscordU (for the sign-in) and the AudioBridge module.");
WUPS_PLUGIN_VERSION("v" DV_VERSION);
WUPS_PLUGIN_AUTHOR("DiiscordU");
WUPS_PLUGIN_LICENSE("MIT");

// The plugin reads/writes files on the SD card: wut's file system for plugins (sockets come with WUPS_PLUGIN_NAME, as in Ufin-BGM).
WUPS_USE_WUT_DEVOPTAB();

namespace {
bool g_active = false;

// System applications (Wii U Menu, Homebrew Launcher, eShop, Browser ...) have title ids 00050010-xxxxxxxx: voice needs a game.
bool isSystemApp() { return (OSGetTitleID() >> 32) == 0x00050010u; }
} // namespace

INITIALIZE_PLUGIN() {
    dv::logfile::rotate();
    dv::initConfigMenu();        // registers the menu only; nothing is built, loaded or connected until it is opened
    dv::notify::init();          // Aroma notifications (does nothing without the NotificationModule)
}

DEINITIALIZE_PLUGIN() {
    dv::notify::shutdown();
}

ON_APPLICATION_START() {
    g_active = !isSystemApp();
    dv::Settings s;
    dv::loadSettings(dv::kPluginSettingsPath, s);
    dv::library::setPreferredAccount(s.account);
    dv::notify::init();                                       // retries if the first try (plugin load) failed
    dv::logfile::setEnabled(s.writeLog);
    DV_LOG("DiiscordU Voice %s, built %s %s", DV_VERSION, __DATE__, __TIME__);
    const uint64_t title = OSGetTitleID();                     // written in two halves: a 16-digit run would be redacted like a Discord id
    DV_LOG("application started: title id %08x-%08x, voice %s", (unsigned)(title >> 32), (unsigned)title, g_active ? "available" : "off (system application)");
    DV_LOG("settings: messages=%d toast=%d sound=%d overlay=%d calls=%d", s.notifyMessages, (int)s.notifyToast, (int)s.notifySound, (int)s.overlay, (int)s.notifyCall);
    dv::Session::instance().applicationStarted(g_active);
    if (g_active) dv::Session::instance().applySettings(s);   // starts the standing connection when message notifications are on
}

ON_APPLICATION_REQUESTS_EXIT() {
    if (g_active) dv::Session::instance().leave();      // say goodbye to the call before the game closes its audio
}

ON_APPLICATION_ENDS() {
    dv::Session::instance().applicationEnding();          // leaves, closes the connection, joins the thread, wipes the cached tokens
    g_active = false;
}
