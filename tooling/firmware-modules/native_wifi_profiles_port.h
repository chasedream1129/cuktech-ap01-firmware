#pragma once
#include "native_wifi_profiles.h"

// List storage has its own encrypted PSM key. Current network is read-only.
Ap01WifiProfilesPort ap01WifiProfilesNativePort(void *, bool (*busy)(void *));
