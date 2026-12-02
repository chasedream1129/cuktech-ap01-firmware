#pragma once
#include <stdint.h>

// Stable identifiers for the version 1 persistent boot trace.
enum class Ap01BootEvent : uint32_t {
    UiState=1, Brightness, PanelState, Present, Draw, Mount, Overlay, ThemeDraw,
    StockLog, Trial, Health, AppState, Knob, HostSlide, StockKey, Notice
};

#if defined(__riscv)
// Only UI-thread producers with a published window may use this entry.
void ap01BootEvent(Ap01BootEvent, int32_t value=0);
bool ap01BootTracing(void *services);
#else
inline void ap01BootEvent(Ap01BootEvent, int32_t=0) {}
inline bool ap01BootTracing(void *) {return false;}
#endif
