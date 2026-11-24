#pragma once
#include "app_manifest.h"
#include "native_vfs_api.h"
#include <memory>

// Worker-owned staging, then immutable UI reads. No filesystem callback from UI.
// The caller reserves staging_bytes in addition to Manifest runtime budgets.
enum class Ap01SetFilesResult {Empty,Ready,Io,Manifest,Identity,Budget,Memory,Package};
class Ap01AppSetFiles {
    struct Buffer {std::unique_ptr<uint8_t[]> bytes;uint32_t size=0;};
    Ap01VfsOps io;
    uint8_t manifestBytes[AP01_MANIFEST_HEADER+AP01_MANIFEST_APPS*AP01_MANIFEST_ENTRY+
                          AP01_MANIFEST_DEPS*AP01_MANIFEST_DEP]{};
    uint32_t manifestSize=0;
    Ap01Manifest manifest{};
    Buffer buffers[AP01_MANIFEST_APPS];
    bool readFile(const char *,uint8_t *,uint32_t,uint32_t &,bool);
    static bool readManifest(void *,uint32_t,uint8_t *,uint32_t);
    static bool readPackage(void *,uint32_t,uint8_t *,uint32_t);
    static bool open(void *,const Ap01ManifestEntry &,AppPackageReader &,uint32_t &);
    static void close(void *,AppPackageReader &);
public:
    explicit Ap01AppSetFiles(const Ap01VfsOps &ops):io(ops){}
    // expected=nullptr is the fixed-file D2 bootstrap, not a trusted journal selection.
    Ap01SetFilesResult stage(const char *,const uint8_t *expected,const Ap01ManifestLimits &,uint32_t stagingBytes);
    AppPackageReader reader(){return {this,manifestSize,readManifest};}
    const uint8_t *digest()const{return manifest.digest;}
    uint64_t version()const{return manifest.sequence;}
    Ap01ManifestPackages packages(){return {this,open,close};}
    void discard();
};
