// SPDX-License-Identifier: GPL-3.0-or-later
#include "twoplayer.h"

#include "cpu/m68k.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace x2 {
namespace {

constexpr uint32_t kShip = 0x3F01C; // the first player's ship record
constexpr uint32_t kPool = 0x3F07E; // the object pool: 159 records of $62 bytes
constexpr uint32_t kRecord = 0x62;
constexpr uint32_t kPoolCount = 0x9F;
constexpr uint32_t kSentinel =
    0xA76; // the ship list's end record; its link fields are the list's head ($A88) and tail ($A84)
constexpr uint32_t kHidden = 0x3130; // the game's "draw nothing" routine

// The player's variables the game keeps at fixed addresses. Everything else (the scroll, the level, the objects of the
// level) belongs to both players. `live` marks the stick, which a long call (the shop) leaves as the game's interrupt
// reads it.
struct Range {
    uint32_t addr, len;
    bool live;
};
constexpr Range kVars[] = {
    {0x0428, 0x02, false}, // which player's panel the HUD routines draw (0 left, 1 right)
    {0x042E, 0x08, false}, // the respawn and invulnerability timers
    {0x046C, 0x76, false}, // the ship's recent positions, which the companions follow
    {0x0A00, 0x02, true},  // the stick and its fire latch
    {0x0A02, 0x01, false}, // the ship is lost
    {0x0A6A, 0x01, true},  // the fire latch the weapon reads
    {0x0C60, 0x6E, false}, // the weapons, the score, the money, the energy, the ships, the inventory
    {0x0CDA, 0x02, false}, // the ship's horizontal speed
    {0x0CDE, 0x02, false}, // its drift
    {0x0CF0, 0x10, false}, // the continues and the weapon's saved list head
    {0x0D7C, 0x0A, false}, // the flags: bought items, dead ship, damage halved
    {0x0E06, 0x02, false}, // how far the companions are from the ship (grows while the ship is lost)
};
// A ship record without its two list links.
struct Part {
    uint32_t off, len;
};
constexpr Part kShipParts[] = {{0x00, 0x0E}, {0x16, kRecord - 0x16}};

// The weapon list: its end record, whose links are the list's head ($AEA) and tail ($AE6).
constexpr uint32_t kWeaponsEnd = 0xAD8, kShotsHead = 0xBAE;
constexpr uint32_t kNashwanStart = 0x4A0A, kNashwanArm = 0x4A54, kNashwanEnd = 0x644E, kNashwanTimer = 0xCA2;

constexpr uint32_t kSetHudFlag = 0x80000000u;
// The routine only runs if the player in place has Super Nashwan Power.
constexpr uint32_t kIfNashwanFlag = 0x10000000u;
// The routine is code that runs on to the address of the trap: nothing is pushed for it to return to.
constexpr uint32_t kRunsOnFlag = 0x40000000u;
// The registers the loader takes for the shop module (the track and the count at $91FE/$9200, the module's address).
constexpr uint32_t kShopLoadFlag = 0x20000000u;
constexpr uint32_t kUpdateCall = 0x3662, kUpdateReturn = 0x3664, kUpdateEntry = 0x3656;
constexpr uint32_t kDrawEntry = 0x366A, kDrawCall = 0x3676, kDrawReturn = 0x3678;
constexpr uint32_t kUpdateCallers[] = {0x35DC, 0x35E4, 0x35F6, 0x35FE,
                                       0x3606}; // the return addresses of the five lists
constexpr uint32_t kDrawCallers[] = {0x360E, 0x3616, 0x361E, 0x3626, 0x362E};

struct Check {
    uint32_t addr;
    uint16_t word;
};
// The code the traps stand on, as the canonical disk build has it.
constexpr Check kChecks[] = {
    {kUpdateEntry, 0x4A50}, {kUpdateCall, 0x4E91}, {kUpdateReturn, 0x205F}, {kDrawEntry, 0x4A50},
    {kDrawCall, 0x4E91},    {kDrawReturn, 0x205F}, {0x35E8, 0x11F8},        {0x2434, 0x4E75},
    {0x5550, 0x4A78},       {0x556C, 0x4A78},      {0x8DBA, 0x31C0},        {0x6C9E, 0x4A38},
    {0x6EF2, 0x31FC},       {0x6FE6, 0x4E75},      {0x7906, 0x6100},        {0x7C2C, 0x6100},
    {0x791C, 0x6100},       {0x7B10, 0x6100},      {0x7B28, 0x31FC},        {0x7C26, 0x4EB9},
    {0x9060, 0x4A38},       {0x496E, 0xB078},      {0x7800, 0x6100},        {0x7B08, 0x4A78},
    {0x5D6E, 0x4A78},       {0x5D48, 0x2278},      {0x5F0E, 0x4278},        {0x7AE4, 0x4A38},
    {0x6D22, 0x4EB9},       {0x6E48, 0x41F9},      {0x7874, 0x41F9},        {kNashwanStart, 0x21F8},
    {kNashwanArm, 0x6100},  {kNashwanEnd, 0x2278},
};

// The update routines of the weapon accessories that fly with a ship (the pods, side guns, satellites and their
// attachments), as the weapon routines at $4A00-$5700 install them. The player's own bullets use others.
constexpr uint32_t kAccessories[] = {0x3B4A, 0x3B94, 0x3C7A, 0x3CDC, 0x3F3A, 0x4094, 0x415A, 0x4340};
// The second player's projectiles (the missiles, the twin pods' shots and the main gun's pulses) take the tint too. The
// pick-ups ($4634) do not: they are the level's.
constexpr uint32_t kMissiles[] = {0x3FDA, 0x42A6, 0x45E4, 0x5850};
// The ones that are shots rather than missiles (straight bullets, the wide laser, the pulses): tint_shots rules them.
constexpr uint32_t kShots[] = {0x3FDA, 0x45E4, 0x5850};
// Blasts and explosions the second player's weapons make keep the game's colours.
constexpr uint32_t kBlasts[] = {0x57B6, 0x57BC};
// The kill handler (+$A) of the objects that release a power-up when they are shot (the "carriers").
constexpr uint32_t kCarrierKill = 0x367E;

// The game's box test at $200A: x1 y1 x2 y2 of each box.
bool overlap(const int16_t a[4], const int16_t b[4]) {
    return !(b[2] < a[0] || b[0] > a[2] || b[3] < a[1] || b[1] > a[3]);
}

} // namespace

uint8_t TwoPlayer::u8(uint32_t a) const {
    return m_->chip[a & m_->chip_mask];
}
uint16_t TwoPlayer::u16(uint32_t a) const {
    return uint16_t(u8(a) << 8 | u8(a + 1));
}
uint32_t TwoPlayer::u32(uint32_t a) const {
    return uint32_t(u16(a)) << 16 | u16(a + 2);
}
void TwoPlayer::put8(uint32_t a, uint8_t v) {
    m_->chip[a & m_->chip_mask] = v;
}
void TwoPlayer::put16(uint32_t a, uint16_t v) {
    put8(a, uint8_t(v >> 8));
    put8(a + 1, uint8_t(v));
}
void TwoPlayer::put32(uint32_t a, uint32_t v) {
    put16(a, uint16_t(v >> 16));
    put16(a + 2, uint16_t(v));
}

// A companion or a weapon accessory (of the player the record is owned by).
bool TwoPlayer::is_ship_part(uint32_t record) const {
    if (u16(record) == 0xC4)
        return true;
    const uint32_t update = u32(record + 2);
    for (const uint32_t a : kAccessories)
        if (update == a)
            return true;
    return false;
}

// The second player's ship, its companions, its accessories and its missiles are drawn tinted.
bool TwoPlayer::is_second_ship(uint32_t record) const {
    if (!active_)
        return false;
    if (record == ship2_)
        return true;
    if (!belongs_to_p2(record))
        return false;
    if (is_ship_part(record))
        return true;
    if (!tint_shots)
        for (const uint32_t a : kShots)
            if (u32(record + 2) == a)
                return false;
    const int slot = slot_of(record);
    if (slot >= 0 && tinted_[size_t(slot)])
        return true;
    const uint32_t update = u32(record + 2);
    for (const uint32_t a : kMissiles)
        if (update == a)
            return true;
    return false;
}

int TwoPlayer::slot_of(uint32_t record) const {
    if (record < kPool || (record - kPool) % kRecord)
        return -1;
    const uint32_t i = (record - kPool) / kRecord;
    return i < kPoolCount ? int(i) : -1;
}

bool TwoPlayer::belongs_to_p2(uint32_t record) const {
    if (!active_)
        return false;
    const int s = slot_of(record);
    return s >= 0 && owner_[size_t(s)] != 0;
}

// The player that is not in place has its variables in vars_: where one of them is.
uint8_t* TwoPlayer::var(uint32_t addr) {
    size_t off = 0;
    for (const Range& r : kVars) {
        if (addr >= r.addr && addr < r.addr + r.len)
            return vars_.data() + off + (addr - r.addr);
        off += r.len;
    }
    return nullptr;
}

uint8_t* TwoPlayer::pvar(uint32_t addr) {
    return in_p2_ ? &m_->chip[addr] : var(addr);
}

void TwoPlayer::swap_context() {
    size_t off = 0;
    for (const Range& r : kVars) {
        if (!(in_long_ && r.live))
            for (uint32_t i = 0; i < r.len; ++i)
                std::swap(m_->chip[r.addr + i], vars_[off + i]);
        off += r.len;
    }
    if (in_long_)
        return;
    for (const Part& p : kShipParts)
        for (uint32_t i = 0; i < p.len; ++i)
            std::swap(m_->chip[kShip + p.off + i], m_->chip[ship2_ + p.off + i]);
}

void TwoPlayer::enter(bool long_call) {
    if (in_p2_)
        return;
    in_long_ = long_call;
    if (!long_call) {
        saved_sr_ = m_->sr();
        cpu::cpu.int_mask = 7; // nothing may run between the swap and its undoing
    }
    in_p2_ = true; // (pvar() and the swap read the state)
    swap_context();
}

void TwoPlayer::leave() {
    if (!in_p2_)
        return;
    swap_context();
    in_p2_ = false;
    if (!in_long_)
        cpu::cpu.int_mask = (saved_sr_ >> 8) & 7;
    in_long_ = false;
}

uint8_t* TwoPlayer::weapon_slots(int who) {
    return (who == 1) == in_p2_ ? &m_->chip[0xC66] : var(0xC66);
}

// Takes a record out of its list and gives it back to the pool, as the game does at $5CD8.
void TwoPlayer::free_record(uint32_t record) {
    const uint32_t prev = u32(record + 0xE), next = u32(record + 0x12);
    put32(prev + 0x12, next);
    put32(next + 0xE, prev);
    put32(record + 0xE, u32(0x42A));
    put32(0x42A, record);
    put16(record, 0);
}

// $4A0A up to where it starts making the weapons, for one player's part of the list.
void TwoPlayer::nashwan_begin(int who) {
    if (nashwan_[who].on)
        nashwan_end(who);
    Nashwan& n = nashwan_[who];
    n.weapons.clear();
    uint32_t r = u32(kWeaponsEnd + 0x12);
    for (int i = 0; i < 200 && r && u16(r); ++i) {
        const uint32_t next = u32(r + 0x12);
        if (belongs_to_p2(r) == (who == 1)) {
            put32(u32(r + 0xE) + 0x12, next);
            put32(next + 0xE, u32(r + 0xE));
            n.weapons.push_back(r);
        }
        r = next;
    }
    uint8_t* slots = weapon_slots(who);
    std::memcpy(n.slots.data(), slots, n.slots.size());
    std::memset(slots, 0, n.slots.size());
    n.on = true;
}

// $644E for one player: the weapons it was lent go, the ones put aside come back.
void TwoPlayer::nashwan_end(int who) {
    Nashwan& n = nashwan_[who];
    if (!n.on)
        return;
    uint32_t r = u32(kWeaponsEnd + 0x12);
    for (int i = 0; i < 200 && r && u16(r); ++i) {
        const uint32_t next = u32(r + 0x12);
        if (belongs_to_p2(r) == (who == 1)) {
            if (u16(r) == 0x34) // the beam of this weapon goes with it ($5C22)
                for (uint32_t b = u32(kShotsHead), k = 0; k < 200 && b && u16(b); ++k, b = u32(b + 0x12))
                    if (u16(b) == 0x40 && u32(b + 0x2A) == r) {
                        free_record(b);
                        break;
                    }
            free_record(r);
        }
        r = next;
    }
    for (const uint32_t w : n.weapons) {
        const uint32_t tail = u32(kWeaponsEnd + 0xE);
        put32(w + 0xE, tail);
        put32(w + 0x12, kWeaponsEnd);
        put32(tail + 0x12, w);
        put32(kWeaponsEnd + 0xE, w);
    }
    n.weapons.clear();
    std::memcpy(weapon_slots(who), n.slots.data(), n.slots.size());
    n.on = false;
}

uint32_t TwoPlayer::allocate() {
    const uint32_t a = u32(0x42A);
    if (!a)
        return 0;
    put32(0x42A, u32(a + 0xE));
    put8(a + 0x34, 0);
    put8(a + 0x60, 0);
    put8(a + 0x61, 0);
    return a;
}

void TwoPlayer::create_second_ship() {
    active_ = false;
    in_p2_ = false;
    p2_out_ = false;
    p1_out_ = false;
    shop_p2_ = false;
    p2_shop_done_ = false;
    chain_ = {};
    z_pending_ = false;
    owner_.fill(0);
    seen_.fill(0);
    twins_.clear();
    nashwan_[0] = {};
    nashwan_[1] = {};
    banner_pending_ = false;
    immune_until_[0] = immune_until_[1] = 0;
    // The first player's companions, in list order.
    uint32_t companions[8];
    int n = 0;
    for (uint32_t r = u32(kShip + 0x12); r && r != kSentinel && n < 8; r = u32(r + 0x12))
        if (u16(r) == 0xC4)
            companions[n++] = r;
    const uint32_t s2 = allocate();
    if (!s2)
        return;
    ship2_ = s2;
    for (uint32_t i = 0; i < kRecord; ++i)
        put8(s2 + i, u8(kShip + i));
    // The second ship follows the first in the list (the first stays the head, which the front end looks at).
    const uint32_t next = u32(kShip + 0x12);
    put32(s2 + 0xE, kShip);
    put32(s2 + 0x12, next);
    put32(next + 0xE, s2);
    put32(kShip + 0x12, s2);
    owner_[size_t(slot_of(s2))] = 1;
    for (int i = 0; i < n; ++i) {
        const uint32_t c = allocate();
        if (!c)
            break;
        for (uint32_t b = 0; b < kRecord; ++b)
            put8(c + b, u8(companions[i] + b));
        const uint32_t tail = u32(0xA84);
        put32(0xA84, c);
        put32(c + 0xE, tail);
        put32(c + 0x12, kSentinel);
        put32(tail + 0x12, c);
        owner_[size_t(slot_of(c))] = 1;
    }
    // The second player starts as the game starts the first one, with no weapon yet and the right panel.
    size_t off = 0;
    for (const Range& r : kVars) {
        for (uint32_t i = 0; i < r.len; ++i)
            vars_[off + i] = u8(r.addr + i);
        off += r.len;
    }
    std::memset(var(0xC66), 0, 42);
    var(0x428)[1] = 1;
    prev_stick_ = {};
    active_ = true;
}

// A ship beside the other one, with the trail its companions follow. At the start of a level and after a loss.
// The first player's variables are in place when it is called for it (never from inside the second player's code).
void TwoPlayer::place_ship(bool second) {
    if (!active_)
        return;
    const uint32_t mine = second ? p2rec() : p1rec(), other = second ? p1rec() : p2rec();
    const int xo = int(u16(other + 0x20));
    int x = xo + 0x50;
    if (x > 0x110)
        x = xo - 0x50;
    const uint16_t y = 0xB0, scroll = u16(0xCD0);
    put16(mine + 0x20, uint16_t(x));
    put16(mine + 0x24, y);
    auto set16 = [&](uint32_t a, uint16_t v) {
        if (second)
            set_pvar16(a, v);
        else
            put16(a, v);
    };
    for (uint32_t i = 0; i < 4; ++i) {
        set16(0x46C + 4 * i, uint16_t(x));
        set16(0x46E + 4 * i, y);
    }
    for (uint32_t i = 0; i < 17; ++i) {
        set16(0x47C + 6 * i, scroll);
        set16(0x47E + 6 * i, uint16_t(x));
        set16(0x480 + 6 * i, y);
    }
    set16(0xCDE, 0);
    set16(0xCDA, 0);
    set16(0xE06, 8);
}

// The first ship was lost and has ships left, while the second one plays on: it comes back at once, as the second
// one does, instead of the original's new world and "GET READY" banner (which would stop the other player).
void TwoPlayer::respawn_first_player() {
    put8(0xD84, 0);
    put16(0x42E, 0);
    put16(0x430, 0);
    put16(0x434, 0);
    put8(0xA6B, 0xFF);
    place_ship(false);
    immune_until_[0] = m_->frame + kImmuneFrames;
}

// After the level's objects were cleared (the first player lost a ship, or a new level began): the second player's
// weapons went with them, so they are made again from the inventory, as the game does for the first player ($6D74).
bool TwoPlayer::rebuild_second_player() {
    if (!active_ || p2_out_ || in_p2_)
        return false;
    // The second ship was falling apart when the first one's world was cleared: that loss is counted now.
    if (*var(0xD84) && !charge_second_life())
        return false;
    std::memset(var(0xC66), 0, 42);
    std::memcpy(var(0xC9A), var(0xCA6), 4); // the money of the start of the level
    *var(0xD84) = 0;
    set_pvar16(0x430, 0);
    set_pvar16(0x42E, 0);
    place_second_ship();
    return true;
}

// Runs game routines with the second player's variables in place, from a trap that stands at `resume`: each routine is
// called as the trapped instruction's address, so its return lands on the trap again, which starts the next one. When
// the list is done the trap lets its own instruction run.
void TwoPlayer::start_chain(Machine& m, uint32_t resume, std::initializer_list<uint32_t> routines, bool long_call,
                            std::function<void(Machine&)> done) {
    chain_ = {};
    chain_.resume = resume;
    for (uint32_t r : routines)
        chain_.list[size_t(chain_.n++)] = r;
    chain_.running = true;
    chain_.long_call = long_call;
    chain_.done = std::move(done);
    enter(long_call);
    step_chain(m);
}

bool TwoPlayer::step_chain(Machine& m) {
    if (chain_.i < chain_.n) {
        const uint32_t r = chain_.list[size_t(chain_.i++)];
        if ((r & kIfNashwanFlag) && !u16(kNashwanTimer))
            return step_chain(m);
        if (r & kSetHudFlag)
            put8(0xA6B, 0xFF);
        if (r & kShopLoadFlag) {
            put32(0x6C, 0x2098); // (the loader's own vertical-blank routine)
            m.set_dreg(0, u16(0x91FE));
            m.set_dreg(1, u16(0x9200));
            m.set_areg(0, 0x54E00);
        }
        if (!(r & kRunsOnFlag)) {
            const uint32_t sp = m.areg(7) - 4;
            m.set_areg(7, sp);
            m.write32(sp, chain_.resume);
        }
        uint32_t at = r & 0xFFFFFF;
        if (at == kNashwanStart) { // a trap is not reached by the jump of another one: its work is done here
            nashwan_begin(in_p2_ ? 1 : 0);
            at = kNashwanArm;
        }
        m.set_pc(at);
        return true;
    }
    chain_.running = false;
    leave();
    if (chain_.done) {
        auto done = std::move(chain_.done);
        chain_.done = nullptr;
        done(m);
    }
    return false;
}

// A ship of the second player is lost ($7AE4's work for the first one): the energy is full again and the ship comes
// back at once, or the player is out when it was the last.
bool TwoPlayer::charge_second_life() {
    *pvar(0xA02) = 0;
    set_pvar16(0xC64, 1);
    set_pvar16(0xCC6, 0x27);
    put8(0xA6B, 0xFF);
    const uint16_t ships = uint16_t(std::max(0, int(pvar16(0xCCA)) - 1));
    set_pvar16(0xCCA, ships);
    if (ships) {
        *pvar(0xD84) = 0;
        set_pvar16(0x430, 0);
        set_pvar16(0x42E, 0);
        place_second_ship();
        immune_until_[1] = m_->frame + kImmuneFrames;
    } else {
        p2_out_ = true;
        hide_ship(true);
    }
    return ships != 0;
}

// The second ship was lost and its explosion has ended ($A02 came up in its handler, as for the first one at $7AE4).
void TwoPlayer::second_ship_lost(Machine& m) {
    const bool alive = charge_second_life();
    const bool ends = !alive && p1_out_;
    // The first player is out, so this is a one-player game now: the game shows its banner when the player comes back.
    if (alive && p1_out_)
        banner_pending_ = true;
    // Both players are out: the first one's game over (and the offer to continue) is the game's own, as if the ship it
    // had just lost were its last.
    start_chain(m, kUpdateReturn, {0x176E}, false, [this, ends](Machine&) {
        if (!ends)
            return;
        put8(0xA02, 1);
        put16(0xCCA, 1);
    });
}

// A player who is out: the ship and the companions draw nothing and the ship's box lies where nothing can touch it.
void TwoPlayer::hide_ship(bool second) {
    const uint32_t ship = second ? p2rec() : p1rec();
    put32(ship + 6, kHidden);
    if (!second)
        for (int i = 0; i < 4; ++i)
            put16(ship + 0x36 + 2 * i, uint16_t(0x7000 + (i & 1)));
    for (uint32_t s = 0; s < kPoolCount; ++s)
        if ((owner_[s] != 0) == second) {
            const uint32_t r = kPool + s * kRecord;
            if (u16(r) == 0xC4)
                put32(r + 6, kHidden);
        }
}

// "Continue" after both were out: the second player starts again too, as the first one does at $7B28.
void TwoPlayer::revive_second_player() {
    p1_out_ = false;
    p2_out_ = false;
    set_pvar16(0xCCA, 3);
    set_pvar16(0xCC6, 0x27);
    set_pvar16(0xC64, 1);
    std::memset(var(0xC92), 0, 8); // the score
    std::memset(var(0xD7C), 0, 7); // the flags of the bought items
    *var(0xD84) = 0;
    set_pvar16(0x430, 0);
    set_pvar16(0x42E, 0);
    put8(0xA6B, 0xFF);
}

bool TwoPlayer::install(Machine& m, std::string& why) {
    m_ = &m;
    for (const Check& c : kChecks) {
        if (m.read16(c.addr) != c.word) {
            char at[16];
            std::snprintf(at, sizeof at, "%X", c.addr);
            why = std::string("the game code at $") + at + " is not the canonical build's";
            return false;
        }
    }
    // The menu: "2 players" starts one game that has the second ship instead of the alternating turns.
    m.add_trap(0x8DBA, [this](Machine& mm) {
        requested_ = (mm.dreg(0) & 0xFFFF) == 2;
        if (requested_ && enabled_)
            mm.set_dreg(0, (mm.dreg(0) & 0xFFFF0000u) | 1);
    });
    // The world of a new game exists: the second ship joins it, with a gun of its own (the game's routine for it,
    // $4AFC) and its panel of ships left ($176E), then a drawn energy bar.
    m.add_trap(0x6C9E, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x6C9E) {
            step_chain(mm);
            return;
        }
        const bool want = requested_ && enabled_;
        requested_ = false;
        active_ = false;
        if (!want)
            return;
        create_second_ship();
        if (!active_)
            return;
        start_chain(mm, 0x6C9E, {0x4AFC, 0x176E, kSetHudFlag | 0x16BE}, false,
                    [this](Machine& m2) { place_second_ship(); });
    });
    // The HUD: once a step the game draws the score and the energy bar of the first player ($7906); the second player's
    // are drawn first, with their variables in place and the panel's side set.
    m.add_trap(0x7906, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x7906) {
            step_chain(mm);
            return;
        }
        if (!active_ || in_p2_)
            return;
        spawn_twins();
        hud_flag_ = u8(0xA6B);
        const bool dirty = hud_flag_ != 0;
        auto restore = [this](Machine&) { put8(0xA6B, hud_flag_); };
        if (dirty)
            start_chain(mm, 0x7906, {0x6766, kSetHudFlag | 0x16BE}, false, restore);
        else
            start_chain(mm, 0x7906, {0x6766}, false, restore);
    });
    // Each level start and each respawn of the first ship ($6D9C has just placed it and made its weapons again): the
    // second player's weapons are made again too.
    m.add_trap(0x6EF2, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x6EF2) {
            step_chain(mm);
            return;
        }
        if (!rebuild_second_player())
            return;
        start_chain(mm, 0x6EF2, {0x6D74, kIfNashwanFlag | kNashwanStart, kSetHudFlag | 0x16BE});
    });
    // The per-step routine of the player's own timers ($6372): the weapon's fire period, the ship's state, the timers
    // of the special weapons. The second player's runs first.
    m.add_trap(0x791C, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x791C) {
            step_chain(mm);
            return;
        }
        if (!active_ || in_p2_)
            return;
        start_chain(mm, 0x791C, {0x6372});
    });
    // The level's data and scroll are set up ($6F94): the start of the game and of each level.
    m.add_trap(0x6FE6, [this](Machine&) {
        twins_.clear();
        place_second_ship();
    });
    // The level's objects are cleared ($6D22): the carriers still to come go with them, and the second player's weapons
    // come back from where Super Nashwan Power put them, to be cleared with the rest (the game does it for the first).
    m.add_trap(0x6D22, [this](Machine&) {
        twins_.clear();
        if (active_ && !in_p2_)
            nashwan_end(1);
    });
    // Super Nashwan Power starts and ends for the player whose variables are in place.
    m.add_trap(kNashwanStart, [this](Machine& mm) {
        if (!active_)
            return;
        nashwan_begin(in_p2_ ? 1 : 0);
        mm.set_pc(kNashwanArm);
    });
    m.add_trap(kNashwanEnd, [this](Machine& mm) {
        if (!active_)
            return;
        nashwan_end(in_p2_ ? 1 : 0);
        mm.do_rts();
    });
    // The only player left lost a ship: "GET READY PLAYER n", here at the place in the step where the game shows it for
    // the first player ($7AE4 is where it tests that the ship was lost), but without a new world. The second player's
    // stick answers the banner.
    m.add_trap(0x7AE4, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x7AE4) {
            step_chain(mm);
            return;
        }
        if (!active_ || in_p2_ || !banner_pending_ || p2_out_)
            return;
        banner_pending_ = false;
        shop_p2_ = true;
        start_chain(mm, 0x7AE4, {0x6E38}, true, [this](Machine& m2) {
            shop_p2_ = false;
            immune_until_[1] = m2.frame + kImmuneFrames; // the blinking starts when the banner is gone
        });
    });
    // The first ship is out and the game's own scroll code would wait for it: it keeps its pace.
    // (Handled in on_update_call.) A ship that explodes stops the scroll ($5F0E): not while the other player flies on.
    m.add_trap(0x5F0E, [this](Machine& mm) {
        if (!active_ || in_p2_ || p2_out_ || *var(0xD84))
            return;
        put16(0xCDA, u16(0xCCC));
        mm.set_pc(0x5F12);
    });
    // The first player's shop module has returned (inside the loader at $8FF2, before it reloads the level): the second
    // player's shop follows at once, in the same loader session, so no loading screen comes between the two shops. The
    // module is read in again and run with the second player's variables and stick; the loader's one reload follows.
    m.add_trap(0x9060, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x9060) {
            step_chain(mm);
            return;
        }
        if (!active_ || in_p2_ || p1_out_ || p2_out_ || shop_p2_)
            return;
        if (u8(0x8FEC)) // the ending: no shop ($A07 alone is a finished level, whose shop both players get)
            return;
        p2_shop_done_ = true;
        shop_p2_ = true;
        start_chain(mm, 0x9060, {0x8F9A, kShopLoadFlag | 0x8FD2, kRunsOnFlag | 0x9056}, true,
                    [this](Machine&) { shop_p2_ = false; });
    });
    // The first player's shop has ended: the second player's panel is redrawn after the shop (and, when the first
    // player was out and had no shop, the second player's own shop runs here).
    m.add_trap(0x7C2C, [this](Machine& mm) {
        if (chain_.running && chain_.resume == 0x7C2C) {
            step_chain(mm);
            return;
        }
        if (!active_ || p2_out_ || in_p2_)
            return;
        shop_p2_ = true;
        if (p2_shop_done_) {
            p2_shop_done_ = false;
            start_chain(mm, 0x7C2C, {kIfNashwanFlag | kNashwanStart, 0x176E}, true,
                        [this](Machine&) { shop_p2_ = false; });
            return;
        }
        start_chain(mm, 0x7C2C, {0x8FF2, kIfNashwanFlag | kNashwanStart, 0x176E}, true,
                    [this](Machine&) { shop_p2_ = false; });
    });
    // The "Z" pick-up flashes the screen for 30 frames, waiting for each on the frame counter ($41C). The second ship's
    // handlers run with the interrupts masked, where the counter does not move: when that player takes it, the routine
    // is run as soon as their code has finished (on_update_return), with the interrupts on.
    m.add_trap(0x4926, [this](Machine& mm) {
        if (!active_ || !in_p2_ || in_long_)
            return;
        z_pending_ = true;
        mm.do_rts();
    });

    // The first player lost the last ship. While the second one still plays, the first is simply out: no game over and
    // no offer to continue yet, no new world, and the enemies aim at the second ship.
    m.add_trap(0x7B10, [this](Machine& mm) {
        if (!active_ || in_p2_ || p2_out_ || p1_out_)
            return;
        p1_out_ = true;
        hide_ship(false);
        mm.set_pc(0x7B72);
    });
    // The first player lost a ship and has others left ($7B08 tests them). The original starts the level over from its
    // checkpoint, with "GET READY PLAYER 1" and a wait for fire, which would stop the second player: here the ship just
    // comes back, blinking and immune. With the second player out the game's own flow stays (it is a one-player game).
    m.add_trap(0x7B08, [this](Machine& mm) {
        if (!active_ || in_p2_ || p1_out_ || p2_out_ || chain_.running || u16(0xCCA) == 0)
            return;
        respawn_first_player();
        mm.set_pc(0x7B72);
    });
    // A ship is lost: the game takes the newest weapon from the list of weapons ($5D48), skipping a level-0 main gun.
    // That list is shared, so it would take the other player's (the main gun of the one who did not die): only the
    // weapons of the player who died are looked at.
    m.add_trap(0x5D48, [this](Machine& mm) {
        if (!active_)
            return;
        const bool mine_p2 = in_p2_;
        uint32_t target = 0;
        int skipped = 0;
        uint32_t r = u32(0xAEA);
        for (int n = 0; n < 64 && r && u16(r); ++n, r = u32(r + 0x12)) {
            if (belongs_to_p2(r) != mine_p2)
                continue;
            if (!skipped && u16(r) == 0x94 && u16(r + 0x42) == 0) {
                skipped = 1;
                continue;
            }
            target = r;
            break;
        }
        if (!target) {
            mm.do_rts();
            return;
        }
        mm.set_areg(1, target);
        mm.set_pc(0x5D64); // the game's own removal and the new main gun when there is none ($5C3E, $5540)
    });
    // Damage to a ship (walls, anything that does not go through the hit tests): nothing while it is immune.
    m.add_trap(0x5D6E, [this](Machine& mm) {
        if (active_ && immune(in_p2_ ? 1 : 0))
            mm.do_rts();
    });
    // "Continue": the second player comes back with the first.
    m.add_trap(0x7B28, [this](Machine&) {
        if (active_ && !in_p2_)
            revive_second_player();
    });
    // The first player's shop is not held when they are out.
    m.add_trap(0x7C26, [this](Machine& mm) {
        if (active_ && p1_out_ && !in_p2_)
            mm.set_pc(0x7C2C);
    });

    // The game starts over (after a game over, or a new game from the menu): the two-ships game is over.
    m.add_trap(0x7800, [this](Machine&) {
        active_ = false;
        in_p2_ = false;
        p1_out_ = p2_out_ = false;
        shop_p2_ = p2_shop_done_ = false;
        banner_pending_ = false;
        twins_.clear();
        nashwan_[0] = {};
        nashwan_[1] = {};
        chain_ = {};
        z_pending_ = false;
    });

    // The banner's text is a fixed field of 20 characters at $8836 ("GET READY PLAYER n"); the game has just put the
    // player's digit at $8848. While both players are in, it names both. $7874 is where a new game shows it and $6E48
    // where the game shows it again after a loss.
    for (const uint32_t at : {0x7874u, 0x6E48u})
        m.add_trap(at, [this](Machine&) {
            if (!active_)
                return;
            const bool both = !p1_out_ && !p2_out_ && !shop_p2_;
            const char* text = both ? "READY PLAYER 1 AND 2" : " GET READY PLAYER _ ";
            const uint8_t digit = u8(0x8848);
            for (uint32_t k = 0; k < 20; ++k)
                put8(0x8836 + k, text[k] == '_' ? digit : uint8_t(text[k]));
        });
    // Which list the loops are on.
    m.add_trap(kUpdateEntry, [this](Machine& mm) {
        const uint32_t ret = mm.read32(mm.areg(7));
        list_ = -1;
        for (int i = 0; i < 5; ++i)
            if (ret == kUpdateCallers[i])
                list_ = i;
    });
    m.add_trap(kDrawEntry, [this](Machine& mm) {
        const uint32_t ret = mm.read32(mm.areg(7));
        list_ = -1;
        for (int i = 0; i < 5; ++i)
            if (ret == kDrawCallers[i])
                list_ = i;
    });
    // The shop lists what can be sold by walking the weapon list, which holds both players' weapons: only those of
    // the player who is shopping are listed. The address is in the shop's module, so the code there is checked.
    m.add_trap(0x55B10, [this](Machine& mm) {
        if (active_ && u32(0x55B02) == 0x22780AEA && u32(0x55B10) == 0x0C510094 && belongs_to_p2(mm.areg(1)) != in_p2_)
            mm.set_pc(0x55B30);
    });
    m.add_trap(kUpdateCall, [this](Machine& mm) { on_update_call(mm); });
    m.add_trap(0x3606, [this](Machine&) {
        ships_links_.clear();
        shots_links_.clear();
        top_links_.clear();
        top_lists_.clear();
        if (active_ && !in_p2_ && !p1_out_ && !p2_out_)
            split_draw_planes();
        if (on_top_ && !in_p2_)
            draw_ships_last();
    });
    // With the ships drawn last, every relinked list stays as it is until the last one has been drawn.
    m.add_trap(0x3616, [this](Machine&) {
        if (top_links_.empty())
            restore_links(ships_links_);
    });
    m.add_trap(0x3626, [this](Machine&) {
        if (top_links_.empty())
            restore_links(shots_links_);
    });
    m.add_trap(0x362E, [this](Machine&) { restore_draw_links(); });
    m.add_trap(kUpdateReturn, [this](Machine& mm) { on_update_return(mm); });
    m.add_trap(kDrawCall, [this](Machine& mm) {
        const uint32_t record = mm.areg(0);
        int list = list_;
        if (list == 4)
            for (const auto& [moved, own] : top_lists_)
                if (moved == record)
                    list = own;
        drawing_p2_ = active_ && list == 0 && belongs_to_p2(record);
        if (active_) {
            // Whatever the second player's code made and is drawn in the ships', weapons' or bullets' lists is theirs
            // and is tinted: the carriers' copies and the pick-ups are the level's.
            const int s = slot_of(record);
            const uint32_t update = u32(record + 2);
            bool blast = false;
            for (const uint32_t a : kBlasts)
                blast |= update == a;
            if (s >= 0)
                tinted_[size_t(s)] = belongs_to_p2(record) && (list == 0 || list == 1 || list == 3) &&
                                     update != 0x4634 && !blast && u32(record + 0xA) != kCarrierKill;
        }
        // A ship that has just come back blinks: its ship, companions and accessories are not drawn half of the time.
        if (active_ && (record == kShip || record == ship2_ || is_ship_part(record)) &&
            blink_off(belongs_to_p2(record) ? 1 : 0)) {
            drawing_p2_ = false;
            mm.set_pc(kDrawReturn);
        }
    });
    m.add_trap(kDrawReturn, [this](Machine&) { drawing_p2_ = false; });

    // The fire latch the weapons read is copied once a step, after the ships' update.
    m.add_trap(0x35E8, [this](Machine&) {
        if (!active_ || in_p2_)
            return;
        uint8_t* a01 = var(0xA01);
        uint8_t* a6a = var(0xA6A);
        *a6a = *a01;
        *a01 = 0;
    });
    // A new object: it is the second player's if the second player's code asked for it.
    m.add_trap(0x2434, [this](Machine& mm) {
        if (!active_)
            return;
        const int s = slot_of(mm.areg(0));
        if (s >= 0) {
            owner_[size_t(s)] = in_p2_ ? 1 : 0;
            seen_[size_t(s)] = 0;
            tinted_[size_t(s)] = 0;
        }
    });
    // The enemies' and pick-ups' tests against the ship.
    m.add_trap(0x5550, [this](Machine& mm) { hit_test_box(mm); });
    m.add_trap(0x556C, [this](Machine& mm) { hit_test_point(mm); });
    return true;
}

void TwoPlayer::split_draw_planes() {
    constexpr uint32_t kShipsEnd = 0xA76, kShotsEnd = 0xB9C, kFlame = 0x40;
    auto records = [this](uint32_t sentinel) {
        std::vector<uint32_t> out;
        for (uint32_t r = u32(sentinel + 0x12); r != sentinel && u16(r) && out.size() < 160; r = u32(r + 0x12))
            out.push_back(r);
        return out;
    };
    auto link = [this](std::vector<std::pair<uint32_t, uint32_t>>& undo, uint32_t at, uint32_t value) {
        if (u32(at) == value)
            return;
        undo.emplace_back(at, u32(at));
        put32(at, value);
    };
    std::vector<uint32_t> ships[2], weapons[2], flames, shots;
    for (const uint32_t r : records(kShipsEnd))
        ships[belongs_to_p2(r)].push_back(r);
    for (const uint32_t r : records(kWeaponsEnd))
        weapons[belongs_to_p2(r)].push_back(r);
    if (ships[0].empty() || ships[1].empty())
        return;
    // A side pod's flame is an object of the shots' list; it goes with its pod.
    for (const uint32_t r : records(kShotsEnd)) {
        const bool flame =
            u16(r) == kFlame && std::find(weapons[1].begin(), weapons[1].end(), u32(r + 0x2A)) != weapons[1].end();
        (flame ? flames : shots).push_back(r);
    }
    std::vector<uint32_t> middle = weapons[1];
    middle.insert(middle.end(), flames.begin(), flames.end());
    middle.insert(middle.end(), ships[0].begin(), ships[0].end());
    middle.insert(middle.end(), weapons[0].begin(), weapons[0].end());
    auto chain = [&](std::vector<std::pair<uint32_t, uint32_t>>& undo, uint32_t sentinel,
                     const std::vector<uint32_t>& list) {
        uint32_t at = sentinel + 0x12;
        for (const uint32_t r : list) {
            link(undo, at, r);
            at = r + 0x12;
        }
        link(undo, at, sentinel);
    };
    if (!flames.empty())
        chain(shots_links_, kShotsEnd, shots); // before the flames' own links change
    chain(ships_links_, kShipsEnd, ships[1]);
    chain(ships_links_, kWeaponsEnd, middle);
}

void TwoPlayer::draw_ships_last() {
    constexpr uint32_t kShipsEnd = 0xA76, kShotsEnd = 0xB9C, kLastEnd = 0xBFE, kFlame = 0x40;
    auto records = [this](uint32_t sentinel) {
        std::vector<uint32_t> out;
        for (uint32_t r = u32(sentinel + 0x12); r != sentinel && u16(r) && out.size() < 160; r = u32(r + 0x12))
            out.push_back(r);
        return out;
    };
    auto chain = [this](uint32_t sentinel, const std::vector<uint32_t>& list) {
        uint32_t at = sentinel + 0x12;
        auto link = [this, &at](uint32_t value) {
            if (u32(at) == value)
                return;
            top_links_.emplace_back(at, u32(at));
            put32(at, value);
        };
        for (const uint32_t r : list) {
            link(r);
            at = r + 0x12;
        }
        link(sentinel);
    };
    const std::vector<uint32_t> ships = records(kShipsEnd), weapons = records(kWeaponsEnd);
    if (ships.empty() && weapons.empty())
        return;
    // A side pod's flame is an object of the shots' list; it stays above its pod.
    std::vector<uint32_t> flames, shots;
    for (const uint32_t r : records(kShotsEnd)) {
        const bool flame =
            u16(r) == kFlame && std::find(weapons.begin(), weapons.end(), u32(r + 0x2A)) != weapons.end();
        (flame ? flames : shots).push_back(r);
    }
    std::vector<uint32_t> last = records(kLastEnd);
    auto add = [this, &last](const std::vector<uint32_t>& from, int list) {
        for (const uint32_t r : from) {
            last.push_back(r);
            top_lists_.emplace_back(r, list);
        }
    };
    add(ships, 0);
    add(weapons, 1);
    add(flames, 3);
    if (!flames.empty())
        chain(kShotsEnd, shots); // before the flames' own links change
    chain(kShipsEnd, {});
    chain(kWeaponsEnd, {});
    chain(kLastEnd, last);
}

void TwoPlayer::restore_draw_links() {
    restore_links(top_links_); // the last relinking first
    restore_links(ships_links_);
    restore_links(shots_links_);
    top_lists_.clear();
}

void TwoPlayer::restore_links(std::vector<std::pair<uint32_t, uint32_t>>& links) {
    for (auto it = links.rbegin(); it != links.rend(); ++it)
        put32(it->first, it->second);
    links.clear();
}

void TwoPlayer::frame_start(const Machine::Stick& stick) {
    if (!active_ || in_p2_)
        return;
    if (p1_out_) { // the first ship is gone: the enemies aim where the second one is
        put16(kShip + 0x20, u16(ship2_ + 0x20));
        put16(kShip + 0x24, u16(ship2_ + 0x24));
    }
    const Machine::Stick s = p2_out_ ? Machine::Stick{} : stick;
    const uint8_t n =
        uint8_t((s.up ? 1 : 0) | (s.down ? 2 : 0) | (s.left ? 4 : 0) | (s.right ? 8 : 0) | (s.fire ? 0x80 : 0));
    uint8_t* a00 = var(0xA00);
    uint8_t* a01 = var(0xA01);
    if (n != *a00) {
        // The game's own latch ($2136): a fire press, while the last one has been taken.
        if (!*a01 && (n & 0x80) && !(*a00 & 0x80))
            *a01 = 0xFF;
        *a00 = n;
    }
}

void TwoPlayer::note_ship_move(uint32_t record) {
    moving_ = 0;
    if (!collide_ || list_ != 0 || in_p2_ || (record != kShip && record != ship2_))
        return;
    moving_ = record;
    moving_from_[0] = int16_t(u16(record + 0x20));
    moving_from_[1] = int16_t(u16(record + 0x24));
    for (uint32_t i = 0; i < 4; ++i)
        moving_from_[2 + i] = int16_t(u16(record + 0x36 + 2 * i));
}

// A ship has just moved: what of the move would take it into the other ship is taken back, each axis on its own, so
// that it slides along the other one. Ships that already overlapped (one has just come back) are left to part.
void TwoPlayer::stop_at_other_ship() {
    const uint32_t record = moving_;
    moving_ = 0;
    if (!record || in_p2_ || p1_out_ || p2_out_ || immune(0) || immune(1))
        return;
    const uint32_t other = record == kShip ? ship2_ : kShip;
    int box[4], wall[4];
    for (uint32_t i = 0; i < 4; ++i) {
        box[i] = int16_t(u16(record + 0x36 + 2 * i));
        wall[i] = int16_t(u16(other + 0x36 + 2 * i));
    }
    const int x = int16_t(u16(record + 0x20)), y = int16_t(u16(record + 0x24));
    const int dx = x - moving_from_[0], dy = y - moving_from_[1];
    if ((!dx && !dy) || std::abs(dx) > 16 || std::abs(dy) > 16)
        return; // still, or put somewhere else
    auto hits = [&wall](int x1, int y1, int x2, int y2) {
        return x1 <= wall[2] && x2 >= wall[0] && y1 <= wall[3] && y2 >= wall[1];
    };
    const auto& was = moving_from_;
    if (!hits(box[0], box[1], box[2], box[3]) || hits(was[2], was[3], was[4], was[5]))
        return;
    int backx = 0, backy = 0;
    if (!hits(box[0] - dx, box[1], box[2] - dx, box[3]))
        backx = dx;
    else if (!hits(box[0], box[1] - dy, box[2], box[3] - dy))
        backy = dy;
    else
        backx = dx, backy = dy;
    put16(record + 0x20, uint16_t(x - backx));
    put16(record + 0x24, uint16_t(y - backy));
    for (uint32_t i = 0; i < 4; ++i)
        put16(record + 0x36 + 2 * i, uint16_t(box[i] - (i & 1 ? backy : backx)));
}

void TwoPlayer::on_update_call(Machine& m) {
    in_update_ = true;
    if (!active_)
        return;
    const uint32_t record = m.areg(0);
    note_ship_move(record);
    if (list_ == 1 && u32(record + 0xA) == kCarrierKill)
        note_carrier(record);
    if (!belongs_to_p2(record)) {
        if (p1_out_ && list_ == 0) {
            if (record == kShip)
                put16(0xCDA, u16(0xCCC)); // the ship that sets the scroll's pace is not there
            m.set_pc(kUpdateReturn);
        }
        return;
    }
    if (p2_out_ && list_ == 0) { // nothing of the lost player runs any more
        m.set_pc(kUpdateReturn);
        return;
    }
    enter();
    // The ship runs on the record the game's code names; its other parts do not care.
    if (record == ship2_) {
        m.set_areg(0, kShip);
        ship_call_ = true;
    }
}

void TwoPlayer::on_update_return(Machine& m) {
    if (chain_.running && chain_.resume == kUpdateReturn) {
        step_chain(m);
        return;
    }
    in_update_ = false;
    if (in_p2_ && ship_call_ && u8(0xA02)) {
        ship_call_ = false;
        second_ship_lost(m);
        return; // the chain's last step leaves
    }
    ship_call_ = false;
    leave();
    stop_at_other_ship();
    if (z_pending_ && !in_p2_) { // it returns here, where this trap lets the loop go on
        z_pending_ = false;
        const uint32_t sp = m.areg(7) - 4;
        m.set_areg(7, sp);
        m.write32(sp, kUpdateReturn);
        m.set_pc(0x4926);
    }
}

// $5550: A0 is an enemy or a pick-up; the answer is in Z (clear = it touches the ship).
void TwoPlayer::hit_test_box(Machine& m) {
    if (!active_ || in_p2_ || !in_update_)
        return;
    const uint32_t a0 = m.areg(0);
    int16_t enemy[4], mine[4], other[4];
    for (int i = 0; i < 4; ++i) {
        enemy[i] = int16_t(u16(a0 + 0x36 + 2 * i));
        mine[i] = int16_t(u16(kShip + 0x36 + 2 * i));
        other[i] = int16_t(u16(ship2_ + 0x36 + 2 * i));
    }
    const bool first_immune = immune(0);
    if (!first_immune && !u16(0x430) && overlap(enemy, mine))
        return; // the first ship: the game's own test says so
    const uint8_t* inv = var(0x430);
    if (p2_out_ || immune(1) || inv[0] || inv[1] || !overlap(enemy, other)) {
        if (first_immune) { // no hit: what the game's own test answers for a ship that cannot be hit ($5568)
            m.set_dreg(4, 0);
            cpu::cpu.z = 1;
            cpu::cpu.n = cpu::cpu.v = cpu::cpu.c = 0;
            m.do_rts();
        }
        return;
    }
    enter();
    for (int i = 0; i < 4; ++i) {
        m.set_dreg(i, uint32_t(int32_t(enemy[i])));
        m.set_dreg(4 + i, uint32_t(int32_t(other[i])));
    }
    cpu::cpu.z = 0;
    m.do_rts();
}

// $556C: the point (D0, D1) against the ship; D4 = -1 and Z clear for a hit.
void TwoPlayer::hit_test_point(Machine& m) {
    if (!active_ || in_p2_ || !in_update_)
        return;
    const int16_t x = int16_t(m.dreg(0)), y = int16_t(m.dreg(1));
    auto inside = [&](uint32_t ship) {
        const int16_t x1 = int16_t(u16(ship + 0x36)), y1 = int16_t(u16(ship + 0x38)), x2 = int16_t(u16(ship + 0x3A)),
                      y2 = int16_t(u16(ship + 0x3C));
        return !(x1 > x || x2 < x || y1 > y || y2 < y);
    };
    const bool first_immune = immune(0);
    if (!first_immune && !u16(0x430) && inside(kShip))
        return;
    const uint8_t* inv = var(0x430);
    if (p2_out_ || immune(1) || inv[0] || inv[1] || !inside(ship2_)) {
        if (first_immune) { // no hit ($558E)
            m.set_dreg(4, 0);
            cpu::cpu.z = 1;
            cpu::cpu.n = cpu::cpu.v = cpu::cpu.c = 0;
            m.do_rts();
        }
        return;
    }
    enter();
    m.set_dreg(4, 0xFFFFFFFFu);
    cpu::cpu.n = 1;
    cpu::cpu.z = 0;
    cpu::cpu.v = 0;
    cpu::cpu.c = 0;
    m.do_rts();
}

// A carrier (the object that is shot to release a power-up) is seen for the first time: its twin is due two seconds
// later, 20 pixels lower. The twin is run by the other player's side, so the power-up it releases is the other player's
// to take.
void TwoPlayer::note_carrier(uint32_t record) {
    const int slot = slot_of(record);
    if (slot < 0 || seen_[size_t(slot)] || p1_out_ || p2_out_)
        return;
    seen_[size_t(slot)] = 1;
    Twin t;
    t.due = m_->frame + kTwinDelay;
    t.owner = owner_[size_t(slot)] ? 0 : 1;
    uint32_t r = record;
    for (int n = 0; n < 200 && r >= kPool; ++n)
        r = u32(r + 0x12);
    if (r >= kPool)
        return; // not a list the loops know
    t.sentinel = r;
    for (uint32_t i = 0; i < kRecord; ++i)
        t.data[i] = u8(record + i);
    twins_.push_back(t);
}

// Called once a step before the objects run: the carriers whose time has come are made, at the end of their list.
void TwoPlayer::spawn_twins() {
    if (twins_.empty())
        return;
    if (p1_out_ || p2_out_) {
        twins_.clear();
        return;
    }
    for (size_t i = 0; i < twins_.size();) {
        const Twin& t = twins_[i];
        if (m_->frame < t.due) {
            ++i;
            continue;
        }
        if (const uint32_t a = allocate()) {
            for (uint32_t b = 0; b < kRecord; ++b)
                if (b < 0xE || b >= 0x16)
                    put8(a + b, t.data[b]);
            const uint16_t y = u16(a + 0x24);
            put16(a + 0x24, uint16_t(std::min<uint32_t>(y + kTwinDrop, 0xB0)));
            const uint32_t tail = u32(t.sentinel + 0xE);
            put32(a + 0xE, tail);
            put32(a + 0x12, t.sentinel);
            put32(tail + 0x12, a);
            put32(t.sentinel + 0xE, a);
            const int s = slot_of(a);
            if (s >= 0) {
                owner_[size_t(s)] = uint8_t(t.owner);
                seen_[size_t(s)] = 2;
            }
        }
        twins_.erase(twins_.begin() + std::ptrdiff_t(i));
    }
}

void TwoPlayer::set_money(uint32_t v) {
    if (!active_)
        return;
    for (uint32_t i = 0; i < 4; ++i) {
        const uint8_t b = uint8_t(v >> (24 - 8 * i));
        put8(0xC9A + i, b);  // whoever's money is in the game's place...
        *var(0xC9A + i) = b; // ...and the other player's in the side store
    }
}

} // namespace x2
