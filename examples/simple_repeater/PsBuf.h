#pragma once
// PsBuf.h - large buffers live in PSRAM (Heltec V4), to leave the internal SRAM for WiFi and the radio.
// Allocated once, on first use, and never freed. Falls back to internal RAM if PSRAM is not there.
// Returns zeroed memory, or NULL when there is none: callers must check.
#include <stdlib.h>
#include <stddef.h>
#ifdef ARDUINO
  #include <Arduino.h>
#endif

static inline void* psBuf(size_t n) {
#if defined(ESP32) && defined(BOARD_HAS_PSRAM)
  void* p = ps_calloc(1, n);
  if (p) return p;
#endif
  return calloc(1, n);
}
