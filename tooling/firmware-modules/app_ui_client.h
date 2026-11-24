#pragma once
#include "app_runtime.h"
// Source adapter for the existing renderer/host integration. The referenced
// host/window/registry slot are owned by the resident platform.
#define ap01_lvgl (*ap01RuntimeApi()->ui.lvgl)
#define ap01_screens (*ap01RuntimeApi()->ui.screens)
#define ap01_host_find ap01_screens.find_screen
#define ap01_host_enter_ready ap01_screens.enter_ready
#define ap01_host_current ap01RuntimeApi()->ui.current
#define ap01_host_retire ap01RuntimeApi()->ui.retire
#define ap01_host_poll ap01RuntimeApi()->ui.poll
#define ap01_host_set_blocked ap01RuntimeApi()->ui.blocked
#define ap01_host_cancel ap01RuntimeApi()->ui.cancel
#define ap01_host_button ap01RuntimeApi()->ui.button
#define ap01_host_rotate ap01RuntimeApi()->ui.rotate
#define ap01_host_short ap01RuntimeApi()->ui.short_press
#define ap01_window_active ap01RuntimeApi()->ui.active
#define ap01_window_visible ap01RuntimeApi()->ui.visible
#define ap01_window_awake ap01RuntimeApi()->ui.awake
#define ap01_window_idle ap01RuntimeApi()->ui.idle
#define ap01_window_overlay ap01RuntimeApi()->ui.overlay
#define ap01_window_activity ap01RuntimeApi()->ui.activity
#define ap01_window_wake ap01RuntimeApi()->ui.wake
#define ap01_event_code ap01RuntimeApi()->ui.event_code
#define ap01_event_key ap01RuntimeApi()->ui.event_key
#define ap01_event_context ap01RuntimeApi()->ui.event_context
#define ap01_event_target ap01RuntimeApi()->ui.event_target
