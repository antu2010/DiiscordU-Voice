#pragma once
#include <functional>
struct ConfigItemBoolean; struct WUPSConfigItemBoolean { static int Create(const char*, const char*, bool, bool, void (*)(ConfigItemBoolean*, bool)) { return 0; } };
