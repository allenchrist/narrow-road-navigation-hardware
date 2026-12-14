#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t millis(void);
#ifdef __cplusplus
}
#include <algorithm>
using std::min; using std::max;
bool getLocalTime(struct tm *t, uint32_t ms = 5000);
// Serial.printf goes to the terminal
#include <stdarg.h>
struct HostSerial {
  int printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vprintf(fmt, args);
    va_end(args);
    return n;
  }
};
static HostSerial Serial;
#endif
