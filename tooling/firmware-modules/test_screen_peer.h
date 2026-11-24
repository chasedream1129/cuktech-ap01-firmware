#pragma once
/* Opt-in offline fixture; not linked into ordinary application candidates. */
#include "screen_port.h"
struct ap01_test_peer {
    ap01_screen_slot slots[2]{};
    ap01_page pages[2]{};
    ap01_screen_app *app=nullptr;
    unsigned polls=0,draws=0,inputs=0,escapes=0,drawEvents=0,matchedEvents=0;
};
int ap01_test_peer_mount(ap01_test_peer *,ap01_screen_app *,ap01_window *);
int ap01_test_peer_replace(ap01_test_peer *,unsigned count,int reverse);
int ap01_test_peer_hidden(ap01_test_peer *);
unsigned ap01_test_peer_diagnostic(ap01_test_peer *,unsigned);
