#pragma once
#include "app_power_api.h"
#include <stddef.h>
#include <stdint.h>

// Read-only memory pointers corresponding to PogoPinMng / UsbIfaceMng / MiIotMng
// globals in AP01 1.0.2_0055. Separated into a POD view so host ASan/UBSan tests
// execute the exact same parsing code as the RV32 ROM module.
struct Ap01NativePowerMemory {
    const uint8_t *runtime_entries; // gPortRuntimePtr (8 B per port)
    const uint8_t *cap_entries;     // gPortCapPtr     (8 B per port)
    const uint8_t *show_header;     // gIfaceShowHdr   (+0 items ptr, +4 total_dw, +6 count)
    const uint8_t *show_items;      // *(const uint8_t * const *)show_header (424 B per port)
    uint8_t  show_count;            // *(show_header + 6)
    uint16_t show_total_dw;         // *(uint16_t *)(show_header + 4)
    uint8_t  port_count;            // gPortCount
    uint8_t  raw_power_mode;        // gPowerMode (0..3 -> API reports +1)
    uint16_t avg_power_dw;          // gTotalAvgPower (0.1 W)
    uint16_t charger_pid;           // gUsbIfaceFixedInfo.PID
    uint8_t  charger_model;         // gChargerModelType
    uint8_t  temp_adc_mapped;       // gPortTempAdc
};

int32_t ap01ReadPowerFromMemory(const Ap01NativePowerMemory &mem, Ap01PowerSnapshot *out);
int32_t ap01ReadSettingsFromMemory(const uint8_t *specProp256, Ap01DeviceSettings *out);

int32_t ap01NativePowerSnapshot(Ap01PowerSnapshot *out);
int32_t ap01NativeDeviceSettings(Ap01DeviceSettings *out);
