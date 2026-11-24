#pragma once
#include "app_set_files.h"
#include "native_app_set.h"
#include "app_set_selection.h"
class Ap01SetService;
// One worker stages bounded immutable bytes, one UI executor consumes once.
class Ap01NativeAppFileBoot {
    Ap01AppSetFiles files;
    Ap01NativeAppSet apps;
    Ap01ManifestLimits limits;
    uint32_t stagingBytes;
    std::atomic<uint32_t> phase{0}; // 0 absent, 1 worker, 2 staged, 3 consumed, 4 failed
    std::atomic<Ap01SetFilesResult> ioResult{Ap01SetFilesResult::Empty};
    std::atomic<Ap01AppSetResult> bootResult{Ap01AppSetResult::Waiting};
    Ap01AppSupervision supervisor;
    Ap01AppReboot reboot;
    std::atomic<Ap01SetService *> installer{nullptr};
    std::atomic<uint32_t> journalSnapshot{255};
    static void poll(void *,bool afterApps);
public:
    Ap01NativeAppFileBoot(uint64_t,const Ap01VfsOps &,const Ap01BootPort &,
                            const Ap01ManifestLimits &,uint32_t stagingBytes);
    // Worker: requires listening. An unsuccessful attempt is not retried this boot.
    bool stage(const char *path,const uint8_t *expected=nullptr);
    Ap01SetSelection stageSelected(Ap01SetSelector &);
    // Transaction worker, after independent monitor has published its status.
    Ap01SetHealthDecision healthSelected(Ap01SetSelector &,uint32_t now);
    void monitor(uint32_t now);
    void workerFailed(){supervisor.fail(Ap01SupervisorFault::Worker);}
    Ap01SupervisorSnapshot status()const;
    Ap01RuntimeSnapshot runtime();
    void journalStatus(Ap01SetJournalResult result,const Ap01SetJournal &journal){
        uint32_t phase=journal.current()?uint32_t(journal.current()->phase):0;
        journalSnapshot.store(uint32_t(result)|(phase<<8),std::memory_order_release);
    }
    void attachInstaller(Ap01SetService *service){installer.store(service,std::memory_order_release);}
    Ap01SetService *installService()const{return installer.load(std::memory_order_acquire);}
    const Ap01ManifestLimits &installLimits()const{return limits;}
    Ap01AppReboot &installReboot(){return reboot;}
    void dispatchReboot(uint32_t now,void *context,void (*callback)(void *)){reboot.tick(now,context,callback);}
    Ap01NativeAppSet &set(){return apps;}
    Ap01SetFilesResult fileResult()const{return ioResult.load(std::memory_order_acquire);}
    Ap01AppSetResult result()const{return bootResult.load(std::memory_order_acquire);}
};
