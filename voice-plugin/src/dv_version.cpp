// Replaces DiiscordU's util/version.cpp (which needs the CMake-generated buildinfo.h): the same four functions, for this plugin.
// discord::Api puts dcu::userAgent() on every request, so Discord sees "DiiscordU-Voice/<version> (Nintendo Wii U)".
#include "util/version.h"

#include "dv_version.h"

namespace dcu {
const char* version() { return DV_VERSION; }
const char* buildTime() { return __DATE__ " " __TIME__; }
std::string userAgent() { return std::string("DiiscordU-Voice/") + DV_VERSION + " (Nintendo Wii U)"; }
std::string versionLine() { return std::string("DiiscordU-Voice ") + DV_VERSION + ", built " + buildTime(); }
} // namespace dcu
