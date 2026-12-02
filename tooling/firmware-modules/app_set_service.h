#pragma once
#include "app_set_http.h"
#include "update_progress.h"
#include "app_set_begin.h"
#include "app_set_download.h"
#include "app_set_commit.h"
#include "app_set_cleanup.h"
#include "app_set_files.h"
#include <memory>
#include "app_supervision.h"
// Called under the platform operation lease, after device-code authentication.
// Journal is shared with the boot worker under that same lease.
class Ap01SetService {
    struct ManifestFile {
        uint8_t bytes[3584]{};uint32_t size=0;Ap01Manifest parsed{};
        AppPackageReader reader();
    };
    Ap01VfsOps io;Ap01SetJournal &journal;Ap01AppWriteGate &gate;Ap01AppReboot &reboot;
    Ap01ManifestLimits limits;uint64_t boot,reserve;uint8_t mac[6];char device[13]{};
    std::unique_ptr<ManifestFile> previous,candidate;
    std::unique_ptr<Ap01SetDownload> download;
    std::unique_ptr<Ap01SetCommit> commit;
    uint8_t commitTransaction[16]{};
    void *runtimeContext=nullptr;
    Ap01RuntimeSnapshot (*runtimeSnapshot)(void *)=nullptr;
    Ap01UpdateProgress *progress=nullptr;
    Ap01SetPhase displayedPhase{};
    bool rebootFailureShown=false;
    void publish(Ap01UpdatePhase,unsigned index=8,const char *error=nullptr);
    void unknown(const uint8_t transaction[16]);
    void syncProgress();
    bool frozen=false,cleanupAttempted=false;
    uint32_t cleanupAt=0;
    bool readManifest(std::unique_ptr<ManifestFile> &,const uint8_t *,uint64_t);
    bool hydrate();
    Ap01HttpReply reply(int,const char *,bool disclose=true,bool storage=false);
public:
    Ap01SetService(const Ap01VfsOps &,Ap01SetJournal &,Ap01AppWriteGate &,Ap01AppReboot &,
        const Ap01ManifestLimits &,const uint8_t mac[6],uint64_t boot,uint64_t maintenanceReserve);
    void updateProgress(Ap01UpdateProgress &screen){progress=&screen;}
    void runtime(void *context,Ap01RuntimeSnapshot (*snapshot)(void *)){runtimeContext=context;runtimeSnapshot=snapshot;}
    // Boot worker, under the same operation lease as handle().
    void tick(uint32_t now);
    Ap01HttpReply handle(const Ap01HttpRequest &,const char *principal,uint32_t now);
};
