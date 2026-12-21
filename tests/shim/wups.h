// A STAND-IN for WUPS, only so that dv_ui.cpp / main.cpp can be type-checked on a PC. The real headers come from devkitPro (wiiu-env/WiiUPluginSystem).
// Shapes copied from how Ufin-BGM uses the API; it is NOT a copy of WUPS and proves nothing about linking on the console.
#pragma once
#include <cstdint>
#include <span>
#include <functional>
#include <string>
#include "wups/config.h"
#define WUPS_PLUGIN_NAME(x) static const char* shim_name = x
#define WUPS_PLUGIN_DESCRIPTION(x) static const char* shim_desc = x
#define WUPS_PLUGIN_VERSION(x) static const char* shim_ver = x
#define WUPS_PLUGIN_AUTHOR(x) static const char* shim_author = x
#define WUPS_PLUGIN_LICENSE(x) static const char* shim_lic = x
#define WUPS_USE_WUT_DEVOPTAB() static int shim_devoptab = 0
#define INITIALIZE_PLUGIN() void shim_initialize_plugin()
#define ON_APPLICATION_START() void shim_on_start()
#define ON_APPLICATION_REQUESTS_EXIT() void shim_on_requests_exit()
#define ON_APPLICATION_ENDS() void shim_on_ends()
