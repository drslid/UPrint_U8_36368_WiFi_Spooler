#pragma once
#if defined(ARDUINO_ARCH_ESP32)
#include <sdkconfig.h>
#endif
#if (defined(CONFIG_IDF_TARGET_ESP32) && CONFIG_IDF_TARGET_ESP32) || defined(U8_TEST_WROOM4)
#define U8_WROOM4 1
#else
#define U8_WROOM4 0
#endif
