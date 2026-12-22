// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The CPU loop: at every instruction boundary it enters the translated function that holds the PC. The boundaries and
// the cycle counting are those of a 68000 core's execute loop, which the machine's timing model was written against.
#include "recomp/recomp.h"

#include "cpu/m68k.h"
#include "machine.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace x2::recomp {

namespace {

constexpr uint32_t kWords = kChipRamMax / 2;

const x2r_module* g_mods = nullptr;
uint8_t* g_ram = nullptr;
int g_hooked = 0; // set by translated code returning after the hook for the current PC has run
uint64_t g_executed = 0;
uint32_t g_missing = 0;

// Per 16-bit word of chip RAM: 0 = no translation, else the index in g_pool of a null-terminated candidate list (one
// entry per module with a translation at this address).
std::vector<uint32_t> g_slot;
std::vector<const x2r_entry*> g_pool;
size_t g_count = 0;

void hook(uint32_t pc) {
    current_machine()->instruction_hook(pc & 0xFFFFFFu);
}

// Runs translated code at `pc` if a candidate's bytes match memory. Returns the instructions executed.
int run_translated(uint32_t pc) {
    if (pc >= kChipRamMax || (pc & 1))
        return 0;
    const uint32_t s = g_slot[pc >> 1];
    if (!s)
        return 0;
    for (uint32_t i = s; g_pool[i]; ++i) {
        g_hooked = 0;
        const int k = g_pool[i]->fn(pc);
        if (k) {
            if (i != s)
                std::swap(g_pool[i], g_pool[s]); // the module now loaded is tried first next time
            g_executed += uint64_t(k);
            return k;
        }
    }
    return 0;
}

} // namespace

bool attach(ModuleInit init) {
    static const ModuleBus api{&cpu::cpu, &cpu::bus_table, &g_ram, &g_hooked, &hook};
    if (!init || g_mods)
        return false;
    const x2r_module* mods = init(&api, sizeof api, sizeof(cpu::Cpu));
    if (!mods || !mods->name || mods->count <= 0)
        return false;
    g_mods = mods;
    std::vector<std::vector<const x2r_entry*>> lists(kWords);
    for (const x2r_module* m = g_mods; m->name; ++m)
        for (int i = 0; i < m->count; ++i) {
            const x2r_entry& e = m->entries[i];
            if (e.pc < kChipRamMax && !(e.pc & 1))
                lists[e.pc >> 1].push_back(&e);
        }
    g_slot.assign(kWords, 0);
    g_pool.assign(1, nullptr);
    for (uint32_t w = 0; w < kWords; ++w) {
        if (lists[w].empty())
            continue;
        g_slot[w] = uint32_t(g_pool.size());
        for (const x2r_entry* e : lists[w])
            g_pool.push_back(e);
        g_pool.push_back(nullptr);
        g_count += lists[w].size();
    }
    return true;
}

bool enable(Machine& m, std::string& err) {
    if (!g_count) {
        err = "no translated game code is loaded";
        return false;
    }
    g_ram = m.chip.data();
    m.cpu_execute = &execute;
    return true;
}

size_t translated_instructions() {
    return g_count;
}
uint64_t executed_instructions() {
    return g_executed;
}
uint32_t missing() {
    return g_missing;
}
uint32_t take_missing() {
    const uint32_t pc = g_missing;
    g_missing = 0;
    return pc;
}

int execute(int num_cycles) {
    cpu::Cpu& m = cpu::cpu;
    if (m.reset_cycles) {
        const int reset = m.reset_cycles;
        m.reset_cycles = 0;
        num_cycles -= reset;
        if (num_cycles <= 0)
            return reset;
    }
    m.cycles = m.initial_cycles = num_cycles;
    cpu::check_interrupts();
    if (m.stopped) {
        m.cycles = 0;
        return m.initial_cycles;
    }
    // `hooked`: the hook for the current boundary has already run (inside translated code). The instruction at the PC
    // then runs without looking at the cycle count again.
    bool hooked = false;
    for (;;) {
        if (!hooked)
            hook(m.pc);
        if (m.stopped) { // a trap halted the CPU (Machine::halt_cpu)
            m.cycles = 0;
            break;
        }
        if (run_translated(m.pc & 0xFFFFFFu)) {
            hooked = g_hooked != 0;
            if (!hooked && m.cycles <= 0)
                break;
            continue;
        }
        if (!g_missing) {
            g_missing = m.pc & 0xFFFFFFu;
            std::fprintf(stderr, "recomp: no translation for $%06X (reached from $%06X)\n", g_missing,
                         m.ppc & 0xFFFFFFu);
        }
        m.stopped = 1;
        m.cycles = 0;
        break;
    }
    m.ppc = m.pc;
    return m.initial_cycles - m.cycles;
}

} // namespace x2::recomp
