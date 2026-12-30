// Checks the headset seat (xr/seat.h): wherever the player stands in the room and whichever way they face, the seat
// puts their eye in front of the board at reach, as Unreal's AWarlokXRPawn::Recenter does.

#include "xr/seat.h"

#include <cstdio>

namespace {

int g_fails = 0;

bool near(const glm::vec3& a, const glm::vec3& b, float eps = 1e-4f) { return glm::length(a - b) < eps; }

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}

glm::quat facing(float yaw_deg, float pitch_deg = 0.0f) {
    return glm::angleAxis(glm::radians(yaw_deg), glm::vec3(0, 1, 0)) *
           glm::angleAxis(glm::radians(pitch_deg), glm::vec3(1, 0, 0));
}

} // namespace

int main() {
    using namespace warlok::xr;
    const SeatParams sp;
    const glm::vec3 seat(0.0f, sp.eye_y, sp.seat_dist);
    const glm::vec3 board(0.0f, sp.eye_y, 0.0f);  // the board's centre at eye height

    // 1. The PICO's floor origin far from the player (Justin, 2026-12-04: "the briefcase spawned in a location I
    // could not reach"): seated 2.3 m right, 1.7 m ahead of the origin, facing right.
    {
        const glm::vec3 head(2.3f, 1.10f, -1.7f);
        const glm::quat rot = facing(-90.0f);  // turned right: facing +X
        const SeatTransform s = seat_head({}, head, rot, SeatYaw::FaceBoard);
        check(near(s.point(head), seat), "far from the origin: the eye lands on the seat");
        check(near(s.dir(rot * glm::vec3(0, 0, -1)), glm::vec3(0, 0, -1)), "far from the origin: the eye faces the board");
        const glm::vec3 ahead = head + rot * glm::vec3(0, 0, -sp.seat_dist);
        check(near(s.point(ahead), board), "a point 46 cm ahead of the eye is the board's centre");
    }
    // 2. Facing behind the origin's forward.
    {
        const glm::vec3 head(-0.4f, 1.2f, 0.9f);
        const glm::quat rot = facing(180.0f);
        const SeatTransform s = seat_head({}, head, rot, SeatYaw::FaceBoard);
        check(near(s.point(head + rot * glm::vec3(0, 0, -sp.seat_dist)), board), "facing backwards: the board is ahead");
    }
    // 3. Looking down at the hands when the seat is taken: the turn still follows the body.
    {
        const glm::vec3 head(1.0f, 1.2f, 1.0f);
        const glm::quat rot = facing(35.0f, -85.0f);
        const SeatTransform s = seat_head({}, head, rot, SeatYaw::FaceBoard);
        check(std::fabs(s.yaw - glm::radians(-35.0f)) < 1e-3f, "looking down: the turn is the body's");
    }
    // 4. Standing (playtest 18): 14 cm further back.
    {
        const glm::vec3 head(0.3f, 1.65f, 0.2f);
        const SeatTransform s = seat_head({}, head, facing(0.0f), SeatYaw::FaceBoard);
        // Unreal's 14 cm (playtest 18) is capped since playtest 26: the eye never more than 8 cm past the game's seat.
        check(near(s.point(head), glm::vec3(0.0f, sp.eye_y, sp.seat_dist + sp.reach_back_max)), "standing: 8 cm further back, the cap");
        check(seat_is_standing(head), "a 165 cm head counts as standing");
    }
    // 5. Keep and Reset.
    {
        SeatTransform cur;
        cur.yaw = 0.7f;
        const glm::vec3 head(0.5f, 1.2f, -0.3f);
        const SeatTransform k = seat_head(cur, head, facing(20.0f), SeatYaw::Keep);
        check(std::fabs(k.yaw - 0.7f) < 1e-6f && near(k.point(head), seat), "keep: the turn stays, the eye is seated");
        const SeatTransform r = seat_head(cur, head, facing(20.0f), SeatYaw::Reset);
        check(std::fabs(r.yaw) < 1e-6f && near(r.point(head), seat), "reset: no turn, the eye is seated");
    }
    // 6. Hands move with the head: a hand 30 cm ahead and 40 cm down stays 30 cm ahead and 40 cm down.
    {
        const glm::vec3 head(-1.5f, 1.15f, 2.0f);
        const glm::quat rot = facing(120.0f);
        const SeatTransform s = seat_head({}, head, rot, SeatYaw::FaceBoard);
        const glm::vec3 hand = head + rot * glm::vec3(0.0f, -0.40f, -0.30f);
        check(near(s.point(hand), seat + glm::vec3(0.0f, -0.40f, -0.30f)), "a hand keeps its place relative to the eye");
    }

    // 7. Height only: seated standing, then sat down 45 cm lower and 20 cm forward. The eye's height is the seat's again;
    // the table hasn't moved or turned in the room (a point of the room maps as before, except for height).
    {
        const glm::vec3 standing(0.4f, 1.68f, 0.9f);
        const glm::quat rot = facing(35.0f);
        const SeatTransform a = seat_head({}, standing, rot, SeatYaw::FaceBoard);
        const glm::vec3 sat = standing + glm::vec3(0.0f, -0.45f, 0.0f) + rot * glm::vec3(0.0f, 0.0f, -0.20f);
        const SeatTransform b = seat_height(a, sat);
        const glm::vec3 room(1.0f, 0.7f, -2.0f);
        const glm::vec3 pa = a.point(room), pb = b.point(room);
        check(std::fabs(b.point(sat).y - sp.eye_y) < 1e-4f, "height only: the eye is at the seat's height again");
        check(std::fabs(b.yaw - a.yaw) < 1e-6f && std::fabs(pa.x - pb.x) < 1e-4f && std::fabs(pa.z - pb.z) < 1e-4f,
              "height only: the table hasn't moved or turned in the room");
    }

    // 8. One flat hand places the table (SolveOneHandSeat): seated anywhere in the room, a palm 28 cm ahead and to the
    // right, 42 cm under the eye. The felt lands 1.5 cm over the hand's lowest point, the table faces away along
    // head -> palm with the head on its centre line, and the board's near edge is 4 cm past the palm.
    {
        const glm::vec3 head(1.4f, 1.18f, -0.6f);
        const glm::quat rot = facing(70.0f);
        const glm::vec3 palm = head + glm::vec3(0.20f, -0.42f, -0.20f);   // 28 cm off, at 45 degrees in the room
        SeatTransform s;
        const bool ok = seat_palm(head, rot, palm, palm.y - 0.01f, 0.015f, s);
        const glm::vec3 wh = s.point(head), wp = s.point(palm);
        const float dist = glm::length(glm::vec2(0.20f, 0.20f));
        check(ok && std::fabs(s.point(glm::vec3(palm.x, palm.y - 0.01f, palm.z)).y - (sp.felt_y - 0.015f)) < 1e-4f,
              "palm: the felt is 1.5 cm over the hand's lowest point");
        check(std::fabs(wh.x) < 1e-4f && std::fabs(wp.x) < 1e-4f && wp.z < wh.z, "palm: head and hand on the board's centre line, the hand ahead");
        check(std::fabs(wh.z - (dist + sp.board_half + 0.04f)) < 1e-4f && std::fabs((wp.z - sp.board_half) - 0.04f) < 1e-4f,
              "palm: the board's near edge is 4 cm past the palm");
        // Kept, then the next launch seats the head at that desk: the same felt, the same distance.
        const SeatDesk desk = seat_keep(s, head);
        const SeatTransform again = seat_head({}, head, facing(15.0f), SeatYaw::FaceBoard, sp, desk);
        const SeatPlace a = seat_describe(s, head), b = seat_describe(again, head);
        check(seat_at_desk(desk, head) && std::fabs(a.felt - b.felt) < 1e-4f && std::fabs(a.eye_to_board - b.eye_to_board) < 1e-4f,
              "kept: the next launch finds the felt at its height and the eye at its distance");
        // Slouched 9 cm lower at that launch: the table is still at the real desk's height (the eye isn't what places it).
        const glm::vec3 low = head - glm::vec3(0.0f, 0.09f, 0.0f);
        check(std::fabs(seat_describe(seat_head({}, low, facing(15.0f), SeatYaw::FaceBoard, sp, desk), low).felt - a.felt) < 1e-4f,
              "kept: a lower head doesn't lower the table");
        // Stood up (the felt over 85 cm under the eye): the desk doesn't apply, the eye's height does.
        const glm::vec3 up(head.x, 1.72f, head.z);
        check(!seat_at_desk(desk, up) && std::fabs(seat_head({}, up, rot, SeatYaw::FaceBoard, sp, desk).point(up).y - sp.eye_y) < 1e-4f,
              "kept: standing falls back to the eye's height");
    }
    // 9. A palm far out, on the floor, or too near the eye: inside reach all the same.
    {
        const glm::vec3 head(0.0f, 1.20f, 0.0f);
        SeatTransform s;
        seat_palm(head, facing(0.0f), head + glm::vec3(0.0f, -0.40f, -0.70f), 0.80f, 0.015f, s);
        check(std::fabs(seat_describe(s, head).eye_to_board - seat_eye_cap()) < 1e-4f, "palm: an arm's length out is capped at 54 cm from the eye");
        seat_palm(head, facing(0.0f), head + glm::vec3(0.0f, -1.15f, -0.30f), 0.05f, 0.015f, s);
        check(std::fabs(seat_describe(s, head).felt - 0.35f) < 1e-4f, "palm: a hand at the floor gives a 35 cm table, no lower");
        seat_palm(head, facing(0.0f), head + glm::vec3(0.0f, -0.05f, -0.30f), 1.15f, 0.015f, s);
        check(std::fabs(seat_describe(s, head).felt - 1.05f) < 1e-4f, "palm: a hand at the chin gives a table 15 cm under the eye, no higher");
        // The hand straight under the head: the head's own facing is used.
        seat_palm(head, facing(-90.0f), head + glm::vec3(0.02f, -0.40f, 0.0f), 0.80f, 0.015f, s);
        check(near(s.dir(facing(-90.0f) * glm::vec3(0, 0, -1)), glm::vec3(0, 0, -1)), "palm: a hand under the head leaves the facing to the head");
    }
    // 10. Moving the table (MoveSeat): it follows the hand, and never leaves reach.
    {
        const glm::vec3 head(0.7f, 1.20f, 0.3f);
        const SeatTransform a = seat_head({}, head, facing(40.0f), SeatYaw::FaceBoard);
        const glm::vec3 room(0.2f, 0.9f, -0.5f);
        const SeatTransform b = seat_move(a, head, glm::vec3(0.05f, -0.03f, 0.04f));
        check(near(b.point(room), a.point(room) - glm::vec3(0.05f, -0.03f, 0.04f)), "move: the table goes with the hand (the room the other way)");
        const SeatPlace far = seat_describe(seat_move(a, head, glm::vec3(1.5f, -2.0f, -2.0f)), head);
        check(std::fabs(far.eye_to_board - seat_eye_cap()) < 1e-4f && std::fabs(std::fabs(far.aside) - 0.60f) < 1e-4f &&
              std::fabs(far.felt - 0.35f) < 1e-4f, "move: pushed 2 m away, it stops at 54 cm ahead, 60 cm aside and 85 cm under the eye");
    }
    // 11. RESET and CENTER (SolveHeadSeat): the board straight ahead of the head again.
    {
        const glm::vec3 head(0.7f, 1.10f, 0.3f);
        SeatTransform placed;
        seat_palm(head, facing(0.0f), head + glm::vec3(0.0f, -0.45f, -0.10f), 0.64f, 0.015f, placed);
        const glm::quat rot = facing(-120.0f);
        const SeatTransform centre = seat_ahead(placed, head, rot, false);
        const SeatPlace was = seat_describe(placed, head), now = seat_describe(centre, head);
        check(near(centre.dir(rot * glm::vec3(0, 0, -1)), glm::vec3(0, 0, -1)) && std::fabs(now.aside) < 1e-4f &&
              std::fabs(now.felt - was.felt) < 1e-4f && std::fabs(now.eye_to_board - was.eye_to_board) < 1e-4f,
              "center: ahead of the head, the same height and distance");
        const SeatTransform reset = seat_ahead(placed, head, rot, true);
        check(near(reset.point(head), seat), "reset: the game's own seat");
    }

    // 12. The head after the headset comes back (HeadSettle): PICO's warm resume gives about 0.8 s of the height from before
    // its recenter, steady, then the new one. Nothing is placed from the stale stretch.
    {
        auto run = [](float stale_sec, float stale_y, float real_y, float hz, float jitter, float lose_until, float* fired_at, float* y) {
            HeadSettle hs;
            hs.begin();
            const float dt = 1.0f / hz;
            for (int f = 0; f < 600; ++f) {
                const float t = (f + 1) * dt;
                const bool ok = t > lose_until;
                const float h = (t <= stale_sec ? stale_y : real_y) + ((f & 1) ? jitter : -jitter);
                if (hs.step(dt, ok, h)) { *fired_at = t; *y = hs.settled_y; return true; }
            }
            return false;
        };
        float at = 0.0f, y = 0.0f;
        check(run(0.8f, 1.52f, 0.91f, 72.0f, 0.002f, 0.0f, &at, &y) && at >= 1.4f && at < 1.45f && std::fabs(y - 0.91f) < 0.005f,
              "settle: 0.8 s of a stale 1.52 m, then 0.91 m: settled at 1.4 s on 0.91 m (PICO's measured case)");
        check(run(0.0f, 0.0f, 1.10f, 90.0f, 0.004f, 0.0f, &at, &y) && at >= 1.4f && at < 1.45f && std::fabs(y - 1.10f) < 0.005f,
              "settle: a head that was right all along still waits the 1.4 s");
        check(run(1.3f, 1.52f, 0.91f, 72.0f, 0.002f, 0.0f, &at, &y) && at >= 1.58f && at < 1.66f && std::fabs(y - 0.91f) < 0.005f,
              "settle: a jump at 1.3 s holds it until the new height has stood 0.3 s");
        check(run(9.0f, 1.20f, 1.20f, 72.0f, 0.03f, 0.0f, &at, &y) && at >= 2.5f && at < 2.55f,
              "settle: a head that never holds still is taken at 2.5 s");
        check(run(0.0f, 0.0f, 1.00f, 72.0f, 0.0f, 3.0f, &at, &y) && at > 3.0f && at < 3.05f,
              "settle: no pose until 3 s: it waits for one, then takes it");
        HeadSettle hs;
        check(!hs.step(0.1f, true, 1.0f), "settle: nothing fires when no window was begun");
        hs.begin();
        for (int f = 0; f < 72; ++f) hs.step(1.0f / 72.0f, true, 1.52f);
        hs.restart();   // the runtime announced its recenter 1 s in
        bool early = false;
        float fired = 0.0f;
        for (int f = 0; f < 400 && fired == 0.0f; ++f) {
            if (hs.step(1.0f / 72.0f, true, 0.91f)) fired = 1.0f + (f + 1) / 72.0f;
            else if (f < 90) early = early || !hs.waiting;
        }
        check(!early && fired >= 2.4f && fired < 2.45f && std::fabs(hs.settled_y - 0.91f) < 1e-3f,
              "settle: a space change 1 s in starts the window again (settled 1.4 s after it)");
        hs.begin();
        hs.begin();   // FOCUSED and the headset-on event together: one window
        check(hs.waiting && hs.t == 0.0f, "settle: two wake-up events make one window");
    }

    std::printf("%s seat tests, %d failed\n", g_fails ? "FAIL" : "PASS", g_fails);
    return g_fails ? 1 : 0;
}
