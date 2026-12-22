// SPDX-License-Identifier: GPL-3.0-or-later
#include "states.h"
#include "settings.h"
#include "startup.h"
#include "machine.h"
#include "gfx/video.h"
#include <fstream>
#include <cstring>
#include <type_traits>
#include "cpu/m68k.h"
#include "cdtv/inflate_stream.h"
namespace x2 {
// Local, versioned frame-boundary snapshot. Never store callbacks, native addresses,
// device objects, container layouts, generated dispatch tables or temporary patches.
bool Snapshot::transfer(Machine& m, Video& v, uint64_t image, const std::string& path, bool save, std::string& err) {
    auto& p = m.paula;
    // Saves written up to 1.0.0 began with the program's earlier name instead, and still load.
    static constexpr char kMagic[] = "X2ERS004", kEarlierMagic[] = "ASTRAS04";
    std::string bytes = kMagic;
    auto add = [&](auto x) { bytes.append(reinterpret_cast<const char*>(&x), sizeof x); };
    add(image);
    add(m.chip_size);
    add(m.lines_);
    add(m.cpu_mult_);
    add(m.timing_);
    add(p.internal_rate_);
    size_t header = bytes.size();
    size_t offset = header;
    bool restoring = false;
    auto raw = [&](void* ptr, size_t n) {
        if (!n)
            return;
        if (restoring)
            std::memcpy(ptr, bytes.data() + offset, n);
        else
            bytes.append(static_cast<const char*>(ptr), n);
        offset += n;
    };
    auto item = [&](auto& t) {
        static_assert(std::is_trivially_copyable_v<std::remove_reference_t<decltype(t)>>);
        raw(&t, sizeof t);
    };
    auto fields = [&](auto&... args) { (item(args), ...); };
    auto data = [&]() {
        fields(m.regs, m.dmacon, m.intena, m.intreq, m.adkcon, m.cia_a, m.cia_b, m.frame, m.line, m.display);
        raw(m.chip.data(), m.chip.size());
        fields(m.line_cycles_, m.cpu_debt_, m.cia_eclock_acc_, m.irq_level_, m.cop_pc_, m.cop_waiting_, m.cop_stopped_,
               m.cop_skip_, m.cop_depth_, m.cop_wait_ir1_, m.cop_wait_ir2_, m.cop_cur_insn_, m.blit_pending_,
               m.blit_zero_, m.idle_, m.line_start_abs_, m.line_base_, m.bus_cursor_, m.access_cck_, m.prev_pc_,
               m.prev_len_, m.dma_blank_, m.dma_display_, m.dma_dirty_, m.bpl_vstart_, m.bpl_vstop_, m.audio_dma_,
               m.audio_fetches_, m.dma_cop_, m.cop_dma_line_, m.cop_dma_next_, m.cop_write_cck_, m.bs_, m.blt_cck_,
               m.blt_start_cck_, m.blt_done_cck_, m.div_pending_, m.movem_extra_, m.exc_pending_, m.exc_prefetch_,
               m.in_exception_, m.kb_wait_handshake_, m.kb_wait_lines_, m.kb_cooldown_, m.kb_hs_seen_, m.joy0dat_,
               m.joy1dat_, m.fire1_, m.button2_);
        fields(cpu::cpu);
        fields(v.s_, v.frames_, p.ch_, p.mir_, p.mir_owned_, p.fetches_, p.dma_, p.led_, p.now_, p.extra_, p.pan_,
               p.send_, p.extra_age_, p.send_l_, p.send_r_, p.send_sum_l_, p.send_sum_r_, p.unit_left_, p.acc_l_,
               p.acc_r_, p.rc_l_, p.rc_r_, p.bq_l_, p.bq_r_, p.hp_xl_, p.hp_yl_, p.hp_xr_, p.hp_yr_, p.hist_pos_,
               p.phase_, p.frames_out_);
        raw(p.hist_l_.data(), p.hist_l_.size() * sizeof(double));
        raw(p.hist_r_.data(), p.hist_r_.size() * sizeof(double));
        raw(v.front_.data(), v.front_.size());
        raw(v.back_.data(), v.back_.size());
    };
    data();
    auto checksum = [](const std::string& str, size_t n) {
        return cdtv::crc32_update(0, reinterpret_cast<const uint8_t*>(str.data()), n);
    };
    if (save) {
        add(checksum(bytes, offset));
        return atomic_file(path, bytes, err);
    }
    std::ifstream in(path, std::ios::binary);
    std::string disk(offset + 4, '\0');
    if (!in.read(disk.data(), disk.size()) || in.peek() != EOF ||
        (disk.compare(0, 8, kMagic) != 0 && disk.compare(0, 8, kEarlierMagic) != 0) ||
        disk.compare(8, header - 8, bytes, 8, header - 8)) {
        err = startup::spanish ? "Estado incompatible. Comprueba el perfil y la CPU."
                               : "Incompatible state. Check profile and CPU.";
        return false;
    }
    uint32_t crc;
    std::memcpy(&crc, disk.data() + offset, 4);
    if (checksum(disk, offset) != crc) {
        err = startup::spanish ? "Partida dañada" : "Corrupt save";
        return false;
    }
    bytes.swap(disk);
    offset = header;
    restoring = true;
    data();
    m.key_queue_.clear();
    p.out_.clear();
    v.events_.clear();
    return true;
}
} // namespace x2
