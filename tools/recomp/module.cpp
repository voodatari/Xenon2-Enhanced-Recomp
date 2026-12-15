// SPDX-License-Identifier: GPL-3.0-or-later
// The entry point of the module built from the player's disks.
#include "recomp/module.h"

const AstraBus* astra;

extern "C" __declspec(dllexport) const x2r_module* astra_init(const AstraBus* api, unsigned bytes, unsigned cpu_bytes) {
    if (sizeof(AstraBus) != bytes || sizeof(x2::cpu::Cpu) != cpu_bytes)
        return nullptr;
    astra = api;
    x2::cpu::g_cpu = api->cpu;
    x2::cpu::g_bus = api->bus;
    return x2r_modules;
}
