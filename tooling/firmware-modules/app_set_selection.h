#pragma once
#include "app_set_journal.h"
#include "app_startup_budget.h"
// Worker only. check validates/stages the entire immutable collection; it must
// never invoke App code. Returned selections authorize one boot only.
enum class Ap01SetBootMode {Maintenance,Empty,Stable,Trial,Rollback};
enum class Ap01SetHealthDecision {Waiting,Approved,Maintenance};
struct Ap01SetSelection {
    Ap01SetBootMode mode=Ap01SetBootMode::Maintenance;
    uint8_t digest[32]{};uint64_t version=0;
};
class Ap01SetSelector {
    Ap01SetJournal &journal;uint64_t boot;
    bool attempted=false,authorized=false;
    Ap01SetBootMode mode=Ap01SetBootMode::Maintenance;
    bool observing=false;
    uint32_t startedAt=0;
    Ap01SetHealthDecision decision=Ap01SetHealthDecision::Waiting;
    bool persist(Ap01SetRecord &,Ap01SetPhase,uint32_t error=0);
public:
    using Check=bool (*)(void *,const uint8_t digest[32],uint64_t version);
    Ap01SetSelector(Ap01SetJournal &j,uint64_t bootId):journal(j),boot(bootId){}
    // Requires successful journal.load(). Empty journal is maintenance/bootstrap,
    // never implicit permission to run an arbitrary fixed-path candidate.
    Ap01SetSelection select(void *,Check);
    // Only after full-set health acceptance. No second reboot on success.
    bool accept();
    // After any App may have executed, never load another set in this boot.
    // Keep maintenance available for an explicit replacement.
    void failed(uint32_t error);
    // Begin immediately before publishing to UI. Cannot reset the deadline.
    void beginObservation(uint32_t now);
    // Worker passes aggregate supervisor health (including maintenance/UI).
    // The first healthy sample approves the collection.
    Ap01SetHealthDecision observe(uint32_t now,bool healthy,bool fault);
};
