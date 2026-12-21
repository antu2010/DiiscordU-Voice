// dv_paths.h -- where the plugin's files live, and where it READS DiiscordU's.
//
// DV_SD_ROOT is how a WUPS plugin reaches the SD card through wut's devoptab ("fs:/vol/external01", the same value
// Ufin-BGM uses). DiiscordU itself, being an application, writes "/vol/external01". Override with
// -DDV_SD_ROOT=\"...\" if your setup mounts it differently.
#pragma once

#ifndef DV_SD_ROOT
#define DV_SD_ROOT "fs:/vol/external01"
#endif

namespace dv {
// DiiscordU's own files: READ-ONLY for this plugin (it never writes, renames or deletes any of them).
constexpr const char* kDiiscordUTokenDir = DV_SD_ROOT "/diiscordu";                       // auth.dat / auth.json
constexpr const char* kDiiscordULegacyAccounts = DV_SD_ROOT "/wiiu/apps/DiiscordU/accounts.json";
// The plugin's own file, next to DiiscordU's but separate from it.
constexpr const char* kPluginSettingsPath = DV_SD_ROOT "/wiiu/apps/DiiscordU/voice_plugin.json";
} // namespace dv
