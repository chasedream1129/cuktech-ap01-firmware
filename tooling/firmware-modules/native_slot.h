#pragma once
#include "native_firmware.h"
int ap01SelectedSlot();
bool ap01InspectSlot(unsigned slot, Ap01SlotImage &out);
int ap01SelectSlot(unsigned slot);
