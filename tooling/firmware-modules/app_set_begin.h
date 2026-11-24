#pragma once
#include "app_set_journal.h"
#include "app_manifest.h"
enum class Ap01SetBeginResult {New,Replay,Conflict,Busy,Space,Invalid,Unknown,Storage};
// Pure admission plan. Both Manifests are parsed/validated immutable objects;
// old=nullptr means initial empty installation. No file or journal mutation.
// Caller must reserve this space under the maintenance lease, durably publish
// both referenced Manifests, then journal.save(plan). Never save before publish.
Ap01SetBeginResult ap01PlanSetBegin(const Ap01SetJournal &,const Ap01Manifest *old,
    const Ap01Manifest &candidate,const uint8_t transaction[16],const uint8_t mac[6],const char *principal,
    uint64_t freeBytes,uint64_t maintenanceReserve,Ap01SetRecord &plan);

enum class Ap01ManifestPublishResult {Ok,Invalid,Conflict,Storage,Unknown};
// Single installer worker, immutable input. Parent directories already prepared.
// Unknown requires observing/reconciling storage before proceeding to journal.save.
Ap01ManifestPublishResult ap01PublishManifest(const Ap01VfsOps &,const AppPackageReader &,
    const Ap01ManifestLimits &,Ap01Manifest &validated);
// Actual begin under the single platform maintenance-operation lease. Replay
// does not mutate storage. On New, creates store directories, queries capacity,
// publishes both Manifests, and only then persists Receiving. Unknown freezes
// the caller's transaction executor until journal/storage reconciliation.
Ap01SetBeginResult ap01BeginSet(Ap01SetJournal &,const Ap01VfsOps &,const AppPackageReader *old,
    const AppPackageReader &candidate,const Ap01ManifestLimits &,const uint8_t transaction[16],
    const uint8_t mac[6],const char *principal,uint64_t maintenanceReserve,
    Ap01Manifest &validated,Ap01SetRecord &plan);
