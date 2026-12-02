#pragma once

// Exact 0041 Settings font, retaining its original glyphs and metrics.
// Only missing menu glyphs use the generated 20px supplement.
const void *ap01DeviceCodeFont(bool selected);
// Original 25px/baseline4 title font, supplementing only missing title glyphs.
const void *ap01DeviceCodeTitleFont();
// Complete stock 20px digit face for both focused and unfocused code rows.
const void *ap01DeviceCodeNumberFont();

const void *ap01WifiSsidFont();
const void *ap01UpdateProgressFont();
