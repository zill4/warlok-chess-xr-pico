// The roulette turntable, as Unreal's (2026-12-05; Source/WarlokChessXR/WarlokXRDuelControls.cpp 120-155 and 702-934;
// docs/XR_PORT_AUDIT.md A8, C1).
//
// A pinch turns it, never a fist (DCU:557), anywhere on it but the 7x7 squares: the board's frame, the hub, the pockets
// and the rims, out to 0.59 table metres from the centre and from 2 cm under to 14 cm over the plinth's top (DCU:719-730).
// While it is held it follows the hand about the centre and keeps a 60 ms average of its speed, which is the flick it
// coasts on with when let go (DCU:862-881, 749-757); it slows by 70 deg/s^2 plus 0.9/s of its speed (DCU:913-915). A free
// hand resting on it brakes it to a stop in about 0.3 s (DCU:817-843, 908-912). It eases all the way home when your turn
// starts and after a battle, 0.8 x (0.4 + 0.6 |from| / 180) s, cubic out (DCU:789-795, 882-892, 1188-1196). It holds
// still while a piece slides or dies and through a battle (DCU:810-812). A halo on the felt shows it is yours to turn
// (DCU:844-853), and each of its 36 pockets ticks as it passes (DCU:919-931).
//
// turntable_angle_ is Unreal's WheelYaw in radians (board_ue, duel_board.cpp); turntable_vel_ is WheelVel in rad/s.

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/log.h"

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kSetFloorZ = -1051.5f;     // table metres' origin (WarlokXRTable.h:184)
constexpr float kTmUu = 1400.0f;           // uu a table metre
constexpr float kTile = 116.0f;            // uu a square
constexpr float kTableTopM = 0.70f;        // the plinth's top, where the turntable stands (DCU:55)
constexpr float kWheelRimOutM = 0.59f;     // WheelRimOutM: just past the base's gold lip (DCU:127)
constexpr float kWheelHandleUpM = 0.14f;   // WheelHandleUpM
constexpr float kWheelPocketDeg = 10.0f;   // WheelPocketDeg: 360 / 36
constexpr float kCentreM = 0.06f;          // right over the centre the angle jumps (DCU:823, 870: 6 x S())
constexpr float kFriction = 70.0f;         // warlok.XR.WheelFriction, deg/s^2 (DCU:135)
constexpr float kDrag = 0.9f;              // warlok.XR.WheelDrag, 1/s (DCU:137)
constexpr float kMaxSpeed = 540.0f;        // warlok.XR.WheelMaxSpeed, deg/s (DCU:139)
constexpr float kReturnSec = 0.8f;         // warlok.XR.WheelReturnSec (DCU:141)
constexpr float kRestMin = 30.0f;          // warlok.XR.WheelBrushMin, deg/s: slower than this, a hand on it rests (DCU:150)
constexpr float kRestBrake = 0.3f;         // warlok.XR.WheelBrushBrake, s (DCU:154)

// FMath::FindDeltaAngleDegrees: the short way from one angle to another.
float delta_deg(float from, float to) {
    return std::remainder(to - from, 360.0f);
}

} // namespace

// A world point in table metres (Real(x, y, z) backwards: +X your left, +Y away, z from the set's floor).
glm::vec3 WarlokXrGame::world_tm(const glm::vec3& world) const {
    const glm::vec3 u = glm::vec3(glm::inverse(set_place() * ue::to_engine()) * glm::vec4(world, 1.0f));
    return { u.x / kTmUu, u.y / kTmUu, (u.z - kSetFloorZ) / kTmUu };
}

// OnWheelHandle (DCU:719-730): on the turntable, and not over the 7x7 squares in the board's own frame (the squares turn
// with it: those are the pieces' and the cards').
bool WarlokXrGame::on_wheel_handle(const glm::vec3& world) const {
    if (screen_ != XrScreen::Duel) return false;
    const glm::vec3 tm = world_tm(world);
    const float up = tm.z - kTableTopM;
    if (up < -0.02f || up > kWheelHandleUpM || glm::length(glm::vec2(tm.x, tm.y)) > kWheelRimOutM) return false;
    const glm::vec3 l = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(world, 1.0f));
    return std::max(std::fabs(l.x), std::fabs(l.y)) >= 3.5f * kTile;
}

// WheelAngleOf (DCU:702-707): the point's bearing from the board's centre, in Unreal's degrees. The board turns by the
// same angle (board_ue), so what the fingers took stays under them.
float WarlokXrGame::wheel_angle_of(const glm::vec3& world) const {
    const glm::vec3 tm = world_tm(world);
    return glm::degrees(std::atan2(tm.y, tm.x));
}

// TryPinchWheel (DCU:732-747), from PinchPressed after the hourglass (DCU:637). A fist never takes it (DCU:557).
bool WarlokXrGame::try_take_wheel(int h, bool fist) {
    if (fist || wheel_hand_ >= 0) return false;
    const DuelHand& d = dh_[h];
    if (!d.live || !on_wheel_handle(d.tip)) return false;
    wheel_hand_ = h;
    wheel_fist_ = false;
    turntable_dragging_ = true;
    wheel_prev_ang_ = wheel_angle_of(d.tip);
    turntable_vel_ = 0.0f;
    tt_home_t_ = -1.0f;
    wheel_rest_on_[h] = false;
    if (xr_session_) xr_session_->trigger_haptic(h, 0.35f, 40.0f);
    WARLOK_LOG_INFO("WARLOK_XRDUEL turntable pinched (hand %d) at %.0f deg", h, glm::degrees(turntable_angle_));
    return true;
}

// ReleaseWheel (DCU:749-757): it coasts on with the flick, capped; under 25 deg/s it was let go, not flicked.
void WarlokXrGame::release_wheel() {
    wheel_hand_ = -1;
    turntable_dragging_ = false;
    float v = std::clamp(glm::degrees(turntable_vel_), -kMaxSpeed, kMaxSpeed);
    if (std::fabs(v) < 25.0f) v = 0.0f;
    turntable_vel_ = glm::radians(v);
    WARLOK_LOG_INFO("WARLOK_XRDUEL turntable released at %.0f deg, coasting %.0f deg/s", glm::degrees(turntable_angle_), v);
}

// Back to your side, the short way round: when your turn starts (DCU:789-794) and when a battle's framing ends
// (EndBattleFrame, DCU:1188-1196). Under half a degree it is home already.
void WarlokXrGame::begin_wheel_return() {
    const float yaw = std::remainder(glm::degrees(turntable_angle_), 360.0f);   // FRotator::NormalizeAxis
    if (std::fabs(yaw) > 0.5f) {
        turntable_angle_ = glm::radians(yaw);
        wheel_pocket_ = static_cast<int>(std::floor(yaw / kWheelPocketDeg));   // the same pocket, counted from this side
        tt_home_from_ = turntable_angle_;
        tt_home_t_ = 0.0f;
        tt_home_waited_ = false;
        tt_home_dur_ = std::max(0.1f, kReturnSec * (0.4f + 0.6f * std::fabs(yaw) / 180.0f));
        turntable_vel_ = 0.0f;
    }
}

// UpdateWheel (DCU:759-934), every frame.
void WarlokXrGame::tick_turntable(float dt) {
    wheel_tick_gap_ = std::max(0.0f, wheel_tick_gap_ - dt);
    float yaw = glm::degrees(turntable_angle_);
    float yaw0 = yaw;
    float vel = glm::degrees(turntable_vel_);

    // The return home, shared by the duel and the pages after it.
    auto ease_home = [&]() {
        tt_home_t_ += dt;
        const float from = glm::degrees(tt_home_from_);
        const float u = settings_.reduced_motion ? 1.0f : std::clamp(tt_home_t_ / std::max(0.1f, tt_home_dur_), 0.0f, 1.0f);
        yaw = from * std::pow(1.0f - u, 3.0f);   // From x (1 - InterpEaseOut(0, 1, U, 3))
        if (u >= 1.0f) { yaw = 0.0f; tt_home_t_ = -1.0f; }
    };

    if (screen_ != XrScreen::Duel) {
        // Outside the duel the board sits at home, still (DCU:774-788). Unreal puts it there at once, its board hidden; here
        // the board can still be in sight (the result page), so it eases there instead of jumping.
        wheel_hand_ = -1;
        turntable_dragging_ = false;
        wheel_rest_on_[0] = wheel_rest_on_[1] = false;
        wheel_rest_hold_[0] = wheel_rest_hold_[1] = false;
        tt_turn_seen_ = -1;
        wheel_glow_ = 0.0f;
        vel = 0.0f;
        if (tt_home_t_ < 0.0f && std::fabs(yaw) > 0.5f) {
            begin_wheel_return();
            yaw = yaw0 = glm::degrees(turntable_angle_);
        }
        if (tt_home_t_ >= 0.0f) ease_home();
        if (yaw != yaw0) turntable_angle_ = glm::radians(yaw);
        turntable_vel_ = 0.0f;
        return;
    }
    if (pause_open_) return;   // the table waits while the pause page is up

    // Your turn starts: ease back to your side, the short way round (DCU:789-795).
    if (duel_.Current == 0 && tt_turn_seen_ != 0 && wheel_hand_ < 0) {
        begin_wheel_return();
        yaw = yaw0 = glm::degrees(turntable_angle_);
        vel = glm::degrees(turntable_vel_);
    }
    tt_turn_seen_ = duel_.Current;

    // A battle's framing turn runs first, then holds the board there until the battle ends (DCU:796-809; tick_battle turns
    // it, end_battle sends it home). A hand that held the wheel has lost it.
    if (battle_.active && battle_.fight) {
        if (wheel_hand_ >= 0) { wheel_hand_ = -1; turntable_dragging_ = false; }
        turntable_vel_ = 0.0f;
        return;
    }

    // It holds still while anything on the board animates: slides, battles and deaths are laid out where the board was
    // (DCU:810-812: IsPresentationBusy, or a piece sliding or dying).
    bool busy = battle_.active;
    for (const auto& kv : piece_vis_) {
        if (busy) break;
        busy = kv.second.move_t < 1.0f || kv.second.is_dying;
    }

    // The pinch that held it has opened, or its hand has been out of sight for 0.35 s (PinchReleased, DCU:640-648).
    if (wheel_hand_ >= 0 && (!dh_[wheel_hand_].live || !dh_[wheel_hand_].pinch_down)) {
        turntable_vel_ = glm::radians(vel);
        release_wheel();
        vel = glm::degrees(turntable_vel_);
    }

    // A free hand on the turning band (DCU:817-843). With warlok.XR.WheelBrush 0, Unreal's default since playtest 10, it
    // never pushes the wheel round: moving slower than 30 deg/s about the centre it rests there, and a resting hand brakes
    // a coasting wheel. A busy hand (holding a card or a piece, at a card, on the drawer, pinching the wheel or the
    // hourglass) counts only once it has left the wheel and come back, so a flick's follow-through doesn't brake it.
    bool rest = false;
    for (int h = 0; h < 2; ++h) {
        const DuelHand& d = dh_[h];
        const glm::vec3 tm = world_tm(d.tip);
        const bool on_handle = d.live && on_wheel_handle(d.tip) && glm::length(glm::vec2(tm.x, tm.y)) >= kCentreM;
        const bool hand_busy = (card_hand_ == h && (dragging_card_idx_ >= 0 || dragging_bundle_)) || (h == pick_hand() && hovered_hand_idx_ >= 0) ||
                               (piece_hand_ == h && !dragging_piece_id_.empty()) || drawer_hand_ == h;
        if (hand_busy || wheel_hand_ == h || hg_hand_ == h) wheel_rest_hold_[h] = true;
        else if (!on_handle) wheel_rest_hold_[h] = false;
        if (!on_handle || wheel_rest_hold_[h]) {
            wheel_rest_on_[h] = false;
            wheel_rest_vel_[h] = 0.0f;
            continue;
        }
        const float a = wheel_angle_of(d.tip);
        if (wheel_rest_on_[h] && dt > 0.0f) {
            wheel_rest_vel_[h] = glm::mix(wheel_rest_vel_[h], delta_deg(wheel_rest_prev_[h], a) / dt, 1.0f - std::exp(-dt / 0.05f));
            if (std::fabs(wheel_rest_vel_[h]) < kRestMin) rest = true;
        }
        wheel_rest_prev_[h] = a;
        wheel_rest_on_[h] = true;
    }

    // The halo: soft while a free hand is on the turning band, bright while the wheel is held or coasting (DCU:844-853).
    {
        const bool turning = wheel_hand_ >= 0 || std::fabs(vel) > 15.0f;
        const float want = turning ? 1.2f : ((wheel_rest_on_[0] || wheel_rest_on_[1]) ? 0.5f : 0.0f);
        wheel_glow_ += (want - wheel_glow_) * (1.0f - std::exp(-dt / (want > wheel_glow_ ? 0.06f : 0.3f)));
    }

    if (wheel_hand_ >= 0) {
        // Held: it follows the hand about the centre; the flick is a ~60 ms average of its speed (DCU:862-881).
        const DuelHand& d = dh_[wheel_hand_];
        if (d.lost_t <= 0.0f) {
            const float a = wheel_angle_of(d.tip);
            const float step = delta_deg(wheel_prev_ang_, a);
            wheel_prev_ang_ = a;
            const glm::vec3 tm = world_tm(d.tip);
            const bool steady = glm::length(glm::vec2(tm.x, tm.y)) > kCentreM;
            if (!busy && steady && dt > 0.0f) {
                yaw += step;
                vel = glm::mix(vel, step / dt, 1.0f - std::exp(-dt / 0.06f));
            } else {
                vel = 0.0f;
            }
        } else if (d.lost_t > 0.15f) {
            vel = 0.0f;   // a long loss stops the wheel; a brief tracker blink right on a flick keeps the flick's speed
        }
    } else if (tt_home_t_ >= 0.0f) {
        if (!busy) {
            ease_home();   // DCU:882-892
        } else if (tt_home_t_ == 0.0f && !tt_home_waited_) {
            tt_home_waited_ = true;
            WARLOK_LOG_INFO("WARLOK_XRDUEL turntable at %.0f deg waits to turn home: a piece is still moving", yaw);
        }
    } else if (vel != 0.0f) {
        // Coasting (DCU:893-917).
        if (busy) {
            vel = 0.0f;
        } else {
            if (rest) {
                vel *= std::exp(-3.0f * dt / kRestBrake);   // ~5 % left after 0.3 s
                if (std::fabs(vel) < 5.0f) vel = 0.0f;
                ++wheel_brakes_;
            }
            yaw += vel * dt;
            const float slow = (kFriction + kDrag * std::fabs(vel)) * dt;
            vel = std::fabs(vel) <= slow ? 0.0f : vel - (vel > 0.0f ? slow : -slow);
        }
    }
    turntable_vel_ = glm::radians(vel);
    if (yaw == yaw0) return;

    // A pocket passing the fixed pointer ticks (and buzzes the holding hand), at most 30 times a second (DCU:919-931).
    const int pocket = static_cast<int>(std::floor(yaw / kWheelPocketDeg));
    if (pocket != wheel_pocket_) {
        wheel_pocket_ = pocket;
        if (wheel_tick_gap_ <= 0.0f) {
            const float speed = std::clamp(std::fabs(yaw - yaw0) / std::max(dt, 0.001f) / 360.0f, 0.0f, 1.0f);
            if (audio_) audio_->play_sfx("S_UITick", 0.18f + 0.22f * speed, 0.85f + 0.4f * speed);
            wheel_tick_gap_ = 1.0f / 30.0f;
            ++wheel_ticks_;
            if (wheel_hand_ >= 0 && xr_session_) xr_session_->trigger_haptic(wheel_hand_, 0.25f, 20.0f);
        }
    }
    turntable_angle_ = glm::radians(yaw);
}

} // namespace warlok::game
