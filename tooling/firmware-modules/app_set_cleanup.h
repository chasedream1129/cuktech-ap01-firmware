#pragma once
#include "app_set_journal.h"
#include "app_manifest.h"
enum class Ap01SetCleanupResult {Ok,State,Identity,Storage,Unknown};
// Single installer worker under maintenance lease. Parsed Manifests must match
// the journal. Retain receipt Manifest metadata; remove only obsolete packages
// in this transaction and its temporary files. No directory sweep.
Ap01SetCleanupResult ap01CleanupSet(Ap01SetJournal &,const Ap01VfsOps &,
    const Ap01Manifest *old,const Ap01Manifest &candidate);
