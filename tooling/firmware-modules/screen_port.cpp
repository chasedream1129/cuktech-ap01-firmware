#include "native_rom_addresses.h"
#include "screen_port.h"
#include "boot_trace.h"
#include "native_device_code_font.h"
#include "update_progress.h"
#include <new>
#include <stdio.h>
#include <string.h>
#ifndef ROM
#define ROM(address,type) ((type)(uintptr_t)(address))
#endif
#ifdef __riscv
static_assert(sizeof(ap01_page_tag)==20&&sizeof(ap01_image)==24,"0041 RV32 ABI");

/* Power1's stock DELETE callback passes its optional, uncreated timer to
   lv_timer_delete. The builder redirects that entry here; non-NULL calls
   replay its exact 8-byte prologue and continue at the untouched ROM tail. */
extern "C" __attribute__((naked,used)) void ap01TimerDelete(void *) {
    __asm__ volatile(
        "beqz a0, 1f\n"
        "addi sp, sp, -16\n"
        "sw ra, 12(sp)\n"
        "sw s0, 8(sp)\n"
        "sw s1, 4(sp)\n"
        "li t0, " AP01_ROM_STRING(0xa008ae60) "\n"
        "jr t0\n"
        "1: ret\n");
}
#endif

static void *create(void *parent) {
    /* lv_obj_create asserts on allocation failure. Use its two verified leaves. */
    void *obj=ROM(AP01_ROM_ADDR(0xa00d76ae),void *(*)(const void *,void *))((const void *)AP01_ROM_ADDR(0xa0263ef4),parent);
    if(obj)ROM(AP01_ROM_ADDR(0xa00d9110),void (*)(void *))(obj);
    return obj;
}
/* Public lv_obj_delete: DELETE event, children, unlink and free. a00d7806
   only walks class destructors and leaves the object in its parent's list. */
static void destroy(void *obj) {if(obj)ROM(AP01_ROM_ADDR(0xa00ded6c),void (*)(void *))(obj);}
static void size(void *obj,int w,int h) {ROM(AP01_ROM_ADDR(0xa00d8e96),void (*)(void *,int,int))(obj,w,h);}
static void align(void *obj,unsigned a,int x,int y) {ROM(AP01_ROM_ADDR(0xa00d92ec),void (*)(void *,unsigned,int,int))(obj,a,x,y);}
static void hide(void *obj,int hidden) {
    if(!obj)return;
    if(hidden)ROM(AP01_ROM_ADDR(0xa00d8f7c),void (*)(void *,uint32_t))(obj,1);
    else ROM(AP01_ROM_ADDR(0xa00d9044),void (*)(void *,uint32_t))(obj,1);
}
static void style(void *obj) {
    ROM(AP01_ROM_ADDR(0xa00d9044),void (*)(void *,uint32_t))(obj,0x400|4|0x10);
    ROM(AP01_ROM_ADDR(0xa00dfb70),void (*)(void *,uint32_t,unsigned))(obj,0,0);
    ROM(AP01_ROM_ADDR(0xa019d5b8),void (*)(void *,int))(obj,0);
    ROM(AP01_ROM_ADDR(0xa00dfbca),void (*)(void *,int,unsigned))(obj,0,0);
    ROM(AP01_ROM_ADDR(0xa00a5c0c),void (*)(void *,int,unsigned))(obj,0,0);
    size(obj,320,240);
}
static void draw(void *obj,void (*cb)(void *),void *ctx) {ROM(AP01_ROM_ADDR(0xa01ad654),void (*)(void *,void (*)(void *),unsigned,void *))(obj,cb,0x1e,ctx);}
static void text(void *obj,const char *value){ROM(AP01_ROM_ADDR(0xa0091b3a),void (*)(void *,const char *))(obj,value);}
static void background(void *obj,uint32_t color){ROM(AP01_ROM_ADDR(0xa00dfb70),void (*)(void *,uint32_t,unsigned))(obj,color,0);}
static void text_color(void *obj,uint32_t color){ROM(AP01_ROM_ADDR(0xa019d0e6),void (*)(void *,uint32_t))(obj,color);}
static void text_font(void *obj,const void *font){ROM(AP01_ROM_ADDR(0xa019d0ae),void (*)(void *,const void *))(obj,font);}
static void *label(void *parent,const char *text,int x,int y) {
    void *obj=ROM(AP01_ROM_ADDR(0xa009090e),void *(*)(void *))(parent);if(!obj)return nullptr;
    ROM(AP01_ROM_ADDR(0xa0091b3a),void (*)(void *,const char *))(obj,text);
    ROM(AP01_ROM_ADDR(0xa019d0ae),void (*)(void *,const void *))(obj,(const void *)AP01_ROM_ADDR(0xa02549f4));
    ROM(AP01_ROM_ADDR(0xa019d0ca),void (*)(void *,unsigned))(obj,0);
    ROM(AP01_ROM_ADDR(0xa019d0e6),void (*)(void *,uint32_t))(obj,0xffffff);
    align(obj,1,x,y);return obj;
}
static void image_event(void *event) {
    auto *s=(ap01_surface *)ap01_event_context(event);if(!s)return;
    unsigned code=ap01_event_code(event);
    if(code==0x29) {
        ROM(AP01_ROM_ADDR(0xa00890e8),void (*)(const void *))(&s->descriptor);
        delete[] s->bytes;s->bytes=nullptr;s->image=nullptr;s->descriptor={};s->generation=0;
    } else if(code==0x1e&&s->drawn) {
        ap01BootEvent(Ap01BootEvent::Draw,int32_t(s->generation));
        /* A draw notification is borrowed for this synchronous callback only. */
        uint32_t notification[5];memcpy(notification,event,sizeof(notification));
        notification[3]=(uint32_t)(uintptr_t)s->draw_context;s->drawn(notification);
    }
}
static void retire(ap01_surface *s) {
    if(!s)return;
    if(s->image){ROM(AP01_ROM_ADDR(0xa00890e8),void (*)(const void *))(&s->descriptor);destroy(s->image);}
    delete[] s->bytes;memset(s,0,sizeof(*s));
}
static int present(ap01_surface *s,void *parent,const uint8_t *pixels,const uint16_t *palette,
                   uint32_t generation,void (*cb)(void *),void *ctx) {
    auto failure=[](int reason){ap01BootEvent(Ap01BootEvent::Present,reason);return 0;};
    if(!s||!parent||!pixels||!palette)return failure(-1);
    uintptr_t cache=*(volatile uint32_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc9698);
    if(!cache||*(uint32_t *)(cache+8)<1280)return failure(-2);
    auto *candidate=new(std::nothrow) uint8_t[38464];if(!candidate)return failure(-3);
    for(unsigned i=0;i<16;++i) {
        unsigned c=palette[i],r=(c>>11)&31,g=(c>>5)&63,b=c&31;
        uint32_t argb=0xff000000|(((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|(b<<3)|(b>>2);
        memcpy(candidate+4*i,&argb,4);
    }
    memcpy(candidate+64,pixels,38400);
    if(!s->image){s->image=ROM(AP01_ROM_ADDR(0xa00ed0a8),void *(*)(void *))(parent);if(!s->image){delete[] candidate;return failure(-4);}
        s->drawn=cb;s->draw_context=ctx;
        ROM(AP01_ROM_ADDR(0xa01ad654),void (*)(void *,void (*)(void *),unsigned,void *))(s->image,image_event,0,s);}
    ROM(AP01_ROM_ADDR(0xa00890e8),void (*)(const void *))(&s->descriptor);
    ap01_image old=s->descriptor;
    s->descriptor={{0x19,0x09,0,320,240,160,0},38464,candidate,nullptr};
    ROM(AP01_ROM_ADDR(0xa00ed560),void (*)(void *,const ap01_image *))(s->image,&s->descriptor);
    if(*(const void **)((uint8_t *)s->image+0x2c)!=&s->descriptor||
       *(uint32_t *)((uint8_t *)s->image+0x3c)!=320||*(uint32_t *)((uint8_t *)s->image+0x40)!=240) {
        s->descriptor=old;
        ROM(AP01_ROM_ADDR(0xa00890e8),void (*)(const void *))(&s->descriptor);
        if(old.data)ROM(AP01_ROM_ADDR(0xa00ed560),void (*)(void *,const ap01_image *))(s->image,&s->descriptor);
        else {destroy(s->image);s->image=nullptr;}
        delete[] candidate;return failure(-5);
    }
    delete[] s->bytes;s->bytes=candidate;s->generation=generation;
    ap01BootEvent(Ap01BootEvent::Present,1);return 1;
}
extern "C" const ap01_lvgl_api ap01_lvgl={create,destroy,size,align,hide,label,present,retire,draw,text,background,text_color,text_font};
extern "C" unsigned ap01_event_code(void *e){return *(uint32_t *)((uint8_t *)e+8)&0xffff7fff;}
extern "C" unsigned ap01_event_key(void *e){return ROM(AP01_ROM_ADDR(0xa00d8af6),unsigned (*)(void *))(e);}
extern "C" void *ap01_event_context(void *e){void *context;memcpy(&context,(uint8_t *)e+12,sizeof(context));return context;}
extern "C" void *ap01_event_target(void *e){return *(void **)e;}
extern "C" unsigned ap01_window_active(ap01_window *w){return ROM(AP01_ROM_ADDR(0xa00b2ff4),unsigned (*)(void *))(w->win);}
extern "C" int ap01_window_visible(ap01_window *w){return w->win&&!*(volatile uint8_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc4053)&&
    *(volatile uint32_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc95bc)==*(uint32_t *)((uint8_t *)w->win+0x30)&&!*((uint8_t *)w->win+0x4d);}
extern "C" int ap01_window_awake(ap01_window *w){return ap01_window_visible(w)&&*(volatile uint8_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc4039)==1;}
extern "C" int ap01_window_idle(ap01_window *w){return w->win&&*((uint8_t *)w->win+0x4c);}
extern "C" void ap01_window_activity(void){*(volatile uint8_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc403a)=1;}
extern "C" void ap01_window_wake(void){ROM(AP01_ROM_ADDR(0xa00a769a),int (*)())();ap01_window_activity();}
extern "C" void *ap01_window_child(ap01_window *w,unsigned index){return ROM(AP01_ROM_ADDR(0xa00dcee4),void *(*)(void *,int))(w->win,index);}
static unsigned active(void *p){return ap01_window_active((ap01_window *)p);}
static int idle(void *p){return ap01_window_idle((ap01_window *)p);}
static int available(void *p){return ap01_window_awake((ap01_window *)p);}
static void slide(void *p,unsigned child,unsigned direction){auto *w=(ap01_window *)p;
    if(ap01BootTracing(w->services))ap01BootEvent(Ap01BootEvent::HostSlide,(active(p)&255)|((child&255)<<8)|(direction<<16));
    ROM(AP01_ROM_ADDR(0xa00b3106),void (*)(void *,int,int))(w->win,child,direction);}
static void edge(void *p,unsigned source,unsigned target) {
    auto *w=(ap01_window *)p;
    if(source==7){void *pet=ap01_window_child(w,7);auto *state=*(void **)(*(uintptr_t *)((uint8_t *)pet+0x10)+4);
        auto *gif=*(uint8_t **)state;ROM(AP01_ROM_ADDR(0xa008bd16),void (*)(void *))(*(void **)(gif+0x60));}
    if(target==6) {
        /* Same argument extraction as the stock Pet -> Settings edge. */
        uint32_t fields[2]={};ROM(AP01_ROM_ADDR(0xa00a68a8),void (*)(void *))(fields);
        unsigned format=ROM(AP01_ROM_ADDR(0xa00a5c94),unsigned (*)())();
        auto *page=(uint8_t *)ap01_window_child(w,6);
        auto *state=*(uint8_t **)(*(uintptr_t *)(page+0x10)+4);
        ROM(AP01_ROM_ADDR(0xa01a516c),void (*)(void *,unsigned,unsigned,unsigned,unsigned))
            (*(void **)(state+4),format,fields[0]&255,(fields[0]>>8)&255,fields[0]>>24);
    }
}
extern "C" ap01_screen_port ap01_window_port(ap01_window *w){return {w,active,idle,available,slide,edge};}
extern "C" int ap01_window_mount(ap01_window *w,ap01_screen_slot *slots,ap01_page *pages,unsigned count) {
    auto result=[](int outcome){ap01BootEvent(Ap01BootEvent::Mount,outcome);return outcome>0?1:0;};
    if(!w||!w->win||!slots||!pages||!count)return result(-1);
    unsigned before=ROM(AP01_ROM_ADDR(0xa00dd144),unsigned (*)(void *))(w->win),made=0;
    if(before<AP01_STOCK_SCREEN_COUNT)return result(-2);
    void *stock[AP01_STOCK_SCREEN_COUNT];
    for(unsigned i=0;i<AP01_STOCK_SCREEN_COUNT;++i)stock[i]=ap01_window_child(w,i);
    for(;made<count;++made) {
        void *obj=create(w->win);if(!obj)break;
        slots[made].root=obj;slots[made].child=before+made;
        pages[made].tag.kind=0x80+before-AP01_STOCK_SCREEN_COUNT+made;pages[made].tag.state=&pages[made];
        *(void **)((uint8_t *)obj+0x10)=&pages[made].tag;
        style(obj);ROM(AP01_ROM_ADDR(0xa00d8c12),void (*)(void *,int))(obj,320);
    }
    bool intact=made==count&&ROM(AP01_ROM_ADDR(0xa00dd144),unsigned (*)(void *))(w->win)==before+count;
    for(unsigned i=0;i<AP01_STOCK_SCREEN_COUNT;++i)if(ap01_window_child(w,i)!=stock[i])intact=false;
    if(intact)return result(int(count));
    while(made){--made;destroy(slots[made].root);slots[made].root=nullptr;}
    return result(-3);
}
extern "C" void *ap01_window_overlay(ap01_window *w) {
    void *obj=create(ap01_window_child(w,ap01_window_active(w)));if(!obj)return nullptr;
    style(obj);ROM(AP01_ROM_ADDR(0xa00d8f7c),void (*)(void *,uint32_t))(obj,(1u<<17)|(1u<<18));align(obj,1,0,0);hide(obj,1);return obj;
}
extern "C" void ap01_window_unmount(ap01_screen_slot *slots,ap01_page *pages,unsigned count) {
    while(count){--count;retire(&pages[count].surface);destroy(slots[count].root);slots[count].root=nullptr;}
}

namespace {
struct UpdateView {
    Ap01UpdateProgress *progress=nullptr;
    Ap01UpdatePhase displayPhase=Ap01UpdatePhase::Idle;
    void *root=nullptr,*title=nullptr,*phase=nullptr,*name=nullptr,*detail=nullptr;
    void *track=nullptr,*fill=nullptr,*page=nullptr;
    uint32_t revision=0,focus=0;
    bool visible=false,covered=false;
    bool consumedDown=false,consumedConfirm=false,awaitingConfirm=false;
    char shownName[256]={},shownDetail[64]={};
};

constexpr unsigned updateWidth=272;
constexpr unsigned fileHeight=66; // Three 20px lines, with room for native line spacing.
constexpr uint32_t accent=0x89d8f3;

const char *updatePhase(Ap01UpdatePhase phase,bool uninstall) {
    if(uninstall)switch(phase){
    case Ap01UpdatePhase::Ready:return "准备卸载";
    case Ap01UpdatePhase::Installing:return "正在卸载";
    case Ap01UpdatePhase::Trial:return "确认卸载结果";
    case Ap01UpdatePhase::Succeeded:return "卸载成功";
    case Ap01UpdatePhase::Failed:return "卸载失败";
    case Ap01UpdatePhase::RolledBack:return "已恢复原应用";
    default:break;
    }
    switch(phase) {
    case Ap01UpdatePhase::Uploading:return "正在上传";
    case Ap01UpdatePhase::Verifying:return "正在校验";
    case Ap01UpdatePhase::Installing:return "正在安装";
    case Ap01UpdatePhase::Ready:return "已就绪";
    case Ap01UpdatePhase::Rebooting:return "准备重启";
    case Ap01UpdatePhase::Trial:return "启动确认";
    case Ap01UpdatePhase::Succeeded:return "更新成功";
    case Ap01UpdatePhase::Failed:return "更新失败";
    case Ap01UpdatePhase::RollingBack:return "正在恢复";
    case Ap01UpdatePhase::RolledBack:return "已回滚";
    case Ap01UpdatePhase::Unknown:return "结果待确认";
    case Ap01UpdatePhase::Cancelled:return "已取消";
    case Ap01UpdatePhase::Idle:return "";
    }
    return "";
}

void updateViewDelete(void *e) {
    auto *view=(UpdateView *)ap01_event_context(e);
    if(view&&ap01_event_target(e)==view->root) {
        view->root=nullptr;view->page=nullptr;
        if(view->visible)view->revision=0; // Rebuild on a recreated display.
    }
}

void *updateLabel(void *root,const char *value,int y,uint32_t color) {
    // set_text can synchronously measure glyphs. The stock label face has a
    // self-referencing fallback in 0055 and lacks the Chinese update strings.
    void *obj=label(root,"",24,y);
    if(obj){
        text_font(obj,ap01UpdateProgressFont());text_color(obj,color);
        if(*value)text(obj,value);
    }
    return obj;
}

void updateBox(void *obj,uint32_t color) {
    style(obj);
    // Keep encoder events with the stock window behind this display layer.
    ROM(AP01_ROM_ADDR(0xa00d9044),void (*)(void *,uint32_t))(obj,1u<<1);
    ROM(AP01_ROM_ADDR(0xa019cd76),void (*)(void *,unsigned))(obj,255);
    background(obj,color);
}

bool mountUpdateView(UpdateView &view,void *page) {
    if(!page)return false;
    // A child of the ordinary page follows its native slide, including reversal.
    void *root=create(page);if(!root)return false;
    updateBox(root,0x141c22);align(root,1,0,0);hide(root,1);
    view.title=updateLabel(root,"",20,accent);
    view.phase=updateLabel(root,"",57,0xffffff);
    view.name=updateLabel(root,"",93,0xd7e4eb);
    view.detail=updateLabel(root,"",164,0xffffff);
    void *hint=updateLabel(root,"旋钮退出",211,0x9db2bf);
    view.track=create(root);view.fill=view.track?create(view.track):nullptr;
    if(!view.title||!view.phase||!view.name||!view.detail||!hint||!view.track||!view.fill){
        destroy(root);return false;
    }
    // 0055 lv_label_t: 0x5c low nibble is long_mode and bit 6 is expand.
    // Set DOT on a fresh, empty label before the native set_text owns its text.
    auto &labelFlags=*((uint8_t *)view.name+0x5c);
    labelFlags=(labelFlags&~0x4fu)|1u;
    size(view.name,updateWidth,fileHeight);
    updateBox(view.track,0x344650);size(view.track,updateWidth,6);align(view.track,1,24,192);
    updateBox(view.fill,accent);size(view.fill,1,6);align(view.fill,1,0,0);
    draw(root,[](void *e){
        auto *v=(UpdateView *)ap01_event_context(e);
        if(v&&v->visible)v->progress->drawn.store(v->displayPhase,std::memory_order_relaxed);
    },&view);
    view.root=root;view.page=page;
    ROM(AP01_ROM_ADDR(0xa01ad654),void (*)(void *,void (*)(void *),unsigned,void *))
        (root,updateViewDelete,0x29,&view);
    return true;
}

void showUpdate(UpdateView &view,const Ap01UpdateSnapshot &snapshot,bool rebuild) {
    auto phase=snapshot.phase;
    view.displayPhase=phase;
    bool uninstall=snapshot.kind==Ap01UpdateKind::Uninstall;
    bool app=snapshot.kind!=Ap01UpdateKind::Rom;
    bool focus=snapshot.focus!=view.focus;
    if(focus||rebuild) {
        text(view.title,uninstall?"应用卸载":app?"应用更新":"固件更新");
        text(view.phase,updatePhase(phase,uninstall));
        uint32_t color=phase==Ap01UpdatePhase::Succeeded?0x8de5b3:
            phase==Ap01UpdatePhase::Failed?0xffa38f:0xffffff;
        text_color(view.phase,color);
    }
    const char *name=snapshot.name[0]?snapshot.name:app?"应用集合":"ROM 固件包";
    if(rebuild||strcmp(view.shownName,name)) {
        text(view.name,name);
        strcpy(view.shownName,name);
    }

    char description[sizeof(view.shownDetail)]={};
    bool transferring=phase==Ap01UpdatePhase::Uploading&&snapshot.total;
    if(transferring) {
        unsigned percent=snapshot.received>=snapshot.total?100:
            uint64_t(snapshot.received)*100/snapshot.total;
        if(app&&snapshot.packageCount)
            snprintf(description,sizeof(description),"%u%%    %u/%u",percent,
                     unsigned(snapshot.packageOrdinal),unsigned(snapshot.packageCount));
        else snprintf(description,sizeof(description),"%u%%",percent);
        if(percent)size(view.fill,int(updateWidth*percent/100),6);
        hide(view.fill,!percent);
    } else if(snapshot.error[0]) {
        snprintf(description,sizeof(description),"错误 %s",snapshot.error);
    } else if(uninstall) {
        if(snapshot.packageCount>1)snprintf(description,sizeof(description),"共 %u 个应用",unsigned(snapshot.packageCount));
    } else if(app&&snapshot.packageCount) {
        snprintf(description,sizeof(description),"共 %u 个包",unsigned(snapshot.packageCount));
    }
    hide(view.track,!transferring);
    if(rebuild||strcmp(view.shownDetail,description)) {
        text(view.detail,description);
        strcpy(view.shownDetail,description);
    }
    if(focus||rebuild) {
        ROM(AP01_ROM_ADDR(0xa00de128),void (*)(void *,int))(view.root,-1);
        hide(view.root,0);
        view.visible=true;
        view.covered=false;
        if(focus)ap01_window_wake();
    }
    view.focus=snapshot.focus;
}

void pollUpdate(ap01_window &w,bool available,bool idle) {
    auto *progress=(Ap01UpdateProgress *)w.update_progress;
    if(!progress)return;
    auto *view=(UpdateView *)w.update_view;
    if(!available) {
        if(view&&view->visible&&!view->covered){hide(view->root,1);view->covered=true;}
        return;
    }
    // A slide can reverse before settling. Retire this notice only once
    // the browser is idle on another page, even if progress has not changed.
    if(view&&view->visible&&view->page&&w.win&&idle) {
        void *active=ap01_window_child(&w,ap01_window_active(&w));
        if(active&&active!=view->page) {
            ap01BootEvent(Ap01BootEvent::Notice,(ap01_window_active(&w)&255)|(unsigned(view->displayPhase)<<8)|(2u<<16));
            hide(view->root,1);
            view->visible=false;
            view->covered=false;
        }
    }
    uint32_t revision=view?view->revision:0;
    Ap01UpdateSnapshot snapshot;
    if(!progress->read(snapshot,revision)) {
        if(view&&view->visible&&view->covered&&idle){hide(view->root,0);view->covered=false;}
        return;
    }
    if(snapshot.phase==Ap01UpdatePhase::Idle) {
        if(view){hide(view->root,1);view->visible=false;view->revision=revision;}
        return;
    }
    if(!idle&&(!view||view->focus!=snapshot.focus||!view->root))return;
    if(!view) {
        view=new(std::nothrow) UpdateView;
        if(!view)return;
        view->progress=progress;
        w.update_view=view;
    }
    if(!view->visible&&view->focus==snapshot.focus) {
        view->revision=revision;
        return;
    }
    void *page=view->page;
    if(!view->root||view->focus!=snapshot.focus) {
        if(!w.win)return;
        page=ap01_window_child(&w,ap01_window_active(&w));
        if(!page)return;
        if(view->root&&page!=view->page)destroy(view->root);
    }
    bool rebuild=!view->root;
    if(rebuild&&!mountUpdateView(*view,page))return;
    if(rebuild||snapshot.focus!=view->focus)
        ap01BootEvent(Ap01BootEvent::Notice,(ap01_window_active(&w)&255)|(unsigned(snapshot.phase)<<8)|(1u<<16));
    showUpdate(*view,snapshot,rebuild);
    if(view->visible&&view->covered&&idle){hide(view->root,0);view->covered=false;}
    view->revision=revision;
}

bool consumeUpdateButton(ap01_window &w,void *e) {
    auto *view=(UpdateView *)w.update_view;
    if(!view)return false;
    unsigned code=ap01_event_code(e);
    bool confirm=code==0x11&&ap01_event_key(e)==10;
    if(code==1) {
        // A new physical press always starts a distinct gesture.
        view->consumedDown=view->consumedConfirm=view->awaitingConfirm=false;
    } else if(view->consumedDown) {
        if(confirm)view->consumedConfirm=true;
        if(code==0xb||code==3) { // RELEASED or PRESS_LOST
            view->consumedDown=false;
            view->awaitingConfirm=code==0xb&&!view->consumedConfirm;
        }
        if(confirm||(code>=2&&code<=0xb))return true;
    } else if(view->awaitingConfirm&&code==0x11) {
        view->awaitingConfirm=false;
        if(confirm)return true;
    }
    if((code!=1&&!confirm)||!view->visible||view->covered||!w.win||
       !ap01_window_idle(&w)||ap01_window_child(&w,ap01_window_active(&w))!=view->page)return false;
    ap01BootEvent(Ap01BootEvent::Notice,(ap01_window_active(&w)&255)|(unsigned(view->displayPhase)<<8)|(3u<<16));
    view->consumedDown=code==1;
    hide(view->root,1);
    view->visible=false;
    return true;
}
}

// Read stock state only in the GUI thread, after the retained window is bound.
static void observeDisplay(ap01_window &w) {
    if(!ap01BootTracing(w.services))return;
    unsigned page=w.win?ap01_window_active(&w)&255u:255u;
    unsigned flags=page|(unsigned(ap01_window_visible(&w)!=0)<<8)|
        (unsigned(ap01_window_awake(&w)!=0)<<9)|(unsigned(ap01_window_idle(&w)!=0)<<10)|
        (unsigned(w.win!=nullptr)<<11);
    ap01BootEvent(Ap01BootEvent::UiState,flags);
    auto *overlay=static_cast<UpdateView *>(w.update_view);
    bool onPage=overlay&&overlay->root&&w.win&&
        overlay->page==ap01_window_child(&w,ap01_window_active(&w));
    unsigned state=overlay?(unsigned(overlay->displayPhase)|(unsigned(overlay->visible&&onPage)<<8)|
                            (unsigned(overlay->covered)<<9)):0;
    ap01BootEvent(Ap01BootEvent::Overlay,state);
#ifdef __riscv
    // 0055 lv_screen_saver_close_init reads saver/off from config+2/+3.
    auto *config=reinterpret_cast<volatile const uint8_t *>(0x62fca74c);
    auto *awake=reinterpret_cast<volatile const uint8_t *>(AP01_ROM_ADDR(0x62fc4039));
    // backlight_set_duty_cycle (0055 0xa01b876c/87ba) caches its accepted
    // input before the PWM get/set ioctls. This value is not a hardware readback.
    auto *driver=reinterpret_cast<volatile const uint8_t *>(0x62fcaa80);
    int32_t driverFd=*reinterpret_cast<volatile const int32_t *>(driver+8);
    unsigned brightness=config[4]|(unsigned(driver[13])<<8)|(unsigned(driverFd>=0)<<16);
    ap01BootEvent(Ap01BootEvent::Brightness,brightness);
    ap01BootEvent(Ap01BootEvent::PanelState,*awake|(unsigned(config[3])<<8)|(unsigned(config[2])<<16));
#endif
}

static void timer(void *t){
    ap01_window *w;memcpy(&w,(uint8_t *)t+12,sizeof(w));
    if(w&&w->poll){
        ++w->dispatch_depth;
        w->poll(w->context);
        if(w->update_progress)pollUpdate(*w,ap01_window_visible(w),ap01_window_idle(w));
        observeDisplay(*w);
        --w->dispatch_depth;
    }
}
static void event(void *e){
    auto *w=(ap01_window *)ap01_event_context(e);if(!w)return;
    if(ap01_event_code(e)==0x1e&&w->win&&ap01_event_target(e)==w->win&&ap01BootTracing(w->services))
        ap01BootEvent(Ap01BootEvent::ThemeDraw,int32_t(ap01_window_active(w)));
    if(w->win&&ap01_event_code(e)==0x11&&ap01BootTracing(w->services)){
        unsigned key=ap01_event_key(e);
        if(key==0x13||key==0x14||key==10)
            ap01BootEvent(Ap01BootEvent::Knob,(ap01_window_active(w)&255)|(key<<8));
    }
    bool deleting=ap01_event_code(e)==0x29&&ap01_event_target(e)==w->event_root;
    ++w->dispatch_depth;
    if(!consumeUpdateButton(*w,e)&&w->event)w->event(w->context,e);
    if(deleting){w->event_root=nullptr;w->win=nullptr;}
    --w->dispatch_depth;
}
extern "C" void *ap01_window_find(void (*poll)(void *)) {
    /* Verified 0041 lv_ll: node size, head, tail; next follows node+size+4.
       Only inspect our timer callback before interpreting its user_data. */
    auto *list=(uintptr_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc95f0);
    if(list[0]!=24)return nullptr;
    for(auto *t=(uint8_t *)list[1];t;t=*(uint8_t **)(t+28)) {
        if(*(void (**)(void *))(t+8)!=timer)continue;
        auto *w=*(ap01_window **)(t+12);
        if(w&&w->timer==t&&w->poll==poll)return w->context;
    }
    return nullptr;
}
extern "C" void *ap01_window_services(void) {
    /* Verified 0041 lv_ll: node size, head, tail; next follows node+size+4.
       Only inspect our timer callback before interpreting its user_data. */
    auto *list=(uintptr_t *)(uintptr_t)AP01_ROM_ADDR(0x62fc95f0);
    if(list[0]!=24)return nullptr;
    for(auto *t=(uint8_t *)list[1];t;t=*(uint8_t **)(t+28)) {
        if(*(void (**)(void *))(t+8)!=timer)continue;
        auto *w=*(ap01_window **)(t+12);
        if(w&&w->timer==t&&w->services)return w->services;
    }
    return nullptr;
}
extern "C" int ap01_window_bind(ap01_window *w) {
    if(!w||!w->win||!w->event||!w->poll)return 0;
    if(w->dispatch_depth)return 0;
    if(w->event_root)return w->event_root==w->win;
    if(!w->timer)w->timer=ROM(AP01_ROM_ADDR(0xa008bc64),void *(*)(void (*)(void *),unsigned,void *))(timer,50,w);
    if(!w->timer)return 0;
    w->event_root=w->win;
    ROM(AP01_ROM_ADDR(0xa01ad654),void (*)(void *,void (*)(void *),unsigned,void *))(w->win,event,0,w);return 1;
}
static unsigned stock_bindings(void *win,int remove) {
    /* Stock registration deduplicates by callback and never refreshes its
       context. Remove only the four subscriptions owned by this window. */
    static const uintptr_t bindings[][2]={
        {AP01_ROM_ADDR(0x62fcb554),AP01_ROM_ADDR(0xa00ad07e)},{AP01_ROM_ADDR(0x62fcb530),AP01_ROM_ADDR(0xa00adabc)},
        {AP01_ROM_ADDR(0x62fcb548),AP01_ROM_ADDR(0xa00ac93c)},{AP01_ROM_ADDR(0x62fcb4ec),AP01_ROM_ADDR(0xa00abfe6)}};
    unsigned count=0;
    for(auto &binding:bindings) {
        auto *list=(uintptr_t *)binding[0];if(list[0]!=8)continue;
        for(auto *node=(uintptr_t *)list[1];node;) {
            auto *next=*(uintptr_t **)((uint8_t *)node+12);
            if(node[0]==binding[1]&&(void *)node[1]==win) {
                ++count;
                if(remove) {
                    ROM(AP01_ROM_ADDR(0xa0089d02),void (*)(void *,void *))(list,node);
                    ROM(AP01_ROM_ADDR(0xa008ab8a),void (*)(void *))(node);
                }
            }
            node=next;
        }
    }
    return count;
}
extern "C" unsigned ap01_window_binding_count(void *win){return stock_bindings(win,0);}
extern "C" void ap01_window_detach(ap01_window *w){
    if(w->win&&(*(uint16_t *)((uint8_t *)w->win+0x2a)&0x1000))stock_bindings(w->win,1);
    w->win=nullptr;
}
extern "C" int ap01_window_unbind(ap01_window *w){
    if(!w||w->event_root||w->dispatch_depth)return 0;
    if(w->timer)ROM(AP01_ROM_ADDR(0xa008ae58),void (*)(void *))(w->timer);
    if(auto *view=(UpdateView *)w->update_view){destroy(view->root);delete view;w->update_view=nullptr;}
    w->timer=nullptr;w->win=nullptr;return 1;
}
