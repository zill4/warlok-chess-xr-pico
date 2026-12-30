// Checks the model of PICO's hand tracker (xr/pico_hand_model.h): its sample rates and latency, its tremble, its drop-out
// statistics against Heavenly Hollow's PICO measurement, PICO's documented range with its soft edge, one hand covering the
// other, a hand out of sight, that the same seed gives the same hands, and that the hand shapes it is fed read as what they
// are through the headset's own HandTrackerFilter (a pinch, a fist, an open hand), also through the tracker's faults.

#include "xr/pico_hand_model.h"

#include <cstdio>
#include <vector>

namespace {

using namespace warlok::xr;

int g_fails = 0;

void check(bool ok, const char* what, double value, const char* unit = "") {
    std::printf("%s %s (%.3g%s)\n", ok ? "PASS" : "FAIL", what, value, unit);
    if (!ok) ++g_fails;
}
void info(const char* what, double value, const char* unit = "") { std::printf("INFO %s (%.3g%s)\n", what, value, unit); }

// The seated eye of the play bot (xr/seat.h: 125 cm up, looking 45 deg down at the board).
HeadPose head_pose() {
    HeadPose h;
    h.pos = glm::vec3(0.0f, 1.25f, 0.46f);
    h.rot = glm::angleAxis(glm::radians(-45.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    h.forward = h.rot * glm::vec3(0.0f, 0.0f, -1.0f);
    h.up = h.rot * glm::vec3(0.0f, 1.0f, 0.0f);
    h.right = h.rot * glm::vec3(1.0f, 0.0f, 0.0f);
    return h;
}

// A hand whose palm is at `palm`, fingers along the head's forward axis, palm down.
PicoHandTruth hand_at(int h, const glm::vec3& palm, const HeadPose& head, const BareHandShape& s = {}) {
    PicoHandTruth t;
    const glm::quat rot = bare_hand_rot(head.forward, glm::vec3(0.0f, -1.0f, 0.0f));
    const auto L = bare_hand_local(h, s);
    const glm::vec3 wrist = palm - rot * L[kJointPalm];
    for (int j = 0; j < kHandJointCount; ++j) t.joints[j] = wrist + rot * L[j];
    t.aim_origin = t.joints[kJointIndexProx];
    t.aim_dir = head.forward;
    return t;
}

// The palm `dist` from the eye, `up` degrees above the head's forward axis and `aside` to its right.
glm::vec3 palm_at(const HeadPose& head, float dist, float up, float aside) {
    const float u = glm::radians(up), a = glm::radians(aside);
    const glm::vec3 d = head.forward * (std::cos(u) * std::cos(a)) + head.up * std::sin(u) + head.right * (std::cos(u) * std::sin(a));
    return head.pos + glm::normalize(d) * dist;
}

// The tracked share of a still right hand's frames over `secs` (the left hand out of sight).
float tracked_share(const PicoTrackerParams& p, const glm::vec3& palm, float secs = 60.0f, uint64_t seed = 7) {
    PicoHandTracker tr(p, seed);
    const HeadPose head = head_pose();
    PicoHandTruth t[2];
    t[kHandLeft].present = false;
    t[kHandRight] = hand_at(kHandRight, palm, head);
    int n = 0, seen = 0;
    const double dt = 1.0 / 72.0;
    for (double now = 0.0; now < secs; now += dt) {
        tr.step(now, head, t);
        if (now < 1.0) continue;
        ++n;
        if (tr.report(kHandRight).tracked) ++seen;
    }
    return n ? static_cast<float>(seen) / n : 0.0f;
}

// The headset's filter on a report, as OpenXrSession::update_hands calls it for a bare hand (no grip, no runtime pinch or
// grasp, not a controller).
void filter(HandTrackerFilter& f, HandState& hs, const PicoHandReport& r, float dt, int h) {
    hs = HandState{};
    f.update(hs, r.tracked, r.tracked, r.joints, r.radii, false, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 0.0f, 0.0f,
             r.aim_valid, r.aim_origin, r.aim_dir, dt, h == kHandRight, false, false);
}

PicoTrackerParams quiet() {   // no drop-outs or glitches: the tremble, the rate and the latency only
    PicoTrackerParams p;
    p.dropout_per_min = 0.0f;
    p.glitch_per_min = 0.0f;
    return p;
}

} // namespace

int main() {
    const HeadPose head = head_pose();
    const glm::vec3 near_palm = palm_at(head, 0.35f, 0.0f, 0.0f);

    // 1. The sample rate: the joints change 30 (or 60) times a second, whatever the frame rate, and repeat in between.
    for (float hz : { 30.0f, 60.0f }) {
        for (double fps : { 72.0, 90.0, 144.0 }) {
            PicoTrackerParams p = quiet();
            p.sample_hz = hz;
            PicoHandTracker tr(p, 3);
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            t[kHandRight] = hand_at(kHandRight, near_palm, head);
            uint64_t last_n = 0, first_n = 0;
            int seen = 0, repeats_differ = 0;
            glm::vec3 last_tip(0.0f);
            for (double now = 0.0; now < 20.0; now += 1.0 / fps) {
                tr.step(now, head, t);
                const auto& r = tr.report(kHandRight);
                if (now < 1.0 || !r.tracked) { first_n = last_n = r.sample_n; last_tip = r.joints[kJointIndexTip]; continue; }
                if (r.sample_n != last_n) ++seen;
                else if (r.joints[kJointIndexTip] != last_tip) ++repeats_differ;
                last_n = r.sample_n;
                last_tip = r.joints[kJointIndexTip];
            }
            // Every sample is taken; the app sees each one unless two land in one frame (60 Hz samples at 72 fps).
            const double taken = static_cast<double>(last_n - first_n);
            char what[200];
            std::snprintf(what, sizeof(what), "%.0f Hz tracking at %.0f fps: %.0f samples in 19 s, %d of them seen, the same joints in between",
                          hz, fps, taken, seen);
            check(std::abs(taken - 19.0 * hz) <= 2.0 && seen >= 0.9 * std::min<double>(taken, 19.0 * fps) && repeats_differ == 0, what, taken, " samples");
        }
    }

    // 2. The latency: the joints the app reads were taken latency (+- jitter) plus up to a sample period and a frame ago.
    {
        const PicoTrackerParams p = quiet();
        PicoHandTracker tr(p, 4);
        PicoHandTruth t[2];
        t[kHandLeft].present = false;
        t[kHandRight] = hand_at(kHandRight, near_palm, head);
        const double dt = 1.0 / 72.0;
        double lo = 1.0, hi = 0.0, sum = 0.0;
        int n = 0;
        for (double now = 0.0; now < 10.0; now += dt) {
            tr.step(now, head, t);
            if (now < 1.0) continue;
            const double age = now - tr.report(kHandRight).sample_t;
            lo = std::min(lo, age);
            hi = std::max(hi, age);
            sum += age;
            ++n;
        }
        const double period = 1.0 / p.sample_hz;
        check(lo >= p.latency_sec - p.latency_jitter_sec - 1e-6 && hi <= p.latency_sec + p.latency_jitter_sec + period + dt + 1e-6,
              "the joints are latency + up to a sample old (mean ms)", 1000.0 * sum / n, " ms");
    }

    // 3. The tremble: a still hand's fingertip and knuckle wobble by HH's measured 2.5 and 1.5 mm (plus the whole hand's 1 mm).
    {
        PicoHandTracker tr(quiet(), 5);
        PicoHandTruth t[2];
        t[kHandLeft].present = false;
        t[kHandRight] = hand_at(kHandRight, near_palm, head);
        double tip2 = 0.0, knuckle2 = 0.0;
        int n = 0;
        uint64_t last_n = 0;
        for (double now = 0.0; now < 30.0; now += 1.0 / 72.0) {
            tr.step(now, head, t);
            const auto& r = tr.report(kHandRight);
            if (now < 1.0 || !r.tracked || r.sample_n == last_n) continue;
            last_n = r.sample_n;
            const glm::vec3 dt_ = r.joints[kJointIndexTip] - t[kHandRight].joints[kJointIndexTip];
            const glm::vec3 dk = r.joints[kJointIndexProx] - t[kHandRight].joints[kJointIndexProx];
            tip2 += glm::dot(dt_, dt_) / 3.0;
            knuckle2 += glm::dot(dk, dk) / 3.0;
            ++n;
        }
        const double tip = std::sqrt(tip2 / n) * 1000.0, knuckle = std::sqrt(knuckle2 / n) * 1000.0;
        check(tip > 2.3 && tip < 3.4, "a still fingertip trembles about 2.5 mm a sample, an axis (with the whole hand's 1 mm)", tip, " mm");
        check(knuckle > 1.4 && knuckle < 2.4, "a still knuckle trembles about 1.5 mm a sample, an axis", knuckle, " mm");
    }

    // 4. Drop-outs: about 18 in 3 minutes (HH's PICO count), mostly a few frames, the odd one long. Thirty minutes in view.
    {
        PicoTrackerParams p;
        p.glitch_per_min = 0.0f;
        PicoHandTracker tr(p, 6);
        PicoHandTruth t[2];
        t[kHandLeft].present = false;
        t[kHandRight] = hand_at(kHandRight, near_palm, head);
        int frames = 0, seen = 0;
        for (double now = 0.0; now < 1800.0; now += 1.0 / 72.0) {
            tr.step(now, head, t);
            if (now < 1.0) continue;
            ++frames;
            if (tr.report(kHandRight).tracked) ++seen;
        }
        const auto& s = tr.stats(kHandRight);
        const int drops = s.losses[static_cast<int>(PicoLoss::Dropout)];
        int ended = 0;
        for (int b = 0; b < 6; ++b) ended += s.lengths[b];
        check(drops >= 140 && drops <= 220, "drop-outs in 30 minutes in view: about 180 (HH: 18 in 3 minutes)", drops);
        check(s.losses[static_cast<int>(PicoLoss::Range)] == 0 && s.losses[static_cast<int>(PicoLoss::Occluded)] == 0,
              "a hand well in view is lost to nothing but drop-outs", s.losses[static_cast<int>(PicoLoss::Range)]);
        const double short_share = 100.0 * s.lengths[0] / std::max(ended, 1);
        check(short_share > 40.0 && short_share < 65.0, "about half the drop-outs are under 0.1 s (a few frames)", short_share, " %");
        const double longer = 100.0 * (s.lengths[4] + s.lengths[5]) / std::max(ended, 1);
        check(longer > 2.0 && longer < 15.0, "the odd drop-out lasts 0.4 s or more (about 1 in 14 at 30 Hz)", longer, " %");
        check(s.longest_sec <= p.long_dropout_max_sec + 0.04f, "none longer than 1.5 s", s.longest_sec, " s");
        check(seen > frames * 0.97, "a hand in view is tracked over 97 % of the time", 100.0 * seen / frames, " %");
    }

    // 5. PICO's range, with the soft edge: well inside it the hand is seen; past 50 cm it is lost more, and for good at 95 cm;
    //    under 15 cm never; past each angle's limit and its band, never.
    {
        PicoTrackerParams p;
        p.dropout_per_min = 0.0f;
        p.glitch_per_min = 0.0f;
        check(tracked_share(p, palm_at(head, 0.30f, 0.0f, 0.0f)) > 0.999f, "30 cm straight ahead: always seen", tracked_share(p, palm_at(head, 0.30f, 0.0f, 0.0f)));
        const float at70 = tracked_share(p, palm_at(head, 0.70f, 0.0f, 0.0f), 300.0f);
        check(at70 > 0.85f && at70 < 0.999f, "70 cm (past the documented 50): seen, with losses", at70);
        check(tracked_share(p, palm_at(head, 0.97f, 0.0f, 0.0f)) == 0.0f, "97 cm: never", 0.0);
        check(tracked_share(p, palm_at(head, 0.14f, 0.0f, 0.0f)) == 0.0f, "14 cm from the eye: never", 0.0);
        const float near18 = tracked_share(p, palm_at(head, 0.18f, 0.0f, 0.0f), 120.0f);
        check(near18 > 0.0f && near18 < 0.99f, "18 cm (nearing the face): seen with losses", near18);
        check(tracked_share(p, palm_at(head, 0.35f, 50.0f, 0.0f)) > 0.999f, "50 deg up: seen", 1.0);
        check(tracked_share(p, palm_at(head, 0.35f, 70.0f, 0.0f)) == 0.0f, "70 deg up (57.5 + 10): never", 0.0);
        const float down78 = tracked_share(p, palm_at(head, 0.35f, -78.0f, 0.0f), 120.0f);
        check(down78 > 0.0f && down78 < 0.999f, "78 deg down (past 72.5): seen with losses", down78);
        check(tracked_share(p, palm_at(head, 0.35f, -85.0f, 0.0f)) == 0.0f, "85 deg down: never", 0.0);
        check(tracked_share(p, palm_at(head, 0.35f, 0.0f, 55.0f)) > 0.999f, "55 deg right: seen", 1.0);
        check(tracked_share(p, palm_at(head, 0.35f, 0.0f, -75.0f)) == 0.0f, "75 deg left: never", 0.0);
        PicoTrackerParams w = PicoTrackerParams::doc_wall();
        w.dropout_per_min = 0.0f;
        w.glitch_per_min = 0.0f;
        check(tracked_share(w, palm_at(head, 0.40f, 0.0f, 0.0f)) > 0.999f, "the documented range as a wall: 40 cm seen", 1.0);
        check(tracked_share(w, palm_at(head, 0.56f, 0.0f, 0.0f)) == 0.0f, "the documented range as a wall: 56 cm never", 0.0);
    }

    // 6. One hand over the other: the far hand right behind the near one (as the eye sees them) is lost; side by side, seen.
    {
        PicoTrackerParams p = quiet();
        for (int k = 0; k < 2; ++k) {
            PicoHandTracker tr(p, 8);
            PicoHandTruth t[2];
            t[kHandRight] = hand_at(kHandRight, palm_at(head, 0.45f, 0.0f, 0.0f), head);
            t[kHandLeft] = hand_at(kHandLeft, palm_at(head, 0.30f, 0.0f, k == 0 ? 0.0f : -30.0f), head);
            int n = 0, seen = 0;
            for (double now = 0.0; now < 30.0; now += 1.0 / 72.0) {
                tr.step(now, head, t);
                if (now < 1.0) continue;
                ++n;
                if (tr.report(kHandRight).tracked) ++seen;
            }
            const float share = static_cast<float>(seen) / n;
            if (k == 0) check(share < 0.05f, "a hand right behind the other (from the eye) is lost", share);
            else check(share > 0.999f, "a hand beside the other is seen", share);
        }
    }

    // 7. Out of sight (the bot's lost keys): not tracked, and seen again no sooner than the reacquire time after it is back.
    {
        PicoHandTracker tr(quiet(), 9);
        PicoHandTruth t[2];
        t[kHandLeft].present = false;
        t[kHandRight] = hand_at(kHandRight, near_palm, head);
        double back_at = -1.0, gone_seen = 0.0;
        for (double now = 0.0; now < 4.0; now += 1.0 / 72.0) {
            t[kHandRight].present = !(now >= 1.0 && now < 2.0);
            tr.step(now, head, t);
            const bool tracked = tr.report(kHandRight).tracked;
            if (now >= 1.1 && now < 2.0 && tracked) gone_seen += 1.0;
            if (now >= 2.0 && tracked && back_at < 0.0) back_at = now;
        }
        check(gone_seen == 0.0 && back_at >= 2.0 + quiet().reacquire_sec && back_at < 2.0 + quiet().reacquire_sec + 0.1,
              "out of sight: lost, and back after the reacquire time (s after it returned)", back_at - 2.0, " s");
    }

    // 8. The same seed, the same hands.
    {
        PicoHandTracker a(PicoTrackerParams::harsh(), 11), b(PicoTrackerParams::harsh(), 11);
        PicoHandTruth t[2];
        t[kHandLeft] = hand_at(kHandLeft, palm_at(head, 0.4f, -20.0f, -25.0f), head);
        t[kHandRight] = hand_at(kHandRight, palm_at(head, 0.6f, -10.0f, 15.0f), head);
        bool same = true;
        for (double now = 0.0; now < 20.0 && same; now += 1.0 / 72.0) {
            a.step(now, head, t);
            b.step(now, head, t);
            for (int h = 0; h < 2; ++h) {
                same = same && a.report(h).tracked == b.report(h).tracked && a.report(h).joints == b.report(h).joints;
            }
        }
        check(same, "the same seed gives the same reports", 0.0);
    }

    // 9. The shapes through the headset's filter: an open hand is no pinch and no fist; a pinch presses; a fist closes without a
    //    pinch on the way; each again through the tracker's tremble, rate and latency; and a pinch held 3 s is one pinch.
    {
        const float dt = 1.0f / 72.0f;
        auto read = [&](int h, const BareHandShape& s, int frames, HandState& hs) {
            HandTrackerFilter f;
            PicoHandReport r;
            r.tracked = true;
            r.radii.fill(0.015f);
            const auto t = hand_at(h, near_palm, head, s);
            r.joints = t.joints;
            for (int i = 0; i < frames; ++i) filter(f, hs, r, dt, h);
        };
        for (int h : { kHandLeft, kHandRight }) {
            HandState hs;
            read(h, BareHandShape{}, 20, hs);
            check(!hs.pinch_down && !hs.grasp_down && hs.pinch_strength < 0.1f && hs.grasp_strength < 0.1f,
                  h == kHandRight ? "R: a relaxed open hand is no pinch and no fist (pinch strength)" : "L: a relaxed open hand is no pinch and no fist (pinch strength)",
                  hs.pinch_strength);
            BareHandShape pinch;
            pinch.pinch = 1.0f;
            read(h, pinch, 20, hs);
            check(hs.pinch_down && !hs.grasp_down, h == kHandRight ? "R: a pinch reads as a pinch" : "L: a pinch reads as a pinch", hs.pinch_strength);
            BareHandShape fist;
            fist.fist = 1.0f;
            read(h, fist, 20, hs);
            check(hs.grasp_down && !hs.pinch_down, h == kHandRight ? "R: a fist reads as a fist" : "L: a fist reads as a fist", hs.grasp_strength);
            // Closing to a fist and opening again, slowly: never a pinch on the way.
            HandTrackerFilter f;
            float most = 0.0f;
            bool pinched = false;
            for (int i = 0; i <= 144; ++i) {
                BareHandShape s;
                s.fist = i <= 72 ? i / 72.0f : (144 - i) / 72.0f;
                PicoHandReport r;
                r.tracked = true;
                r.radii.fill(0.015f);
                r.joints = hand_at(h, near_palm, head, s).joints;
                filter(f, hs, r, dt, h);
                most = std::max(most, hs.pinch_strength);
                pinched = pinched || hs.pinch_down;
            }
            check(!pinched, h == kHandRight ? "R: closing to a fist and opening never pinches (most pinch)" : "L: closing to a fist and opening never pinches (most pinch)", most);
        }
        // Where along a pinch's close the filter presses, and where along its opening it lets go (the shape's pinch amount).
        {
            HandTrackerFilter f;
            HandState hs;
            float on_at = -1.0f, off_at = -1.0f;
            for (int i = 0; i <= 200; ++i) {
                BareHandShape s;
                s.pinch = i <= 100 ? i / 100.0f : (200 - i) / 100.0f;
                PicoHandReport r;
                r.tracked = true;
                r.radii.fill(0.015f);
                r.joints = hand_at(kHandRight, near_palm, head, s).joints;
                for (int k = 0; k < 3; ++k) {
                    filter(f, hs, r, dt, kHandRight);
                    if (hs.pinch_pressed && on_at < 0.0f) on_at = s.pinch;
                    if (hs.pinch_released && off_at < 0.0f) off_at = s.pinch;
                }
            }
            info("a pinch closing presses at this much of its close", on_at);
            info("and opening, lets go at", off_at);
            check(on_at > 0.5f && on_at < 1.0f && off_at > 0.2f && off_at < on_at, "a pinch presses near its close and lets go on its way open", on_at);
        }
        // A pointing hand (the index out, the rest curled): what the filter reads. Its fist reader is the middle, ring and
        // little fingers curled, which a pointing hand is.
        {
            HandState hs;
            BareHandShape s;
            s.point = 1.0f;
            read(kHandRight, s, 20, hs);
            info("a pointing hand's fist strength (1 = a fist)", hs.grasp_strength);
            info("a pointing hand reads as a fist (grasp_down)", hs.grasp_down ? 1.0 : 0.0);
        }
        // Through the tracker (tremble, 30 and 60 Hz, latency): a pinch held 3 s is one pinch; from the shape's close to the
        // filter's press.
        for (float hz : { 30.0f, 60.0f }) {
            PicoTrackerParams p = quiet();
            p.sample_hz = hz;
            PicoHandTracker tr(p, 12);
            HandTrackerFilter f;
            HandState hs;
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            int presses = 0, releases = 0;
            double pressed_at = -1.0;
            for (double now = 0.0; now < 6.0; now += dt) {
                BareHandShape s;
                s.pinch = (now >= 1.0 && now < 4.0) ? 1.0f : 0.0f;
                t[kHandRight] = hand_at(kHandRight, near_palm, head, s);
                tr.step(now, head, t);
                filter(f, hs, tr.report(kHandRight), dt, kHandRight);
                if (hs.pinch_pressed) { ++presses; if (pressed_at < 0.0) pressed_at = now; }
                if (hs.pinch_released && now < 4.0) ++releases;
            }
            char what[160];
            std::snprintf(what, sizeof(what), "%.0f Hz: a pinch held 3 s through the tremble is one pinch, pressed this long after it closed", hz);
            check(presses == 1 && releases == 0, what, 1000.0 * (pressed_at - 1.0), " ms");
        }
        // A fist made over 0.15 s (as the bot's hands make one), held 3 s through the tremble, and opened: one fist, no pinch.
        // Made at once instead (the shape jumping from open to a fist between two samples): what the filter reads on the way.
        for (int instant = 0; instant < 2; ++instant) {
            PicoHandTracker tr(quiet(), 13);
            HandTrackerFilter f;
            HandState hs;
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            int presses = 0, pinches = 0;
            for (double now = 0.0; now < 5.0; now += dt) {
                BareHandShape s;
                const float a = instant ? ((now >= 1.0 && now < 4.0) ? 1.0f : 0.0f)
                                        : static_cast<float>(std::clamp(std::min(now - 1.0, 4.0 - now) / 0.15, 0.0, 1.0));
                s.fist = a * a * (3.0f - 2.0f * a);
                t[kHandRight] = hand_at(kHandRight, near_palm, head, s);
                tr.step(now, head, t);
                filter(f, hs, tr.report(kHandRight), dt, kHandRight);
                if (hs.grasp_pressed) ++presses;
                if (hs.pinch_pressed) ++pinches;
            }
            if (!instant) check(presses == 1 && pinches == 0, "a fist made in 0.15 s, held 3 s through the tremble: one fist, no pinch", pinches);
            else info("a fist made between two samples: pinches read on the way", pinches);
        }
    }

    // 10. The palm: a hand turned palm down reads palm down; turned to the eye, toward the eye.
    {
        const float dt = 1.0f / 72.0f;
        for (int k = 0; k < 2; ++k) {
            const glm::vec3 to_eye = glm::normalize(head.pos - near_palm);
            const glm::vec3 n = k == 0 ? glm::vec3(0.0f, -1.0f, 0.0f) : to_eye;
            const glm::vec3 fingers = k == 0 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::normalize(glm::cross(to_eye, head.right));
            const glm::quat rot = bare_hand_rot(fingers, n);
            const auto L = bare_hand_local(kHandLeft, BareHandShape{});
            PicoHandReport r;
            r.tracked = true;
            r.radii.fill(0.015f);
            for (int j = 0; j < kHandJointCount; ++j) r.joints[j] = near_palm + rot * (L[j] - L[kJointPalm]);
            HandTrackerFilter f;
            HandState hs;
            for (int i = 0; i < 20; ++i) filter(f, hs, r, dt, kHandLeft);
            const float face = glm::dot(hs.palm_rot * glm::vec3(0.0f, -1.0f, 0.0f), n);
            check(face > 0.9f, k == 0 ? "a left hand turned palm down reads palm down" : "a left hand turned to the eye reads facing it", face);
        }
    }

    // 11. Measured for the release review (INFO, not checks): what the headset's filter leaves of the tracker's faults, against
    //     the game's own thresholds.
    {
        const float dt = 1.0f / 72.0f;
        // a. A flat hand held still to lay the table, and one gliding slowly (warlok_xr_game.cpp's one-hand placement: how far
        //    the palm is from where it rested, a point easing after it over 0.25 s, over those 0.25 s; eased at 10/s; still
        //    under 3.5 cm/s for 1.3 s). Until 2026-12-05 the game took the speed from one frame to the next on the palm's x/z
        //    with the hand's lowest point, as Unreal and Heavenly Hollow do: those readings are shown beside it.
        for (const float glide : { 0.0f, 0.05f }) {
            PicoTrackerParams p = quiet();
            PicoHandTracker tr(p, 21);
            HandTrackerFilter f;
            HandState hs;
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            const glm::quat rot = bare_hand_rot(glm::normalize(glm::vec3(0.0f, -0.08f, -1.0f)), glm::vec3(0.0f, -1.0f, 0.0f));
            const auto L = bare_hand_local(kHandRight, BareHandShape{});
            const glm::vec3 wrist0 = glm::vec3(0.0f, 0.75f, 0.19f) - rot * L[kJointIndexTip];
            struct Reading { float speed = 1.0f, still = 0.0f, longest = 0.0f, total = 0.0f, dwell = 0.0f, most = 0.0f; double sum = 0.0; glm::vec3 prev{ 0.0f }; };
            Reading game, palm, low;   // the game's (drift from the resting point), frame to frame on the palm, on the lowest point
            glm::vec3 rest(0.0f);
            int n = 0;
            bool have = false;
            auto ease = [&](Reading& r, float inst, bool count) {
                r.speed += (inst - r.speed) * std::min(1.0f, dt * 10.0f);
                if (!count) return;
                r.sum += r.speed;
                r.still = r.speed < 0.035f ? r.still + dt : 0.0f;
                if (r.speed < 0.035f) r.total += dt;
                r.longest = std::max(r.longest, r.still);
                // the game's hold: up by dt / 1.3 s while still, down twice as fast while not; it locks at 1
                r.dwell = r.speed < 0.035f ? std::min(1.0f, r.dwell + dt / 1.3f) : std::max(0.0f, r.dwell - dt * 2.0f);
                r.most = std::max(r.most, r.dwell);
            };
            auto frame = [&](Reading& r, const glm::vec3& at, bool count) {
                if (have) ease(r, glm::length(at - r.prev) / dt, count);
                r.prev = at;
            };
            for (double now = 0.0; now < 20.0; now += dt) {
                // gliding: back and forth 10 cm along x at `glide` m/s
                const float x = glide > 0.0f ? 0.05f - std::fabs(std::fmod(static_cast<float>(now) * glide, 0.2f) - 0.1f) : 0.0f;
                for (int j = 0; j < kHandJointCount; ++j) t[kHandRight].joints[j] = wrist0 + glm::vec3(x, 0.0f, 0.0f) + rot * L[j];
                tr.step(now, head, t);
                filter(f, hs, tr.report(kHandRight), dt, kHandRight);
                if (!hs.joints_valid) continue;
                float lowest = hs.palm_pos.y - 0.01f;
                for (int j = 0; j < kHandJointCount; ++j) lowest = std::min(lowest, hs.joints[j].y - hs.radii[j]);
                const bool count = now >= 2.0;
                rest = have ? glm::mix(rest, hs.palm_pos, 1.0f - std::exp(-dt / 0.25f)) : hs.palm_pos;
                if (have) ease(game, glm::length(hs.palm_pos - rest) / 0.25f, count);
                frame(palm, hs.palm_pos, count);
                frame(low, glm::vec3(hs.palm_pos.x, lowest, hs.palm_pos.z), count);
                have = true;
                if (count) ++n;
            }
            if (glide == 0.0f) {
                check(game.longest >= 1.3f, "a flat hand held still locks the table: it reads still for 1.3 s at a stretch", game.longest, " s");
                info("  its speed reading (the game counts under 3.5 cm/s as still)", 100.0 * game.sum / n, " cm/s mean");
                info("  frame to frame on the palm instead", 100.0 * palm.sum / n, " cm/s mean");
                info("  frame to frame on the lowest point (Unreal's and HH's measure)", 100.0 * low.sum / n, " cm/s mean");
                info("  its longest still stretch there", low.longest, " s");
            } else {
                check(game.most < 1.0f, "a hand gliding at 5 cm/s, back and forth, never locks the table (the most its hold filled)", game.most * 100.0f, " %");
                info("  its speed reading", 100.0 * game.sum / n, " cm/s mean");
                info("  its longest still stretch (at the turns)", game.longest, " s");
            }
        }
        // b. One sample of the whole joint set 5 cm off (a glitch under the filter's 15 cm jump check): how far the game's
        //    fingertip goes with it.
        {
            HandTrackerFilter f;
            HandState hs;
            PicoHandReport r;
            r.tracked = true;
            r.radii.fill(0.015f);
            const auto base = hand_at(kHandRight, near_palm, head).joints;
            float most = 0.0f;
            for (int i = 0; i < 144; ++i) {
                const double now = i * dt;
                const bool glitch = now >= 1.0 && now < 1.0 + 1.0 / 30.0;   // one 30 Hz sample
                r.joints = base;
                if (glitch) for (auto& j : r.joints) j += glm::vec3(0.05f, 0.0f, 0.0f);
                filter(f, hs, r, dt, kHandRight);
                if (now >= 1.0) most = std::max(most, glm::length(hs.index_tip - base[kJointIndexTip]));
            }
            info("a 5 cm one-sample glitch moves the game's fingertip", 100.0 * most, " cm");
        }
        // c. A still hand's pinch, made at a hand's pace (closed in 0.1 s, held 0.15 s, opened in 0.12 s) with the pinch's middle
        //    kept on the target: how far the game's fingertip moves between the press and the let-go (the drawer counts a tap
        //    under 3 cm of travel).
        {
            PicoHandTracker tr(quiet(), 22);
            HandTrackerFilter f;
            HandState hs;
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            const glm::vec3 target = palm_at(head, 0.45f, -10.0f, -20.0f);
            const glm::quat rot = bare_hand_rot(head.forward, glm::vec3(0.0f, -1.0f, 0.0f));
            glm::vec3 at_press(0.0f);
            float moved = 0.0f;
            for (double now = 0.0; now < 3.0; now += dt) {
                const double u = now - 1.0;
                const float a = static_cast<float>(u < 0.0 ? 0.0 : u < 0.1 ? u / 0.1 : u < 0.25 ? 1.0 : u < 0.37 ? 1.0 - (u - 0.25) / 0.12 : 0.0);
                BareHandShape s;
                s.pinch = a * a * (3.0f - 2.0f * a);
                const auto L = bare_hand_local(kHandRight, s);
                const glm::vec3 anchor = glm::mix(L[kJointIndexTip], 0.5f * (L[kJointIndexTip] + L[kJointThumbTip]), s.pinch);
                const glm::vec3 wrist = target - rot * anchor;
                for (int j = 0; j < kHandJointCount; ++j) t[kHandRight].joints[j] = wrist + rot * L[j];
                tr.step(now, head, t);
                filter(f, hs, tr.report(kHandRight), dt, kHandRight);
                if (hs.pinch_pressed) at_press = hs.index_tip;
                if (hs.pinch_released) moved = glm::length(hs.index_tip - at_press);
            }
            info("a still hand's quick pinch: the game's fingertip moves between press and let-go", 100.0 * moved, " cm");
        }
        // d. A quick pinch (closed in 0.1 s, the tips together for `touch` s, opened in 0.12 s) as the game times it, press to
        //    let-go, against PC:3158-3173's quick pinch (under 0.3 s opens a rival's card).
        for (float touch : { 0.05f, 0.10f, 0.15f }) {
            PicoHandTracker tr(quiet(), 23);
            HandTrackerFilter f;
            HandState hs;
            PicoHandTruth t[2];
            t[kHandLeft].present = false;
            double pressed = -1.0, held = -1.0;
            for (double now = 0.0; now < 3.0; now += dt) {
                const double u = now - 1.0, c = 0.1, o = 0.12;
                const float a = static_cast<float>(u < 0.0 ? 0.0 : u < c ? u / c : u < c + touch ? 1.0 : u < c + touch + o ? 1.0 - (u - c - touch) / o : 0.0);
                BareHandShape s;
                s.pinch = a * a * (3.0f - 2.0f * a);
                t[kHandRight] = hand_at(kHandRight, near_palm, head, s);
                tr.step(now, head, t);
                filter(f, hs, tr.report(kHandRight), dt, kHandRight);
                if (hs.pinch_pressed) pressed = now;
                if (hs.pinch_released && pressed >= 0.0 && held < 0.0) held = now - pressed;
            }
            char what[120];
            std::snprintf(what, sizeof(what), "a quick pinch with the tips together %.2f s: the game holds it", touch);
            info(what, held, " s");
        }
    }

    std::printf("%s: %d failed\n", g_fails ? "FAIL" : "PASS", g_fails);
    return g_fails ? 1 : 0;
}
