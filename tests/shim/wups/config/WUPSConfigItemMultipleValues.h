#pragma once
#include <cstdint>
#include <span>
struct ConfigItemMultipleValues; struct WUPSConfigItemMultipleValues { struct ValuePair { uint32_t value; const char* name; };
  static int CreateFromValue(const char*, const char*, int, int, std::span<const ValuePair>, void (*)(ConfigItemMultipleValues*, uint32_t)) { return 0; } };
