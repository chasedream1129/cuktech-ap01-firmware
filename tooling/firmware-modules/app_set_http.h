#pragma once
#include "native_http.h"
#include <stdint.h>
enum class Ap01SetHttpAction {Status,Result,Begin,Chunk,Ready,Commit,Cancel,RetryRollback};
struct Ap01SetHttpCommand {
    Ap01SetHttpAction action=Ap01SetHttpAction::Status;
    uint8_t transaction[16]{},expected[32]{};
    uint64_t expectedVersion=0,expectedSequence=0;
    uint32_t index=0,offset=0;
    const uint8_t *bytes=nullptr;uint32_t length=0;
};
// Called only after device-code authentication by the maintenance router.
// Borrowed body is valid only during handle. No mutation or allocation here.
// Returns HTTP status 200 on valid syntax, 400/404/405/413 otherwise.
int ap01ParseSetHttp(const Ap01HttpRequest &,const char *deviceMac,Ap01SetHttpCommand &);
