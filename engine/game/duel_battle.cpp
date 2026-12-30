// A battle on the board as Unreal's XR plays it (2026-12-04; docs/UNREAL_PLAY_SPEC.md 3.4, WarlokDuelGameMode.cpp:2897-3110,
// warlok.BattleBlows 0). After the 1.5 s intro of the two cards: the pieces turn to face each other, the attacker walks
// to the stand-off, hit 1 lands; a surviving defender lunges back for hit 2; the knock-back; at the resolve the loser
// plays its defeat over a shadow pool and sinks; the winner glides onto its square. The rules already settled it.
//
// 2026-12-05 (docs/XR_PORT_AUDIT.md C5): a hit on a leader is the same scene (GM:1553-1559: Battle, Direct and a trap
// that fires all start one; a Direct takes the board path, GM:2546), and a sprung trap is the short scene of GM:2640-2716.
// The scene ends where Unreal's does: the resolve + 1.15 s when a piece falls, + 0.7 s when none does (GM:2921-2922); a
// trap's at 2.85 s (the plate at 0.75 s + 2.1, GM:2538-2539). The board catches up at the landing (GM:3091-3105, 2706-2712),
// and a duel that ended in the fight ends there (CompleteAction, GM:1604-1620).

#include "game/warlok_xr_game.h"
#include "core/log.h"
#include "core/motion.h"
#include "game/ue_space.h"
#include "rules/rules_cvars.h"
#include "WarlokArtMap.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace warlok::game {

namespace {
constexpr float kFigureK = 1.5f;            // GM:405-409 FigureK in XR
constexpr float kUu = 1.0f / 2030.0f;       // metres a uu
constexpr float kTile = 116.0f;             // uu a square
constexpr float kS14 = 14.0f;               // uu a table cm (AWarlokXRTable::SetScale)

// StandOff (GM:413-422): where a lunge from home stops short of its target: frac of the way off, never closer than frac of
// an adjacent square x K, so the bigger figures keep their room.
glm::vec3 stand_off(const glm::vec3& home, const glm::vec3& target, float frac) {
    const glm::vec3 to = target - home;
    const float dist = glm::length(to);
    if (dist < 1.0f * kUu) return home;
    const float gap = std::min(std::max(frac * dist, frac * kTile * kFigureK * kUu), 0.9f * dist);
    return target - to / dist * gap;
}

std::string upper8(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
}

void WarlokXrGame::begin_battle_fight(const WarlokCore::FEvent& ev, const WarlokCore::FPiece& a, const WarlokCore::FPiece& d) {
    battle_.fight = true;
    battle_.att_id = ui::fstr_to_utf8(a.Id);
    battle_.def_id = ui::fstr_to_utf8(d.Id);
    battle_.att_from = board_square_world(a.X, a.Y, 0.0f);
    battle_.def_at = board_square_world(d.X, d.Y, 0.0f);
    battle_.att_ue = glm::vec3((a.X - 3) * 116.0f, (a.Y - 3) * 116.0f, 12.5f);
    battle_.def_ue = glm::vec3((d.X - 3) * 116.0f, (d.Y - 3) * 116.0f, 12.5f);
    // Framing (DC:1170-1196): the wheel turns so the attacker -> defender line runs along your right, the attacker on your
    // left: Unreal yaw = 180 - the line's board angle (your right is Unreal -X).
    battle_.frame_from = turntable_angle_;
    const float want = 3.14159265f - std::atan2(battle_.def_ue.y - battle_.att_ue.y, battle_.def_ue.x - battle_.att_ue.x);
    battle_.frame_to = battle_.frame_from + std::remainder(want - battle_.frame_from, 6.2831853f);
    tt_home_t_ = -1.0f;
    // A hit on a leader (GM:2944, 3041-3042): no one falls in the scene, and the leader doesn't strike back (bCounter is a
    // Battle's alone, GM:2537).
    battle_.direct = ev.Kind == WarlokCore::EEventKind::Direct;
    battle_.kind = battle_.direct ? "direct" : "battle";
    battle_.att_died = !battle_.direct && ev.bAttackerDied;
    battle_.def_died = !battle_.direct && ev.bDefenderDied;
    // The walk is to the stand-off, 0.38 of the way short of the defender (GM:2903, 2915-2916).
    const float walk_uu = glm::length(stand_off(battle_.att_from, battle_.def_at, 0.38f) - battle_.att_from) / kUu;
    battle_.walk_end = std::clamp(walk_uu / 160.0f, 0.38f, 1.05f);
    battle_.hit1 = battle_.walk_end + 0.14f;
    battle_.hit2 = (battle_.direct || battle_.def_died) ? -1.0f : battle_.hit1 + 0.52f;   // a surviving defender lunges back
    const float last = battle_.hit2 > 0.0f ? battle_.hit2 : battle_.hit1;
    battle_.resolve = last + 0.38f;
    const bool death = battle_.att_died || battle_.def_died;
    battle_.land = battle_.resolve + (death ? 1.25f : 0.45f);   // LandAt: after the sink (0.4 + 0.85), else 0.45 s (GM:3043-3044)
    battle_.end = battle_.resolve + (death ? 1.15f : 0.7f);     // EndAt (GM:2921-2922)
    const float intro_sec = warlok::rules::battle_intro_sec();
    battle_.intro = intro_sec;
    battle_.face_from = intro_sec + 0.05f;
    battle_.face_until = intro_sec + battle_.end + 0.7f;        // EndAt - T + 0.3 (GM:2487), + 0.4 in XR (PC:1895)
    battle_.cue = 0;
    battle_.skip_hold = 0.0f;
    WARLOK_LOG_INFO("WARLOK_BATTLE scene start kind=%s atk=%s def=%s counter=%d: intro %.2f, hit %.2f, resolve %.2f, ends %.2f s after it "
                    "(Unreal: the resolve + %.2f)", battle_.kind.c_str(), battle_.att_id.c_str(), battle_.def_id.c_str(), battle_.hit2 > 0.0f ? 1 : 0,
                    battle_.intro, battle_.hit1, battle_.resolve, battle_.end, death ? 1.15f : 0.7f);
    if (settings_.reduced_motion) end_battle();
}

// A leader's face-off card (GetLeaderName / GetLeaderArtPath, GM:2194-2217): a run's rival by name with their own card art,
// else their portrait; you as the leader your deck names. The two (stats 0 / 0, as a hit on one shows them) are asked of the
// loader when a duel begins, so the first hit on a leader paints nothing on the frame thread.
ui::CardFaceCache::FaceSpec WarlokXrGame::leader_face_spec(int owner, int atk, int def) const {
    FString name, art;
    if (owner == 1) {
        const auto& node = WarlokRun::CurrentNode(run_);
        name = FString(node.RivalName);
        art = WarlokArt::MJTexturePath(WarlokArt::RivalFigureId(FString(node.Id)));
        if (art.IsEmpty()) art = WarlokArt::TexturePath(FString(node.PortraitArtId));
    } else {
        name = WarlokArt::LeaderName(0);
        art = WarlokArt::TexturePath(WarlokArt::LeaderArtId(0));
    }
    return card_faces_.leader_face_spec(ui::fstr_to_utf8(name), art, atk, def);
}

// A sprung trap's scene (GM:2507-2545, 2640-2716; no intro and no framing turn: those are the board path's). The intruder
// lunges from its square 0.05 to 0.4 s, back by 0.7; at 0.4 the set card turns face-up under a violet pillar with its sound
// and TRAP! NAME; the face-off plate from 0.75 s; the board catches up at 1.65; the scene ends at 2.85.
bool WarlokXrGame::start_trap_scene(const WarlokCore::FEvent& ev) {
    if (!settings_.battle_scenes || handsim_mode_ || settings_.reduced_motion || ev.bTrapFizzled) return false;
    const auto* intruder = WarlokCore::FindPiece(prev_duel_, ev.OtherId);
    const auto* trap = WarlokCore::FindPiece(prev_duel_, ev.PieceId);
    if (!intruder || !trap) return false;
    battle_ = {};
    battle_.active = battle_.fight = battle_.trap = true;
    battle_.kind = "trap";
    battle_.att_id = ui::fstr_to_utf8(intruder->Id);
    battle_.def_id = ui::fstr_to_utf8(trap->Id);
    auto sq = [](const WarlokCore::FPiece& p) { return glm::vec3((p.X - 3) * kTile, (p.Y - 3) * kTile, 12.5f); };
    battle_.att_ue = sq(*intruder);
    battle_.def_ue = sq(*trap);
    battle_.strike_ue = battle_.def_ue;
    if (!ev.TargetId.IsEmpty()) {   // a guard trap: the attack it stops (GM:2532-2535)
        if (const auto* ward = WarlokCore::FindPiece(prev_duel_, ev.TargetId)) battle_.strike_ue = sq(*ward);
    }
    battle_.trap_x = trap->X;
    battle_.trap_y = trap->Y;
    battle_.att_from = board_square_world(intruder->X, intruder->Y, 0.0f);
    battle_.def_at = board_square_world(trap->X, trap->Y, 0.0f);
    battle_.att_died = ev.bAttackerDied;
    battle_.frame_from = battle_.frame_to = turntable_angle_;   // no framing turn: the wheel holds where it is (tick_turntable)
    battle_.intro = 0.0f;
    battle_.face_from = 0.75f;           // PanelAt (GM:2538)
    battle_.land = 0.75f + 0.9f;         // the board catches up (GM:2706)
    battle_.end = 0.75f + 2.1f;          // EndAt (GM:2539)
    battle_.face_until = 0.75f + 2.1f + 0.4f;   // ShowTrapFaceOff: 2.1 s (GM:2818), + 0.4 in XR (PC:1895)
    // The plate (PC:1885-1896 from ShowTrapFaceOff's fields): the intruder and its ATK, the trap by name with "TRAP 0" as
    // Unreal prints it (DefenderStat TRAP, DefenderValue unset), then what it did.
    const std::string royal = upper8(ui::fstr_to_utf8(WarlokCore::RoyalCardName(trap->Card)));
    battle_.face = upper8(ui::fstr_to_utf8(intruder->Name)) + "  ATK " + std::to_string(ev.AtkValue) + "\nVS  " + royal + "  TRAP 0\n" +
                   upper8(ui::fstr_to_utf8(ev.Text));
    battle_.trap_toast = "TRAP!  " + royal;
    WARLOK_LOG_INFO("WARLOK_BATTLE scene start kind=trap intruder=%s trap=%s (%s) killed=%d: springs at 0.40, the plate at 0.75, the board at 1.65, "
                    "ends at %.2f s (Unreal: 0.75 + 2.1)", battle_.att_id.c_str(), battle_.def_id.c_str(), royal.c_str(), ev.bAttackerDied ? 1 : 0, battle_.end);
    return true;
}

// The board catches up (CompleteAction from the scene, GM:3091-3105, 2706-2712): the two pieces are the board's again. One
// the rules moved glides on from where it stands; a fallen one leaves; a duel that ended in the fight ends now.
void WarlokXrGame::land_battle() {
    if (battle_.landed) return;
    battle_.landed = true;
    for (const std::string* id : { &battle_.att_id, &battle_.def_id }) {
        auto it = piece_vis_.find(*id);
        if (it == piece_vis_.end()) continue;
        auto& v = it->second;
        if (!WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(*id))) {
            // Fallen. Sunk through the shadow it is under the board already and goes unseen; a trap's card, or a piece in
            // a skipped fight, leaves as any fallen piece does.
            v.is_dying = true;
            v.death_timer = 0.0f;
            if (v.animator.state() != anim::FigureAnimState::Defeat) v.animator.play(anim::FigureAnimState::Defeat, 0.10f);
            continue;
        }
        v.battle_scale = 1.0f;
        if (glm::length(v.pos - v.target_pos) > 0.002f) {
            v.start_pos = v.pos;
            v.move_t = 0.0f;
            v.move_dur = settings_.reduced_motion ? 0.01f : 0.3f;   // the board's glide carries it on (GM:3098-3104)
            v.animator.play(anim::FigureAnimState::Walk, 0.10f);
        } else {
            v.move_t = 1.0f;
            if (v.animator.state() != anim::FigureAnimState::Idle) v.animator.play(anim::FigureAnimState::Idle, 0.16f);
        }
    }
    WARLOK_LOG_INFO("WARLOK_BATTLE scene kind=%s: the board catches up at %.2f s%s", battle_.kind.c_str(), battle_.t - battle_.intro,
                    battle_.finish_pending ? ", and the duel ends" : "");
    if (battle_.finish_pending) {
        battle_.finish_pending = false;
        finish_duel_check();
    }
}

// Where the face-off plate stands (GetBattleFocus, GM:2853-2864; DuelControls::UpdateFace, DC:1291-1305): over the middle
// of the fight, half a tile toward you and 20 table cm up; beside the rival's leader 1.3 tiles toward you and only 6 cm up,
// clear of its chip sign.
glm::vec3 WarlokXrGame::battle_face_at() const {
    const glm::vec3 mid_ue = (battle_.att_ue + (battle_.trap ? battle_.strike_ue : battle_.def_ue)) * 0.5f + glm::vec3(0.0f, 0.0f, 150.0f * (kFigureK - 1.0f));
    const glm::vec3 mid = glm::vec3(board_to_world() * glm::vec4(mid_ue, 1.0f));
    glm::vec3 toward = fan_eye_ - mid;
    toward.y = 0.0f;
    toward = glm::length(toward) > 1e-4f ? glm::normalize(toward) : glm::vec3(0.0f, 0.0f, 1.0f);
    bool by_foe = false;
    if (const auto* foe = WarlokCore::LeaderOf(duel_, 1)) {
        const glm::vec2 d(mid_ue.x - (foe->X - 3) * kTile, mid_ue.y - (foe->Y - 3) * kTile);
        by_foe = glm::length(d) < 1.6f * kTile;
    }
    return mid + toward * (kTile * kUu * (by_foe ? 1.3f : 0.5f)) + glm::vec3(0.0f, (by_foe ? 6.0f : 20.0f) * kS14 * kUu, 0.0f);
}

// The scene is over (FinishBattleSeq, GM:2718-2756), or skipped (SkipBattle, GM:2758-2776): the board catches up if it
// hasn't, and the wheel eases home. Nothing snaps: a piece goes on from where it stands (land_battle).
void WarlokXrGame::end_battle() {
    if (!battle_.fight) { battle_.active = false; return; }
    const float tf = battle_.t - battle_.intro;
    const bool skipped = tf < battle_.end - 0.02f;
    land_battle();
    battle_.fight = false;
    battle_.active = false;
    if (skipped) battle_.face_until = std::min(battle_.face_until, battle_.t + 0.3f);   // NotifyHideFaceOff: the plate goes with it
    WARLOK_LOG_INFO("WARLOK_BATTLE scene %s kind=%s t=%.2f s into the fight (Unreal's end: %.2f)%s", skipped ? "skipped" : "done", battle_.kind.c_str(),
                    tf, battle_.end, battle_.trap ? "" : (battle_.att_died || battle_.def_died) ? ", the resolve + 1.15" : ", the resolve + 0.70");
    if (battle_.trap) return;   // no framing turn to undo
    // Then the wheel eases back to your side, the short way, as at the start of your turn (EndBattleFrame, DCU:1188-1196):
    // 0.8 x (0.4 + 0.6 |yaw| / 180) s, cubic out, all the way home (begin_wheel_return and tick_turntable, duel_wheel.cpp).
    begin_wheel_return();
    battle_.frame_to = battle_.frame_from;
}

void WarlokXrGame::tick_battle(float dt) {
    // (The wheel's turn home after a battle is the turntable's own: tick_turntable, duel_wheel.cpp.)
    if (!battle_.active) {
        if (battle_.t < battle_.face_until) battle_.t += dt;   // the face-off plate outlasts the fight (render_battle_intro)
        return;
    }
    battle_.t += dt;
    if (!battle_.fight) { battle_.active = false; return; }
    auto* att = piece_vis_.count(battle_.att_id) ? &piece_vis_[battle_.att_id] : nullptr;
    auto* def = piece_vis_.count(battle_.def_id) ? &piece_vis_[battle_.def_id] : nullptr;
    // The cues, once each.
    const float tf = battle_.t - battle_.intro;   // fight time
    // The play bot's stills of the first two hits on a leader and the first two traps of a run, for the sheet.
    if (battle_.shots < 0) {
        static int taken[2] = { 0, 0 };
        const int kind = battle_.trap ? 1 : battle_.direct ? 0 : -1;
        battle_.shots = (bot_.active && kind >= 0 && taken[kind]++ < 2) ? 0 : 0x7fffffff;
    }
    auto still = [&](int bit, float at, const char* tag) {
        if ((battle_.shots & (1 << bit)) || battle_.t < at || !bot_.shot.empty()) return;
        battle_.shots |= 1 << bit;
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_SCENE_%s_%s.png", ++bot_.shot_n, battle_.kind.c_str(), tag);
        bot_.shot = name;
    };
    if (battle_.trap) {
        still(0, 0.30f, "1_lunge");
        still(1, 0.62f, "2_sprung");
        still(2, 1.20f, "3_plate");
        still(3, 2.00f, "4_landed");
    } else {
        still(0, 0.35f, "1_chips");
        still(1, 0.95f, "2_cards");
        still(2, battle_.intro + battle_.hit1 + 0.06f, "3_blow");
        still(3, battle_.intro + battle_.resolve + 0.10f, "4_resolve");
        still(4, battle_.intro + battle_.resolve + 0.60f, "5_landed");
    }
    auto cue = [&](int n, float at) { if (battle_.cue < n && tf >= at) { battle_.cue = n; return true; } return false; };
    auto burst = [&](const glm::vec3& at, const glm::vec3& col, int n) {   // SpawnImpact (GM:2840-2852), as the fight's shards
        for (int s = 0; s < n; ++s) {
            const float ang = 6.28318f * s / static_cast<float>(n);
            DeathShard sh;
            sh.pos = at;
            sh.vel = glm::vec3(std::cos(ang) * 0.18f, 0.22f + (s % 3) * 0.06f, std::sin(ang) * 0.18f);
            sh.color = col;
            shards_.push_back(sh);
        }
    };

    if (battle_.trap) {
        if (tf >= battle_.end) { end_battle(); return; }
        const glm::mat4 bw = board_to_world();
        const glm::vec3 home = glm::vec3(bw * glm::vec4(battle_.att_ue, 1.0f)), target = glm::vec3(bw * glm::vec4(battle_.strike_ue, 1.0f));
        const glm::vec3 trap_at = glm::vec3(bw * glm::vec4(battle_.def_ue, 1.0f));
        if (cue(1, 0.4f)) {
            // The set card springs (GM:2668-2679): face-up with its flash, a violet pillar, the sound, TRAP! NAME.
            if (def) def->flash_timer = 0.34f;
            add_pillar(battle_.trap_x, battle_.trap_y, glm::vec3(0.62f, 0.3f, 1.0f), 7.0f);
            if (audio_) audio_->play_sfx("S_Trap", 0.95f);
            toast(battle_.trap_toast, ui::Color::hex(0xE1B3FF));   // FLinearColor(0.75, 0.45, 1) as the eye sees it
        }
        if (!battle_.landed && tf >= battle_.land) land_battle();
        if (battle_.landed) return;
        if (att) {
            // One lunge (GM:2644-2662): out to the stand-off 0.3 short of the target with a little hop, a fast start; then back.
            const glm::vec3 peak = stand_off(home, target, 0.3f);
            if (tf < 0.05f) att->pos = home;
            else if (tf < 0.4f) {
                const float u = (tf - 0.05f) / 0.35f;
                att->pos = glm::mix(home, peak, 1.0f - (1.0f - u) * (1.0f - u)) + glm::vec3(0.0f, std::sin(u * 3.14159f) * 28.0f * kFigureK * kUu, 0.0f);
            } else if (tf < 0.7f) att->pos = glm::mix(peak, home, ue::smoothstep(0.0f, 1.0f, (tf - 0.4f) / 0.3f));
            else att->pos = home;
            att->move_t = 1.0f;
            if (att->animator.state() == anim::FigureAnimState::Walk) att->animator.play(anim::FigureAnimState::Idle, 0.16f);
        }
        if (def) {
            def->pos = trap_at;
            def->move_t = 1.0f;
            if (tf >= 0.4f) def->flip_angle = warlok::motion::exp_approach(def->flip_angle, 0.0f, dt, 0.18f, settings_.reduced_motion);
        }
        return;
    }

    if (!settings_.reduced_motion) {
        // the framing turn: cubic out over max(0.3, 0.7 x intro) s, held through the fight
        const float u = std::clamp(battle_.t / std::max(0.3f, 0.7f * battle_.intro), 0.0f, 1.0f);
        turntable_angle_ = glm::mix(battle_.frame_from, battle_.frame_to, 1.0f - std::pow(1.0f - u, 3.0f));
        turntable_vel_ = 0.0f;
        const glm::mat4 bw = board_to_world();
        battle_.att_from = glm::vec3(bw * glm::vec4(battle_.att_ue, 1.0f));
        battle_.def_at = glm::vec3(bw * glm::vec4(battle_.def_ue, 1.0f));
    }
    if (tf >= battle_.end) { end_battle(); return; }
    if (!battle_.landed && tf >= battle_.land) land_battle();
    if (battle_.landed) return;   // the pieces are the board's; the plate and the framing hold to the end
    const glm::vec3 dir = glm::length(battle_.def_at - battle_.att_from) > 1e-4f ? glm::normalize(battle_.def_at - battle_.att_from) : glm::vec3(0, 0, -1);
    const glm::vec3 contact = stand_off(battle_.att_from, battle_.def_at, 0.38f);   // Seq.Contact (GM:2903)
    const float k_up = kFigureK * kUu;

    // Facing each other (over 0.2 s from the fight's start): board yaw atan2(dy, dx) - 90 (ChessPiece.cpp:1238-1281).
    auto face = [&](AnimatedPieceVisual* v, const glm::vec3& to) {
        if (!v || tf < 0.0f) return;
        const glm::mat4 inv = glm::inverse(board_to_world());
        const glm::vec3 a = glm::vec3(inv * glm::vec4(v->pos, 1.0f)), b = glm::vec3(inv * glm::vec4(to, 1.0f));
        const float ue_yaw = glm::degrees(std::atan2(b.y - a.y, b.x - a.x)) - 90.0f;
        const float want = turntable_angle_ + glm::radians(180.0f - ue_yaw);
        const float k = std::clamp(tf / 0.2f, 0.0f, 1.0f);
        float d = std::remainder(want - v->yaw, 6.2831853f);
        v->yaw += d * k;
    };

    // The walk, hit 1 (the defender flinches), hit 2, the resolve (the loser's defeat; a leader's red burst), the shadows.
    if (tf < 0.0f && att && att->animator.state() == anim::FigureAnimState::Walk) att->animator.play(anim::FigureAnimState::Idle, 0.16f);   // it stands through the intro
    if (cue(1, 0.0f) && att) att->animator.play(anim::FigureAnimState::Walk, 0.10f);
    if (cue(2, battle_.hit1 - 0.3f) && att) att->animator.play(anim::FigureAnimState::Attack, 0.08f, 0.55f);
    if (cue(3, battle_.hit1)) {
        if (audio_) audio_->play_sfx("S_Clash", 0.9f);
        if (xr_session_) xr_session_->trigger_haptic(xr::kHandRight, 0.7f, 60.0f);
        if (def) {
            def->animator.play(anim::FigureAnimState::Hit, 0.08f);
            def->flash_timer = 0.34f;   // PlayCombatFlash (GM:2992)
        }
        burst(glm::mix(contact, battle_.def_at, 0.5f) + glm::vec3(0.0f, 60.0f * k_up, 0.0f), glm::vec3(1.0f, 0.78f, 0.35f), 10);
    }
    if (battle_.hit2 > 0.0f) {
        if (cue(4, battle_.hit2 - 0.3f) && def) def->animator.play(anim::FigureAnimState::Attack, 0.08f, 0.55f);
        if (cue(5, battle_.hit2)) {
            if (audio_) audio_->play_sfx("S_Clash", 0.8f, 0.85f);
            if (att) {
                att->animator.play(anim::FigureAnimState::Hit, 0.08f);
                att->flash_timer = 0.34f;
            }
            burst(glm::mix(battle_.def_at, contact, 0.5f) + glm::vec3(0.0f, 60.0f * k_up, 0.0f), glm::vec3(0.55f, 0.75f, 1.0f), 10);
        }
    }
    if (cue(6, battle_.resolve)) {
        if (battle_.def_died && def) def->animator.play(anim::FigureAnimState::Defeat, 0.10f);
        if (battle_.att_died && att) att->animator.play(anim::FigureAnimState::Defeat, 0.10f);
        if (!battle_.att_died && att) att->animator.play(anim::FigureAnimState::Idle, 0.16f);
        if (battle_.direct && def) {
            // The hit on the leader (GM:3050): its flash and a red burst over it.
            def->flash_timer = 0.34f;
            burst(battle_.def_at + glm::vec3(0.0f, 70.0f * k_up, 0.0f), glm::vec3(1.0f, 0.3f, 0.25f), 12);
        }
        if (audio_) audio_->play_sfx("S_Clash", 0.6f, 0.6f);   // GM:3051
    }
    if ((battle_.att_died || battle_.def_died) && cue(7, battle_.resolve + 0.15f)) {
        if (audio_) audio_->play_sfx("S_Bind", 0.55f, 0.6f);   // the shadows are down (GM:3058-3063)
    }

    // The attacker: the walk to the stand-off; after the resolve it goes home over 0.3 s unless it fell or won the square
    // (then the board's glide carries it in at the landing; GM:3084-3089, 3096-3104).
    if (att) {
        face(att, battle_.def_at);
        if (tf < 0.0f) att->pos = battle_.att_from;
        else if (tf < battle_.walk_end) att->pos = glm::mix(battle_.att_from, contact, ue::smoothstep(0.0f, 1.0f, tf / battle_.walk_end));
        else if (tf < battle_.resolve || battle_.att_died || battle_.def_died) att->pos = contact;
        else att->pos = glm::mix(contact, battle_.att_from, ue::smoothstep(0.0f, 1.0f, std::clamp((tf - battle_.resolve) / 0.3f, 0.0f, 1.0f)));
        if (battle_.hit2 > 0.0f && tf > battle_.hit2 && tf < battle_.hit2 + 0.4f && tf < battle_.resolve) {   // knocked back by hit 2
            const float u = (tf - battle_.hit2) / 0.4f;
            att->pos += -dir * (24.0f * kUu * std::sin(u * 3.14159f)) + glm::vec3(0, 8.0f * k_up * std::sin(u * 3.14159f), 0);
        }
        att->move_t = 1.0f;
    }
    // The defender: stands, knocked back by hit 1, a counter-lunge for hit 2.
    if (def) {
        face(def, battle_.att_from);
        def->pos = battle_.def_at;
        if (tf > battle_.hit1 && tf < battle_.hit1 + 0.4f) {
            const float u = (tf - battle_.hit1) / 0.4f;
            def->pos += dir * (24.0f * kUu * std::sin(u * 3.14159f)) + glm::vec3(0, 8.0f * k_up * std::sin(u * 3.14159f), 0);
        }
        if (battle_.hit2 > 0.0f && tf > battle_.hit2 - 0.3f && tf < battle_.hit2 + 0.1f) {
            const float u = std::clamp((tf - battle_.hit2 + 0.3f) / 0.4f, 0.0f, 1.0f);
            def->pos -= dir * (0.3f * glm::length(battle_.def_at - contact) * std::sin(u * 3.14159f));
        }
        def->move_t = 1.0f;
    }
    // The loser sinks from 0.4 s after the resolve over 0.85 s (ease-in, 190 x K uu), then shrinks to 0.02.
    for (auto* v : { battle_.att_died ? att : nullptr, battle_.def_died ? def : nullptr }) {
        if (!v) continue;
        const float u = std::clamp((tf - battle_.resolve - 0.4f) / 0.85f, 0.0f, 1.0f);
        v->pos -= glm::vec3(0.0f, 190.0f * kFigureK * kUu * u * u, 0.0f);
        v->battle_scale = u >= 1.0f ? 0.02f : 1.0f;
    }
}

// The shadow pool under a loser (GM:3485-3531): a 1.45-tile dark disc spreading over 0.3 s to 0.95.
void WarlokXrGame::render_battle_fx() {
    // From 0.15 s after the resolve (SinkAt - 0.25, GM:3058), for the sink's 0.85 s + 0.9 (SpawnShadowPool): it outlasts the
    // scene, fading with the plate.
    if (battle_.trap || battle_.direct || !(battle_.att_died || battle_.def_died)) return;
    const float tf = battle_.t - battle_.intro;
    const float pool_end = battle_.face_until - battle_.intro;   // the resolve + 1.85 (Unreal: + 0.15 + 1.75)
    if (tf < battle_.resolve + 0.15f || tf > pool_end) return;
    const float e = std::clamp((tf - battle_.resolve - 0.15f) / 0.3f, 0.0f, 1.0f) * std::clamp((pool_end - tf) / 0.3f, 0.0f, 1.0f);
    static render::TextureId radial = render::kInvalidTexture;
    if (radial == render::kInvalidTexture) radial = tex_mgr_->load("ui_art/DS/radial.png", true);
    // On the board as it stands now (the wheel turns home under it): the defender's square, and where the attacker stood
    // to strike (AtkFloor at Seq.Contact, GM:3057).
    const glm::mat4 bw = board_to_world();
    const glm::vec3 home = glm::vec3(bw * glm::vec4(battle_.att_ue, 1.0f)), def_at = glm::vec3(bw * glm::vec4(battle_.def_ue, 1.0f));
    const glm::vec3 att_at = stand_off(home, def_at, 0.38f);
    for (const glm::vec3* at : { battle_.att_died ? &att_at : nullptr, battle_.def_died ? &def_at : nullptr }) {
        if (!at) continue;
        const float d = 1.45f * 116.0f * kUu * glm::mix(0.4f, 1.0f, e);
        render::FxQuadDraw fd;
        fd.model = glm::translate(glm::mat4(1.0f), *at + glm::vec3(0.0f, 0.002f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(d, 1.0f, d));
        fd.main_tex = radial;
        fd.mode = render::kFxUiQuad;
        fd.xz_plane = true;
        fd.color = glm::vec4(0.0f, 0.0f, 0.0f, 0.95f * e);
        renderer_->submit_fx_quad(fd);
    }
}

} // namespace warlok::game
