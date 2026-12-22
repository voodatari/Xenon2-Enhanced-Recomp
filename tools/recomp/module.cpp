// SPDX-License-Identifier: GPL-3.0-or-later
// The entry point of the module built from the player's disks.
#include "recomp/module.h"

const ModuleBus* x2r_bus;

#ifdef _WIN32
#define X2R_EXPORT __declspec(dllexport)
#else
#define X2R_EXPORT __attribute__((visibility("default")))
#endif

extern "C" X2R_EXPORT const x2r_module* x2r_init(const ModuleBus* api, unsigned bytes, unsigned cpu_bytes) {
    if (sizeof(ModuleBus) != bytes || sizeof(x2::cpu::Cpu) != cpu_bytes)
        return nullptr;
    x2r_bus = api;
    x2::cpu::g_cpu = api->cpu;
    x2::cpu::g_bus = api->bus;
    return x2r_modules;
}
