#pragma once
#include "app_set_journal.h"
#include "app_manifest.h"
#include "app_write_gate.h"
#include "app_reboot.h"
enum class Ap01SetCommitResult {Pending,Busy,Conflict,NotReady,Package,Unknown,State,DrainTimeout,RebootFailed,Cancelled,RebootInFlight};
// One transaction worker owns this and the write gate throughout commit.
// Caller authenticates principal/MAC and acquires the platform-wide maintenance
// operation lease before calling; the lease also prevents background reopening.
class Ap01SetCommit {
    Ap01SetJournal &journal;Ap01AppWriteGate &writes;Ap01AppReboot &reboot;
    bool draining=false,expired=false;uint32_t drainAt=0;
public:
    Ap01SetCommit(Ap01SetJournal &j,Ap01AppWriteGate &g,Ap01AppReboot &r):journal(j),writes(g),reboot(r){}
    Ap01SetCommitResult cancel(const uint8_t transaction[16],uint32_t now);
    Ap01SetCommitResult commit(const uint8_t transaction[16],const uint8_t expectedCurrent[32],uint64_t expectedVersion,
        const Ap01Manifest &,const Ap01ManifestPackages &,uint32_t now);
};
