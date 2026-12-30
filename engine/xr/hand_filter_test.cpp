// Checks the hand-joint filter (xr/hand_filter.h, Unreal's FHandFilter ported): a moving hand isn't left behind, a real jump
// is followed rather than frozen (playtest 27, Justin: hands "frozen or stuck", "in the wrong place"), and a skeleton that
// isn't a hand is ridden out.

#include "xr/hand_filter.h"

#include <cstdio>

namespace {

int g_fails = 0;

void check(bool ok, const char* what, float value) {
    std::printf("%s %s (%.1f cm)\n", ok ? "PASS" : "FAIL", what, value * 100.0f);
    if (!ok) ++g_fails;
}

std::array<glm::vec3, warlok::xr::kHandJointCount> hand_at(const glm::vec3& wrist) {
    std::array<glm::vec3, warlok::xr::kHandJointCount> j{};
    std::array<float, warlok::xr::kHandJointCount> r{};
    warlok::xr::synthesize_hand_joints(warlok::xr::kHandRight, wrist, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 0.0f, 0.0f, j, r);
    return j;
}

} // namespace

int main() {
    using namespace warlok::xr;
    const float dt = 1.0f / 72.0f;
    std::array<float, kHandJointCount> radii{};
    radii.fill(0.009f);

    // 1. A hand sweeping sideways at 1 m/s for half a second: the shown wrist trails the real one by little.
    {
        JointFilter f;
        glm::vec3 w(0.0f, 1.0f, -0.3f);
        for (int i = 0; i < 36; ++i) { w.x += 1.0f * dt; auto j = hand_at(w); f.step(&j, radii, dt); }
        const float lag = glm::length(f.pos()[kJointWrist] - w);
        check(lag < 0.025f, "a hand moving at 1 m/s trails by under 2.5 cm", lag);
    }
    // 2. Held still: the shown hand settles on the real one.
    {
        JointFilter f;
        const glm::vec3 w(0.1f, 1.0f, -0.3f);
        for (int i = 0; i < 72; ++i) { auto j = hand_at(w); f.step(&j, radii, dt); }
        const float off = glm::length(f.pos()[kJointWrist] - w);
        check(off < 0.002f, "a still hand settles on the real one", off);
    }
    // 3. A real 30 cm jump (a recenter, a fast hand at 30 fps): ridden out, then followed. Never frozen at the old place.
    {
        JointFilter f;
        const glm::vec3 a(0.0f, 1.0f, -0.3f), b(0.3f, 1.0f, -0.3f);
        for (int i = 0; i < 36; ++i) { auto j = hand_at(a); f.step(&j, radii, dt); }
        bool shown = true;
        for (int i = 0; i < 72; ++i) { auto j = hand_at(b); shown = f.step(&j, radii, dt); }
        const float off = glm::length(f.pos()[kJointWrist] - b);
        check(shown && off < 0.01f, "after a 30 cm jump the hand is where it really is within a second", off);
    }
    // 4. A skeleton that isn't a hand (every joint on one point) isn't shown as one.
    {
        JointFilter f;
        std::array<glm::vec3, kHandJointCount> j{};
        j.fill(glm::vec3(0.0f, 1.0f, -0.3f));
        const bool shown = f.step(&j, radii, dt);
        check(!shown, "a collapsed skeleton isn't a hand", 0.0f);
    }
    // 5. Lost for a moment (under the 0.4 s grace): it coasts, then comes back without a jump.
    {
        JointFilter f;
        glm::vec3 w(0.0f, 1.0f, -0.3f);
        for (int i = 0; i < 36; ++i) { auto j = hand_at(w); f.step(&j, radii, dt); }
        bool coasting = true;
        for (int i = 0; i < 10; ++i) coasting = coasting && f.step(nullptr, radii, dt);
        for (int i = 0; i < 36; ++i) { auto j = hand_at(w); f.step(&j, radii, dt); }
        const float off = glm::length(f.pos()[kJointWrist] - w);
        check(coasting && off < 0.005f, "a hand lost for 0.14 s coasts, then settles back", off);
    }
    // --- The gestures and the palm, read from the joints alone (Heavenly Hollow's and Unreal's way) ---
    auto run = [&](HandTrackerFilter& f, const std::array<glm::vec3, kHandJointCount>& j, const std::array<float, kHandJointCount>& r,
                   float rt_pinch, float rt_grasp, bool right, int frames) {
        HandState hs;
        for (int i = 0; i < frames; ++i) {
            f.update(hs, true, true, j, r, false, j[kJointPalm], glm::quat(1.0f, 0.0f, 0.0f, 0.0f), rt_pinch, rt_grasp, false,
                     glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), dt, right);
        }
        return hs;
    };
    const glm::vec3 w0(0.1f, 1.0f, -0.3f);
    // 6. PICO's own values on a relaxed open hand (grasp 0.5 to 0.75, a pinch value that spikes): not a pinch, not a fist.
    {
        HandTrackerFilter f;
        const HandState hs = run(f, hand_at(w0), radii, 0.9f, 0.7f, true, 30);
        check(!hs.pinch_down && !hs.grasp_down, "a relaxed open hand is no pinch and no fist, whatever the runtime's values say", 0.0f);
    }
    // 7. Thumb and index tips together: a pinch at once, between the two tips; parted, it lets go after its 0.08 s hold.
    {
        HandTrackerFilter f;
        auto j = hand_at(w0);
        j[kJointThumbTip] = j[kJointIndexTip] + glm::vec3(0.008f, 0.0f, 0.0f);
        HandState hs = run(f, j, radii, 0.0f, 0.0f, true, 3);
        const float off = glm::length(hs.pinch_pos - 0.5f * (j[kJointThumbTip] + j[kJointIndexTip]));
        check(hs.pinch_down && off < 0.004f, "thumb and index tips together is a pinch, at the point between them", off);
        j[kJointThumbTip] = j[kJointIndexTip] + glm::vec3(0.06f, 0.0f, 0.0f);
        hs = run(f, j, radii, 1.0f, 0.0f, true, 3);
        const bool held = hs.pinch_down;   // 3 frames = 0.04 s: still held (and the filter is still easing the tips apart)
        hs = run(f, j, radii, 1.0f, 0.0f, true, 30);
        check(held && !hs.pinch_down, "parted, the pinch lets go after its hold, whatever the runtime's pinch value says", 0.0f);
    }
    // 8. The middle, ring and little fingers folded back into the palm: a fist. Not while a pinch is held.
    {
        auto fist = hand_at(w0);
        for (int base : { kJointMiddleMeta, kJointRingMeta, kJointLittleMeta }) {
            const glm::vec3 prox = fist[base + 1];
            fist[base + 2] = prox + glm::vec3(0.0f, -0.020f, -0.010f);
            fist[base + 3] = prox + glm::vec3(0.0f, -0.030f, 0.010f);
            fist[base + 4] = prox + glm::vec3(0.0f, -0.020f, 0.030f);
        }
        HandTrackerFilter f;
        HandState hs = run(f, fist, radii, 0.0f, 0.0f, true, 20);
        check(hs.grasp_down && !hs.pinch_down, "three fingers folded into the palm is a fist", 0.0f);
        HandTrackerFilter f2;
        auto both = fist;
        both[kJointThumbTip] = both[kJointIndexTip] + glm::vec3(0.008f, 0.0f, 0.0f);
        hs = run(f2, both, radii, 0.0f, 0.0f, true, 20);
        check(hs.pinch_down && !hs.grasp_down, "a fist doesn't start while a pinch is held", 0.0f);
    }
    // 8b. And the other way round: a pinch doesn't start inside a held fist (the thumb meeting the index as a fist carries).
    {
        auto fist = hand_at(w0);
        for (int base : { kJointMiddleMeta, kJointRingMeta, kJointLittleMeta }) {
            const glm::vec3 prox = fist[base + 1];
            fist[base + 2] = prox + glm::vec3(0.0f, -0.020f, -0.010f);
            fist[base + 3] = prox + glm::vec3(0.0f, -0.030f, 0.010f);
            fist[base + 4] = prox + glm::vec3(0.0f, -0.020f, 0.030f);
        }
        HandTrackerFilter f;
        HandState hs = run(f, fist, radii, 0.0f, 0.0f, true, 20);
        const bool was_fist = hs.grasp_down && !hs.pinch_down;
        auto both = fist;
        both[kJointThumbTip] = both[kJointIndexTip] + glm::vec3(0.008f, 0.0f, 0.0f);
        hs = run(f, both, radii, 0.0f, 0.0f, true, 20);
        check(was_fist && hs.grasp_down && !hs.pinch_down, "a pinch doesn't start inside a held fist", 0.0f);
    }
    // 9. The palm's facing from the joints, the same on either hand: a hand held palm down faces down, turned over it faces up.
    {
        auto left_hand = [&](const glm::quat& rot) {
            std::array<glm::vec3, kHandJointCount> j{};
            std::array<float, kHandJointCount> r{};
            synthesize_hand_joints(kHandLeft, w0, rot, 0.0f, 0.0f, j, r);
            return j;
        };
        auto right_hand = [&](const glm::quat& rot) {
            std::array<glm::vec3, kHandJointCount> j{};
            std::array<float, kHandJointCount> r{};
            synthesize_hand_joints(kHandRight, w0, rot, 0.0f, 0.0f, j, r);
            return j;
        };
        const glm::quat flat(1.0f, 0.0f, 0.0f, 0.0f), over = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        HandTrackerFilter a, b, c, d;
        const float rd = (run(a, right_hand(flat), radii, 0, 0, true, 5).palm_rot * glm::vec3(0.0f, -1.0f, 0.0f)).y;
        const float ld = (run(b, left_hand(flat), radii, 0, 0, false, 5).palm_rot * glm::vec3(0.0f, -1.0f, 0.0f)).y;
        const float ru = (run(c, right_hand(over), radii, 0, 0, true, 5).palm_rot * glm::vec3(0.0f, -1.0f, 0.0f)).y;
        const float lu = (run(d, left_hand(over), radii, 0, 0, false, 5).palm_rot * glm::vec3(0.0f, -1.0f, 0.0f)).y;
        check(rd < -0.9f && ld < -0.9f && ru > 0.9f && lu > 0.9f, "the palm faces down held flat and up turned over, on either hand", 0.0f);
    }
    // 10. PICO's radii, 15 mm on every joint: replaced by a hand's (a fingertip under 9 mm).
    {
        std::array<float, kHandJointCount> pico{};
        pico.fill(0.015f);
        HandTrackerFilter f;
        const HandState hs = run(f, hand_at(w0), pico, 0, 0, true, 3);
        check(hs.radii[kJointIndexTip] < 0.009f && hs.radii[kJointPalm] > hs.radii[kJointIndexTip], "15 mm on every joint becomes a hand's radii",
              hs.radii[kJointIndexTip]);
    }
    // 11. A bare hand whose joints are lost while it pinches (Heavenly Hollow's rule, as the headset session now feeds it:
    // no grip, no aim and none of the runtime's values for a bare hand): it is held, still pinching, through the 0.4 s
    // grace, then it is gone and has let go. A runtime pinch value of 1 through the loss presses nothing.
    {
        HandTrackerFilter f;
        auto j = hand_at(w0);
        j[kJointThumbTip] = j[kJointIndexTip] + glm::vec3(0.008f, 0.0f, 0.0f);
        HandState hs = run(f, j, radii, 0.0f, 0.0f, true, 10);
        const bool pinching = hs.tracked && hs.pinch_down;
        auto lost = [&](int frames) {
            for (int i = 0; i < frames; ++i) {
                f.update(hs, false, false, j, radii, false, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 0.0f, 0.0f, false,
                         glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), dt, true);
            }
        };
        lost(20);   // 0.28 s
        const bool held = hs.tracked && hs.joints_valid && hs.pinch_down && !hs.pinch_released;
        lost(15);   // 0.49 s in all
        const bool gone = !hs.tracked && !hs.joints_valid && !hs.pinch_down;
        check(pinching && held && gone, "a pinching hand lost by the tracker is held 0.4 s, then is gone and has let go", 0.0f);
        // back, open: it is a hand again at once, and nothing is pressed by coming back
        hs = run(f, hand_at(w0), radii, 1.0f, 1.0f, true, 2);
        check(hs.tracked && hs.joints_valid && !hs.pinch_down && !hs.grasp_down, "back and open, it is tracked again and presses nothing", 0.0f);
    }
    std::printf("%s hand filter tests, %d failed\n", g_fails ? "FAIL" : "PASS", g_fails);
    return g_fails ? 1 : 0;
}
