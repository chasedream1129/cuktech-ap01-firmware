#pragma once

extern "C" void *ap01SettingsList(void *parent);
extern "C" void ap01SettingsRegister(void *object, void (*callback)(void *),
                                         unsigned filter, void *user);
