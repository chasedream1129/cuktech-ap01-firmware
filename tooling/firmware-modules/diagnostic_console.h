#ifndef AP01_DIAGNOSTIC_CONSOLE_H
#define AP01_DIAGNOSTIC_CONSOLE_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
    void *ctx;
    int (*read)(void *,void *,size_t,uint32_t);
    int (*write)(void *,const void *,size_t,uint32_t);
    uint64_t (*now_ms)(void *);
} diagnostic_console_io;
/* Authenticate one raw TCP console session; never echo a supplied key.
 * On success the caller hands this connection to an isolated native shell.
 * This function executes no commands and accesses no firmware storage. */
int diagnostic_console_authenticate(const diagnostic_console_io *,const char *,uint64_t deadline);
enum diagnostic_operation {DIAGNOSTIC_INVALID,DIAGNOSTIC_SHELL,DIAGNOSTIC_STATUS,
                           DIAGNOSTIC_INTERRUPT,DIAGNOSTIC_CLOSE,DIAGNOSTIC_LOGS,DIAGNOSTIC_FLASH};
enum diagnostic_operation diagnostic_console_operation(const diagnostic_console_io *,uint64_t deadline);
/* Physical read only: 1..64 KiB inside the board's 16 MiB NOR. */
int diagnostic_console_flash_range(const diagnostic_console_io *,uint64_t,uint32_t *,uint32_t *);
typedef struct {int shell_pid,parent_pid;int flash_busy;} diagnostic_console_state;
/* One nonblocking guard for our OTA writer and physical diagnostic readers.
 * Release before any network output; LOGS only reads its RAM snapshot. */
static inline int diagnostic_flash_acquire(diagnostic_console_state *s)
{return !__atomic_exchange_n(&s->flash_busy,1,__ATOMIC_ACQUIRE);}
static inline void diagnostic_flash_release(diagnostic_console_state *s)
{__atomic_store_n(&s->flash_busy,0,__ATOMIC_RELEASE);}
#endif
