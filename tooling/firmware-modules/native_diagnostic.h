#pragma once
#include "native_http.h"
#include "native_wifi_trace.h"
#include "app_supervision.h"

// Owned by the resident maintenance service, independent of business/UI state.
// Readers return a byte count or negative errno; they never open for writing.
struct Ap01DiagnosticPort {
    void *context = nullptr;
    int (*file)(void *, const char *, uint32_t, uint8_t *, unsigned, uint32_t *) = nullptr;
    int (*flash)(void *, uint32_t, uint8_t *, unsigned) = nullptr;
    bool (*busy)(void *) = nullptr;
    bool (*trace)(void *, Ap01WifiTraceSnapshot &) = nullptr;
    const char *romBuild = nullptr;
    // Non-null only when this ROM supports file App loading. Snapshot is read-only.
    Ap01RuntimeSnapshot (*runtime)(void *) = nullptr;
    bool (*logStatus)(void *,uint32_t &seq,uint32_t &errors,uint32_t &dropped) = nullptr;
};
Ap01HttpReply ap01DiagnosticHttp(const Ap01DiagnosticPort &, const Ap01HttpRequest &,
                                    const char *mac, uint64_t boot);
int ap01DiagnosticFile(void *, const char *, uint32_t, uint8_t *, unsigned, uint32_t *);
int ap01DiagnosticFlash(void *, uint32_t, uint8_t *, unsigned);
