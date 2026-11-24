#include "native_app_set.h"
#include <new>

Ap01NativeAppSet::Ap01NativeAppSet(uint64_t boot,const Ap01ManifestPackages &p,const Ap01BootPort &b)
    :resident(boot,AP01_MANIFEST_APPS),packages(p),backend(b),
     loader({{this,open,close},ready,prepare}){}
bool Ap01NativeAppSet::open(void *p,const Ap01ManifestEntry &entry,AppPackageReader &reader,uint32_t &version){
    auto &s=*(Ap01NativeAppSet *)p;
    return s.packages.open&&s.packages.close&&s.packages.open(s.packages.context,entry,reader,version);
}
void Ap01NativeAppSet::close(void *p,AppPackageReader &reader){
    auto &s=*(Ap01NativeAppSet *)p;s.packages.close(s.packages.context,reader);
}
bool Ap01NativeAppSet::ready(void *p){return ((Ap01NativeAppSet *)p)->resident.listening();}
bool Ap01NativeAppSet::prepare(void *p,const Ap01ManifestEntry &entry,Ap01AppBoot *&loader,
                               const Ap01PlatformApi *&api,void *&context){
    auto &s=*(Ap01NativeAppSet *)p;
    if(s.count==AP01_MANIFEST_APPS)return false;
    auto &app=s.contexts[s.count];
    app.reset(new(std::nothrow) Ap01NativeAppPlatform(s.resident,s.backend,entry));
    if(!app)return false;
    ++s.count;loader=&app->execution();api=&app->table();context=app.get();
    return api->abi_major==3;
}
