#pragma once

namespace warlok::rules {

// Registers all balance, AI, run, rails, and UI CVars plus the `warlok.Preset` command
// (matching Source/WarlokChess/WarlokDuelGameMode.cpp GPresetKnobs 1:1).
void register_balance_cvars();

// Applies Run v2 (`warlok.Preset v2`) as the active game ruleset in `engine/`.
void apply_run_v2_preset();

// Applies the named preset ("v2" or "today").
void apply_preset(const char* name);

// Battle pacing knobs (synced with warlok.BattleIntro / warlok.BattleBlows).
float battle_intro_sec();
bool battle_blows_enabled();

} // namespace warlok::rules
