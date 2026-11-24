#pragma once
#include "app_package.h"
// Format bound only; actual count/resources are admitted by platform limits.
enum : uint32_t {AP01_MANIFEST_HEADER=64,AP01_MANIFEST_ENTRY=160,
    AP01_MANIFEST_DEP=40,AP01_MANIFEST_APPS=8,AP01_MANIFEST_DEPS=56};
struct Ap01ManifestEntry {
    char id[32],version[32];uint8_t digest[32];
    uint32_t package_bytes,image_bytes,heap_bytes,stack_bytes;
    uint32_t data_min,data_max,data_write;
    uint64_t capabilities;
    uint16_t tcp,udp,order,tasks,pages;
};
struct Ap01Manifest {
    uint64_t sequence=0;uint32_t count=0;uint8_t digest[32]={};
    Ap01ManifestEntry entries[AP01_MANIFEST_APPS]{};
    uint8_t order[AP01_MANIFEST_APPS]{};
};
struct Ap01ManifestLimits {
    uint32_t apps;uint64_t package_bytes,image_bytes,heap_bytes,stack_bytes;
    uint32_t tasks,pages;uint64_t capabilities;
    // Total usable RAM and resident maintenance reserve are explicit, not guessed.
    uint64_t ram_bytes,resident_bytes;
};
enum class Ap01ManifestError {Ok,Read,Header,Identity,Integrity,Order,Resource,Dependency,Package};
// Reader immutable throughout. Output is usable only on Ok. No allocation/start.
Ap01ManifestError ap01ReadManifest(const AppPackageReader &,const Ap01ManifestLimits &,Ap01Manifest &);
// Validate every APP_PACKAGE before any executable reservation/start. Open callback returns
// an immutable reader for the requested digest; close always follows a successful open.
struct Ap01ManifestPackages {
    void *context;
    bool (*open)(void *,const Ap01ManifestEntry &,AppPackageReader &,uint32_t &dataVersion);
    void (*close)(void *,AppPackageReader &);
};
Ap01ManifestError ap01CheckManifestPackages(const Ap01Manifest &,const Ap01ManifestPackages &);

Ap01ManifestError ap01CheckManifestPackage(const Ap01ManifestEntry &,const AppPackageReader &,uint32_t dataVersion);
