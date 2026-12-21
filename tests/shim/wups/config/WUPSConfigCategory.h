#pragma once
#include "../config_api.h"
#include <utility>
class WUPSConfigCategory { public:
    explicit WUPSConfigCategory(WUPSConfigCategoryHandle h) : h_(h) {}
    static WUPSConfigCategory Create(const char*) { return WUPSConfigCategory(nullptr); }
    WUPSConfigCategoryHandle getHandle() const { return h_; }
    template <class T> void add(T&&) {}
private: WUPSConfigCategoryHandle h_; };
