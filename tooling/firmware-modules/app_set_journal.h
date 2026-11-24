#pragma once
#include "native_vfs_api.h"

enum class Ap01SetPhase:uint32_t {Receiving=1,Ready,SwitchPending,TrialStarted,RollbackPending,
    RollbackStarted,Succeeded,FailedRolledBack,RecoveryRequired,Cancelled};
struct Ap01SetRecord {
    uint64_t sequence=0,oldVersion=0,newVersion=0,trialBoot=0,rollbackBoot=0,changedBytes=0;
    Ap01SetPhase phase=Ap01SetPhase::Receiving;
    uint32_t error=0;
    uint32_t received[8]{};
    uint8_t trialStarts=0,rollbackStarts=0,cleanupPending=0,changedMask=0,readyMask=0;
    uint8_t transaction[16]{},mac[6]{},oldDigest[32]{},newDigest[32]{},requestDigest[32]{};
    char principal[65]{};
};
constexpr uint32_t AP01_SET_RECORD_BYTES=320;
bool ap01EncodeSetRecord(const Ap01SetRecord &,uint8_t out[AP01_SET_RECORD_BYTES]);
bool ap01DecodeSetRecord(const uint8_t in[AP01_SET_RECORD_BYTES],Ap01SetRecord &);
bool ap01SetTransition(const Ap01SetRecord &,const Ap01SetRecord &);
enum class Ap01SetJournalResult {Ok,Empty,Invalid,Corrupt,Io,Unknown};
// One platform transaction worker. No App invocation, package publication or
// reboot here. VFS write must sync before returning; close errors are observed.
class Ap01SetJournal {
    Ap01VfsOps io;uint8_t device[6];
    Ap01SetRecord record{};bool resolved=false,present=false;unsigned slot=0;
    Ap01SetJournalResult read(unsigned,uint8_t *,bool &);
public:
    Ap01SetJournal(const Ap01VfsOps &,const uint8_t mac[6]);
    Ap01SetJournalResult load();
    Ap01SetJournalResult save(const Ap01SetRecord &);
    const Ap01SetRecord *current()const{return resolved&&present?&record:nullptr;}
    bool writable()const{return resolved;}
};
