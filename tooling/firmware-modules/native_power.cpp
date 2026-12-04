#include "native_power.h"
#include "native_rom_addresses.h"
#include <string.h>

namespace {
constexpr size_t kRuntimeStride = 8;
constexpr size_t kCapStride = 8;
constexpr size_t kShowItemStride = 424;

inline uint16_t readU16(const uint8_t *p) {
    return uint16_t(p[0]) | uint16_t(uint16_t(p[1]) << 8);
}
} // namespace

int32_t ap01ReadPowerFromMemory(const Ap01NativePowerMemory &mem, Ap01PowerSnapshot *out) {
    if (!out || out->struct_bytes != sizeof(*out)) return AP01_APP_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_bytes = sizeof(*out);

    uint8_t count = mem.port_count;
    if (count > AP01_POWER_MAX_PORTS) count = AP01_POWER_MAX_PORTS;
    out->port_count = count;
    out->power_mode = uint8_t(mem.raw_power_mode + 1u);
    out->avg_power_dw = mem.avg_power_dw;
    out->charger_pid = mem.charger_pid;
    out->charger_model = mem.charger_model;
    out->temp_adc_mapped = mem.temp_adc_mapped;

    if (mem.runtime_entries) {
        out->flags |= AP01_POWER_FLAG_RUNTIME;
        for (uint8_t i = 0; i < count; ++i) {
            const uint8_t *entry = mem.runtime_entries + size_t(i) * kRuntimeStride;
            out->ports[i].voltage_mv = readU16(entry + 0);
            out->ports[i].current_ma = readU16(entry + 2);
            out->ports[i].status_flags = readU16(entry + 4);
            out->ports[i].runtime_proto_byte = entry[7];
        }
    }

    if (mem.cap_entries) {
        out->flags |= AP01_POWER_FLAG_CAP;
        for (uint8_t i = 0; i < count; ++i) {
            const uint8_t *entry = mem.cap_entries + size_t(i) * kCapStride;
            uint8_t proto = entry[0];
            uint16_t capCw = readU16(entry + 2);
            // Match stock MiIotMnDataHandleProcess @0xa00b2db8: C1/C2 PD with cap<=11 is AVS.
            if (i <= 1 && proto == AP01_PROTO_PD && capCw <= 11u) {
                proto = AP01_PROTO_AVS;
            }
            out->ports[i].protocol = proto;
            out->ports[i].protocol_sub = entry[1];
            out->ports[i].negotiated_cw = capCw;
        }
    }

    if (mem.show_header) {
        out->flags |= AP01_POWER_FLAG_SHOW;
        out->total_power_dw = mem.show_total_dw;
        uint8_t showCount = mem.show_count;
        if (showCount > AP01_POWER_MAX_PORTS) showCount = AP01_POWER_MAX_PORTS;
        if (mem.show_items) {
            for (uint8_t i = 0; i < showCount; ++i) {
                const uint8_t *item = mem.show_items + size_t(i) * kShowItemStride;
                out->ports[i].power_dw = readU16(item + 8);
                out->ports[i].port_switch = readU16(item + 10);
                out->ports[i].anxin_mode = item[12];
                out->ports[i].connected = item[13];
                if (!mem.cap_entries) {
                    out->ports[i].negotiated_cw = readU16(item + 16);
                    out->ports[i].protocol = item[18];
                }
            }
            if (out->port_count == 0) out->port_count = showCount;
        }
    }
    return AP01_APP_OK;
}

int32_t ap01ReadSettingsFromMemory(const uint8_t *specProp256, Ap01DeviceSettings *out) {
    if (!out || out->struct_bytes != sizeof(*out)) return AP01_APP_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_bytes = sizeof(*out);
    if (!specProp256) return AP01_APP_FAILED;

    out->backlight = specProp256[200];
    out->screen_saver_mode = specProp256[203];
    out->screen_saver_time = specProp256[204];
    out->screen_power_theme = specProp256[205];
    out->buzzer_enabled = specProp256[207];
    out->screen_saver_param = specProp256[208];
    out->anxin_switch[0] = specProp256[249];
    out->anxin_switch[1] = specProp256[250];
    out->port_switch[0] = specProp256[251];
    out->port_switch[1] = specProp256[252];
    out->port_switch[2] = specProp256[253];
    out->port_switch[3] = specProp256[254];
    return AP01_APP_OK;
}

#ifdef __riscv
int32_t ap01NativePowerSnapshot(Ap01PowerSnapshot *out) {
    Ap01NativePowerMemory mem{};
    mem.runtime_entries = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcae98);
    mem.cap_entries = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcaea0);
    const uint8_t *hdr = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcae94);
    if (hdr) {
        mem.show_header = hdr;
        mem.show_items = *(const uint8_t * const volatile *)hdr;
        mem.show_total_dw = readU16(hdr + 4);
        mem.show_count = hdr[6];
    }
    mem.port_count = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcba5d);
    mem.raw_power_mode = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcba60);
    mem.avg_power_dw = *(const volatile uint16_t *)AP01_ROM_ADDR(0x62fca860);
    mem.charger_pid = *(const volatile uint16_t *)AP01_ROM_ADDR(0x62fcae3e);
    mem.charger_model = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcb892);
    mem.temp_adc_mapped = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcba61);
    return ap01ReadPowerFromMemory(mem, out);
}

int32_t ap01NativeDeviceSettings(Ap01DeviceSettings *out) {
    const uint8_t *spec = (const uint8_t *)AP01_ROM_ADDR(0x62fcb930);
    return ap01ReadSettingsFromMemory(spec, out);
}
#endif
