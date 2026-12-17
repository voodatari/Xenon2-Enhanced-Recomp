// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Two ships at once.
//
// The disk game only has alternating turns: its second player waits while the first one plays. Here the second player
// (joystick port 1: the WASD keys or a second pad) flies beside the first in the same level, with the ship, the
// companions and the shots of its own and its own score, money, weapons, energy and ships.
//
// How it works: the game runs ONE ship and ONE set of player variables. The second player's copy of those variables is
// kept here, and each time the game's object loop runs something that belongs to the second player (its ship, its
// companions, its shots) the two sets are exchanged for the length of that call, with the interrupts masked, so the
// game's own code runs unchanged on the second player's numbers. The same exchange happens in the middle of an enemy's
// or a pick-up's update when its hit test finds the second ship, so the damage, the money and the power-ups go to
// the second player. The routines that draw the second player's panel and run the second player's shop are the game's
// own, called with the second player's variables in place. See docs/re-notes/two-ships.md.
#pragma once
#include "machine.h"

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace x2 {

class TwoPlayer {
public:
    // Puts the traps in a machine that holds the canonical disk build (checked by its bytes). False with the reason
    // when this build is another one.
    bool install(Machine& m, std::string& why);

    // The option: with it on, "2 PLAYER GAME" in the menu starts the game with the two ships.
    void set_enabled(bool on) { enabled_ = on; }
    // The option: the two ships are solid to each other (off: one flies over the other).
    void set_collide(bool on) { collide_ = on; }
    // The option (also for one player): the ships and their accessories are drawn above everything else. The game draws
    // them first, so a big enemy they fly over hides them.
    void set_ships_on_top(bool on) { on_top_ = on; }

    // The second player's stick for the next frame (the main loop calls it once per emulated frame, before it).
    void frame_start(const Machine::Stick& stick);

    // The two-ships game is running.
    bool active() const { return active_; }
    // The second player is in the shop: the stick of port 2, which the game reads, must be theirs.
    bool shop_p2() const { return active_ && shop_p2_; }
    // True while the draw loop draws something of the second player (ship, companions, shots).
    bool drawing_p2() const { return drawing_p2_; }
    // The second player's ship record, 0 when there is none.
    uint32_t ship2() const { return active_ ? ship2_ : 0; }
    // The record is the second player's ship or one of its companions (they are drawn tinted).
    bool is_second_ship(uint32_t record) const;
    // True while the second player's variables are in the game's place.
    bool in_p2() const { return in_p2_; }
    bool tint_shots = true; // false: the second player's shots (not its missiles) keep the game's colours
    // The second player has no ship left.
    bool p2_out() const { return active_ && p2_out_; }
    // The cheat "infinite money": both players' money is set to the value (the first player's is the game's, the
    // second's is kept here).
    void set_money(uint32_t v);
    // The first player has no ship left and the second one flies on.
    bool p1_out() const { return active_ && p1_out_; }

private:
    Machine* m_ = nullptr;
    bool enabled_ = false;
    bool collide_ = false;
    bool on_top_ = false;
    std::vector<std::pair<uint32_t, uint32_t>> top_links_; // address, value to put back
    std::vector<std::pair<uint32_t, int>> top_lists_;      // records drawn with the last list, and their own list
    void draw_ships_last();
    void restore_draw_links();
    uint32_t moving_ = 0;                  // the ship whose update is running
    std::array<int16_t, 6> moving_from_{}; // its x, y and hit box before it
    void note_ship_move(uint32_t record);
    void stop_at_other_ship();
    bool requested_ = false; // "2 PLAYER" was chosen in the menu
    bool active_ = false;    // the second ship exists in the running game
    bool p2_out_ = false;    // the second player lost the last ship
    bool p1_out_ = false;    // the first player lost the last ship while the second one still plays
    bool in_p2_ = false;     // the second player's variables are in place
    bool z_pending_ = false; // the second player took a "Z" pick-up, whose routine is still to run
    bool in_long_ = false;   // ... for a long call (the shop): the interrupts run and the stick is the live one
    bool shop_p2_ = false;
    bool p2_shop_done_ = false; // the second player's shop already ran inside the first player's loader session
    bool in_update_ = false;    // inside a call of the update loop
    bool ship_call_ = false;    // ... and it is the second ship's own handler
    bool drawing_p2_ = false;
    struct Chain {
        uint32_t resume = 0;
        std::array<uint32_t, 6> list{};
        int n = 0, i = 0;
        bool running = false, long_call = false;
        std::function<void(Machine&)> done;
    } chain_;
    uint8_t hud_flag_ = 0;
    int list_ = -1; // the object list the loop is on (0 ships, 1 enemies, 2 shots, 3, 4)
    uint16_t saved_sr_ = 0;
    uint32_t ship2_ = 0;                // the second ship's record (a slot of the object pool)
    std::array<uint8_t, 0x200> vars_{}; // the other player's variables while they are not in place
    std::array<uint8_t, 160> owner_{};  // per pool slot: 1 = the second player's
    std::array<uint8_t, 160> tinted_{}; // per pool slot: drawn tinted (set when it is drawn)
    Machine::Stick prev_stick_;
    bool banner_pending_ = false; // the survivor lost a ship while the other player is out: "GET READY PLAYER n" is due
    // Carriers (the objects that are shot to release a power-up) come in pairs: a copy of each one appears two seconds
    // later, 20 pixels lower, and the power-up it releases is the other player's.
    static constexpr uint32_t kTwinDelay = 100; // frames (two seconds)
    static constexpr uint32_t kTwinDrop = 20;   // pixels: a carrier is 16 high, so a few pixels of gap
    struct Twin {
        uint32_t due = 0;      // the frame it appears at
        uint32_t sentinel = 0; // the end record of the object list the original is in
        int owner = 0;         // 1 = the second player's
        std::array<uint8_t, 0x62> data{};
    };
    std::vector<Twin> twins_;
    std::array<uint8_t, 160> seen_{}; // per pool slot: 0 = not seen yet, 1 = its twin is scheduled, 2 = it is a twin
    void note_carrier(uint32_t record);
    void spawn_twins();

    uint8_t u8(uint32_t a) const;
    uint16_t u16(uint32_t a) const;
    uint32_t u32(uint32_t a) const;
    void put8(uint32_t a, uint8_t v);
    void put16(uint32_t a, uint16_t v);
    void put32(uint32_t a, uint32_t v);
    int slot_of(uint32_t record) const; // pool slot of a record, -1 outside the pool
    bool belongs_to_p2(uint32_t record) const;
    bool is_ship_part(uint32_t record) const;
    uint32_t allocate();
    uint8_t* var(uint32_t addr);  // a variable of the player that is NOT in place
    uint8_t* pvar(uint32_t addr); // a variable of the second player, wherever it is now
    uint32_t p1rec() const {
        return in_p2_ ? ship2_ : 0x3F01C;
    } // the first ship's record, wherever its contents are now
    uint32_t p2rec() const { return in_p2_ ? 0x3F01C : ship2_; }
    uint16_t pvar16(uint32_t addr) {
        uint8_t* p = pvar(addr);
        return uint16_t(p[0] << 8 | p[1]);
    }
    void set_pvar16(uint32_t addr, uint16_t v) {
        uint8_t* p = pvar(addr);
        p[0] = uint8_t(v >> 8);
        p[1] = uint8_t(v);
    }
    void create_second_ship();
    void place_ship(bool second); // beside the other one, with its trail
    void place_second_ship() { place_ship(true); }
    void respawn_first_player(); // the first ship comes back at once, as the second one does (no new world, no banner)
    // A ship that has just come back is immune and blinks for two seconds.
    static constexpr uint32_t kImmuneFrames = 100;
    uint32_t immune_until_[2] = {0, 0}; // the frame at which each player's immunity ends (0: first player, 1: second)
    bool immune(int who) const { return m_ && m_->frame < immune_until_[who]; }
    bool blink_off(int who) const { return immune(who) && ((immune_until_[who] - m_->frame) / 6) % 2 == 1; }
    bool
    rebuild_second_player(); // after the level's objects were cleared: the weapons of the second player's inventory
    void enter(bool long_call = false);
    void leave();
    void swap_context();
    void start_chain(Machine& m, uint32_t resume, std::initializer_list<uint32_t> routines, bool long_call = false,
                     std::function<void(Machine&)> done = {});
    bool step_chain(Machine& m);
    void second_ship_lost(Machine& m);
    bool charge_second_life(); // the second ship is lost: a ship less, the energy back; false when none is left
    void hide_ship(bool second);
    void revive_second_player();
    // "Super Nashwan Power": a player's weapons are put aside, all weapons are given for a while and then the ones put
    // aside come back. The game does it with its one weapon list, which here is shared: each player has its own.
    struct Nashwan {
        bool on = false;
        std::vector<uint32_t> weapons;   // the records put aside, in list order
        std::array<uint8_t, 42> slots{}; // and the player's weapon slots ($C66)
    };
    Nashwan nashwan_[2];
    uint8_t* weapon_slots(int who);
    void free_record(uint32_t record);
    void nashwan_begin(int who);
    void nashwan_end(int who);
    // Each player's ship and accessories are drawn together, the first player's above the second one's. The game draws
    // every ship and then every accessory, so the lists are relinked while they are drawn and put back afterwards.
    std::vector<std::pair<uint32_t, uint32_t>> ships_links_, shots_links_; // address, value to put back
    void split_draw_planes();
    void restore_links(std::vector<std::pair<uint32_t, uint32_t>>& links);
    void hit_test_box(Machine& m);
    void hit_test_point(Machine& m);
    void on_update_call(Machine& m);
    void on_update_return(Machine& m);
};

} // namespace x2
