// Independently linked ABI 3 example: one page and one background task. No ROM imports.
#include "app_platform_api.h"
#include <atomic>
#include <new>
struct Peer {
    const Ap01PlatformApi *api;void *context;
    ap01_screen_slot slot[1]{};ap01_page page[1]{};
    std::atomic<uint32_t> beats{0},lastBeat{0};std::atomic<uint32_t> ticks{0};std::atomic<bool> attached{false};
    Peer(const Ap01PlatformApi *a,void *c):api(a),context(c){}
};
// A 320 x 240 indexed image stores two pixels per byte. The compiler draws it
// once; entering the page only submits the finished frame to the platform.
static constexpr uint16_t palette[16] = {
    0x0885, 0x51cd, 0x948f, 0xe578, 0xfecf, 0xffb8, 0x9e9e, 0xffff
};
static constexpr uint8_t skyColor(int x,int y){
    int dx=x-159, dy=y-116;
    int ringY=dy*4+dx;
    int ring=dx*dx+ringY*ringY;
    bool onRing=ring>8200 && ring<10200;
    bool planet=dx*dx+dy*dy<48*48;
    if(onRing && (ringY>0 || !planet))return ring<9000?2:5;
    if(planet){
        if(dx+dy>35)return 1;
        return ((y+dx/7)/9)%3==0?3:4;
    }
    // Deterministic star positions, with a few brighter foreground stars.
    unsigned hash=unsigned(x)*48271u ^ unsigned(y)*2654435761u;
    return hash%647u==0 ? 7 : hash%373u==0 ? 6 : 0;
}
struct SkyFrame {
    uint8_t pixels[320*240/2]{};
    constexpr SkyFrame(){
        for(int y=0;y<240;++y)
            for(int x=0;x<320;x+=2)
                pixels[(320*y+x)/2]=(skyColor(x,y)<<4)|skyColor(x+1,y);
    }
};
static constexpr SkyFrame sky{};
static int prepare(void *context,ap01_screen_slot *slot,uint32_t){
    auto &s=*static_cast<Peer *>(context);
    auto &surface=s.page[0].surface;
    if(surface.image)return AP01_ENTER_READY;
    return s.api->ui.lvgl->i4_present(&surface,slot->root,sky.pixels,palette,1,nullptr,nullptr)
        ? AP01_ENTER_READY : AP01_ENTER_FAILED;
}
static void releaseFrame(void *context,ap01_screen_slot *){
    auto &s=*static_cast<Peer *>(context);
    s.api->ui.lvgl->i4_retire(&s.page[0].surface);
}
static void poll(void *,uint32_t){}
static void tick(void *p){++((Peer *)p)->ticks;}
static void event(void *p,void *e){
    auto &s=*(Peer *)p;
    if(s.api->ui.event_code(e)==0x29&&s.api->ui.event_target(e)==s.api->ui.window->win)s.attached=false;
}
static int attach(Peer &s){
    if(s.api->ui.attach(s.context,&s,s.slot,s.page,1,poll,tick,event))return AP01_APP_FAILED;
    ap01_screen_desc desc{1,sizeof(ap01_screen_desc),"peer",&s,prepare,nullptr,releaseFrame,releaseFrame,nullptr,1};
    if(s.api->ui.screens->replace_screen_set(s.api->ui.app,s.api->ui.app->revision,&desc,1))return AP01_APP_FAILED;
    s.attached=true;return AP01_APP_OK;
}
static void *worker(void *p){
    auto &s=*(Peer *)p;
    for(;;){s.lastBeat.store(uint32_t(s.api->now_ms(s.context)),std::memory_order_release);s.beats.fetch_add(1,std::memory_order_release);s.api->pause_ms(s.context,10);}
}
extern "C" int32_t ap01_app_start(const Ap01PlatformApi *api,void *context,void **out){
    if(!api||api->abi_version!=3||api->struct_bytes<sizeof(*api)||!out)return AP01_APP_INVALID;
    void *memory=api->allocate(context,sizeof(Peer));if(!memory)return AP01_APP_FAILED;
    auto *s=new(memory) Peer(api,context);*out=s;
    if(attach(*s)||api->task_start(context,"peer",worker,2048,s))return AP01_APP_FAILED;
    return AP01_APP_OK;
}
extern "C" int32_t ap01_app_event(void *p,uint32_t kind,const void *,uint32_t){
    if(!p)return AP01_APP_INVALID;
    return kind==3?attach(*(Peer *)p):AP01_APP_OK;
}
extern "C" int32_t ap01_app_health(void *p){
    if(!p)return AP01_APP_FAILED;
    auto &s=*(Peer *)p;
    bool ran=s.beats.load(std::memory_order_acquire)!=0;
    uint32_t last=s.lastBeat.load(std::memory_order_acquire),now=uint32_t(s.api->now_ms(s.context));
    if(ran&&uint32_t(now-last)>5000)return AP01_APP_FAILED;
    return s.attached&&s.ticks&&s.beats.load(std::memory_order_acquire)?AP01_APP_OK:AP01_APP_PENDING;
}
