#pragma once
#include "app_set_journal.h"
#include "app_manifest.h"
enum class Ap01SetDownloadResult {Ok,Conflict,Bounds,Storage,Unknown,State,Package};
// Single transaction worker. Manifest was validated and durably published before
// Receiving; authentication, capacity reservation and parent directories belong
// to begin. No deletion or truncation of an existing partial file.
class Ap01SetDownload {
    Ap01VfsOps io;Ap01SetJournal &journal;const Ap01Manifest &manifest;
    bool uncertain=false;
public:
    Ap01SetDownload(const Ap01VfsOps &v,Ap01SetJournal &j,const Ap01Manifest &m):io(v),journal(j),manifest(m){}
    Ap01SetDownloadResult ready(const uint8_t transaction[16],unsigned index,uint32_t dataVersion);
    // After Unknown reconstruct only after journal.load and revalidate Manifest.
    Ap01SetDownloadResult chunk(const uint8_t transaction[16],unsigned index,uint32_t offset,const uint8_t *,uint32_t size);
};
