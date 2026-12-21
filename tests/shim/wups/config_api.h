#pragma once
#include <cstdint>
#include "config.h"
typedef void* WUPSConfigCategoryHandle; typedef void* WUPSConfigItemHandle;
enum WUPSConfigAPIStatus { WUPSCONFIG_API_RESULT_SUCCESS = 0 };
enum WUPSConfigAPICallbackStatus { WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS = 0, WUPSCONFIG_API_CALLBACK_RESULT_ERROR = 1 };
struct WUPSConfigAPIItemCallbacksV2 {
    int32_t (*getCurrentValueDisplay)(void*, char*, int32_t); int32_t (*getCurrentValueSelectedDisplay)(void*, char*, int32_t);
    void (*onSelected)(void*, bool); void (*onInput)(void*, WUPSConfigSimplePadData); bool (*isMovementAllowed)(void*); void (*onDelete)(void*);
};
struct WUPSConfigAPIItemOptionsV2 { const char* displayName; void* context; WUPSConfigAPIItemCallbacksV2 callbacks; };
struct WUPSConfigAPIOptionsV1 { const char* name; };
WUPSConfigAPIStatus WUPSConfigAPI_Item_Create(WUPSConfigAPIItemOptionsV2, WUPSConfigItemHandle*);
WUPSConfigAPIStatus WUPSConfigAPI_Category_AddItem(WUPSConfigCategoryHandle, WUPSConfigItemHandle);
WUPSConfigAPIStatus WUPSConfigAPI_Item_Destroy(WUPSConfigItemHandle);
WUPSConfigAPIStatus WUPSConfigAPI_Init(WUPSConfigAPIOptionsV1, WUPSConfigAPICallbackStatus (*)(WUPSConfigCategoryHandle), void (*)());
