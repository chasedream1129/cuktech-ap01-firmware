#ifndef AP01_APP_PLATFORM_API_H
#define AP01_APP_PLATFORM_API_H
#include "app_abi.h"
#include "native_vfs_api.h"
#include "app_network_api.h"
#include "screen_port.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Request strings/body are borrowed for pairing(); reply bytes are borrowed
 * only during emit(). The platform copies them before emit returns. */
typedef struct Ap01AppHttpRequest {
    const char *method,*path,*token,*device_token,*content_type;
    const char *request_id,*offset,*nonce;
    const uint8_t *body;uint32_t length;
    const char *chunk_sha256,*device_mac;
} Ap01AppHttpRequest;
typedef int32_t (*Ap01Reply)(void *,uint32_t status,const uint8_t *,uint32_t);
typedef struct Ap01AppBinding {
    void *context;
    int32_t (*principal)(void *,const char *,char out[65]);
    int32_t (*pairing)(void *,const Ap01AppHttpRequest *,uint64_t,Ap01Reply,void *);
    int32_t (*online)(void *);
} Ap01AppBinding;

/* The platform owns the sole host/window and assigns one registry slot.
 * These are frozen public C layouts, not C++ private objects. App may read host
 * state on the UI executor; mutation goes through the functions below.
 * All UI calls/callbacks execute on that same executor. Slots/pages/pixels are
 * App-owned and stay alive while registered; attach copies callback pointers.
 */
typedef struct Ap01Ui {
    ap01_screen_host *host;ap01_screen_app *app;ap01_window *window;
    const ap01_lvgl_api *lvgl;
    const ap01_host_api *screens;
    int32_t (*attach)(void *app_context,void *instance,ap01_screen_slot *,ap01_page *,uint32_t,
                      void (*poll)(void *,uint32_t),void (*tick)(void *),void (*event)(void *,void *));
    ap01_screen_slot *(*current)(ap01_screen_host *);
    void (*retire)(ap01_screen_app *);
    void (*poll)(ap01_screen_host *,uint32_t);
    void (*blocked)(ap01_screen_host *,int);
    void (*cancel)(ap01_screen_host *);
    void (*button)(ap01_screen_host *,int,uint32_t);
    int (*rotate)(ap01_screen_host *,int,uint32_t);
    int (*short_press)(ap01_screen_host *);
    unsigned (*active)(ap01_window *);
    int (*visible)(ap01_window *),(*awake)(ap01_window *),(*idle)(ap01_window *);
    void *(*overlay)(ap01_window *);
    void (*activity)(void),(*wake)(void);
    unsigned (*event_code)(void *),(*event_key)(void *);
    void *(*event_context)(void *),*(*event_target)(void *);
} Ap01Ui;

#define AP01_CAP_CORE UINT64_C(1)
#define AP01_CAP_FILES UINT64_C(2)
#define AP01_CAP_NETWORK UINT64_C(4)
#define AP01_CAP_MEMORY UINT64_C(8)
#define AP01_CAP_UI UINT64_C(16)
#define AP01_CAP_TASKS UINT64_C(32)
#define AP01_CAP_BINDING UINT64_C(64)
#define AP01_CODEX_CAPS UINT64_C(127)

/* ABI 3.0 frozen RV32 layout; append-only compatible minor revisions. The platform reserves budgets before publishing this table.
 * One immutable table/context per loaded image, lifetime until reboot.
 * allocate/reallocate/release are thread-safe quota wrappers; never UI-wait.
 * task_start is worker-only execution of entry, not an inline call.
 * bind copies binding once; maintenance already exists independently.
 * format uses the frozen RV32 ILP32F varargs ABI and standard snprintf result.
 */
struct Ap01PlatformApi {
    uint32_t abi_major,abi_minor,struct_bytes,reserved;
    uint64_t capabilities,boot_id;
    const char *private_root;
    const char *platform_build,*app_digest;
    uint32_t rom_bytes;
    uint64_t (*now_ms)(void *);
    void (*pause_ms)(void *,uint32_t);
    int32_t (*random)(void *,uint8_t *,uint32_t);
    int32_t (*mac)(void *,char out[13]);
    int64_t (*utc_seconds)(void *);
    void *(*allocate)(void *,uint32_t);
    void *(*reallocate)(void *,void *,uint32_t);
    void (*release)(void *,void *);
    int (*format)(char *,size_t,const char *,...);
    int *(*errno_slot)(void *);
    int32_t (*task_start)(void *,const char *,void *(*)(void *),uint32_t,void *);
    int32_t (*busy)(void *);
    int32_t (*writes_allowed)(void *);
    int32_t (*bind)(void *,const Ap01AppBinding *);
    Ap01VfsOps files;
    Ap01NetworkOps network;
    Ap01Ui ui;
    uint32_t reserved_0_padding; /* Preserve the old RV32 tail padding. */
    /* ABI 3.1 append-only. Worker-only, synchronous, non-nested callback.
     * PENDING means callback was not called and *result is unchanged. OK means
     * it ran; *result is its return value, not necessarily business success.
     * No exceptions, asynchronous work, or waiting for another writer inside.
     * Require abi_minor>=1 and struct_bytes through this member before use. */
    int32_t (*write_scope)(void *,int32_t (*callback)(void *),void *,int32_t *result);
};

static inline int32_t ap01WriteScope(const Ap01PlatformApi *api,void *context,
        int32_t (*callback)(void *),void *argument,int32_t *result){
    if(!api||api->abi_major!=3||api->abi_minor<1||
       api->struct_bytes<offsetof(Ap01PlatformApi,write_scope)+sizeof(api->write_scope)||
       !api->write_scope)return AP01_APP_UNSUPPORTED;
    return api->write_scope(context,callback,argument,result);
}

#ifdef __cplusplus
}
#endif
#if defined(__riscv) && __riscv_xlen == 32
#ifdef __cplusplus
#define AP01_ABI_ASSERT static_assert
#else
#define AP01_ABI_ASSERT _Static_assert
#endif
AP01_ABI_ASSERT(offsetof(Ap01PlatformApi,write_scope)==296,"ABI 3.0 prefix unchanged");
AP01_ABI_ASSERT(sizeof(Ap01PlatformApi)==304,"ABI 3.1 platform layout");
AP01_ABI_ASSERT(sizeof(Ap01Ui)==100,"ABI 3 UI layout");
AP01_ABI_ASSERT(sizeof(Ap01AppBinding)==16,"ABI 3 binding layout");
AP01_ABI_ASSERT(sizeof(Ap01AppHttpRequest)==48,"ABI 3 HTTP layout");
AP01_ABI_ASSERT(sizeof(Ap01VfsOps)==52,"ABI 3 file layout");
AP01_ABI_ASSERT(sizeof(Ap01NetworkOps)==36,"ABI 3 network layout");
#undef AP01_ABI_ASSERT
#endif
#endif
