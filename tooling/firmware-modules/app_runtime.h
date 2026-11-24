#pragma once
#include "app_platform_api.h"
#ifdef __cplusplus
#include <cstdio>
#else
#include <stdio.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif
int ap01BindRuntime(const Ap01PlatformApi *,void *);
const Ap01PlatformApi *ap01RuntimeApi(void);
void *ap01RuntimeContext(void);
static inline int32_t ap01RuntimeWriteScope(int32_t (*callback)(void *),void *argument,int32_t *result){
    return ap01WriteScope(ap01RuntimeApi(),ap01RuntimeContext(),callback,argument,result);
}
#ifdef __cplusplus
}
#endif
// Include C++ stdio before installing the macro: <cstdio> otherwise undefines
// snprintf when another App header includes it later. Varargs
// pass directly to the platform implementation; no private printf engine.
#define snprintf(...) (ap01RuntimeApi()->format(__VA_ARGS__))
