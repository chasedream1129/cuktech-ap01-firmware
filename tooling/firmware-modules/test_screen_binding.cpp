#include "native_rom_addresses.h"
// Production window dispatch with fake native registrations. No ROM execution.
#include <cassert>
#include <cstring>
#include <cstdio>
#include <type_traits>
#include <vector>
#include "screen_port.h"
static unsigned registrations, deletions, polls, events;
static bool failTimer;
static void (*nativeEvent)(void *);
static void (*nativeTimer)(void *);
static unsigned wakes,raises,drawnNames;
static uint8_t displayActivity;
#undef AP01_ROM_ADDRESS_0x62fc403a
#define AP01_ROM_ADDRESS_0x62fc403a ((uintptr_t)&displayActivity)

struct Widget {
    uint8_t data[0x70]{};
    Widget *parent=nullptr;
    std::vector<Widget *> children;
    void (*onDelete)(void *)=nullptr;
    void *deleteContext=nullptr;
    void (*onDraw)(void *)=nullptr;
    void *drawContext=nullptr;
    int width=0,height=0,x=0,y=0;
    bool hidden=false;
    const void *font=nullptr;
    char text[256]={};
};
static Widget display,otherPage,browser;
static unsigned activePage,key;
static unsigned currentPage(void *window){assert(window==&browser);return activePage;}
static void *pageChild(void *window,int index){
    assert(window==&browser&&(index==0||index==1));return index?&otherPage:&display;
}
static unsigned eventKey(void *){return key;}
const void *ap01UpdateProgressFont(){return &display;}
static void *topLayer(void *d){assert(!d);return &display;}
static void *widget(void *parent){
    auto *child=new Widget;child->parent=(Widget *)parent;
    child->parent->children.push_back(child);return child;
}
static void *createWidget(const void *,void *parent){return widget(parent);}
static void deleteWidget(void *obj) {
    auto *child=(Widget *)obj;
    while(!child->children.empty())deleteWidget(child->children.back());
    if(child->onDelete) {
        alignas(void *) unsigned char data[32]={};
        unsigned code=0x29;
        memcpy(data,&obj,sizeof(obj));memcpy(data+8,&code,4);
        memcpy(data+12,&child->deleteContext,sizeof(void *));child->onDelete(data);
    }
    auto &siblings=child->parent->children;
    assert(siblings.back()==child);siblings.pop_back();
    delete child;
}
static void initializeWidget(void *){}
static void sizeWidget(void *obj,int width,int height){auto *w=(Widget *)obj;w->width=width;w->height=height;}
static void alignWidget(void *obj,unsigned align,int x,int y){assert(align==1);auto *w=(Widget *)obj;w->x=x;w->y=y;}
static void setFlags(void *obj,uint32_t flags){if(flags&1)((Widget *)obj)->hidden=true;}
static void clearFlags(void *obj,uint32_t flags){if(flags&1)((Widget *)obj)->hidden=false;}
static void noStyle(void *,int){}
static void noSet(void *,unsigned){}
static void noStyleSelector(void *,int,unsigned){}
static void noBackground(void *,uint32_t,unsigned){}
static void setFont(void *obj,const void *font){((Widget *)obj)->font=font;}
static void noColor(void *,uint32_t){}
static void setText(void *obj,const char *value) {
    auto *w=(Widget *)obj;
    for(const unsigned char *c=(const unsigned char *)value;*c;++c)
        if(*c>=0x80)assert(w->font==ap01UpdateProgressFont());
    assert(strlen(value)<sizeof(w->text));strcpy(w->text,value);
    if((w->data[0x5c]&0xf)==1)++drawnNames;
}
static void moveWidget(void *obj,int index){
    assert(index==-1&&((Widget *)obj)->parent->children.back()==obj);++raises;
}
static int wake(){++wakes;return 0;}
alignas(void *) static unsigned char timerData[32];
static void *makeTimer(void (*cb)(void *),unsigned period,void *ctx) {
    assert(period==50);if(failTimer)return nullptr;
    nativeTimer=cb;memcpy(timerData+12,&ctx,sizeof(ctx));return timerData;
}
static void deleteTimer(void *t){assert(t==timerData);++deletions;}
static void registerEvent(void *obj,void (*cb)(void *),unsigned filter,void *context) {
    if(filter==0x1e){auto *w=(Widget *)obj;w->onDraw=cb;w->drawContext=context;return;}
    if(filter==0x29) {
        auto *w=(Widget *)obj;w->onDelete=cb;w->deleteContext=context;return;
    }
    assert(filter==0);nativeEvent=cb;++registrations;
}
template<class T,class F>static T checked(F fn) {
    if constexpr(std::is_same_v<T,F>)return fn;
    else {assert(!"native signature mismatch");return nullptr;}
}
template<class T>static T rom(uintptr_t address) {
    switch(address) {
    case AP01_ROM_ADDR(0xa00b2ff4):return checked<T>(&currentPage);
    case AP01_ROM_ADDR(0xa00dcee4):return checked<T>(&pageChild);
    case AP01_ROM_ADDR(0xa00d8af6):return checked<T>(&eventKey);
    case AP01_ROM_ADDR(0xa008bc64):return checked<T>(&makeTimer);
    case AP01_ROM_ADDR(0xa008ae58):return checked<T>(&deleteTimer);
    case AP01_ROM_ADDR(0xa01ad654):return checked<T>(&registerEvent);
    case AP01_ROM_ADDR(0xa0080f06):return checked<T>(&topLayer);
    case AP01_ROM_ADDR(0xa00d76ae):return checked<T>(&createWidget);
    case AP01_ROM_ADDR(0xa00d9110):return checked<T>(&initializeWidget);
    case AP01_ROM_ADDR(0xa00ded6c):return checked<T>(&deleteWidget);
    case AP01_ROM_ADDR(0xa00d8e96):return checked<T>(&sizeWidget);
    case AP01_ROM_ADDR(0xa00d92ec):return checked<T>(&alignWidget);
    case AP01_ROM_ADDR(0xa00d8f7c):return checked<T>(&setFlags);
    case AP01_ROM_ADDR(0xa00d9044):return checked<T>(&clearFlags);
    case AP01_ROM_ADDR(0xa00dfb70):return checked<T>(&noBackground);
    case AP01_ROM_ADDR(0xa019d5b8):return checked<T>(&noStyle);
    case AP01_ROM_ADDR(0xa00dfbca):
    case AP01_ROM_ADDR(0xa00a5c0c):return checked<T>(&noStyleSelector);
    case AP01_ROM_ADDR(0xa009090e):return checked<T>(&widget);
    case AP01_ROM_ADDR(0xa0091b3a):return checked<T>(&setText);
    case AP01_ROM_ADDR(0xa019d0ae):return checked<T>(&setFont);
    case AP01_ROM_ADDR(0xa019d0ca):
    case AP01_ROM_ADDR(0xa019cd76):return checked<T>(&noSet);
    case AP01_ROM_ADDR(0xa019d0e6):return checked<T>(&noColor);
    case AP01_ROM_ADDR(0xa00de128):return checked<T>(&moveWidget);
    case AP01_ROM_ADDR(0xa00a769a):return checked<T>(&wake);
    default:assert(!"unexpected native call");return nullptr;
    }
}
#define ROM(a,t) rom<t>(a)
#include "screen_port.cpp"
static void pollCallback(void *p) {
    auto *w=(ap01_window *)p;++polls;
    assert(!ap01_window_unbind(w));assert(!ap01_window_bind(w));
}
static void eventCallback(void *p,void *e) {
    auto *w=(ap01_window *)p;++events;
    assert(!ap01_window_unbind(w));assert(!ap01_window_bind(w));
    // Nested timer callbacks must not clear the outer dispatch guard.
    nativeTimer(timerData);assert(w->dispatch_depth==1);
    if(ap01_event_code(e)==0x29)w->win=nullptr;
    assert(!ap01_window_unbind(w));
}
static void send(void *target,ap01_window &w,unsigned code) {
    alignas(void *) unsigned char data[32]={};
    memcpy(data,&target,sizeof(target));memcpy(data+8,&code,4);
    auto *context=&w;memcpy(data+12,&context,sizeof(context));nativeEvent(data);
}
static void updateProgress() {
    using Kind=Ap01UpdateKind;using Phase=Ap01UpdatePhase;
    Ap01UpdateProgress progress;ap01_window w{};
    w.win=&browser;browser.data[0x4c]=1;
    w.update_progress=&progress;
    progress.publish(Kind::Rom,Phase::Uploading,"rom");
    pollUpdate(w,false,true);
    pollUpdate(w,true,false);
    assert(!w.update_view&&!wakes);
    pollUpdate(w,true,true);
    auto &view=*(UpdateView *)w.update_view;
    auto *name=(Widget *)view.name;
    assert(display.children.size()==1&&view.visible&&wakes==1&&raises==1);
    assert(!strcmp(name->text,"ROM 固件包")&&drawnNames==1);
    auto *root=(Widget *)view.root;
    alignas(void *) unsigned char drawEvent[32]={};
    memcpy(drawEvent+12,&root->drawContext,sizeof(void *));
    assert(progress.drawn.load()==Phase::Idle);
    root->onDraw(drawEvent);
    assert(progress.drawn.load()==Phase::Uploading);
    assert((name->data[0x5c]&0x4f)==1&&name->width==272&&name->height>=3*20&&name->height<4*20);
    assert(((Widget *)view.detail)->y>=name->y+name->height);
    char longName[256]={};
    for(unsigned offset=0;offset<255;offset+=3)memcpy(longName+offset,"件",3);
    progress.publish(Kind::Rom,Phase::Uploading,"rom",longName,1,4);
    pollUpdate(w,true,true);
    assert(!strcmp(name->text,longName)&&wakes==1&&raises==1&&drawnNames==2);
    assert(!strcmp(((Widget *)view.detail)->text,"25%"));
    std::vector<unsigned> forwarded;
    w.context=&forwarded;
    w.event=[](void *p,void *e){((std::vector<unsigned> *)p)->push_back(ap01_event_key(e));};
    key=0x13;send(&browser,w,0x11);
    assert(view.visible&&!root->hidden&&root->parent==&display);
    activePage=1;browser.data[0x4c]=0;
    key=0x14;send(&browser,w,0x11);
    assert((forwarded==std::vector<unsigned>{0x13,0x14}));
    progress.publish(Kind::Rom,Phase::Uploading,"rom",nullptr,2,4);
    pollUpdate(w,true,false);
    assert(root->parent==&display&&!root->hidden&&wakes==1&&raises==1);
    // A cancelled slide returns the same view at its newest progress.
    activePage=0;browser.data[0x4c]=1;pollUpdate(w,true,true);
    assert(view.visible&&!root->hidden&&view.root==root&&!strcmp(((Widget *)view.detail)->text,"50%"));
    key=0x14;send(&browser,w,0x11);
    activePage=1;pollUpdate(w,true,false);
    assert(view.visible&&!root->hidden);
    pollUpdate(w,true,true);
    assert(!view.visible&&root->hidden);
    activePage=0;pollUpdate(w,true,true);
    progress.publish(Kind::Rom,Phase::Uploading,"rom",nullptr,3,4);
    pollUpdate(w,true,true);
    assert(!view.visible&&root->hidden);
    activePage=1; // A new focus after a completed slide belongs to its new page.
    progress.publish(Kind::Rom,Phase::Rebooting,"rom");
    pollUpdate(w,false,true);
    assert(!view.visible&&wakes==1);
    pollUpdate(w,true,true);
    assert(display.children.empty()&&view.page==&otherPage&&view.visible&&wakes==2&&!strcmp(((Widget *)view.phase)->text,"准备重启"));
    pollUpdate(w,false,true);
    assert(((Widget *)view.root)->hidden);
    pollUpdate(w,true,true);
    assert(!((Widget *)view.root)->hidden&&wakes==2);
    progress.publish(Kind::App,Phase::Uploading,"app","a.apx",1,2,1,3);
    pollUpdate(w,true,true);
    progress.publish(Kind::App,Phase::Uploading,"app","b.apx",1,5,2,3);
    pollUpdate(w,true,true);
    assert(wakes==3&&!strcmp(((Widget *)view.name)->text,"b.apx")&&!strcmp(((Widget *)view.detail)->text,"20%    2/3"));
    progress.publish(Kind::App,Phase::Succeeded,"app",nullptr,0,0,0,3);
    pollUpdate(w,true,true);
    assert(wakes==4&&!strcmp(((Widget *)view.phase)->text,"更新成功")&&
        !strcmp(((Widget *)view.detail)->text,"共 3 个包"));
    deleteWidget(view.root);
    pollUpdate(w,true,true);
    assert(view.root&&wakes==4); // Display re-created during the same phase.
    progress.publish(Kind::Uninstall,Phase::Ready,"remove","z_probe 0.1.5",0,0,0,1);
    pollUpdate(w,true,true);
    assert(!strcmp(((Widget *)view.title)->text,"应用卸载")&&!strcmp(((Widget *)view.phase)->text,"准备卸载"));
    progress.publish(Kind::Uninstall,Phase::Succeeded,"remove",nullptr,0,0,0,1);
    pollUpdate(w,true,true);
    assert(!strcmp(((Widget *)view.name)->text,"z_probe 0.1.5")&&!strcmp(((Widget *)view.phase)->text,"卸载成功"));
    assert(!((Widget *)view.detail)->text[0]&&((Widget *)view.track)->hidden);
    // The app/stock dispatcher must see none of the dismissing gesture.
    size_t before=forwarded.size();
    key=10;send(&browser,w,1);
    assert(!view.visible&&((Widget *)view.root)->hidden);
    send(&browser,w,0x11);send(&browser,w,0xb);
    assert(forwarded.size()==before);
    send(&browser,w,1);send(&browser,w,0x11);send(&browser,w,0xb);
    assert(forwarded.size()==before+3);

    progress.publish(Kind::Rom,Phase::Ready,"second");pollUpdate(w,true,true);
    before=forwarded.size();
    send(&browser,w,1);send(&browser,w,0xb);send(&browser,w,0x11);
    assert(!view.visible&&forwarded.size()==before);
    send(&browser,w,1);send(&browser,w,0xb);send(&browser,w,0x11);
    assert(forwarded.size()==before+3);

    progress.publish(Kind::Rom,Phase::Succeeded,"second");pollUpdate(w,true,true);
    before=forwarded.size();
    send(&browser,w,0x11);
    assert(!view.visible&&forwarded.size()==before);
    send(&browser,w,0x11);
    assert(forwarded.size()==before+1);
    assert(ap01_window_unbind(&w)&&display.children.empty()&&otherPage.children.empty());
}
int main() {
    int root,other;ap01_window w{};
    w.win=&root;w.context=&w;w.poll=pollCallback;w.event=eventCallback;
    failTimer=true;assert(!ap01_window_bind(&w));assert(!w.event_root&&!registrations);
    failTimer=false;assert(ap01_window_bind(&w));assert(ap01_window_bind(&w));assert(registrations==1);
    assert(!ap01_window_unbind(&w));assert(!deletions);
    w.win=&other;assert(!ap01_window_bind(&w));w.win=&root;
    send(&root,w,1);assert(w.event_root==&root&&!w.dispatch_depth);
    // Clearing win alone cannot discard the outstanding native subscription.
    w.win=nullptr;assert(!ap01_window_unbind(&w));w.win=&root;
    send(&other,w,0x29);assert(w.event_root==&root);w.win=&root;
    send(&root,w,0x29);assert(!w.event_root&&!w.win&&!w.dispatch_depth);
    // A retained timer is still protected during its own callback.
    nativeTimer(timerData);assert(ap01_window_unbind(&w));assert(deletions==1&&!w.timer);
    w.win=&other;assert(ap01_window_bind(&w));assert(registrations==2);
    send(&other,w,0x29);assert(ap01_window_unbind(&w));assert(deletions==2);
    assert(ap01_window_unbind(&w));assert(deletions==2);
    assert(events==4&&polls==5);
    updateProgress();
    puts("window binding: duplicate/rebind, creation failure, live subscription, nested dispatch and DELETE lifetime passed");
    puts("update view: modal deferral, phase focus, chunk refresh, bidirectional page navigation, press dismissal, three-line DOT filename and cleanup passed");
}
