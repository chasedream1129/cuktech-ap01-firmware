#include "native_power.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

namespace {
void putU16(uint8_t *p, uint16_t v) {
    p[0] = uint8_t(v & 0xffu);
    p[1] = uint8_t((v >> 8) & 0xffu);
}
} // namespace

int main() {
    static_assert(sizeof(Ap01PowerPort) == 20, "host port size");
    static_assert(sizeof(Ap01PowerSnapshot) == 100, "host snapshot size");
    static_assert(sizeof(Ap01DeviceSettings) == 16, "host settings size");

    // 1. Invalid pointer / struct_bytes rejected
    Ap01NativePowerMemory empty{};
    assert(ap01ReadPowerFromMemory(empty, nullptr) == AP01_APP_INVALID);
    Ap01PowerSnapshot snap{};
    assert(ap01ReadPowerFromMemory(empty, &snap) == AP01_APP_INVALID);
    snap.struct_bytes = sizeof(snap) - 4;
    assert(ap01ReadPowerFromMemory(empty, &snap) == AP01_APP_INVALID);

    // 2. Null ROM pointers safely produce zeroed snapshot with flags=0
    snap.struct_bytes = sizeof(snap);
    snap.flags = 0xdeadbeefu;
    assert(ap01ReadPowerFromMemory(empty, &snap) == AP01_APP_OK);
    assert(snap.struct_bytes == sizeof(snap) && snap.flags == 0 && snap.port_count == 0);
    assert(snap.power_mode == AP01_POWER_MODE_AI);

    // 3. Full 4-port telemetry + untruncated 100W cap + AVS remap on C1/C2 only + clamping
    uint8_t runtime[4 * 8]{};
    uint8_t cap[4 * 8]{};
    uint8_t showItems[4 * 424]{};
    uint8_t dummyHdr[8]{};

    // Port 0 (C1): 19540 mV, 4820 mA, PPS 100.00 W (10000 cW) -> previously truncated to 0xE8 over MiOT!
    putU16(runtime + 0 * 8 + 0, 19540);
    putU16(runtime + 0 * 8 + 2, 4820);
    putU16(runtime + 0 * 8 + 4, 0x0403);
    runtime[0 * 8 + 7] = 0x08;
    cap[0 * 8 + 0] = AP01_PROTO_PPS;
    cap[0 * 8 + 1] = 0x11;
    putU16(cap + 0 * 8 + 2, 10000);
    putU16(showItems + 0 * 424 + 8, 942);
    putU16(showItems + 0 * 424 + 10, 1);
    showItems[0 * 424 + 12] = 1;
    showItems[0 * 424 + 13] = 1;

    // Port 1 (C2): PD with cap=11 -> must remap to AVS (matches 0xa00b2db8)
    putU16(runtime + 1 * 8 + 0, 28000);
    putU16(runtime + 1 * 8 + 2, 1500);
    putU16(runtime + 1 * 8 + 4, 0x0003);
    cap[1 * 8 + 0] = AP01_PROTO_PD;
    putU16(cap + 1 * 8 + 2, 11);
    putU16(showItems + 1 * 424 + 8, 420);
    showItems[1 * 424 + 13] = 1;

    // Port 2 (C3): PD with cap=11 -> index > 1, must NOT remap to AVS
    putU16(runtime + 2 * 8 + 0, 5020);
    putU16(runtime + 2 * 8 + 2, 1000);
    cap[2 * 8 + 0] = AP01_PROTO_PD;
    putU16(cap + 2 * 8 + 2, 11);
    putU16(showItems + 2 * 424 + 8, 50);
    showItems[2 * 424 + 13] = 1;

    // Port 3 (USB-A): UFCS 33.00 W (3300 cW)
    putU16(runtime + 3 * 8 + 0, 11050);
    putU16(runtime + 3 * 8 + 2, 2980);
    cap[3 * 8 + 0] = AP01_PROTO_UFCS;
    putU16(cap + 3 * 8 + 2, 3300);
    putU16(showItems + 3 * 424 + 8, 329);
    showItems[3 * 424 + 13] = 1;

    Ap01NativePowerMemory full{};
    full.runtime_entries = runtime;
    full.cap_entries = cap;
    full.show_header = dummyHdr;
    full.show_items = showItems;
    full.show_count = 9; // exceeds AP01_POWER_MAX_PORTS -> must clamp cleanly
    full.show_total_dw = 1741;
    full.port_count = 7; // exceeds AP01_POWER_MAX_PORTS -> must clamp cleanly
    full.raw_power_mode = 2; // -> AP01_POWER_MODE_BALANCED (3)
    full.avg_power_dw = 1520;
    full.charger_pid = 0x1208;
    full.charger_model = 4;
    full.temp_adc_mapped = 42;

    snap.struct_bytes = sizeof(snap);
    assert(ap01ReadPowerFromMemory(full, &snap) == AP01_APP_OK);
    assert(snap.flags == (AP01_POWER_FLAG_RUNTIME | AP01_POWER_FLAG_CAP | AP01_POWER_FLAG_SHOW));
    assert(snap.port_count == 4);
    assert(snap.power_mode == AP01_POWER_MODE_BALANCED);
    assert(snap.total_power_dw == 1741 && snap.avg_power_dw == 1520);
    assert(snap.charger_pid == 0x1208 && snap.charger_model == 4 && snap.temp_adc_mapped == 42);

    assert(snap.ports[0].voltage_mv == 19540 && snap.ports[0].current_ma == 4820);
    assert(snap.ports[0].negotiated_cw == 10000 && snap.ports[0].protocol == AP01_PROTO_PPS);
    assert(snap.ports[0].protocol_sub == 0x11 && snap.ports[0].power_dw == 942);
    assert(snap.ports[0].port_switch == 1 && snap.ports[0].anxin_mode == 1 && snap.ports[0].connected == 1);

    assert(snap.ports[1].protocol == AP01_PROTO_AVS && snap.ports[1].negotiated_cw == 11);
    assert(snap.ports[2].protocol == AP01_PROTO_PD && snap.ports[2].negotiated_cw == 11);
    assert(snap.ports[3].protocol == AP01_PROTO_UFCS && snap.ports[3].negotiated_cw == 3300);

    // 4. Device settings snapshot + null/size checks
    Ap01DeviceSettings cfg{};
    assert(ap01ReadSettingsFromMemory(nullptr, nullptr) == AP01_APP_INVALID);
    assert(ap01ReadSettingsFromMemory(nullptr, &cfg) == AP01_APP_INVALID);
    cfg.struct_bytes = sizeof(cfg);
    assert(ap01ReadSettingsFromMemory(nullptr, &cfg) == AP01_APP_FAILED);

    uint8_t spec[256]{};
    spec[200] = 80; // backlight
    spec[203] = 2;  // screen_saver_mode
    spec[204] = 30; // screen_saver_time
    spec[205] = 1;  // screen_power_theme
    spec[207] = 1;  // buzzer_enabled
    spec[208] = 0x1f;
    spec[249] = 1; spec[250] = 0;
    spec[251] = 1; spec[252] = 1; spec[253] = 0; spec[254] = 1;
    cfg.struct_bytes = sizeof(cfg);
    assert(ap01ReadSettingsFromMemory(spec, &cfg) == AP01_APP_OK);
    assert(cfg.backlight == 80 && cfg.buzzer_enabled == 1 && cfg.screen_power_theme == 1);
    assert(cfg.screen_saver_mode == 2 && cfg.screen_saver_time == 30 && cfg.screen_saver_param == 0x1f);
    assert(cfg.anxin_switch[0] == 1 && cfg.anxin_switch[1] == 0);
    assert(cfg.port_switch[0] == 1 && cfg.port_switch[1] == 1 && cfg.port_switch[2] == 0 && cfg.port_switch[3] == 1);

    puts("native power telemetry: null guards, port clamping, mV/mA/cW precision, AVS remap, and device settings passed");
    return 0;
}
