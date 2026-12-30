#pragma once

// Where the player sits at the table: the map from the headset's tracking space (LOCAL_FLOOR: the real floor and the
// runtime's own directions) to the game's world (the board's centre at x = z = 0, the seat on +Z, facing -Z).
// Ported from AWarlokXRPawn::Recenter (Source/WarlokChessXR/WarlokXRPawn.cpp:727-766) and its console defaults
// (WarlokXRPawn.cpp:62-73). Header-only so the desktop tests check the same math the headset runs.

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::xr {

struct SeatTransform {
    float yaw = 0.0f;       // radians about +Y, tracking -> world
    glm::vec3 shift{0.0f};  // added after the turn

    glm::quat turn() const { return glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)); }
    glm::vec3 point(const glm::vec3& p) const { return turn() * p + shift; }
    glm::vec3 dir(const glm::vec3& d) const { return turn() * d; }
    glm::quat rot(const glm::quat& q) const { return turn() * q; }
};

// Keep: the table keeps its turn (an automatic refit must never turn it). Reset: the runtime has re-aimed its space at
// the player (a system recenter), so drop our own turn. FaceBoard: wherever the head faces now becomes the board.
enum class SeatYaw { Keep, Reset, FaceBoard };

struct SeatParams {
    float eye_y = 1.25f;            // seated eye over the world floor (warlok.XR.SeatEyeCm, 125 cm default)
    float seat_dist = 0.46f;        // eye to the board's centre (warlok.XR.SeatDistCm 46)
    float stand_back = 0.14f;       // a standing head sits this much further back (warlok.XR.StandBackCm 14, playtest 18)
    float standing_head_y = 1.40f;  // a real head over this height counts as standing (warlok.XR.StandingHeadCm 140)
    float felt_y = 0.76f;           // the board's top over the world floor (TableHeightCm 76)
    float board_half = 0.20f;       // half the board's width (warlok.XR.BoardWidthCm 40)
    float reach_back_max = 0.08f;   // the eye at most this far past the game's seat (ReachBackMaxCm 8, playtest 26)
};

// The player's own table, kept by KEEP or by a palm held still (AWarlokXRPawn::GDesk, WarlokXRPawn.cpp:806-836): its
// felt over the real floor, and how much further back than the game's seat the eye sits at it. felt 0: none kept.
struct SeatDesk {
    float felt = 0.0f;
    float back = 0.0f;
};

// What a seat is in the room (DescribeSeat, WarlokXRPawn.cpp:906): the felt over the real floor, the eye's distance
// from the board's centre, and how far aside of the board's centre line the head is.
struct SeatPlace {
    float felt = 0.0f;
    float eye_to_board = 0.0f;
    float aside = 0.0f;
};

// How far the eye may sit from the board's centre (EyeCapCm, WarlokXRPawn.cpp:124): a little past the game's seat, and
// with a play area known (room_ahead > 0, metres in front of the head) never so far that the board's far edge and a
// fingertip past it leave it. Never under 30 cm.
inline float seat_eye_cap(const SeatParams& sp = {}, float room_ahead = -1.0f) {
    float cap = sp.seat_dist + sp.reach_back_max;
    if (room_ahead > 0.0f) cap = std::min(cap, room_ahead - sp.board_half - 0.08f);
    return std::max(0.30f, cap);
}

// A desk only for a head that sits at it (SeatOriginZ, WarlokXRPawn.cpp:876): the felt 15 to 85 cm under the eye.
// Standing up later, or a desk saved in another room, falls back to the eye's height.
inline bool seat_at_desk(const SeatDesk& desk, const glm::vec3& head_pos) {
    const float below = head_pos.y - desk.felt;
    return desk.felt > 0.0f && below >= 0.15f && below <= 0.85f;
}

// The height part of the map: the desk's own height when the head sits at one, else the eye at the seated height.
inline float seat_shift_y(const glm::vec3& head_pos, const SeatParams& sp = {}, const SeatDesk& desk = {}) {
    return seat_at_desk(desk, head_pos) ? sp.felt_y - desk.felt : sp.eye_y - head_pos.y;
}

// The turn about +Y that puts the head's flat forward on world -Z. Looking straight down, the top of the head points
// the way the body faces, so that is used instead.
inline float face_board_yaw(const glm::quat& head_rot) {
    const glm::vec3 f = head_rot * glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec2 flat(f.x, f.z);
    if (glm::length(flat) < 0.2f) {
        const glm::vec3 u = head_rot * glm::vec3(0.0f, 1.0f, 0.0f);
        flat = glm::vec2(u.x, u.z);
    }
    if (glm::length(flat) < 1e-4f) return 0.0f;
    // A head turned by a about +Y faces (-sin a, 0, -cos a); turning by -a brings it back to -Z.
    return -std::atan2(-flat.x, -flat.y);
}

// Seats the head (tracking space) on the seat: the eye at the seated height (or the table at the kept desk's), seat_dist
// in front of the board's centre, further back when standing or as far back as the desk was kept, but never past
// seat_eye_cap (AWarlokXRPawn::Recenter, WarlokXRPawn.cpp:727-766). The turn is what `mode` asks for.
inline SeatTransform seat_head(const SeatTransform& current, const glm::vec3& head_pos, const glm::quat& head_rot,
                               SeatYaw mode, const SeatParams& sp = {}, const SeatDesk& desk = {}, float room_ahead = -1.0f) {
    SeatTransform s;
    s.yaw = mode == SeatYaw::FaceBoard ? face_board_yaw(head_rot)
          : mode == SeatYaw::Reset     ? 0.0f
                                       : current.yaw;
    const bool standing = head_pos.y > sp.standing_head_y;
    float back = (standing ? sp.stand_back : 0.0f) + (seat_at_desk(desk, head_pos) ? desk.back : 0.0f);
    back = std::min(back, seat_eye_cap(sp, room_ahead) - sp.seat_dist);
    const glm::vec3 turned = s.turn() * glm::vec3(head_pos.x, 0.0f, head_pos.z);
    s.shift = glm::vec3(-turned.x, seat_shift_y(head_pos, sp, desk), sp.seat_dist + back - turned.z);
    return s;
}

// The height alone (AWarlokXRPawn::RefitHeight, WarlokXRPawn.cpp:785-800): sat down after seating standing, or the
// reverse. The eye goes back to the seat's height; the table stays where it stands in the room, turned as it was.
inline SeatTransform seat_height(const SeatTransform& current, const glm::vec3& head_pos, const SeatParams& sp = {},
                                 const SeatDesk& desk = {}) {
    SeatTransform s = current;
    s.shift.y = seat_shift_y(head_pos, sp, desk);
    return s;
}

inline SeatPlace seat_describe(const SeatTransform& s, const glm::vec3& head_pos, const SeatParams& sp = {}) {
    const glm::vec3 h = s.point(head_pos);
    return { sp.felt_y - s.shift.y, h.z, h.x };
}

// The seat as the player's own table (KeepSeatAsMine, WarlokXRPawn.cpp:962; SetDesk's limits).
inline SeatDesk seat_keep(const SeatTransform& s, const glm::vec3& head_pos, const SeatParams& sp = {}) {
    const SeatPlace p = seat_describe(s, head_pos, sp);
    return { std::max(0.0f, p.felt), std::clamp(p.eye_to_board - sp.seat_dist, -0.28f, sp.reach_back_max) };
}

// The table moved by `table_delta` (world metres) in the room: the map moves the other way, and the table never leaves
// reach (MoveSeat, WarlokXRPawn.cpp:938-960): the felt 30 to 140 cm up and 15 to 85 cm under the eye, the eye 30 cm to
// seat_eye_cap from the board's centre, the head at most 60 cm aside of it.
inline SeatTransform seat_move(const SeatTransform& current, const glm::vec3& head_pos, const glm::vec3& table_delta,
                               const SeatParams& sp = {}, float room_ahead = -1.0f) {
    SeatTransform s = current;
    s.shift -= table_delta;
    const float lo = std::max(0.30f, head_pos.y - 0.85f), hi = std::max(lo, std::min(1.40f, head_pos.y - 0.15f));
    s.shift.y = sp.felt_y - std::clamp(sp.felt_y - s.shift.y, lo, hi);
    const glm::vec3 turned = s.turn() * glm::vec3(head_pos.x, 0.0f, head_pos.z);
    s.shift.z = std::clamp(turned.z + s.shift.z, 0.30f, seat_eye_cap(sp, room_ahead)) - turned.z;
    s.shift.x = std::clamp(turned.x + s.shift.x, -0.60f, 0.60f) - turned.x;
    return s;
}

// The table under one flat hand (SolveOneHandSeat, WarlokXRPawn.cpp:1040-1068, Heavenly Hollow's placeByHand): its felt
// `lift` over the hand's lowest point (35 to 135 cm up, 15 to 85 cm under the eye), facing away from the player along
// head -> palm, the board's near edge about 4 cm past the palm and the head on its centre line. All in tracking space.
// False with no head pose yet.
inline bool seat_palm(const glm::vec3& head_pos, const glm::quat& head_rot, const glm::vec3& palm_pos, float lowest_y, float lift,
                      SeatTransform& out, const SeatParams& sp = {}, float room_ahead = -1.0f) {
    if (head_pos.y < 0.20f) return false;
    const float lo = std::max(0.35f, head_pos.y - 0.85f), hi = std::max(lo, std::min(1.35f, head_pos.y - 0.15f));
    const float felt = std::clamp(lowest_y + lift, lo, hi);
    const glm::vec2 to_hand(palm_pos.x - head_pos.x, palm_pos.z - head_pos.z);
    glm::vec2 facing(0.0f, -1.0f);
    if (glm::length(to_hand) > 0.10f) {
        facing = glm::normalize(to_hand);
    } else {
        const glm::vec3 f = head_rot * glm::vec3(0.0f, 0.0f, -1.0f);
        if (glm::length(glm::vec2(f.x, f.z)) > 1e-4f) facing = glm::normalize(glm::vec2(f.x, f.z));
    }
    out.yaw = -std::atan2(-facing.x, -facing.y);   // as face_board_yaw: the turn that puts `facing` on world -Z
    const float hand_dist = std::max(0.10f, glm::dot(to_hand, facing));
    const float eye = std::clamp(hand_dist + sp.board_half + 0.04f, 0.30f, seat_eye_cap(sp, room_ahead));
    const glm::vec3 turned = out.turn() * glm::vec3(head_pos.x, 0.0f, head_pos.z);
    out.shift = glm::vec3(-turned.x, sp.felt_y - felt, eye - turned.z);
    return true;
}

// RESET and CENTER (SolveHeadSeat, WarlokXRPawn.cpp:913-936): the board straight ahead of where the head looks now.
// game_default: the game's own seat (the eye's height, the seat's distance). Else the table keeps its height and the
// eye its distance.
inline SeatTransform seat_ahead(const SeatTransform& current, const glm::vec3& head_pos, const glm::quat& head_rot, bool game_default,
                                const SeatParams& sp = {}, float room_ahead = -1.0f) {
    SeatTransform s;
    s.yaw = face_board_yaw(head_rot);
    float y = current.shift.y, back = 0.0f;
    if (game_default) {
        y = sp.eye_y - head_pos.y;
        back = head_pos.y > sp.standing_head_y ? sp.stand_back : 0.0f;
    } else {
        back = std::max(seat_describe(current, head_pos, sp).eye_to_board, 0.30f) - sp.seat_dist;
    }
    back = std::min(back, seat_eye_cap(sp, room_ahead) - sp.seat_dist);
    const glm::vec3 turned = s.turn() * glm::vec3(head_pos.x, 0.0f, head_pos.z);
    s.shift = glm::vec3(-turned.x, y, sp.seat_dist + back - turned.z);
    return s;
}

inline bool seat_is_standing(const glm::vec3& head_pos, const SeatParams& sp = {}) {
    return head_pos.y > sp.standing_head_y;
}

// The head after the headset comes back (the app in front again, or put on again). Unreal waits 0.6 s for a pose and then
// keeps the seat and puts the tablet back at the eye (WarlokXRPlayerController.cpp:614-622, 1658-1663). On PICO the first
// head heights after a warm resume can still be in the frame from before the runtime's recenter: about 0.8 s of the old
// height, steady, with no flag saying so, then a jump to the new one (PICO's debugging note "warm resume can expose stale
// pre-recenter HMD height": sample over a window longer than the delay and use the settled tail, never the first steady
// samples). So what is placed from the head (the tablet, a seat a system recenter asks for) waits for this:
//  - at least 1.4 s, and the newest heights within 3 cm of each other for 0.3 s or more;
//  - 2.5 s at most, with whatever pose there is then;
//  - a reference-space change inside the window starts it again (that is the jump, announced).
// Heights at or under 0 are no pose. step() says true once, on the frame the head has settled.
struct HeadSettle {
    static constexpr float kMinSec = 1.4f, kMaxSec = 2.5f, kTailSec = 0.3f, kBandM = 0.03f;
    bool waiting = false;
    float t = 0.0f;                 // seconds since the window began
    float settled_y = 0.0f;         // the settled tail's mean height, once step() has said true
    static constexpr int kMax = 512;
    float st[kMax]{}, sy[kMax]{};   // the window's samples: when and how high
    int n = 0;

    void begin() { if (!waiting) { waiting = true; t = 0.0f; n = 0; } }   // several events fire together on a wake-up: one window
    void restart() { if (waiting) { t = 0.0f; n = 0; } }
    void cancel() { waiting = false; n = 0; }

    // The settled tail: back from the newest sample while within the band of it. Its span in seconds, and its mean.
    float tail(float* mean = nullptr) const {
        if (n <= 0) { if (mean) *mean = 0.0f; return 0.0f; }
        const float newest = sy[n - 1];
        int i = n - 1;
        double sum = 0.0;
        while (i >= 0 && std::fabs(sy[i] - newest) <= kBandM) { sum += sy[i]; --i; }
        if (mean) *mean = static_cast<float>(sum / static_cast<double>(n - 1 - i));
        return st[n - 1] - st[i + 1];
    }

    bool step(float dt, bool head_ok, float head_y) {
        if (!waiting) return false;
        t += dt;
        if (head_ok && head_y > 0.0f) {
            if (n == kMax) {   // a very fast display: keep the newer half
                for (int i = 0; i < kMax / 2; ++i) { st[i] = st[i + kMax / 2]; sy[i] = sy[i + kMax / 2]; }
                n = kMax / 2;
            }
            st[n] = t; sy[n] = head_y; ++n;
        }
        if (!head_ok || n == 0) return false;   // no pose to place anything from: the wait goes on (RecenterKeepSeat fails the same way)
        float mean = 0.0f;
        const float span = tail(&mean);
        if ((t >= kMinSec && span >= kTailSec) || t >= kMaxSec) {
            waiting = false;
            settled_y = mean;
            return true;
        }
        return false;
    }
};

} // namespace warlok::xr
