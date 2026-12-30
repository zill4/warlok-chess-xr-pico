#pragma once

#include "WarlokRun.h"
#include "WarlokRunSave.h"

#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace warlok::save {

struct UserSettings {
    // First-launch master volume at 0.5 (PICO Store PXRC R2001), MUSIC at 0.2 (Playtest 15), SOUND at 1.0.
    float master_vol = 0.5f;
    float sfx_vol = 1.0f;
    float music_vol = 0.2f;
    float voice_vol = 1.0f;        // VOICE: the narrator's level (none is recorded yet; Unreal keeps it the same way)
    bool battle_scenes = true;
    float game_speed = 1.0f;       // 1.0, 1.5, or 2.0
    bool large_text = false;
    bool left_handed = false;      // Mirrors card fan, deck, hourglass, chips, pad & menu (D8)
    bool tips_enabled = true;
    bool reduced_motion = false;
    bool passthrough = false;
    bool tutorial_done = false;
    bool first_launch_done = false;
    // The coach's count (Unreal's CoachTurns in GameUserSettings.ini, WarlokTips.cpp:18-51): your turns ended with their card
    // played while the coach was up. It steps back at 8 (the first match's five turns among them), and the count is kept
    // across a restart. Turning TIPS on again starts it from 0.
    int coach_turns = 0;
    // The first-time tips seen, a bit each (Unreal's TipsSeen, WarlokTips.cpp:32-56): the case's three are bits 0 THE RUN,
    // 1 YOUR CHIPS, 2 THE CASHIER. Turning TIPS on again clears them. And the gold hand at the shut case's START, shown once
    // ever after 10 s untouched (StartHandShown, WarlokXRDuelControls.cpp:1763-1775).
    int tips_seen = 0;
    bool start_hand_shown = false;
    std::string language = "en";   // "en" or "zh-Hans"
    float seat_height_m = 1.25f;
    float seat_dist_m = 0.46f;
    glm::vec3 table_offset{0.0f};
    float table_yaw_deg = 0.0f;
    // The player's own table, kept by KEEP or a palm held still (xr::SeatDesk; Unreal's XRDeskFeltCm, XRDeskBackCm): its felt
    // over the real floor and how much further back than the game's seat the eye sits at it, metres. 0: none kept.
    float desk_felt_m = 0.0f;
    float desk_back_m = 0.0f;
    // The headset's eye images in the subsampled layout PICO recommends (xr::OpenXrSession, WARLOK_XR_FOVEATION). Read at
    // launch, before the swapchain is made, so a change takes the next launch: "warlok.XR.FoveationSubsampled 0" at the
    // console turns it off and keeps it off. Not on any page.
    bool foveation_subsampled = true;
};

class SaveStore {
public:
    bool load_settings(UserSettings& out) const;
    bool save_settings(const UserSettings& s) const;

    // Exact WRSV v5 / WREC v5 binary formats shared with Unreal Source/WarlokChess/Rules/WarlokRunSave.cpp
    bool has_saved_run() const;
    bool load_run(WarlokRun::FRunSave& out_save) const;
    bool save_run(const WarlokRun::FRunSave& save) const;
    void clear_run() const;

    bool load_records(TArray<WarlokRun::FDeckRecord>& out_rec) const;
    bool save_records(const TArray<WarlokRun::FDeckRecord>& rec) const;

    // Read-only: saves and clears do nothing (the play bot on a player's headset leaves their kept run and settings as
    // they were). Stays on until the app restarts.
    void set_read_only(bool on) { read_only_ = on; }
    bool read_only() const { return read_only_; }

    // A save is made into bytes here, on the calling thread, and its file is written on the app's file-writing thread
    // (core/worker.h io_worker), in the order the saves were asked for: a save after every action no longer writes to
    // storage on the frame thread (docs/XR_PORT_AUDIT.md E16). The loads wait for the writes before them. flush() returns
    // once every save asked for so far is on disk: call it when the app is paused and before it quits.
    void flush() const;

private:
    bool read_only_ = false;
    mutable int run_exists_ = -1;   // has_saved_run(): -1 not known yet, the disk is asked once; save_run and clear_run keep it
    // The kept run's file as this session last knew it: read once, then kept in step by save_run and clear_run (this store
    // is the file's only writer). A page that shows the kept run's line is built again on every hover, and read the file,
    // after waiting for the writes before it, each time.
    mutable bool run_bytes_known_ = false;
    mutable std::vector<uint8_t> run_bytes_;
};

} // namespace warlok::save
