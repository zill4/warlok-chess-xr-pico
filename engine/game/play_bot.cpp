// The play bot: a scripted player that plays a whole run through the real frame loop, on any session (the desktop window,
// the PICO emulator, a headset). Its right hand moves to each target over time and pinches, pokes or carries it, a frame of
// input at a time through handle_input, as a player's hand would; it waits on the game's own timers and animations (the
// case opening, the drawer sliding, the rival's turn, a battle), checks each step's outcome, and checks every target is in
// reach from the real seated eye. What it couldn't do by hand it logs (PLAYBOT STUCK), does the game's way so the run goes
// on, and counts against the run. The desktop hand sim (run_automated_handsim) checks the same moves without frames; this
// is the check that a run is playable (Justin, 2026-12-04: "make sure the game can be fully simulated before forcing me to
// playtest what is still likely very broken").
//
// Start: the desktop's --playbot <dir>, or the console command "warlok.PlayBot start" (on Android:
// am broadcast -a com.crispcode.warlokchessxr.CMD --es cmd "warlok.PlayBot start"). "start wrong": the first match's
// wrong moves too (bot_wrong_move, below). "tracker": the hands through a model of PICO's hand tracker and the headset's
// filter (play_bot_tracker.cpp).

#include "game/warlok_xr_game.h"

#include "core/log.h"
#include "ui/ui_canvas.h"

#include <algorithm>
#include <memory>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kReachM = 0.75f;      // shoulder to target: a seated arm's comfortable reach, leaning a little
constexpr float kSettleSec = 0.45f;   // a breath between steps, as a player's

float ease_out(float t) { t = std::clamp(t, 0.0f, 1.0f); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }

} // namespace

void WarlokXrGame::start_play_bot(uint32_t seed, bool eye_ray, bool controller) {
    bot_ = PlayBot{};
    bot_.active = true;
    bot_case_stage_ = bot_case_done_ = 0;   // the case's tries, once a run (case_hands.cpp)
    bot_press_plane_logged_ = false;
    bot_.seed = seed;
    bot_.eye_ray = eye_ray;
    bot_.controller = controller;
    // A bot run never writes the player's saves: their kept run and settings stay as they were (until the app restarts).
    save_store_.set_read_only(true);
    bot_.last_screen = screen_;
    WARLOK_LOG_INFO("PLAYBOT start (seed %u, %s) on %s", seed,
                    controller ? "a controller: its tip touches, its ray points" : eye_ray ? "the ray from the eye" : "a hand, the ray from the hand as PICO's",
                    screen_name());
}

std::string WarlokXrGame::play_bot_take_shot_name() {
    std::string s;
    s.swap(bot_.shot);
    return s;
}

void WarlokXrGame::tick_and_render(const xr::XrFrameInput& input) {
    if (!bot_.active) {
        if (capture_hand_[0].on || capture_hand_[1].on) {   // a still's posed hands (misc_for_capture)
            bot_frame_ = input;
            pose_capture_hands(bot_frame_);
            tick_and_render_impl(bot_frame_);
            return;
        }
        tick_and_render_impl(input);
        return;
    }
    bot_frame_ = input;
    bot_drive(bot_frame_);
    bot_key_extras(bot_frame_);
    tick_and_render_impl(bot_frame_);
}

// What a key asks of the hands beyond bot_drive's two (the acting hand at its tip, the other at rest with a pinch): a
// controller's face button on the acting hand (A / X = 1, B / Y = 2; pressed on the key's first frame), and the other hand
// moved to a place of its own and closed in a fist (a free hand's fist at the drawer while the acting hand holds a card).
void WarlokXrGame::bot_key_extras(xr::XrFrameInput& in) {
    // the key bot_drive applied this frame: it has already stepped past one that ended on this frame (key_t back at 0)
    const BotKey* k = nullptr;
    size_t ki = bot_.key_i;
    if (!bot_.intent.empty()) {
        if (bot_.key_t == 0.0f && ki > 0 && ki <= bot_.keys.size()) k = &bot_.keys[--ki];
        else if (ki < bot_.keys.size()) k = &bot_.keys[ki];
    }
    const int b = k ? k->button : 0;
    auto& act = in.hands[bot_hands_.hand];
    if (act.tracked) {
        act.primary_pressed = b == 1 && bot_.prev_button != 1;
        act.secondary_pressed = b == 2 && bot_.prev_button != 2;
    }
    bot_.prev_button = b;
    const int o = 1 - bot_hands_.hand;
    auto& other = in.hands[o];
    const bool fist = k && k->free_at && k->free_grasp;
    if (k && k->free_at && other.tracked && !bot_tracker_) {
        // from its rest over this key when the key before had it at rest, else where the key puts it
        const bool came = ki > 0 && bot_.keys[ki - 1].free_at;
        const float a = came || ki != bot_.key_i ? 1.0f : std::clamp(bot_.key_t / std::max(0.01f, k->dur), 0.0f, 1.0f);
        const glm::vec3 at = glm::mix(bot_hands_.rest[o], k->free_tip, 1.0f - (1.0f - a) * (1.0f - a));
        other.palm_pos = other.index_tip = other.pinch_pos = at;
        other.joints_valid = false;
    }
    if (!bot_tracker_) {
        other.grasp_down = fist;
        other.grasp_pressed = fist && !bot_.prev_free_grasp;
        other.grasp_released = !fist && bot_.prev_free_grasp;
        other.grasp_strength = fist ? 1.0f : 0.0f;
    }
    bot_.prev_free_grasp = fist;
}

std::string WarlokXrGame::bot_sig() {
    std::string s = std::to_string(static_cast<int>(screen_)) + "|" + std::to_string(placer_.state) + std::to_string(placing_over_) +
                    std::to_string(settings_.passthrough) + "|" + std::to_string(title_case_open_) + std::to_string(pause_open_) +
                    std::to_string(pause_sub_) + "|" + confirm_action_ + "|" + std::to_string(inspect_active_) + "|" +
                    std::to_string(pack_reveal_shown_) + "|" + std::to_string(summary_page_) + "|" + std::to_string(dialogue_line_) + "|" +
                    std::to_string(run_.Node) + "|" + std::to_string(run_.Deck.Num()) + "," + std::to_string(run_.DraftRound) + "|" +
                    std::to_string(shop_sel_kind_) + "," + std::to_string(shop_sel_idx_) + "," +
                    std::to_string(burn_mode_) + "," + std::to_string(burn_sel_idx_) + "|" +
                    std::to_string(selected_deck_idx_) + "|" + std::to_string(deck_view_page_) + "|" + std::to_string(pause_deck_page_);
    for (const auto& p : active_panels()) {
        for (const auto& b : p.canvas->buttons()) { s += b.id; s += b.enabled ? '+' : '-'; }
    }
    return s;
}

// A shown button's middle in the world, if a shown page offers it.
bool WarlokXrGame::bot_button_world(const std::string& id, glm::vec3& out, glm::vec3* normal) {
    if (placing() && id.rfind("placer_", 0) == 0) {
        // The placement step's plaques are labels in the world, each pushed through as a page's button is (case_hands.cpp).
        static const char* const kIds[4] = { "placer_reset", "placer_center", "placer_room", "placer_keep" };
        for (int k = 0; k < 4; ++k) {
            glm::vec3 n;
            if (id == kIds[k] && placer_plaque_world(k, out, n)) { if (normal) *normal = n; return true; }
        }
        return false;
    }
    for (const auto& p : active_panels()) {
        for (const auto& b : p.canvas->buttons()) {
            if (b.id != id || !b.enabled) continue;
            const float u = (b.rect.x + b.rect.w * 0.5f) / static_cast<float>(p.canvas->width());
            const float v = (b.rect.y + b.rect.h * 0.5f) / static_cast<float>(p.canvas->height());
            out = p.quad.center + p.quad.right * ((u - 0.5f) * p.quad.width) + p.quad.up * ((0.5f - v) * p.quad.height);
            if (normal) *normal = p.quad.normal;
            return true;
        }
    }
    return false;
}

bool WarlokXrGame::bot_shows(const std::string& id) {
    glm::vec3 at;
    return bot_button_world(id, at);
}

// The intent: a list of steps, each making its keys when it is reached (so it aims where things are then), after its own
// wait; then the outcome it expects, and the game's way if it never comes.
void WarlokXrGame::bot_begin(const std::string& intent, std::vector<BotStep> steps, std::function<bool()> expect,
                             std::function<void()> fallback, float expect_sec) {
    bot_.intent = intent;
    bot_.steps = std::move(steps);
    bot_.step_i = 0;
    bot_.step_wait = 0.0f;
    bot_.keys.clear();
    bot_.key_i = 0;
    bot_.key_t = 0.0f;
    bot_.expect = std::move(expect);
    bot_.fallback = std::move(fallback);
    bot_.expect_left = expect_sec;
    bot_.reach_logged = false;
    bot_.intent_t = 0.0f;
    ++bot_.intents;
    WARLOK_LOG_INFO("PLAYBOT do: %s (%s)", intent.c_str(), screen_name());
}

void WarlokXrGame::bot_press(const std::string& id) {
    const std::string before = bot_sig();
    BotStep st;
    st.make = [this, id]() {
        std::vector<BotKey> k;
        glm::vec3 at;
        if (!bot_button_world(id, at)) return k;
        for (const auto& p : active_panels()) {
            for (const auto& b : p.canvas->buttons()) {
                if (b.id == id) WARLOK_LOG_INFO("PLAYBOT aim: %s on panel %d (%ux%u canvas, rect %d %d %d %d) at (%.2f, %.2f, %.2f); panel centre (%.2f, %.2f, %.2f) %.2f x %.2f m",
                                                id.c_str(), p.slot, p.canvas->width(), p.canvas->height(), b.rect.x, b.rect.y, b.rect.w, b.rect.h,
                                                at.x, at.y, at.z, p.quad.center.x, p.quad.center.y, p.quad.center.z, p.quad.width, p.quad.height);
            }
        }
        if (bot_.eye_ray) {
            // The desktop preview's pointer (the old hand sim's way, which no headset has): the ray onto it, a pinch.
            k.push_back({ at, true, false, false, 0.0f, false, 0.35f });
            k.push_back({ at, true, true, false, 0.0f, false, 0.12f });
            k.push_back({ at, true, false, false, 0.0f, false, 0.15f });
            auto last = std::make_shared<glm::vec3>(at);
            for (auto& key : k) key.track = [this, id, last]() { glm::vec3 p; if (bot_button_world(id, p)) *last = p; return *last; };
            return k;
        }
        // As a player presses it: the fingertip comes up 5 cm in front of the button, goes through the page, and comes
        // back off it (the press is the push, the click is the coming away: PokeHand, spatial_query.h). The eye follows
        // the page if it moves (the tablet settling where you look), and so does the finger.
        const float in_front[6] = { 0.05f, 0.05f, -0.006f, -0.006f, 0.05f, 0.05f };
        const float secs[6] = { 0.40f, 0.20f, 0.22f, 0.14f, 0.22f, 0.12f };
        auto last = std::make_shared<glm::vec3>(at);
        const int end_i = bot_tracker_ ? 2 : 6;
        for (int i = 0; i < end_i; ++i) {
            const float d = in_front[i];
            BotKey key{ at, false, false, false, 0.0f, false, secs[i] };
            key.track = [this, id, last, d]() {
                glm::vec3 p, n(0.0f, 0.0f, 1.0f);
                if (bot_button_world(id, p, &n)) { *last = p + n * d; return *last; }
                return bot_hands_.rest[bot_hands_.hand];
            };
            key.tip = key.track();
            k.push_back(key);
        }
        return k;
    };
    if (bot_tracker_ && !bot_.eye_ray) {
        // Under the tracker, wait at 5 cm in front until the hand is seen before pushing through the button (a player whose
        // hand dropped out doesn't poke blindly through empty air). If a drop-out still swallows the push, poke once more.
        auto push_keys = [this, id](bool include_front) {
            std::vector<BotKey> k;
            glm::vec3 at;
            if (!bot_button_world(id, at)) return k;
            const float in_front[6] = { 0.05f, 0.05f, -0.006f, -0.006f, 0.05f, 0.05f };
            const float secs[6] = { 0.25f, 0.12f, 0.22f, 0.14f, 0.22f, 0.25f };
            auto last = std::make_shared<glm::vec3>(at);
            for (int i = include_front ? 0 : 2; i < 6; ++i) {
                const float d = in_front[i];
                BotKey key{ at, false, false, false, 0.0f, false, secs[i] };
                key.track = [this, id, last, d]() {
                    glm::vec3 p, n(0.0f, 0.0f, 1.0f);
                    if (bot_button_world(id, p, &n)) { *last = p + n * d; return *last; }
                    return bot_hands_.rest[bot_hands_.hand];
                };
                key.tip = key.track();
                k.push_back(key);
            }
            return k;
        };
        BotStep push;
        push.what = "push through " + id;
        push.ready = [this]() { return bot_hands_.tracked[bot_hands_.hand]; };
        push.max_wait = 2.0f;
        push.make = [push_keys]() { return push_keys(false); };
        BotStep retry;
        retry.what = "poke " + id + " again if a drop-out swallowed it";
        retry.ready = [this, before]() { return bot_sig() != before || (bot_hands_.tracked[bot_hands_.hand] && !poke_[bot_hands_.hand].down); };
        retry.max_wait = 2.0f;
        retry.make = [this, before, push_keys]() {
            if (bot_sig() != before) return std::vector<BotKey>{ { bot_hands_.rest[bot_hands_.hand], false, false, false, 0.0f, false, 0.01f } };
            return push_keys(true);
        };
        bot_begin("press " + id, { st, push, retry }, [this, before]() { return bot_sig() != before; }, [this, id]() { handle_ui_button(id); });
        return;
    }
    bot_begin("press " + id, { st }, [this, before]() { return bot_sig() != before; }, [this, id]() { handle_ui_button(id); });
}

// A pinch at a point (a prop: the drawer's pull, the hourglass, the MENU plaque), by the fingertip, not the ray.
WarlokXrGame::BotStep WarlokXrGame::bot_tap_step(std::function<glm::vec3()> where) {
    BotStep st;
    st.make = [where]() {
        const glm::vec3 at = where();
        std::vector<BotKey> k{ { at, false, false, false, 0.0f, false, 0.4f },
                               { at, false, true, false, 0.0f, false, 0.12f },
                               { at, false, false, false, 0.0f, false, 0.18f } };
        for (auto& key : k) key.track = where;
        return k;
    };
    return st;
}

void WarlokXrGame::bot_drive(xr::XrFrameInput& in) {
    // Without input focus (PICO's system menu or a dialog has it, the headset is off) a player can't act, and the game reads
    // no hands: the bot waits too, its steps' clocks stopped, so the wait isn't counted as a step stuck.
    if (!in.focused || !in.user_present) {
        if (!bot_.unfocused_logged) WARLOK_LOG_INFO("PLAYBOT waits: the game has no input focus");
        bot_.unfocused_logged = true;
        return;
    }
    if (bot_.unfocused_logged) WARLOK_LOG_INFO("PLAYBOT goes on: focus is back");
    bot_.unfocused_logged = false;
    // The frame's own step, however short: a hidden window that isn't paced runs thousands of frames a second, and a bot
    // stepping 1 ms on each of them moved its finger many times faster than the page's press timing (real dt) could follow.
    const float dt = std::clamp(in.dt, 0.0f, 0.05f);
    bot_.run_time += dt;
    bot_.eye = in.head.pos;
    const glm::vec3 right = glm::length(in.head.right) > 0.1f ? glm::normalize(glm::vec3(in.head.right.x, 0.0f, in.head.right.z)) : glm::vec3(1, 0, 0);
    // The hand that acts this intent (bot_use_hand): its shoulder and its place of rest are on its own side.
    const int act_hand = bot_hands_.hand;
    const float side = act_hand == xr::kHandRight ? 1.0f : -1.0f;
    const glm::vec3 shoulder = in.head.pos + right * (0.18f * side) - glm::vec3(0.0f, 0.22f, 0.0f);
    const glm::vec3 fwd = glm::normalize(glm::vec3(in.head.forward.x, 0.0f, in.head.forward.z) + glm::vec3(0.0f, 0.0f, -1e-4f));
    for (int s = 0; s < 2; ++s) {   // each hand by the table's edge
        bot_hands_.rest[s] = in.head.pos + right * (s == xr::kHandRight ? 0.2f : -0.2f) + fwd * 0.22f - glm::vec3(0.0f, 0.48f, 0.0f);
    }
    const glm::vec3 rest = bot_hands_.rest[act_hand];

    // A still each time the screen changes (once it has settled), for the run's sheet.
    if (screen_ != bot_.last_screen) {
        WARLOK_LOG_INFO("PLAYBOT screen: %s at %.1f s", screen_name(), bot_.run_time);
        bot_.last_screen = screen_;
        bot_.screen_age = 0.0f;
        bot_.screen_shot = false;
    }
    bot_.screen_age += dt;
    if (!bot_.screen_shot && bot_.screen_age > 1.2f) {
        bot_.screen_shot = true;
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_%s.png", ++bot_.shot_n, screen_name());
        bot_.shot = name;
    }

    // 1. The current intent: its steps' keys, then its outcome.
    if (!bot_.intent.empty()) {
        bot_.intent_t += dt;
        if (bot_.key_i >= bot_.keys.size()) {
            if (bot_.step_i < bot_.steps.size()) {
                auto& st = bot_.steps[bot_.step_i];
                bot_.step_wait += dt;
                if (st.ready && !st.ready() && bot_.step_wait < st.max_wait) {
                    // waiting on the game (the drawer opening, a card lifting)
                } else {
                    if (st.ready && !st.ready()) {
                        bot_fail("waited " + std::to_string(st.max_wait).substr(0, 4) + " s on step " + std::to_string(bot_.step_i + 1) + ": " + st.what);
                        return;
                    }
                    bot_.keys = st.make ? st.make() : std::vector<BotKey>{};
                    if (st.make && bot_.keys.empty()) { bot_fail("step " + std::to_string(bot_.step_i + 1) + " found no target: " + st.what); return; }
                    bot_.key_i = 0;
                    bot_.key_t = 0.0f;
                    bot_.from = bot_.tip;
                    ++bot_.step_i;
                    bot_.step_wait = 0.0f;
                    bot_.step_retries = 0;
                    bot_.watch = 0;
                    bot_.gate_wait = 0.0f;
                }
            } else if (bot_.expect && !bot_.expect()) {
                bot_.expect_left -= dt;
                if (bot_.expect_left <= 0.0f) { bot_fail("no outcome"); return; }
            } else {
                ++bot_.ok;
                bot_.intent.clear();
                bot_.settle = kSettleSec;
            }
        }
        if (bot_.key_i < bot_.keys.size()) {
            BotKey& k = bot_.keys[bot_.key_i];
            if (k.track) k.tip = k.track();   // the eye follows a moving target, and so does the hand
            // "tracker", in the duel: a player pinches (or closes a fist) once the hand they see is where theirs is, so a key that
            // closes one waits, at most 1.5 s, for the hand the game shows to be tracked and within 5 cm of the bot's (a hand back
            // from a drop-out blends in from where it was lost). And a pinch made while the tracker lost the hand, that the game
            // never got, is made once more, as a player does whose pinch did nothing (below, at the key's end); a press that comes
            // late, while the hand opens for the repeat, drops the repeat.
            bool hold = false;   // the hand holds where the last key left it, open, until it is seen there
            if (bot_.key_t == 0.0f && k.retry) {
                k.retry = false;
                if (bot_.key_saw) {
                    WARLOK_LOG_INFO("PLAYBOT TRACKER the %s came late (%s): not made again", bot_.watch == 1 ? "pinch" : "fist", bot_.intent.c_str());
                    k.pinch = k.grasp = false;
                    k.dur = 0.01f;
                    k.button = 0;
                } else {
                    ++bot_.retries;
                    WARLOK_LOG_INFO("PLAYBOT TRACKER the game got no %s while the tracker lost the hand (%s): made again", bot_.watch == 1 ? "pinch" : "fist",
                                    bot_.intent.c_str());
                }
                bot_.watch = 0;
            }
            if (bot_.key_t == 0.0f) {
                const bool closes = bot_tracker_ && screen_ == XrScreen::Duel && !k.ray && !k.lost && !bot_.controller &&
                                    ((k.pinch && !bot_.pinch) || (k.grasp && !bot_.grasp));
                bot_.closing = closes ? (k.pinch && !bot_.pinch ? 1 : 2) : 0;
                if (closes) {
                    const DuelHand& d = dh_[act_hand];
                    const glm::vec3 shown = bot_hands_.fist_palm ? d.palm : d.tip;
                    const glm::vec3 want_at = k.track ? k.tip : bot_.tip;
                    const bool seen = d.live && d.lost_t <= 0.0f && fan_blend_ >= 0.99f && glm::length(shown - want_at) < 0.025f;
                    if (!seen && bot_.gate_wait < 1.5f) {
                        if (k.track) bot_.tip = bot_.from = glm::mix(bot_.tip, k.tip, std::min(1.0f, dt * 12.0f));
                        if (bot_.gate_wait == 0.0f) ++bot_.gate_waits;
                        bot_.gate_wait += dt;
                        bot_.closing = 0;
                        hold = true;
                    } else {
                        if (bot_.gate_wait > 0.0f) {
                            WARLOK_LOG_INFO("PLAYBOT TRACKER waited %.2f s to see the hand there before a %s (%s, %.1f cm from the bot's)",
                                            bot_.gate_wait, k.pinch ? "pinch" : "fist", d.live && d.lost_t <= 0.0f ? "tracked" : "NOT tracked",
                                            glm::length(shown - bot_.tip) * 100.0f);
                        }
                        bot_.gate_wait = 0.0f;
                        bot_.watch = bot_.closing;
                        bot_.key_saw = bot_.key_lost = false;
                    }
                }
            }
            if (!hold) {
                if (bot_.watch && bot_.key_t > 0.0f) {
                    const DuelHand& d = dh_[act_hand];
                    if (bot_.watch == 1 ? (d.pinch_pressed || d.pinch_down) : (d.grasp_pressed || d.grasp_down)) bot_.key_saw = true;
                    if (!d.live || d.lost_t > 0.0f) bot_.key_lost = true;
                }
                // "tracker": a real hand's pinch or fist reaches the game later than a written one (play_bot_tracker.cpp), so a key
                // that makes or lets go of one lasts that much longer before the next step looks at what it did.
                if (bot_tracker_ && bot_.key_t == 0.0f) k.dur += bot_tracker_patience(k.pinch, k.grasp);
                bot_.key_t += dt;
                const float a = ease_out(bot_.key_t / std::max(0.01f, k.dur));
                bot_.tip = glm::mix(bot_.from, k.tip, a);
                bot_.ray = k.ray;
                bot_.pinch = k.pinch;
                bot_.grasp = k.grasp;
                bot_.facing = k.facing;
                bot_.free_pinch = k.free_pinch;
                bot_hands_.lost = k.lost;
                if (!k.ray) {
                    const float reach = glm::length(k.tip - shoulder);
                    bot_.max_reach = std::max(bot_.max_reach, reach);
                    if (reach > kReachM && !bot_.reach_logged) {
                        bot_.reach_logged = true;
                        ++bot_.reach_fails;
                        char b[200];
                        std::snprintf(b, sizeof(b), "PLAYBOT REACH: %s needs %.0f cm from the shoulder (over %.0f) on %s", bot_.intent.c_str(),
                                      reach * 100.0f, kReachM * 100.0f, screen_name());
                        WARLOK_LOG_WARN("%s", b);
                        if (bot_.fails.size() < 60) bot_.fails.push_back(b);
                    }
                }
                if (bot_.key_t >= k.dur) {
                    if (k.hold_watch) {
                        if (!bot_.key_saw && bot_.step_retries < 2) {
                            // Still nothing after waiting with the hand closed: now open and repeat the pinch/fist.
                            ++bot_.step_retries;
                            BotKey again = k;
                            again.hold_watch = false;
                            again.retry = true;
                            again.dur = 0.14f;
                            BotKey open = k;
                            open.hold_watch = false;
                            open.pinch = open.grasp = false;
                            open.dur = 0.25f;
                            open.button = 0;
                            const auto at = bot_.keys.begin() + static_cast<std::ptrdiff_t>(bot_.key_i) + 1;
                            bot_.keys.insert(at, { open, again });
                        } else {
                            bot_.watch = 0;
                        }
                    } else if (bot_.closing) {
                        if (!bot_.key_saw && bot_.key_lost && bot_.step_retries < 2) {
                            // Lost meanwhile and nothing yet: keep the hand closed for 0.25 s first so a delayed press arrives
                            // intact instead of being dropped by an open key; only open & retry if it still never comes.
                            BotKey wait = k;
                            wait.hold_watch = true;
                            wait.dur = 0.25f;
                            const auto at = bot_.keys.begin() + static_cast<std::ptrdiff_t>(bot_.key_i) + 1;
                            bot_.keys.insert(at, wait);
                        } else {
                            bot_.watch = 0;
                        }
                    }
                    bot_.closing = 0;
                    ++bot_.key_i; bot_.key_t = 0.0f; bot_.from = bot_.tip;
                }
            }
        }
    } else if (bot_.settle > 0.0f) {
        bot_.settle -= dt;
        // the hand drifts back toward rest between steps
        bot_.tip = glm::mix(bot_.tip, rest, std::min(1.0f, dt * 3.0f));
        bot_.pinch = bot_.grasp = bot_.free_pinch = false;
        bot_hands_.lost = false;
        bot_hands_.fist_palm = false;
        bot_.ray = false;
        bot_.facing = 0.0f;
    } else {
        if (bot_.failed >= 40 || bot_.run_time > 2400.0f) { bot_finish("gave up (too many stuck steps or 40 minutes)"); return; }
        bot_plan();
        if (!bot_.active) return;
        if (bot_.intent.empty()) {
            // nothing to do yet (the rival's turn, a timer): watch for a game that stopped moving (the probe holds still)
            if (!perf_probe_active()) bot_.idle += dt;
            if (bot_.idle > 45.0f) {
                bot_.idle = 0.0f;
                bot_fail("nothing happened for 45 s on " + std::string(screen_name()));
            }
        } else {
            bot_.idle = 0.0f;
        }
    }

    // 2. The hands this frame: the right hand at the tip (a fingertip, or a ray when it points), the left at rest.
    // A tracked hand as PICO's runtime gives it (XR_EXT_hand_interaction's aim pose): the ray starts at the hand and points
    // from the shoulder through it. Pointing at a far button puts the hand on the shoulder's line to it; touching a card, a
    // piece or a prop puts the fingertip on it, and the ray then points on past it. (eye_ray: the hand sim's old model, the
    // ray from the eye through the fingertip, which no headset gives.)
    in.pointer_rays = bot_.eye_ray;   // the bot plays as a headset player does: no pointer, unless asked for the old one
    auto& h = in.hands[act_hand];
    h = xr::HandState{};
    h.tracked = true;
    h.joints_valid = true;
    h.is_hand_tracking = true;
    const glm::vec3 to_target = bot_.tip - shoulder;
    const glm::vec3 dir = glm::length(to_target) > 1e-3f ? glm::normalize(to_target) : in.head.forward;
    // pointing, the hand is out along the shoulder's line to the target but stays 12 cm short of it (a near page is only 38 cm
    // from the eye: a hand past it would point away from it)
    const float point_reach = std::clamp(glm::length(to_target) - 0.12f, 0.15f, 0.42f);
    const glm::vec3 tip = bot_.ray ? (shoulder + dir * point_reach) : bot_.tip;
    if (bot_.eye_ray) {
        h.aim_origin = in.head.pos;
        h.aim_dir = glm::length(bot_.tip - in.head.pos) > 1e-3f ? glm::normalize(bot_.tip - in.head.pos) : in.head.forward;
        h.joints_valid = !bot_.ray;
    } else {
        h.aim_origin = tip - dir * 0.08f;   // the hand's knuckles, behind the fingertip
        h.aim_dir = dir;
    }
    h.index_tip = h.pinch_pos = tip;
    // A fist closes on what the palm is at (the fingers are curled into it), and the palm stays there as the fist opens:
    // only the fingers move. So once this intent has made a fist, the palm is the point the bot steers.
    if (bot_.grasp) bot_hands_.fist_palm = true;
    h.palm_pos = bot_hands_.fist_palm ? tip : tip - dir * 0.08f;
    if (bot_.controller) {
        // A controller (hand_filter.cpp's controller branch): no joints; its tip is the pinch point, the ray starts there.
        h.joints_valid = false;
        h.is_hand_tracking = false;
        h.palm_pos = h.aim_origin = tip;
        h.aim_dir = dir;
    }
    h.wrist_pos = tip - glm::normalize(tip - shoulder + glm::vec3(0, 0, 1e-4f)) * 0.17f;
    h.hand_dir = glm::normalize(tip - h.wrist_pos + glm::vec3(0, 0, 1e-4f));
    h.thumb_tip = tip + right * (bot_.pinch ? 0.0f : 0.045f);
    if (bot_.facing != 0.0f) {
        const glm::vec3 n = glm::normalize(in.head.pos - tip + glm::vec3(0, 1e-4f, 0)) * bot_.facing;
        h.palm_rot = glm::quat(glm::vec3(0.0f, -1.0f, 0.0f), n);
    }
    for (int j = 0; !bot_.controller && j < xr::kHandJointCount; ++j) {
        const float f = static_cast<float>(j) / static_cast<float>(xr::kHandJointCount - 1);
        h.joints[j] = glm::mix(h.wrist_pos, tip, f);
        h.radii[j] = 0.008f;
    }
    h.joints[xr::kJointWrist] = h.wrist_pos;
    h.joints[xr::kJointIndexTip] = tip;
    h.joints[xr::kJointThumbTip] = h.thumb_tip;
    h.pinch_down = bot_.pinch;
    h.pinch_pressed = bot_.pinch && !bot_.prev_pinch;
    h.pinch_released = !bot_.pinch && bot_.prev_pinch;
    h.pinch_strength = bot_.pinch ? 1.0f : 0.0f;
    h.grasp_down = bot_.grasp;
    h.grasp_pressed = bot_.grasp && !bot_.prev_grasp;
    h.grasp_released = !bot_.grasp && bot_.prev_grasp;
    h.grasp_strength = bot_.grasp ? 1.0f : 0.0f;
    bot_.prev_pinch = bot_.pinch;
    bot_.prev_grasp = bot_.grasp;
    if (bot_hands_.lost) {
        // The tracker has lost the hand (it went out of the cameras' sight, or behind the other): nothing is read from it.
        h = xr::HandState{};
        h.tracked = false;
        h.joints_valid = false;
    }

    auto& l = in.hands[1 - act_hand];
    l = xr::HandState{};
    l.tracked = true;
    l.joints_valid = false;
    l.is_hand_tracking = true;
    l.aim_origin = in.head.pos;
    l.aim_dir = glm::vec3(0.0f, -1.0f, 0.0f);
    l.palm_pos = l.index_tip = l.pinch_pos = bot_hands_.rest[1 - act_hand];
    l.pinch_down = bot_.free_pinch;
    l.pinch_pressed = bot_.free_pinch && !bot_.prev_free;
    l.pinch_released = !bot_.free_pinch && bot_.prev_free;
    l.pinch_strength = bot_.free_pinch ? 1.0f : 0.0f;
    bot_.prev_free = bot_.free_pinch;
    // "tracker": both hands made again as real 26-joint hands, through a model of PICO's tracker and the headset's filter
    // (play_bot_tracker.cpp); what the filter gives replaces the hands above.
    if (bot_tracker_) bot_tracker_hands(in, dt);
}

void WarlokXrGame::bot_fail(const std::string& why) {
    ++bot_.failed;
    char b[320];
    std::snprintf(b, sizeof(b), "PLAYBOT STUCK: %s on %s (step %zu of %zu): %s", bot_.intent.c_str(), screen_name(), bot_.step_i,
                  bot_.steps.size(), why.c_str());
    WARLOK_LOG_WARN("%s", b);
    if (bot_.fails.size() < 60) bot_.fails.push_back(b);
    WARLOK_LOG_WARN("PLAYBOT state: tip (%.2f, %.2f, %.2f) eye (%.2f, %.2f, %.2f), hovered card %d square (%d, %d), held card %d stack %d piece '%s', "
                    "drawer open %d slide %.2f hand %d beds %zu stack %d, hourglass hand %d, pause %d, inspect %d, rails %d, turn of %d, card played %d, "
                    "banner '%s' / '%s'",
                    bot_.tip.x, bot_.tip.y, bot_.tip.z, bot_.eye.x, bot_.eye.y, bot_.eye.z, hovered_hand_idx_, hovered_bx_, hovered_by_,
                    dragging_card_idx_, dragging_bundle_ ? 1 : 0, dragging_piece_id_.c_str(), drawer_open_ ? 1 : 0, drawer_slide_, drawer_hand_,
                    drawer_card_ids_.size(), fusion_stack_ready_ ? 1 : 0, hg_hand_, pause_open_ ? 1 : 0, inspect_active_ ? 1 : 0, rails_active_ ? 1 : 0,
                    duel_.Current, duel_.Players[0].bCardPlayed ? 1 : 0, duel_banner_text_.c_str(), duel_sub_text_.c_str());
    char name[96];
    std::snprintf(name, sizeof(name), "%03d_STUCK_%s.png", ++bot_.shot_n, screen_name());
    bot_.shot = name;
    // leave the table as it was, and do it the game's way so the run goes on
    dragging_card_idx_ = -1;
    dragging_bundle_ = false;
    dragging_piece_id_.clear();
    bot_.keys.clear();
    bot_.key_i = 0;
    bot_.pinch = bot_.grasp = bot_.free_pinch = false;
    if (bot_.fallback) bot_.fallback();
    bot_.intent.clear();
    bot_.settle = kSettleSec;
}

void WarlokXrGame::bot_finish(const char* how) {
    bot_.active = false;
    bot_.finished = true;
    char b[480];
    std::snprintf(b, sizeof(b), "PLAYBOT %s: %s after %.0f s, tables won %d, steps %d (%d by hand, %d stuck), reach misses %d (longest %.0f cm), %d duel actions",
                  bot_.failed == 0 && bot_.reach_fails == 0 && bot_wrong_.leaks == 0 ? "PASS" : "FAIL", how, bot_.run_time, run_.DuelsWon,
                  bot_.intents, bot_.ok, bot_.failed, bot_.reach_fails, bot_.max_reach * 100.0f, bot_.duel_actions);
    bot_.report = b;
    if (bot_wrong_.on) {   // the first match's wrong moves: each refused where the hand reached, nothing left stuck
        std::snprintf(b, sizeof(b), ", wrong moves %d refused, %d leaked", bot_wrong_.oks, bot_wrong_.leaks);
        bot_.report += b;
    }
    std::snprintf(b, sizeof(b), "%s", bot_.report.c_str());
    WARLOK_LOG_INFO("%s", b);
    for (const auto& f : bot_.fails) WARLOK_LOG_INFO("  %s", f.c_str());
    bot_tracker_report();   // "tracker": what PICO's tracker model did to the hands (play_bot_tracker.cpp)
    if (bot_tracker_) {
        WARLOK_LOG_INFO("PLAYBOT TRACKER the bot as a player: %d pinches or fists waited to see the hand there first, %d made again "
                        "when the game got none", bot_.gate_waits, bot_.retries);
    }
}

// The next duel action: the rails' step while the first match is on rails, else the AI's choice for you.
WarlokCore::FAction WarlokXrGame::bot_next_duel_action() {
    if (rails_on()) {
        const auto st = rail_step();
        if (st.IsLesson()) {
            const auto& hand = duel_.Players[0].Hand;
            WarlokCore::FAction a;
            using L = WarlokCore::ERailLesson;
            auto card = [&](int k) { return (k < st.Cards.Num() && st.Cards[k] >= 0 && st.Cards[k] < hand.Num()) ? hand[st.Cards[k]].Id : FString(); };
            switch (st.Lesson) {
                case L::Summon:         a = WarlokCore::FAction::Summon(card(0), st.To.X, st.To.Y, false); break;
                case L::SummonFaceDown: a = WarlokCore::FAction::Summon(card(0), st.To.X, st.To.Y, true); break;
                case L::Fusion:
                case L::Burn: {
                    TArray<FString> ids;
                    for (int k = 0; k < st.Cards.Num(); ++k) ids.Add(card(k));
                    a = WarlokCore::FAction::Fuse(ids, st.To.X, st.To.Y);
                    break;
                }
                case L::Spell:          a = WarlokCore::FAction::Spell(card(0), st.TargetId); break;
                case L::MoveCaptain:
                case L::Move:
                case L::Battle:
                    if (const auto* p = WarlokCore::PieceAt(duel_, st.From.X, st.From.Y)) a = WarlokCore::FAction::MoveTo(p->Id, st.To.X, st.To.Y);
                    break;
                default:                a = WarlokCore::FAction::EndTurn(); break;
            }
            FString why;
            if (WarlokCore::RailAllows(duel_, a, why)) return a;
            WARLOK_LOG_WARN("PLAYBOT rails: the step's own action isn't allowed (%s): %s", ui::fstr_to_utf8(a.ToString()).c_str(),
                            ui::fstr_to_utf8(why).c_str());
        }
    }
    return WarlokCore::AINextAction(duel_);
}

// A duel action as a player's hands do it (the same moves as handsim_play_by_hand, in time).
void WarlokXrGame::bot_play(const WarlokCore::FAction& act) {
    using T = WarlokCore::EActionType;
    const int acted = duel_action_count_;
    const int turn_player = duel_.Current;
    ++bot_.duel_actions;
    // Cards answer the pick hand alone (CH:1599); pieces and the hourglass are taken by either hand, so the bot takes them with
    // each in turn: two moves with the pick hand, two with the hand that holds the fan.
    const bool either = act.Type == T::End || act.Type == T::Move || act.Type == T::Toggle || act.Type == T::Flip;
    bot_use_hand(either && ((bot_.duel_actions / 2) % 2) == 1 ? fan_hand() : pick_hand());
    auto done = [this, acted, turn_player]() { return duel_action_count_ != acted || duel_.Current != turn_player || duel_.IsOver(); };
    auto fallback = [this, act]() { if (!apply_player_action(act)) apply_player_action(WarlokCore::FAction::EndTurn()); };
    const std::string name = ui::fstr_to_utf8(act.ToString());

    auto hand_idx = [this](const FString& id) {
        const auto& hand = duel_.Players[0].Hand;
        for (int i = 0; i < hand.Num(); ++i) if (hand[i].Id == id) return i;
        return -1;
    };
    // a fan card's uncovered part, the point the eye's ray reaches first (the cards overlap). Only the fan's own cards cover it:
    // one laid in the drawer has left the fan, and the others have closed over its place (B8).
    auto card_point = [this](int idx) {
        const int n = duel_.Players[0].Hand.Num();
        const WorldQuad q = fan_rest_quad(idx, n);
        auto top_at = [&](const glm::vec3& p) {
            Ray r{ bot_.eye, glm::normalize(p - bot_.eye) };
            int best = -1;
            float best_t = 99.0f;
            for (int i = 0; i < n; ++i) {
                if (i != idx && (staged_slot(duel_.Players[0].Hand[i].Id) >= 0 || i == dragging_card_idx_)) continue;
                float t = 0, u = 0, v = 0;
                if (ray_intersect_quad(r, fan_rest_quad(i, n), 2.5f, t, u, v) && t < best_t) { best_t = t; best = i; }
            }
            return best;
        };
        const glm::vec2 offs[] = { { 0.0f, 0.20f }, { -0.35f, 0.22f }, { -0.40f, 0.22f }, { 0.35f, 0.22f }, { 0.40f, 0.22f },
                                   { 0.0f, 0.35f }, { -0.35f, -0.3f }, { 0.35f, -0.3f }, { 0.0f, 0.0f } };
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& o : offs) {
                const glm::vec3 p = q.center + q.right * (q.width * o.x) + q.up * (q.height * o.y);
                if (top_at(p) != idx) continue;
                if (pass == 0 && (top_at(p - q.right * 0.007f) != idx || top_at(p + q.right * 0.007f) != idx)) continue;
                return p;
            }
        }
        return q.center;
    };
    // pick a fan card: onto it, pinch
    auto pick_card = [this, card_point, hand_idx](const FString& id) {
        BotStep st;
        st.what = "pick " + ui::fstr_to_utf8(id);
        st.make = [this, card_point, hand_idx, id]() {
            const int i = hand_idx(id);
            if (i < 0) return std::vector<BotKey>{};
            const glm::vec3 p = card_point(i);
            std::vector<BotKey> k{ { p, false, false, false, 0.0f, false, 0.45f }, { p, false, true, false, 0.0f, false, 0.14f } };
            if (bot_tracker_) k.insert(k.begin() + 1, BotKey{ p, false, false, false, 0.0f, false, 0.2f });   // the shown hand on the card first
            // The fan opens as a hand nears it and the nearest card leans out, so the card isn't where it was when the hand
            // set off: the aim follows it, as an eye does.
            for (auto& key : k) key.track = [card_point, hand_idx, id]() { return card_point(hand_idx(id)); };
            if (bot_tracker_) {   // the hand it sees steered onto the card (bot_steer_track)
                const auto steer = bot_steer_track([card_point, hand_idx, id]() { return card_point(hand_idx(id)); });
                for (size_t j = 1; j < k.size(); ++j) k[j].track = steer;
            }
            bot_front_approach(k, [card_point, hand_idx, id]() { return card_point(hand_idx(id)); });
            return k;
        };
        return st;
    };
    auto over_square = [this](int x, int y, float up) { return board_square_world(x, y, 0.0f) + glm::vec3(0.0f, up, 0.0f); };

    if (act.Type == T::End) {
        if (bot_.controller && (bot_.turn_ends++ % 2) == 0) {
            // A controller's A (or X) ends the turn (IA_XR_EndTurn, PC:2517-2522), every other turn; the hourglass the rest.
            BotStep press;
            press.what = "press A";
            press.make = [this]() {
                BotKey down{ bot_.tip, false, false, false, 0.0f, false, 0.12f };
                down.button = 1;
                return std::vector<BotKey>{ down, { bot_.tip, false, false, false, 0.0f, false, 0.12f } };
            };
            const int ended = duel_buttons_ended_;
            bot_begin("end the turn (A)", { press }, [this, done, ended]() {
                if (!done()) return false;
                WARLOK_LOG_INFO("PLAYBOT controller: A ended the turn (%s)", duel_buttons_ended_ > ended ? "the button's own path" : "NOT the button");
                if (duel_buttons_ended_ <= ended && bot_.fails.size() < 60) bot_.fails.push_back("PLAYBOT controller: A did not end the turn");
                return true;
            }, fallback);
            return;
        }
        // Cards answer the pick hand's pinch first (PickPressed, CH:1593): with the hourglass carried round beside the fan by a
        // turned turntable, the fan hand turns it, as a player's would.
        if (bot_hands_.hand == pick_hand()) {
            const auto& h = duel_.Players[0].Hand;
            for (int i = 0; i < h.Num(); ++i) {
                if (staged_slot(h[i].Id) < 0 && glm::length(hand_card_quad(i, h.Num(), 0.0f, false).center - hourglass_world()) < 0.16f) {
                    bot_use_hand(fan_hand());
                    break;
                }
            }
        }
        bot_begin("end the turn (the hourglass)", { bot_tap_step([this]() { return hourglass_world(); }) }, done, fallback);
        return;
    }
    if (act.Type == T::Summon || act.Type == T::SetTrap || act.Type == T::Spell || act.Type == T::SetSpell) {
        const bool want_down = act.Type == T::SetTrap || (WarlokCore::GAllowFaceDown && (act.Type == T::SetSpell || act.bFaceDown));
        int x = act.X, y = act.Y;
        if (act.Type == T::Spell) {
            const auto* tp = act.TargetId.IsEmpty() ? WarlokCore::LeaderOf(duel_, 0) : WarlokCore::FindPiece(duel_, act.TargetId);
            if (tp) { x = tp->X; y = tp->Y; }
        }
        std::vector<BotStep> steps;
        steps.push_back(pick_card(act.CardId));
        BotStep carry;
        carry.what = "carry it to (" + std::to_string(x) + ", " + std::to_string(y) + ")";
        carry.ready = [this]() { return dragging_card_idx_ >= 0; };
        carry.max_wait = 0.6f;
        const bool def = WarlokCore::GAllowFaceDown && want_down && act.Stance == WarlokCore::EStance::Def;
        carry.make = [this, x, y, want_down, def, act]() {
            const glm::vec3 o = card_hold_over_square(x, y, 0.10f);   // the card's centre over the square (CH:1947)
            std::vector<BotKey> k{ { o, false, true, false, 0.0f, false, 0.5f } };
            if (WarlokCore::GAllowFaceDown && bot_.controller && (place_face_down_ != want_down || (def && !place_def_))) {
                // A controller's B (or Y) cycles how it lands (ToggleStance(true), CH:1667-1681): face-down ATK, face-down DEF,
                // face-up ATK; a J / Q / A set or cast. Pressed as often as it takes, the trigger held.
                bool down = place_face_down_, d = place_def_;
                const bool spell = act.Type == WarlokCore::EActionType::Spell || act.Type == WarlokCore::EActionType::SetSpell;
                for (int n = 0; n < 3 && (down != want_down || (def && !d)); ++n) {
                    BotKey b{ o, false, true, false, 0.0f, false, 0.12f };
                    b.button = 2;
                    k.push_back(b);
                    k.push_back({ o, false, true, false, 0.0f, false, 0.1f });
                    if (spell) down = !down;
                    else if (down && !d) d = true;
                    else if (down) { down = false; d = false; }
                    else { down = true; d = false; }
                }
                k.push_back({ o, false, false, false, 0.0f, false, 0.16f });
                return k;
            }
            const float rel_face = (WarlokCore::GAllowFaceDown && place_face_down_ != want_down) ? 1.0f : 0.0f;
            if (WarlokCore::GAllowFaceDown && place_face_down_ != want_down) {   // turn the hand over: palm away, then toward the eye
                k.push_back({ o, false, true, false, -1.0f, false, 0.25f });
                k.push_back({ o, false, true, false, 1.0f, false, 0.25f });
            }
            if (def && !place_def_) k.push_back({ o, false, true, false, rel_face, true, 0.2f });   // DEF: the free hand's pinch
            // Keep the wrist facing steady while opening the fingers so the palm doesn't swing 180 deg and pull the card off its square.
            k.push_back({ o, false, false, false, rel_face, false, 0.16f });
            return k;
        };
        steps.push_back(carry);
        // Played, the card flies from the hand to its square (CH:1840-1849): seen once a run, with a still of it in flight.
        BotStep fly;
        fly.what = "watch it fly to its square";
        fly.make = [this]() {
            if (!bot_.flight_seen && !spent_cards_.empty()) {
                bot_.flight_seen = true;
                WARLOK_LOG_INFO("PLAYBOT the played card flies to its square: %zu in flight, %.0f %% of the way", spent_cards_.size(), spent_cards_.front().t * 100.0f);
                char name[96];
                std::snprintf(name, sizeof(name), "%03d_card_flight.png", ++bot_.shot_n);
                bot_.shot = name;
            }
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };
        };
        steps.push_back(fly);
        bot_begin("play " + name, steps, done, fallback);
        return;
    }
    if (act.Type == T::Fuse && act.CardIds.Num() >= 2) {
        // The drawer: tap the pull (unless it is open already: on rails it slides open by itself for a drawer lesson), wait for
        // it to open, carry each card to a bed (one lying there already stays), tap it shut, wait for the stack, carry it.
        std::vector<BotStep> steps;
        BotStep open;
        open.what = "tap the drawer's pull";
        open.make = [this]() {
            const glm::vec3 at = drawer_pull_world();
            if (drawer_open_) return std::vector<BotKey>{ { at + glm::vec3(0.0f, 0.12f, 0.0f), false, false, false, 0.0f, false, 0.3f } };
            std::vector<BotKey> k{ { at, false, false, false, 0.0f, false, 0.4f }, { at, false, true, false, 0.0f, false, 0.12f },
                                   { at, false, false, false, 0.0f, false, 0.18f } };
            for (auto& key : k) key.track = [this]() { return drawer_pull_world(); };
            return k;
        };
        steps.push_back(open);
        for (int k = 0; k < act.CardIds.Num(); ++k) {
            const FString id = act.CardIds[k];
            BotStep pk = pick_card(id);
            pk.ready = [this]() { return drawer_open_ && drawer_slide_ > 0.9f; };
            pk.max_wait = 1.5f;
            pk.make = [this, id, pick = pk.make]() {
                if (staged_slot(id) >= 0) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };   // in its bed already
                return pick();
            };
            steps.push_back(pk);
            BotStep bed;
            bed.what = "lay it in bed " + std::to_string(k + 1);
            bed.ready = [this, id]() { return dragging_card_idx_ >= 0 || staged_slot(id) >= 0; };
            bed.max_wait = 0.6f;
            bed.make = [this, id]() {
                if (staged_slot(id) >= 0) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };
                const glm::vec3 b = bed_card_quad(std::min(static_cast<int>(drawer_card_ids_.size()), 4)).center + glm::vec3(0.0f, 0.02f, 0.0f);
                return std::vector<BotKey>{ { b, false, true, false, 0.0f, false, 0.45f }, { b, false, false, false, 0.0f, false, 0.16f } };
            };
            steps.push_back(bed);
        }
        BotStep shut = bot_tap_step([this]() { return drawer_pull_world(); });
        shut.what = "tap the pull to shut it on the cards";
        const int n = act.CardIds.Num();
        shut.ready = [this, n]() { return static_cast<int>(drawer_card_ids_.size()) >= n; };
        shut.max_wait = 1.0f;
        steps.push_back(shut);
        BotStep stack;
        stack.what = "pinch the stack";
        stack.ready = [this]() { return fusion_stack_ready_; };
        stack.max_wait = 2.0f;
        stack.make = [this]() {
            const glm::vec3 s = fusion_stack_quad(0, static_cast<int>(drawer_card_ids_.size())).center;
            return std::vector<BotKey>{ { s, false, false, false, 0.0f, false, 0.4f }, { s, false, true, false, 0.0f, false, 0.14f } };
        };
        steps.push_back(stack);
        BotStep place;
        place.what = "carry the stack to its square";
        place.ready = [this]() { return dragging_bundle_; };
        place.max_wait = 0.6f;
        const int x = act.X, y = act.Y;
        place.make = [this, x, y]() {
            // Off the rails the stack in the hand lights the squares it can be played on (ShowHighlights, CH:2084-2128; B13).
            if (!rails_on()) {
                int lit = 0;
                for (const int8_t v : held_plan()) lit += v >= 0 ? 1 : 0;
                char b[200];
                std::snprintf(b, sizeof(b), "the fused stack of %zu in the hand, off the rails: %d squares lit for it, (%d, %d) among them: %s", drawer_card_ids_.size(), lit,
                              x, y, held_plan()[static_cast<size_t>(y * 7 + x)] >= 0 ? "yes" : "NO");
                if (bot_wrong_.on) bot_wrong_result(lit > 0 && held_plan()[static_cast<size_t>(y * 7 + x)] >= 0, b);
                else WARLOK_LOG_INFO("PLAYBOT %s", b);
            }
            const glm::vec3 o = card_hold_over_square(x, y, 0.10f);   // the card's centre over the square (CH:1947)
            return std::vector<BotKey>{ { o, false, true, false, 0.0f, false, 0.5f }, { o, false, false, false, 0.0f, false, 0.16f } };
        };
        steps.push_back(place);
        bot_begin("fuse " + name, steps, done, fallback, 5.0f);
        return;
    }
    if (act.Type == T::Move) {
        const auto* p = WarlokCore::FindPiece(duel_, act.PieceId);
        if (!p) { bot_begin("move " + name, {}, done, fallback); return; }
        const int fx = p->X, fy = p->Y;
        // Three ways, turn about: carried in a fist, carried in a pinch, or picked with a quick pinch and its lit square
        // pinched (PC:2423, 2482; to an empty square only: a pinch at a rival's piece lifts that piece to look at).
        const int style = bot_.duel_actions % 3;
        if (style == 2 && !WarlokCore::PieceAt(duel_, act.X, act.Y)) {
            const std::string pid = ui::fstr_to_utf8(act.PieceId);
            const int x = act.X, y = act.Y;
            BotStep tap;
            tap.what = "a quick pinch on the piece at (" + std::to_string(fx) + ", " + std::to_string(fy) + "): it is picked";
            tap.make = [over_square, fx, fy]() {
                const glm::vec3 a = over_square(fx, fy, 0.03f);
                return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.12f },
                                            { a, false, false, false, 0.0f, false, 0.14f } };
            };
            BotStep sq;
            sq.what = "pinch its lit square (" + std::to_string(x) + ", " + std::to_string(y) + ")";
            sq.ready = [this, pid]() { return dragging_piece_id_.empty() && selected_piece_id_ == pid; };
            sq.max_wait = 0.6f;
            sq.make = [over_square, x, y]() {
                const glm::vec3 o = over_square(x, y, 0.04f);
                return std::vector<BotKey>{ { o, false, false, false, 0.0f, false, 0.4f }, { o, false, true, false, 0.0f, false, 0.12f },
                                            { o, false, false, false, 0.0f, false, 0.12f } };
            };
            bot_begin("move " + name + " (picked, then its square pinched)", { tap, sq }, done, fallback);
            return;
        }
        const bool fist = style == 0;
        BotStep grab;
        grab.what = "take the piece at (" + std::to_string(fx) + ", " + std::to_string(fy) + ")";
        grab.make = [over_square, fx, fy, fist]() {
            const glm::vec3 a = over_square(fx, fy, 0.03f);
            std::vector<BotKey> k{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, !fist, fist, 0.0f, false, 0.14f } };
            for (auto& key : k) key.track = [over_square, fx, fy]() { return over_square(fx, fy, 0.03f); };
            return k;
        };
        BotStep drop;
        drop.what = "carry it to (" + std::to_string(act.X) + ", " + std::to_string(act.Y) + ")";
        drop.ready = [this]() { return !dragging_piece_id_.empty(); };
        drop.max_wait = 0.6f;
        const int x = act.X, y = act.Y;
        drop.make = [over_square, x, y, fist]() {
            const glm::vec3 o = over_square(x, y, 0.05f);
            std::vector<BotKey> k{ { o, false, !fist, fist, 0.0f, false, 0.5f }, { o, false, false, false, 0.0f, false, 0.16f } };
            for (auto& key : k) key.track = [over_square, x, y]() { return over_square(x, y, 0.05f); };
            return k;
        };
        bot_begin("move " + name, { grab, drop }, done, fallback);
        return;
    }
    if (act.Type == T::Toggle || act.Type == T::Flip) {
        // As Unreal's hands do it: the piece is picked up; the other hand's pinch turns it sideways for defence or back
        // (Toggle, PC:2325-2337); turning the carrying hand over, the palm away and then to you, flips a face-down piece
        // face-up or casts a set spell (Flip, PC:3049-3088). A set J with more than one monster of yours then asks which:
        // a pinch at that monster (PC:2349-2373).
        const auto* p = WarlokCore::FindPiece(duel_, act.PieceId);
        if (!p) { bot_begin("switch " + name, {}, done, fallback); return; }
        const int x = p->X, y = p->Y;
        const bool flip = act.Type == T::Flip;
        BotStep grab;
        grab.what = "take the piece at (" + std::to_string(x) + ", " + std::to_string(y) + ")";
        grab.make = [over_square, x, y]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            std::vector<BotKey> k{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.14f } };
            for (auto& key : k) key.track = [over_square, x, y]() { return over_square(x, y, 0.03f); };
            return k;
        };
        BotStep turn;
        turn.what = flip ? "turn the carrying hand over" : "the other hand's pinch";
        turn.ready = [this]() { return !dragging_piece_id_.empty(); };
        turn.max_wait = 0.6f;
        turn.make = [over_square, x, y, flip]() {
            const glm::vec3 a = over_square(x, y, 0.05f);
            if (flip) {
                return std::vector<BotKey>{ { a, false, true, false, -1.0f, false, 0.25f }, { a, false, true, false, 1.0f, false, 0.25f },
                                            { a, false, false, false, 0.0f, false, 0.16f } };
            }
            return std::vector<BotKey>{ { a, false, true, false, 0.0f, false, 0.2f }, { a, false, true, false, 0.0f, true, 0.15f },
                                        { a, false, true, false, 0.0f, false, 0.1f }, { a, false, false, false, 0.0f, false, 0.16f } };
        };
        std::vector<BotStep> steps{ grab, turn };
        if (flip && !act.TargetId.IsEmpty()) {
            if (const auto* tp = WarlokCore::FindPiece(duel_, act.TargetId)) {
                const int tx = tp->X, ty = tp->Y;
                BotStep target;
                target.what = "pinch the J's monster at (" + std::to_string(tx) + ", " + std::to_string(ty) + ")";
                target.make = [this, over_square, tx, ty]() {
                    if (pending_spell_id_.empty()) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };   // one monster: cast already
                    const glm::vec3 a = over_square(tx, ty, 0.03f);
                    return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.4f }, { a, false, true, false, 0.0f, false, 0.12f },
                                                { a, false, false, false, 0.0f, false, 0.12f } };
                };
                steps.push_back(target);
            }
        }
        bot_begin((flip ? "flip " : "switch ") + name, steps, done, fallback);
        return;
    }
    bot_begin("no hand move for " + name, {}, []() { return false; }, fallback, 0.0f);
}

void WarlokXrGame::bot_plan() {
    if (perf_probe_active()) return;   // hands still while the probe measures
    // A page still on its way from the page painter (ui/page_painter.h: a few frames) is not on show yet. The bot reads
    // a page when a player could: it took a new page's missing buttons for a page with none (the run's ending "read" at
    // its first frame).
    if (page_paint_pending()) return;
    // "probe": measure the title with the case open, then a duel at its third turn, then stop.
    if (bot_.probe_stage == 1 && screen_ == XrScreen::Title && title_case_open_ && case_open_t_ >= 1.39f) {
        bot_.probe_stage = 2;
        start_perf_probe("the title, the case open");
        return;
    }
    if (bot_.probe_stage == 2 && screen_ == XrScreen::Duel && duel_.Current == 0 && duel_.Turn >= 3 && !battle_.active) {
        bot_.probe_stage = 3;
        start_perf_probe("a duel, turn " + std::to_string(duel_.Turn));
        return;
    }
    if (bot_.probe_stage == 3) { bot_finish("the perf probe measured the title and a duel"); return; }
    if (screen_ != XrScreen::Duel || pause_open_ || inspect_active_) bot_use_hand(pick_hand());   // pages are poked with the pick hand
    if (bot_plan_tablet()) return;   // once a run: the headset back on, and the tablet carried by its bar (tablet_carry.cpp)
    if (bot_plan_case()) return;     // once a run: the case and its menus as a hand uses them (case_hands.cpp)
    auto press_first = [this](std::initializer_list<const char*> ids) {
        for (const char* id : ids) if (bot_shows(id)) { bot_press(id); return true; }
        return false;
    };
    switch (placing() ? XrScreen::TablePlacement : screen_) {   // the placement step is over the screen under it
        case XrScreen::TablePlacement: {
            if (placer_.state != 1) return;   // gliding, or "TABLE SET": it closes itself
            if (!last_seat_valid_) return;    // no head pose yet
            if (bot_.placed || bot_.controller) { press_first({ "placer_keep" }); return; }
            // The table placed as a player places it: one flat hand, palm down, held still where the table should be until
            // it locks. The hand is a real one's: it keeps its place in the room (tracking space) while the table comes to
            // it, so its place in the world is worked out again each frame from the seat as it then is.
            bot_.placed = true;
            const glm::vec3 f3 = last_raw_head_rot_ * glm::vec3(0.0f, 0.0f, -1.0f);
            const glm::vec3 fwd = glm::normalize(glm::vec3(f3.x, 0.0f, f3.z) + glm::vec3(0.0f, 0.0f, -1e-4f));
            // 27 cm ahead and 50 cm under the eye: the felt then stands where the game's own seat has it (49 cm under the
            // eye, the eye 46 cm from the board's centre), so the bot's hands, which are placed from its head, stay over it.
            const glm::vec3 spot = last_raw_head_pos_ + fwd * 0.27f - glm::vec3(0.0f, 0.50f, 0.0f);
            auto felt_gap = std::make_shared<float>(99.0f);
            BotStep hold;
            hold.what = "hold a flat hand, palm down, where the table goes";
            hold.make = [this, spot]() {
                std::vector<BotKey> k{ { last_seat_.point(spot), false, false, false, 0.0f, false, 0.6f },
                                       { last_seat_.point(spot), false, false, false, 0.0f, false, 3.4f } };
                for (auto& key : k) key.track = [this, spot]() { return last_seat_.point(spot); };
                return k;
            };
            bot_begin("place the table with a flat palm", { hold },
                      [this, spot, felt_gap]() {
                          if (placer_.state != 3 && placing()) return false;
                          // the felt against the hand's lowest point (the fingertip, less its 8 mm): 1.5 cm over it
                          *felt_gap = xr::seat_describe(last_seat_, last_raw_head_pos_).felt - (spot.y - 0.008f);
                          WARLOK_LOG_INFO("PLAYBOT placed: the felt %.1f cm over the hand's lowest point, the eye %.1f cm from the board's centre, "
                                          "the kept table %.1f cm up and %.1f cm back",
                                          *felt_gap * 100.0f, xr::seat_describe(last_seat_, last_raw_head_pos_).eye_to_board * 100.0f,
                                          settings_.desk_felt_m * 100.0f, settings_.desk_back_m * 100.0f);
                          return true;
                      },
                      [this]() { handle_ui_button("placer_keep"); }, 6.0f);
            return;
        }
        case XrScreen::Title:
            if (bot_.run_started) { bot_finish("back on the title"); return; }
            // The headset opens the placement step when it first seats you. The desktop preview seats no one, so the bot
            // opens the same step itself, once, before it touches the case.
            if (!place_asked_ && !bot_.placed && !bot_.controller && !briefcase_opening_ && !title_case_open_) {
                place_asked_ = true;
                open_placement_over("the play bot, standing in for the launch step");
                return;
            }
            if (!title_case_open_) {
                if (case_ready_) {
                    // START: a fingertip pushed onto the case's button
                    BotStep st;
                    st.what = "push START";
                    st.make = [this]() {
                        // down onto the pad from in front of its face, through it, and back off
                        const WorldQuad pad = case_start_quad();
                        const glm::vec3 at = pad.center, n = pad.normal;
                        return std::vector<BotKey>{ { at + n * 0.06f, false, false, false, 0.0f, false, 0.45f },
                                                    { at + n * 0.06f, false, false, false, 0.0f, false, 0.25f },
                                                    { at - n * 0.006f, false, false, false, 0.0f, false, 0.22f },
                                                    { at - n * 0.006f, false, false, false, 0.0f, false, 0.14f },
                                                    { at + n * 0.06f, false, false, false, 0.0f, false, 0.2f } };
                    };
                    bot_begin("push the case's START", { st }, [this]() { return title_case_open_; }, [this]() { handle_ui_button("title_start"); });
                } else {
                    press_first({ "title_start" });
                }
                return;
            }
            if (bot_.resume && press_first({ "menu_continue" })) return;   // "resume": the kept run, as it was left
            if (confirm_action_ == "menu_new") { press_first({ "menu_new_confirm" }); return; }
            press_first({ "menu_new", "deck_quick" });
            return;
        case XrScreen::Draft:
        case XrScreen::Reward: {
            if (pick_anim_t_ < 0.99f) return;
            const int best = WarlokRun::AutoPickIndex(run_);
            const std::string bid = "pick_card_" + std::to_string(best);
            if (!press_first({ bid.c_str() })) press_first({ "pick_card_0", "pick_card_1", "pick_card_2", "pick_card_3" });
            return;
        }
        case XrScreen::DeckPick: {
            const std::string open = "deck_open_" + std::to_string(bot_.deck);
            if (!press_first({ open.c_str() })) press_first({ "deck_open_0", "deck_quick", "deck_begin" });
            return;
        }
        case XrScreen::DeckView:
            // a first run opens the first deck's cards; another deck wanted: back to the decks
            if (bot_.deck != selected_deck_idx_ && bot_.deck_tries++ < 2 && press_first({ "back_to_prev" })) return;
            if (!press_first({ "deck_begin" })) press_first({ "back_to_prev" });
            return;
        case XrScreen::Map:
            bot_.run_started = true;
            press_first({ "map_play" });
            return;
        case XrScreen::VsSplash:
            if (bot_.screen_age > 4.0f) press_first({ "vs_skip" });   // it deals by itself after 1.9 s
            return;
        case XrScreen::Dialogue:
            press_first({ "dlg_next" });
            return;
        case XrScreen::Duel: {
            if (pause_open_) { press_first({ "pause_resume" }); return; }
            if (inspect_active_ && inspect_piece_id_.empty()) { press_first({ "inspect_close" }); return; }
            if (duel_inspect() && !battle_.active && dragging_card_idx_ < 0 && dragging_piece_id_.empty()) {
                // a card read in the air: any pinch puts it away (PC:2495-2499), here one in empty air over the board
                bot_use_hand(pick_hand());
                BotStep air;
                air.what = "pinch in empty air";
                air.make = [this]() {
                    const glm::vec3 a = board_square_world(3, 3, 0.0f) + glm::vec3(0.0f, 0.22f, 0.0f);
                    return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.4f }, { a, false, true, false, 0.0f, false, 0.12f },
                                                { a, false, false, false, 0.0f, false, 0.2f } };
                };
                bot_begin("put the card read away (a pinch in the air)", { air }, [this]() { return !inspect_active_; }, [this]() { inspect_piece(nullptr, false); });
                return;
            }
            if (bot_wrong_.on && duel_.Current != 0 && !bot_.tried_wait && bot_try_wait()) return;   // a card picked on the rival's turn
            if (duel_.IsOver() || duel_.Current != 0) return;   // the rival's turn plays itself
            if (battle_.active || dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty()) return;
            if (tt_home_t_ >= 0.0f || std::fabs(turntable_vel_) > 0.05f) return;   // the board is still turning home after a battle
            // The turntable hasn't seen the turn come back to you yet: the bot plans before the frame's tick (tick_and_render), and
            // the rival's turn ended in last frame's AI step, after that frame's tick_turntable (DCU:789-795's turn start).
            if (tt_turn_seen_ != duel_.Current) return;
            // Quick: a turn played by hand at each table, then the duel decided by the game's console command (the flow's check:
            // every screen of a whole run, the boss's words and a won run's pages included, in minutes).
            if (bot_.quick && duel_.Turn >= 3) {
                const bool lose = bot_.lose_at >= 0 && run_.Node >= bot_.lose_at - 1;
                WARLOK_LOG_INFO("PLAYBOT quick: the duel %s by command at turn %d", lose ? "lost" : "won", duel_.Turn);
                exec_command(lose ? "warlok.Duel.Lose" : "warlok.Duel.Win");
                bot_.settle = 1.0f;
                return;
            }
            if (bot_.screen_age < 1.0f) return;
            if (bot_wrong_.on && bot_wrong_move()) return;   // first what a new player would try wrong, then the step
            bot_play(bot_next_duel_action());
            return;
        }
        case XrScreen::DuelResult:
            if (!duel_result_won_ && bot_.screen_age > 3.0f) press_first({ "result_continue" });
            return;   // a win moves on by itself
        case XrScreen::Shop:
            if (!bot_.bought && shop_sel_kind_ == 0) {
                if (press_first({ "shop_sel_pack_0", "shop_sel_talisman_2", "shop_sel_talisman", "shop_sel_card_0" })) return;
            }
            if (!bot_.bought && shop_sel_kind_ != 0 && bot_shows("shop_buy_selected")) { bot_.bought = true; bot_press("shop_buy_selected"); return; }
            bot_.bought = false;
            press_first({ "shop_leave" });
            return;
        case XrScreen::PackReveal:
            press_first({ "pack_close" });   // the rest turned up first if they are still turning (case_hands.cpp), then the cashier
            return;
        case XrScreen::Summary:
            if (!press_first({ "summary_next" })) bot_finish("the run won, its ending read");
            return;
        case XrScreen::Defeat:
            bot_finish("the run lost, the defeat page shown");
            return;
        default:
            press_first({ "back_to_prev", "pause_back" });
            return;
    }
}

// "wrong", once a run: a card picked on the rival's turn (B14; PickPressed takes a card on any turn, CH:1593). It comes up,
// its line says to wait for yours (CH:2506-2509), and let go it glides back to the fan; nothing is played.
bool WarlokXrGame::bot_try_wait() {
    if (rails_on() || battle_.active || duel_.IsOver() || dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty() || ai_preview_piece_.size()) return false;
    const auto& hand = duel_.Players[0].Hand;
    int idx = -1;
    for (int i = 0; i < hand.Num(); ++i) if (staged_slot(hand[i].Id) < 0) { idx = i; break; }
    if (idx < 0) return false;
    bot_.tried_wait = true;
    bot_use_hand(pick_hand());
    const FString id = hand[idx].Id;
    const std::string name = ui::fstr_to_utf8(WarlokCore::CardLabel(hand[idx]));
    const int hand_n = hand.Num();
    struct S { bool held = false, rival = false, back = false; std::string line; FString held_id; std::string held_name; };
    auto st8 = std::make_shared<S>();
    auto at_card = [this, id]() {
        const auto& h = duel_.Players[0].Hand;
        for (int i = 0; i < h.Num(); ++i) if (h[i].Id == id) { const WorldQuad q = hand_card_quad(i, h.Num(), 0.0f, false); return q.center + q.up * (q.height * 0.3f); }
        return bot_.tip;
    };
    BotStep reach;
    reach.what = "pinch " + name + " on the rival's turn";
    reach.make = [at_card]() {
        std::vector<BotKey> k{ { at_card(), false, false, false, 0.0f, false, 0.45f }, { at_card(), false, true, false, 0.0f, false, 0.14f } };
        for (auto& kk : k) kk.track = at_card;
        return k;
    };
    BotStep up;
    up.what = "hold it up";
    up.ready = [this]() { return dragging_card_idx_ >= 0; };
    up.max_wait = 0.6f;
    up.make = [this, st8]() {
        st8->rival = duel_.Current != 0;
        const glm::vec3 a = bot_.tip + glm::vec3(0.0f, 0.07f, 0.0f);
        return std::vector<BotKey>{ { a, false, true, false, 0.0f, false, 0.3f }, { a, false, true, false, 0.0f, false, 0.2f } };
    };
    BotStep let;
    let.what = "read its line, let go";
    let.make = [this, st8]() {
        st8->held = dragging_card_idx_ >= 0;
        st8->line = held_hint_shown_;
        if (st8->held && dragging_card_idx_ < duel_.Players[0].Hand.Num()) {   // the card the fingertip took (the fan's cards overlap)
            st8->held_id = duel_.Players[0].Hand[dragging_card_idx_].Id;
            st8->held_name = ui::fstr_to_utf8(WarlokCore::CardLabel(duel_.Players[0].Hand[dragging_card_idx_]));
        }
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_WRONG_wait.png", ++bot_.shot_n);
        bot_.shot = name;
        return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.1f }, { bot_.tip + glm::vec3(0.0f, 0.04f, 0.0f), false, false, false, 0.0f, false, 0.35f } };
    };
    bot_begin("wrong: pick " + name + " on the rival's turn", { reach, up, let }, [this, st8, hand_n]() {
        int i = -1;
        const auto& h = duel_.Players[0].Hand;
        for (int j = 0; j < h.Num(); ++j) if (h[j].Id == st8->held_id) i = j;
        st8->back = dragging_card_idx_ < 0 && i >= 0 && staged_slot(st8->held_id) < 0;
        const std::string name = st8->held_name.empty() ? std::string("a card") : st8->held_name;
        const bool said = !st8->rival || st8->line.find("WAIT FOR YOURS") != std::string::npos;
        const bool ok = st8->held && st8->back && said && h.Num() == hand_n;
        bot_wrong_result(ok, std::string("the rival's turn (turn ") + std::to_string(duel_.Turn) + "): " + name + (st8->held ? " picked up" : " NOT picked up") +
                                 (st8->rival ? ", its line \"" + st8->line + "\"" : " (the rival's turn ended as it came up)") +
                                 (st8->back ? "; let go, it went back to the fan, nothing played" : "; it did NOT go back"));
        return true;
    }, nullptr, 2.0f);
    return true;
}

// --- The wrong moves ("warlok.PlayBot start wrong") ---------------------------------------------------------------------
// The first match is a locked script: what the step doesn't want is refused where the hand reaches for it, and nothing is
// left held, selected, staged or played by the try. At each step of the lessons the bot first does what a new player
// would: pinches a card the step doesn't want, pinches a piece it doesn't move, carries the lesson's card to a square that
// isn't the lesson's, lays a drawer lesson's card in a bed and takes it back out, carries the step's piece to another
// square, taps the hourglass early. Each try is a line, PLAYBOT WRONG ok or PLAYBOT WRONG LEAK; a leak fails the run. Then
// the step is played. Once the lessons are walked, one more: a card laid in the drawer off the rails comes back out too.

// LEFT-HANDED: the fan is in the right hand and its cards still overlap left over right (Unreal's fan is the same for
// either hand, CH:1369-1371), so the picking hand now comes in across the cards' uncovered edges: a fingertip sliding in
// from the left makes the first card lean out over the next one's strip, and that card is then the one on top there. A
// left hand reaches for a card from the front instead: 12 cm before it, then straight onto it.
void WarlokXrGame::bot_front_approach(std::vector<BotKey>& keys, std::function<glm::vec3()> at) {
    if (!bot_hands_.left || keys.empty()) return;
    BotKey before{ at() + fan_.n * 0.12f, false, false, false, 0.0f, false, 0.45f };
    before.track = [this, at]() { return at() + fan_.n * 0.12f; };
    keys.front().dur = 0.3f;
    keys.insert(keys.begin(), before);
}

// "tracker": the hand the game shows steered onto a target, as a player's eye steers theirs. The aim is the target plus an
// offset that takes up the difference between the fingertip the game shows and the target, at most 4 cm, with a 0.25 s time
// constant: slower than the tracker's latency, so it settles. (It was the hand moved on by half the difference each frame: with
// the shown hand 50 to 90 ms behind, that overshot and swung the fingertip a card or two to the side of the one meant.)
std::function<glm::vec3()> WarlokXrGame::bot_steer_track(std::function<glm::vec3()> want) {
    const int h = bot_hands_.hand;
    auto off = std::make_shared<glm::vec3>(0.0f);
    return [this, want, h, off]() {
        const glm::vec3 w = want();
        const DuelHand& d = dh_[h];
        const float dt = std::clamp(bot_frame_.dt, 0.0f, 0.05f);
        if (d.live && d.lost_t <= 0.0f) {
            const glm::vec3 shown = bot_hands_.fist_palm ? d.palm : d.tip;
            const glm::vec3 err = w - shown;
            // Only trim small steady-state drift once the hand has arrived (never wind up transit lag from across the table).
            if (glm::length(err) < 0.035f) {
                *off += err * (1.0f - std::exp(-dt / 0.25f));
                if (glm::length(*off) > 0.015f) *off = glm::normalize(*off) * 0.015f;
            } else {
                *off *= std::exp(-dt / 0.12f);
            }
        }
        return w + *off;
    };
}

// The hand that acts next. The other goes back to rest by the table's edge, and this one sets off from its own.
void WarlokXrGame::bot_use_hand(int h) {
    bot_hands_.lost = false;
    bot_hands_.fist_palm = false;
    if (bot_hands_.hand == h) return;
    bot_hands_.hand = h;
    bot_.tip = bot_.from = bot_hands_.rest[h];
    bot_.pinch = bot_.grasp = bot_.free_pinch = false;
    bot_.prev_pinch = bot_.prev_grasp = bot_.prev_free = false;
}

void WarlokXrGame::bot_wrong_result(bool ok, const std::string& what) {
    if (ok) ++bot_wrong_.oks;
    else ++bot_wrong_.leaks;
    const std::string line = std::string("PLAYBOT WRONG ") + (ok ? "ok: " : "LEAK: ") + what;
    if (ok) {
        WARLOK_LOG_INFO("%s", line.c_str());
        return;
    }
    WARLOK_LOG_WARN("%s", line.c_str());
    if (bot_.fails.size() < 60) bot_.fails.push_back(line);
    char name[96];
    std::snprintf(name, sizeof(name), "%03d_LEAK_%s.png", ++bot_.shot_n, screen_name());
    bot_.shot = name;
}

bool WarlokXrGame::bot_wrong_move() {
    const auto& hand = duel_.Players[0].Hand;
    // The turntable was flicked and left turned (try_wheel, below): nothing more is tried that turn, and at the next turn of
    // yours it must be all the way home again (DCU:789-795, 882-892), which bot_plan has already waited for.
    if (bot_wrong_.wheel_wait == 1) {
        const bool new_duel = run_.Node != bot_wrong_.wheel_node || duel_.Turn < bot_wrong_.wheel_turn;
        if (!new_duel && duel_.Turn == bot_wrong_.wheel_turn) return false;
        bot_wrong_.wheel_wait = 2;
        const float now = glm::degrees(turntable_angle_);
        const bool home = tt_home_t_ < 0.0f && turntable_angle_ == 0.0f && turntable_vel_ == 0.0f && wheel_hand_ < 0;
        char b[320];
        std::snprintf(b, sizeof(b), "off the rails (turn %d): the turntable, left turned %.0f deg when turn %d ended, %s: %.1f deg, %s",
                      duel_.Turn, bot_wrong_.wheel_left_deg, bot_wrong_.wheel_turn,
                      new_duel ? "is at home on the next duel's board" : "eased all the way home when your next turn began", now,
                      home ? "still, in no hand" : "NOT home");
        bot_wrong_result(home, b);
    }
    auto over_square = [this](int x, int y, float up) { return board_square_world(x, y, 0.0f) + glm::vec3(0.0f, up, 0.0f); };
    auto hand_idx = [this](const FString& id) {
        const auto& h = duel_.Players[0].Hand;
        for (int i = 0; i < h.Num(); ++i) if (h[i].Id == id) return i;
        return -1;
    };
    // a fan card's uncovered part, the point the eye's ray reaches first (as bot_play's)
    auto card_point = [this](int idx) {
        const int n = duel_.Players[0].Hand.Num();
        const WorldQuad q = fan_rest_quad(idx, n);
        auto top_at = [&](const glm::vec3& p) {
            Ray r{ bot_.eye, glm::normalize(p - bot_.eye) };
            int best = -1;
            float best_t = 99.0f;
            for (int i = 0; i < n; ++i) {
                if (i != idx && (staged_slot(duel_.Players[0].Hand[i].Id) >= 0 || i == dragging_card_idx_)) continue;
                float t = 0, u = 0, v = 0;
                if (ray_intersect_quad(r, fan_rest_quad(i, n), 2.5f, t, u, v) && t < best_t) { best_t = t; best = i; }
            }
            return best;
        };
        const glm::vec2 offs[] = { { 0.0f, 0.20f }, { -0.35f, 0.22f }, { -0.40f, 0.22f }, { 0.35f, 0.22f }, { 0.40f, 0.22f },
                                   { 0.0f, 0.35f }, { -0.35f, -0.3f }, { 0.35f, -0.3f }, { 0.0f, 0.0f } };
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& o : offs) {
                const glm::vec3 p = q.center + q.right * (q.width * o.x) + q.up * (q.height * o.y);
                if (top_at(p) != idx) continue;
                if (pass == 0 && (top_at(p - q.right * 0.007f) != idx || top_at(p + q.right * 0.007f) != idx)) continue;
                return p;
            }
        }
        return q.center;
    };
    auto label = [&hand](int i) { return ui::fstr_to_utf8(WarlokCore::CardLabel(hand[i])); };
    auto pick_keys = [this, card_point, hand_idx](const FString& id) {
        const int i = hand_idx(id);
        if (i < 0) return std::vector<BotKey>{};
        const glm::vec3 p = card_point(i);
        std::vector<BotKey> k{ { p, false, false, false, 0.0f, false, 0.45f }, { p, false, true, false, 0.0f, false, 0.14f } };
        // A tracked hand is shown where the tracker last saw it, a few centimetres behind a hand that moves: a player pinches once
        // the hand they see is on the card, so the bot waits that long at the card first (play_bot_tracker.cpp's latency).
        if (bot_tracker_) k.insert(k.begin() + 1, BotKey{ p, false, false, false, 0.0f, false, 0.2f });
        for (auto& key : k) key.track = [card_point, hand_idx, id]() { return card_point(hand_idx(id)); };   // the fan moves as a hand nears
        if (bot_tracker_) {
            // ... and, as a player's eye does, it steers the hand it sees onto the card (bot_steer_track)
            const auto steer = bot_steer_track([card_point, hand_idx, id]() { return card_point(hand_idx(id)); });
            for (size_t j = 1; j < k.size(); ++j) k[j].track = steer;
        }
        bot_front_approach(k, [card_point, hand_idx, id]() { return card_point(hand_idx(id)); });
        return k;
    };

    // The table before the try, and what a try left stuck on it (empty: nothing).
    const int acted = duel_action_count_;
    const int hand_n = hand.Num();
    const std::vector<std::string> staged = drawer_card_ids_;
    auto stuck = [this, acted, hand_n, staged]() -> std::string {
        if (dragging_card_idx_ >= 0) return "a card is still held";
        if (dragging_bundle_) return "the stack is still held";
        if (!dragging_piece_id_.empty()) return "a piece is still held";
        if (selected_hand_idx_ >= 0) return "a card stayed selected";
        if (duel_action_count_ != acted) return "an action went through";
        if (duel_.Players[0].Hand.Num() != hand_n) return "the hand changed";
        if (drawer_card_ids_ != staged) return "the drawer's cards changed";
        return {};
    };
    auto tidy = [this, staged]() {   // after a leak: the table as it was, so the run goes on
        dragging_card_idx_ = -1;
        dragging_bundle_ = false;
        dragging_piece_id_.clear();
        selected_hand_idx_ = -1;
        selected_piece_id_.clear();
        drawer_card_ids_ = staged;
    };
    auto recent_toast = [this]() { return toast_t_ > 1.8f ? toast_text_ : std::string(); };
    auto still = [this](const char* what) {   // a still of the try as it is refused (the pick and the piece: the first turn's only)
        const std::string w = what;
        if ((w == "pick" || w == "piece") && duel_.Players[0].TurnsTaken > 0) return;
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_WRONG_%s.png", ++bot_.shot_n, what);
        bot_.shot = name;
    };

    // A pinch on a fan card the step doesn't want: it must stay in the fan.
    auto try_pick = [&](int idx, const std::string& where, const std::string& why_wrong) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        auto picked = std::make_shared<bool>(false);
        auto said = std::make_shared<std::string>();
        BotStep reach;
        reach.what = "reach for " + name;
        reach.make = [pick_keys, id]() { return pick_keys(id); };
        BotStep away;
        away.what = "let go";
        away.make = [this, picked, said, recent_toast, still]() {
            *picked = dragging_card_idx_ >= 0;
            *said = recent_toast();
            still("pick");
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.05f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.22f }, { up, false, false, false, 0.0f, false, 0.2f },
                                        { up, false, false, false, 0.0f, false, 0.3f } };
        };
        bot_begin("wrong: pick " + name, { reach, away }, [this, picked, said, stuck, tidy, where, name, why_wrong]() {
            const std::string left = stuck();
            const bool ok = !*picked && left.empty();
            bot_wrong_result(ok, where + ": a pinch on " + name + " (" + why_wrong + ") " +
                                     (*picked ? "picked it up" : "was refused at the pick, toast \"" + *said + "\"") + (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // A pinch (or a fist) at one of your pieces the step doesn't move: it must stay on its square.
    auto try_lift = [&](const WarlokCore::FPiece& pc, bool fist, const std::string& where, const std::string& why_wrong) {
        bot_use_hand(((bot_wrong_.oks + bot_wrong_.leaks) / 2) % 2 == 1 ? fan_hand() : pick_hand());   // either hand, turn about
        const int px = pc.X, py = pc.Y;
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper()) + " at (" + std::to_string(px) + ", " + std::to_string(py) + ")";
        auto lifted = std::make_shared<bool>(false);
        auto said = std::make_shared<std::string>();
        BotStep reach;
        reach.what = "reach for " + name;
        reach.make = [over_square, px, py, fist]() {
            const glm::vec3 a = over_square(px, py, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, !fist, fist, 0.0f, false, 0.14f } };
        };
        BotStep away;
        away.what = "let go";
        away.make = [this, lifted, said, recent_toast, fist, still]() {
            *lifted = !dragging_piece_id_.empty();
            *said = recent_toast();
            still("piece");
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.05f, 0.0f);
            return std::vector<BotKey>{ { up, false, !fist, fist, 0.0f, false, 0.22f }, { up, false, false, false, 0.0f, false, 0.2f },
                                        { up, false, false, false, 0.0f, false, 0.3f } };
        };
        bot_begin(std::string("wrong: ") + (fist ? "a fist on " : "pinch ") + name, { reach, away },
                  [this, lifted, said, stuck, tidy, where, name, why_wrong, fist]() {
            const std::string left = stuck();
            const bool ok = !*lifted && left.empty();
            bot_wrong_result(ok, where + ": " + (fist ? "a fist on " : "a pinch on ") + name + " (" + why_wrong + ") " +
                                     (*lifted ? "lifted it" : "lifted nothing" + (said->empty() ? std::string() : ", toast \"" + *said + "\"")) +
                                     (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // The lesson's own card carried to a square that isn't its play: the square must not take it or light, must say why
    // before the card is let go, and the card must glide back to the fan.
    auto try_drop = [&](int idx, int wx, int wy, const std::string& where, const std::string& why_wrong) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        auto snapped = std::make_shared<bool>(false);
        auto glided = std::make_shared<bool>(false);
        auto why = std::make_shared<std::string>();
        BotStep reach;
        reach.what = "pick " + name;
        reach.make = [pick_keys, id]() { return pick_keys(id); };
        BotStep carry;
        carry.what = "carry it over (" + std::to_string(wx) + ", " + std::to_string(wy) + ")";
        carry.ready = [this]() { return dragging_card_idx_ >= 0; };
        carry.max_wait = 0.6f;
        carry.make = [this, wx, wy]() {
            const glm::vec3 o = card_hold_over_square(wx, wy, 0.10f);
            return std::vector<BotKey>{ { o, false, true, false, 0.0f, false, 0.5f } };
        };
        BotStep hold;
        hold.what = "hold it there";
        hold.make = [this, still]() {
            still("square");   // the card still in the hand over the square: what a player sees before letting go
            return std::vector<BotKey>{ { bot_.tip, false, true, false, 0.0f, false, 0.3f } };
        };
        BotStep let_go;
        let_go.what = "let it go there";
        let_go.make = [this, snapped, why, wx, wy]() {
            *snapped = hovered_bx_ >= 0;
            *why = carry_over_bx_ == wx && carry_over_by_ == wy ? carry_refusal(wx, wy) : std::string();
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.16f } };
        };
        BotStep watch;
        watch.what = "watch it go back";
        watch.ready = [this]() { return dragging_card_idx_ < 0; };
        watch.max_wait = 0.6f;
        watch.make = [this, glided, hand_idx, id]() {
            const int i = hand_idx(id);
            *glided = i >= 0 && i < static_cast<int>(hand_vis_.size()) && hand_vis_[static_cast<size_t>(i)].ret_t < 1.0f;
            return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.0f, 0.04f, 0.0f), false, false, false, 0.0f, false, 0.45f } };
        };
        bot_begin("wrong: " + name + " on (" + std::to_string(wx) + ", " + std::to_string(wy) + ")", { reach, carry, hold, let_go, watch },
                  [this, snapped, glided, why, stuck, tidy, where, name, why_wrong, wx, wy]() {
            const std::string left = stuck();
            const bool ok = !*snapped && !why->empty() && *glided && left.empty();
            bot_wrong_result(ok, where + ": " + name + " carried to (" + std::to_string(wx) + ", " + std::to_string(wy) + ") (" + why_wrong + "): " +
                                     (*snapped ? "the square took it" : why->empty() ? "the square said nothing" : "the square said \"" + *why + "\" before it was let go") +
                                     (*glided ? ", it glided back to the fan" : ", it did not glide back") + (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // A card laid in a bed of the open drawer and taken back out by a pinch: it must come out into the hand and, let go in
    // the air, glide back to the fan. (rails: the lesson's own first card; off the rails: any card.)
    auto try_unstage = [&](int idx, const std::string& where, bool shut_after) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        auto was_staged = std::make_shared<bool>(false);
        auto came_out = std::make_shared<bool>(false);
        auto glided = std::make_shared<bool>(false);
        std::vector<BotStep> steps;
        BotStep open;
        open.what = "tap the drawer's pull";
        open.make = [this]() {
            const glm::vec3 at = drawer_pull_world();
            if (drawer_open_) return std::vector<BotKey>{ { at + glm::vec3(0.0f, 0.12f, 0.0f), false, false, false, 0.0f, false, 0.3f } };
            std::vector<BotKey> k{ { at, false, false, false, 0.0f, false, 0.4f }, { at, false, true, false, 0.0f, false, 0.12f },
                                   { at, false, false, false, 0.0f, false, 0.18f } };
            for (auto& key : k) key.track = [this]() { return drawer_pull_world(); };
            return k;
        };
        steps.push_back(open);
        BotStep reach;
        reach.what = "pick " + name;
        reach.ready = [this]() { return drawer_open_ && drawer_slide_ > 0.9f; };
        reach.max_wait = 1.5f;
        reach.make = [pick_keys, id]() { return pick_keys(id); };
        steps.push_back(reach);
        BotStep lay;
        lay.what = "lay it in a bed";
        lay.ready = [this]() { return dragging_card_idx_ >= 0; };
        lay.max_wait = 0.6f;
        lay.make = [this]() {
            const glm::vec3 b = bed_card_quad(std::min(static_cast<int>(drawer_card_ids_.size()), 4)).center + glm::vec3(0.0f, 0.02f, 0.0f);
            return std::vector<BotKey>{ { b, false, true, false, 0.0f, false, 0.45f }, { b, false, false, false, 0.0f, false, 0.08f } };
        };
        steps.push_back(lay);
        BotStep take;
        take.what = "pinch it in its bed";
        take.ready = [this, id]() { return staged_slot(id) >= 0; };
        take.max_wait = 0.6f;
        take.make = [this, id, was_staged]() {
            *was_staged = staged_slot(id) >= 0;
            const glm::vec3 c = bed_card_quad(std::max(0, staged_slot(id))).center;
            // off the beds first, then down onto the card and a pinch: quicker than the hovering hand's auto-fill (0.35 s)
            return std::vector<BotKey>{ { c + glm::vec3(0.0f, 0.16f, 0.0f), false, false, false, 0.0f, false, 0.18f },
                                        { c + glm::vec3(0.0f, 0.012f, 0.0f), false, false, false, 0.0f, false, 0.26f },
                                        { c + glm::vec3(0.0f, 0.012f, 0.0f), false, true, false, 0.0f, false, 0.14f } };
        };
        steps.push_back(take);
        BotStep lift;
        lift.what = "lift it out and let go in the air";
        lift.make = [this, id, came_out, hand_idx, still]() {
            *came_out = dragging_card_idx_ >= 0 && dragging_card_idx_ == hand_idx(id) && staged_slot(id) < 0;
            still("unstage");
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.2f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.3f }, { up, false, false, false, 0.0f, false, 0.06f } };
        };
        steps.push_back(lift);
        BotStep watch;
        watch.what = "watch it go back";
        watch.make = [this, glided, hand_idx, id]() {
            const int i = hand_idx(id);
            *glided = i >= 0 && i < static_cast<int>(hand_vis_.size()) && hand_vis_[static_cast<size_t>(i)].ret_t < 1.0f;
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.45f } };
        };
        steps.push_back(watch);
        if (shut_after) {
            BotStep shut;
            shut.what = "tap the pull to shut the drawer";
            shut.make = [this]() {
                const glm::vec3 at = drawer_pull_world();
                if (!drawer_open_) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };
                std::vector<BotKey> k{ { at, false, false, false, 0.0f, false, 0.4f }, { at, false, true, false, 0.0f, false, 0.12f },
                                       { at, false, false, false, 0.0f, false, 0.18f } };
                for (auto& key : k) key.track = [this]() { return drawer_pull_world(); };
                return k;
            };
            steps.push_back(shut);
        }
        bot_begin("wrong: lay " + name + " in the drawer and take it back out", steps,
                  [this, id, was_staged, came_out, glided, acted, hand_n, where, name, shut_after, tidy]() {
            std::string left;
            if (dragging_card_idx_ >= 0) left = "it is still held";
            else if (staged_slot(id) >= 0) left = "it is still in the drawer";
            else if (duel_action_count_ != acted || duel_.Players[0].Hand.Num() != hand_n) left = "an action went through";
            else if (selected_hand_idx_ >= 0) left = "a card stayed selected";
            const bool ok = *was_staged && *came_out && *glided && left.empty();
            std::string note;
            if (shut_after && !drawer_card_ids_.empty()) {
                // off the rails the hovering hand's auto-fill may have laid a fusion in meanwhile: put away, for the turn to go on
                note = " (the hovering hand's auto-fill laid " + std::to_string(drawer_card_ids_.size()) + " more in: cleared for the run)";
                drawer_card_ids_.clear();
                fusion_stack_ready_ = false;
            }
            bot_wrong_result(ok, where + ": " + name + " laid in the drawer " + (*was_staged ? "lay in its bed" : "was not staged") +
                                     (*came_out ? ", a pinch took it back out into the hand" : ", a pinch did not take it out") +
                                     (*glided ? ", let go in the air it glided back to the fan" : ", it did not glide back to the fan") +
                                     (left.empty() ? "" : "; " + left) + note);
            if (!ok) { tidy(); drawer_card_ids_.clear(); fusion_stack_ready_ = false; }
            return true;
        }, nullptr, 2.0f);
    };

    // The step's own piece carried to a square that isn't the step's: no square snaps under it, and it glides home.
    auto try_piece_drop = [&](const WarlokCore::FPiece& pc, int wx, int wy, const std::string& where) {
        bot_use_hand(((bot_wrong_.oks + bot_wrong_.leaks) / 2) % 2 == 1 ? fan_hand() : pick_hand());
        const int fx = pc.X, fy = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        auto snapped = std::make_shared<bool>(false);
        auto glided = std::make_shared<bool>(false);
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, fx, fy]() {
            const glm::vec3 a = over_square(fx, fy, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.14f } };
        };
        BotStep carry;
        carry.what = "carry it over (" + std::to_string(wx) + ", " + std::to_string(wy) + ")";
        carry.ready = [this]() { return !dragging_piece_id_.empty(); };
        carry.max_wait = 0.6f;
        carry.make = [over_square, wx, wy]() {
            const glm::vec3 o = over_square(wx, wy, 0.05f);
            return std::vector<BotKey>{ { o, false, true, false, 0.0f, false, 0.5f } };
        };
        BotStep hold;
        hold.what = "hold it there";
        hold.make = [this, still]() {
            still("move");
            return std::vector<BotKey>{ { bot_.tip, false, true, false, 0.0f, false, 0.25f } };
        };
        BotStep let_go;
        let_go.what = "let it go there";
        let_go.make = [this, snapped]() {
            *snapped = hovered_bx_ >= 0;
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.06f } };
        };
        BotStep watch;
        watch.what = "watch it go home";
        watch.make = [this, glided, pid]() {
            const auto it = piece_vis_.find(pid);
            *glided = it != piece_vis_.end() && it->second.move_t < 1.0f;
            return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.0f, 0.04f, 0.0f), false, false, false, 0.0f, false, 0.45f } };
        };
        bot_begin("wrong: " + name + " to (" + std::to_string(wx) + ", " + std::to_string(wy) + ")", { grab, carry, hold, let_go, watch },
                  [this, snapped, glided, stuck, tidy, where, name, wx, wy]() {
            const std::string left = stuck();
            const bool ok = !*snapped && *glided && left.empty();
            bot_wrong_result(ok, where + ": " + name + " carried to (" + std::to_string(wx) + ", " + std::to_string(wy) + "), a legal move that isn't the step's: " +
                                     (*snapped ? "the square took it" : "no square snapped under it") +
                                     (*glided ? ", let go it glided home" : ", it did not glide home") + (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // The tracker loses the hand while it holds something (it leaves the cameras' sight, or goes behind the other hand). For
    // 0.35 s the thing stays held where it was (a blink drops nothing, PC:3399-3406); then it is let go where it is (PC:3407-
    // 3411): in the air, a card glides back to the fan, a piece home, the stack back over the drawer. When the hand comes
    // back, open, nothing is on it.
    auto lost_key = [](const glm::vec3& at, float dur) {
        BotKey k{ at, false, true, false, 0.0f, false, dur };
        k.lost = true;
        return k;
    };
    struct Lost { bool held_mid = false, dropped = false, glided = false; };
    auto try_lose_card = [&](int idx, const std::string& where) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        auto st8 = std::make_shared<Lost>();
        BotStep reach;
        reach.what = "pick " + name;
        reach.make = [pick_keys, id]() { return pick_keys(id); };
        BotStep lift;
        lift.what = "lift it";
        lift.ready = [this]() { return dragging_card_idx_ >= 0; };
        lift.max_wait = 0.6f;
        lift.make = [this]() {
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.3f } };
        };
        BotStep drop_out;
        drop_out.what = "the hand goes out of sight";
        drop_out.ready = [this]() { return dh_[bot_hands_.hand].live && dh_[bot_hands_.hand].lost_t <= 0.0f; };
        drop_out.max_wait = 0.45f;
        drop_out.make = [this, lost_key]() { return std::vector<BotKey>{ lost_key(bot_.tip, 0.2f) }; };
        BotStep blink;
        blink.what = "0.2 s out of sight: still held";
        blink.make = [this, st8, lost_key, still]() {
            st8->held_mid = dragging_card_idx_ >= 0;
            still("lost_card");
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.24f) };
        };
        BotStep gone;
        gone.what = "0.44 s out of sight: let go";
        gone.make = [this, st8, hand_idx, id, lost_key]() {
            const int i = hand_idx(id);
            st8->dropped = dragging_card_idx_ < 0;
            st8->glided = i >= 0 && i < static_cast<int>(hand_vis_.size()) && hand_vis_[static_cast<size_t>(i)].ret_t < 1.0f;
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.3f), { bot_.tip, false, false, false, 0.0f, false, 0.2f },
                                        { bot_.tip + glm::vec3(0.05f, 0.03f, 0.0f), false, false, false, 0.0f, false, 0.25f } };
        };
        bot_begin("wrong: the hand is lost holding " + name, { reach, lift, drop_out, blink, gone }, [this, st8, stuck, tidy, where, name]() {
            const std::string left = stuck();
            const bool ok = st8->held_mid && st8->dropped && st8->glided && left.empty();
            bot_wrong_result(ok, where + ": the hand lost to the tracker while it held " + name + ": " +
                                     (st8->held_mid ? "still held after 0.2 s" : "dropped within 0.2 s") +
                                     (st8->dropped ? ", let go by 0.44 s" : ", still held at 0.44 s") +
                                     (st8->glided ? ", it glided back to the fan" : ", it did not glide back") +
                                     (left.empty() ? "; nothing on the hand when it came back" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };
    auto try_lose_piece = [&](const WarlokCore::FPiece& pc, const std::string& where) {
        const int hnd = ((bot_wrong_.oks + bot_wrong_.leaks) / 2) % 2 == 1 ? fan_hand() : pick_hand();
        bot_use_hand(hnd);
        const int fx = pc.X, fy = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        auto st8 = std::make_shared<Lost>();
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, fx, fy]() {
            const glm::vec3 a = over_square(fx, fy, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.14f } };
        };
        BotStep lift;
        lift.what = "lift it over its own square";
        lift.ready = [this]() { return !dragging_piece_id_.empty(); };
        lift.max_wait = 0.6f;
        lift.make = [this]() {
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.3f } };
        };
        BotStep drop_out;
        drop_out.what = "the hand goes out of sight";
        drop_out.ready = [this]() { return dh_[bot_hands_.hand].live && dh_[bot_hands_.hand].lost_t <= 0.0f; };
        drop_out.max_wait = 0.45f;
        drop_out.make = [this, lost_key]() { return std::vector<BotKey>{ lost_key(bot_.tip, 0.2f) }; };
        BotStep blink;
        blink.what = "0.2 s out of sight: still held";
        blink.make = [this, st8, lost_key, still]() {
            st8->held_mid = !dragging_piece_id_.empty();
            still("lost_piece");
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.24f) };
        };
        BotStep gone;
        gone.what = "0.44 s out of sight: let go";
        gone.make = [this, st8, pid, lost_key]() {
            const auto it = piece_vis_.find(pid);
            st8->dropped = dragging_piece_id_.empty();
            st8->glided = it != piece_vis_.end() && it->second.move_t < 1.0f;
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.3f), { bot_.tip, false, false, false, 0.0f, false, 0.2f },
                                        { bot_.tip + glm::vec3(0.05f, 0.03f, 0.0f), false, false, false, 0.0f, false, 0.25f } };
        };
        bot_begin("wrong: the hand is lost carrying " + name, { grab, lift, drop_out, blink, gone }, [this, st8, stuck, tidy, where, name, hnd]() {
            const std::string left = stuck();
            const bool ok = st8->held_mid && st8->dropped && st8->glided && left.empty();
            bot_wrong_result(ok, where + ": hand " + std::to_string(hnd) + " lost to the tracker while it carried " + name + " over its own square: " +
                                     (st8->held_mid ? "still held after 0.2 s" : "dropped within 0.2 s") +
                                     (st8->dropped ? ", let go by 0.44 s" : ", still held at 0.44 s") +
                                     (st8->glided ? ", it glided home" : ", it did not glide home") +
                                     (left.empty() ? "; nothing on the hand when it came back" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };
    // The stack: the lesson's cards laid in the drawer, the drawer shut, the stack taken, and then the hand is lost.
    auto try_lose_stack = [&](const TArray<FString>& ids, const std::string& where) {
        bot_use_hand(pick_hand());
        auto st8 = std::make_shared<Lost>();
        const int n = ids.Num();
        std::vector<BotStep> steps;
        BotStep open;
        open.what = "tap the drawer's pull";
        open.make = [this]() {
            const glm::vec3 at = drawer_pull_world();
            if (drawer_open_) return std::vector<BotKey>{ { at + glm::vec3(0.0f, 0.12f, 0.0f), false, false, false, 0.0f, false, 0.3f } };
            std::vector<BotKey> k{ { at, false, false, false, 0.0f, false, 0.4f }, { at, false, true, false, 0.0f, false, 0.12f },
                                   { at, false, false, false, 0.0f, false, 0.18f } };
            for (auto& key : k) key.track = [this]() { return drawer_pull_world(); };
            return k;
        };
        steps.push_back(open);
        for (int k = 0; k < n; ++k) {
            const FString id = ids[k];
            BotStep pk;
            pk.what = "pick " + ui::fstr_to_utf8(id);
            pk.ready = [this]() { return drawer_open_ && drawer_slide_ > 0.9f; };
            pk.max_wait = 1.5f;
            pk.make = [this, id, pick_keys]() {
                if (staged_slot(id) >= 0) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };
                return pick_keys(id);
            };
            steps.push_back(pk);
            BotStep bed;
            bed.what = "lay it in a bed";
            bed.ready = [this, id]() { return dragging_card_idx_ >= 0 || staged_slot(id) >= 0; };
            bed.max_wait = 0.6f;
            bed.make = [this, id]() {
                if (staged_slot(id) >= 0) return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.05f } };
                const glm::vec3 b = bed_card_quad(std::min(static_cast<int>(drawer_card_ids_.size()), 4)).center + glm::vec3(0.0f, 0.02f, 0.0f);
                return std::vector<BotKey>{ { b, false, true, false, 0.0f, false, 0.45f }, { b, false, false, false, 0.0f, false, 0.16f } };
            };
            steps.push_back(bed);
        }
        BotStep shut = bot_tap_step([this]() { return drawer_pull_world(); });
        shut.what = "tap the pull to shut it on the cards";
        shut.ready = [this, n]() { return static_cast<int>(drawer_card_ids_.size()) >= n; };
        shut.max_wait = 1.0f;
        steps.push_back(shut);
        BotStep take;
        take.what = "pinch the stack";
        take.ready = [this]() { return fusion_stack_ready_; };
        take.max_wait = 2.0f;
        take.make = [this]() {
            const glm::vec3 s0 = fusion_stack_quad(0, static_cast<int>(drawer_card_ids_.size())).center;
            return std::vector<BotKey>{ { s0, false, false, false, 0.0f, false, 0.4f }, { s0, false, true, false, 0.0f, false, 0.14f } };
        };
        steps.push_back(take);
        BotStep lift;
        lift.what = "lift the stack";
        lift.ready = [this]() { return dragging_bundle_; };
        lift.max_wait = 0.6f;
        lift.make = [this]() {
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.3f } };
        };
        steps.push_back(lift);
        BotStep drop_out;
        drop_out.what = "the hand goes out of sight";
        drop_out.ready = [this]() { return dh_[bot_hands_.hand].live && dh_[bot_hands_.hand].lost_t <= 0.0f; };
        drop_out.max_wait = 0.45f;
        drop_out.make = [this, lost_key]() { return std::vector<BotKey>{ lost_key(bot_.tip, 0.2f) }; };
        steps.push_back(drop_out);
        BotStep blink;
        blink.what = "0.2 s out of sight: still held";
        blink.make = [this, st8, lost_key, still]() {
            st8->held_mid = dragging_bundle_;
            still("lost_stack");
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.24f) };
        };
        steps.push_back(blink);
        BotStep gone;
        gone.what = "0.44 s out of sight: let go";
        gone.make = [this, st8, lost_key]() {
            st8->dropped = !dragging_bundle_;
            st8->glided = false;
            for (const auto& v : hand_vis_) st8->glided = st8->glided || v.ret_t < 1.0f;
            return std::vector<BotKey>{ lost_key(bot_.tip, 0.3f), { bot_.tip, false, false, false, 0.0f, false, 0.2f },
                                        { bot_.tip + glm::vec3(0.05f, 0.03f, 0.0f), false, false, false, 0.0f, false, 0.25f } };
        };
        steps.push_back(gone);
        bot_begin("wrong: the hand is lost holding the stack", steps, [this, st8, acted, hand_n, n, where, tidy]() {
            std::string left;
            if (dragging_bundle_ || dragging_card_idx_ >= 0) left = "something is still held";
            else if (!fusion_stack_ready_ || static_cast<int>(drawer_card_ids_.size()) != n) left = "the stack is not back over the drawer";
            else if (duel_action_count_ != acted || duel_.Players[0].Hand.Num() != hand_n) left = "an action went through";
            const bool ok = st8->held_mid && st8->dropped && st8->glided && left.empty();
            bot_wrong_result(ok, where + ": the hand lost to the tracker while it held the stack of " + std::to_string(n) + ": " +
                                     (st8->held_mid ? "still held after 0.2 s" : "dropped within 0.2 s") +
                                     (st8->dropped ? ", let go by 0.44 s" : ", still held at 0.44 s") +
                                     (st8->glided ? ", its cards glided back over the drawer" : ", its cards did not glide back") +
                                     (left.empty() ? "; the stack waits there, nothing on the hand" : "; " + left));
            if (!ok) { tidy(); dragging_bundle_ = false; }
            return true;
        }, nullptr, 2.0f);
    };

    // A rival's piece under a pinch (PC:2440-2444, 3158-3173): held, it is lifted to look at and floats back, and nothing is
    // played; a quick pinch leaves its card open to read.
    auto try_look = [&](const WarlokCore::FPiece& pc, bool tap, const std::string& where) {
        const int hnd = tap ? fan_hand() : pick_hand();
        bot_use_hand(hnd);
        const int x = pc.X, y = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        auto st8 = std::make_shared<Lost>();
        BotStep grab;
        grab.what = "pinch the rival's piece at (" + std::to_string(x) + ", " + std::to_string(y) + ")";
        grab.make = [this, over_square, x, y]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            std::vector<BotKey> k{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, bot_tracker_ ? 0.04f : 0.12f } };
            if (bot_tracker_) k.insert(k.begin() + 1, BotKey{ a, false, false, false, 0.0f, false, 0.16f });
            return k;
        };
        if (tap) {
            BotStep open;
            open.what = "let go at once";
            open.ready = [this, pid]() { return dragging_piece_id_ == pid && piece_look_; };
            open.max_wait = 0.45f;
            open.make = [this, st8, pid]() {
                st8->held_mid = dragging_piece_id_ == pid && piece_look_;
                return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.3f } };
            };
            bot_begin("wrong: a quick pinch at the rival's piece", { grab, open }, [this, st8, pid, where, hnd, x, y, acted, still]() {
                const bool read = inspect_active_ && inspect_piece_id_ == pid;
                std::string left;
                if (!dragging_piece_id_.empty()) left = "a piece is still held";
                else if (duel_action_count_ != acted) left = "an action went through";
                const bool ok = st8->held_mid && read && left.empty();
                if (read) still("read");
                bot_wrong_result(ok, where + ": a quick pinch by hand " + std::to_string(hnd) + " at the rival's piece at (" + std::to_string(x) + ", " +
                                         std::to_string(y) + ") " + (st8->held_mid ? "took it to look at" : "did not take it") +
                                         (read ? ", let go at once its card is open to read" : ", its card did not open") +
                                         (left.empty() ? "; nothing held, nothing played" : "; " + left));
                return true;
            }, nullptr, 2.0f);
            return;
        }
        BotStep lift;
        lift.what = "lift it 6 cm and hold it";
        lift.ready = [this, pid]() { return dragging_piece_id_ == pid && piece_look_; };
        lift.max_wait = 0.6f;
        lift.make = [this]() {
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.06f, 0.0f);
            return std::vector<BotKey>{ { up, false, true, false, 0.0f, false, 0.4f }, { up, false, true, false, 0.0f, false, 0.2f } };
        };
        BotStep open;
        open.what = "let go";
        open.make = [this, st8, pid, x, y, still]() {
            st8->held_mid = dragging_piece_id_ == pid && piece_look_ && dragging_piece_pos_.y > board_square_world(x, y, 0.0f).y + 0.04f;
            still("look");
            return std::vector<BotKey>{ { bot_.tip, false, true, false, 0.0f, false, 0.12f }, { bot_.tip, false, false, false, 0.0f, false, 0.1f } };
        };
        BotStep after;
        after.what = "it floats back";
        after.ready = [this]() { return dragging_piece_id_.empty(); };
        after.max_wait = 0.5f;
        after.make = [this, st8, pid]() {
            const auto it = piece_vis_.find(pid);
            st8->dropped = dragging_piece_id_.empty();
            st8->glided = it != piece_vis_.end() && it->second.move_t < 1.0f;
            return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.05f, 0.03f, 0.0f), false, false, false, 0.0f, false, 0.3f } };
        };
        bot_begin("wrong: lift the rival's piece", { grab, lift, open, after }, [this, st8, stuck, tidy, where, hnd, x, y]() {
            std::string left = stuck();
            if (left.empty() && inspect_active_) left = "its card opened though it was held, not tapped";
            const bool ok = st8->held_mid && st8->dropped && st8->glided && left.empty();
            bot_wrong_result(ok, where + ": the rival's piece at (" + std::to_string(x) + ", " + std::to_string(y) + ") pinched and held by hand " +
                                     std::to_string(hnd) + (st8->held_mid ? " came up with the hand to look at" : " did not come up with the hand") +
                                     (st8->dropped ? ", let go" : ", still held") + (st8->glided ? " it floated back to its square" : " it did not float back") +
                                     (left.empty() ? "; nothing held, nothing played" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };
    // One of your pieces picked with a quick pinch, then a pinch in empty air: the pick is dropped (PC:2482; HandleBoardHit
    // with nothing hit).
    auto try_deselect = [&](const WarlokCore::FPiece& pc, const std::string& where) {
        const int hnd = pick_hand();
        bot_use_hand(hnd);
        const int x = pc.X, y = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        auto st8 = std::make_shared<Lost>();
        BotStep tap;
        tap.what = "a quick pinch on " + name;
        tap.make = [over_square, x, y]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.12f },
                                        { a, false, false, false, 0.0f, false, 0.2f } };
        };
        BotStep air;
        air.what = "pinch in empty air, 20 cm over the board";
        air.make = [this, st8, pid, over_square]() {
            st8->held_mid = dragging_piece_id_.empty() && selected_piece_id_ == pid;   // put back, it stays picked (PC:2643)
            const glm::vec3 a = over_square(3, 3, 0.20f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.4f }, { a, false, true, false, 0.0f, false, 0.12f },
                                        { a, false, false, false, 0.0f, false, 0.15f } };
        };
        bot_begin("wrong: pick " + name + ", then pinch the air", { tap, air }, [this, st8, stuck, tidy, where, name]() {
            std::string left = stuck();
            if (left.empty() && !selected_piece_id_.empty()) left = "it is still picked";
            const bool ok = st8->held_mid && left.empty();
            bot_wrong_result(ok, where + ": " + name + " picked with a quick pinch " + (st8->held_mid ? "stayed picked on its square" : "did not stay picked") +
                                     (left.empty() ? ", a pinch in empty air dropped the pick; nothing held, nothing played" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // What the rival's AI seldom does for you, each as a player's hands do it, once when the table allows it.
    // A face-down monster of yours picked up and the carrying hand turned over, the palm away and then to you: it flips
    // face-up in the hand (PC:3049-3088). Or, held while the other hand pinches: it turns sideways for defence or back
    // (PC:2325-2337).
    auto try_turn = [&](const WarlokCore::FPiece& pc, bool flip, const std::string& where) {
        const int hnd = flip ? fan_hand() : pick_hand();
        bot_use_hand(hnd);
        const int x = pc.X, y = pc.Y;
        const FString id = pc.Id;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        const bool was_def = pc.Stance == WarlokCore::EStance::Def;
        auto st8 = std::make_shared<Lost>();
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, x, y]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.14f } };
        };
        BotStep turn;
        turn.what = flip ? "turn the carrying hand over" : "the other hand's pinch";
        turn.ready = [this, pid]() { return dragging_piece_id_ == pid; };
        turn.max_wait = 0.6f;
        turn.make = [over_square, x, y, flip]() {
            const glm::vec3 a = over_square(x, y, 0.06f);
            if (flip) return std::vector<BotKey>{ { a, false, true, false, -1.0f, false, 0.3f }, { a, false, true, false, 1.0f, false, 0.3f } };
            return std::vector<BotKey>{ { a, false, true, false, 0.0f, false, 0.3f }, { a, false, true, false, 0.0f, true, 0.15f },
                                        { a, false, true, false, 0.0f, false, 0.12f } };
        };
        BotStep down;
        down.what = "set it back down";
        down.make = [this, st8, id, pid, flip, was_def, over_square, x, y, still]() {
            const auto* p = WarlokCore::FindPiece(duel_, id);
            const bool turned = p && (flip ? !p->bFaceDown : (p->Stance == WarlokCore::EStance::Def) != was_def);
            st8->held_mid = turned && dragging_piece_id_ == pid;   // it turned in the hand, and is still in it
            still(flip ? "flip" : "switch");
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ { a, false, true, false, 0.0f, false, 0.2f }, { a, false, false, false, 0.0f, false, 0.25f } };
        };
        bot_begin(std::string("wrong: ") + (flip ? "turn " : "switch ") + name + " in the hand", { grab, turn, down },
                  [this, st8, id, where, name, hnd, flip, was_def, x, y]() {
            const auto* p = WarlokCore::FindPiece(duel_, id);
            const bool turned = p && (flip ? !p->bFaceDown : (p->Stance == WarlokCore::EStance::Def) != was_def);
            std::string left;
            if (!dragging_piece_id_.empty()) left = "it is still held";
            else if (!p || p->X != x || p->Y != y) left = "it is not on its square";
            const bool ok = st8->held_mid && turned && left.empty();
            bot_wrong_result(ok, where + ": " + name + (flip ? " picked up face-down by hand " : " picked up by hand ") + std::to_string(hnd) +
                                     (flip ? (st8->held_mid ? ", the hand turned over: it flipped face-up in the hand" : ", the hand turned over: it did not flip")
                                           : (st8->held_mid ? ", the other hand pinched: it turned to its other stance in the hand" : ", the other hand pinched: its stance did not change")) +
                                     (left.empty() ? "; set back down on its square, nothing held" : "; " + left));
            if (!ok) { dragging_piece_id_.clear(); selected_piece_id_.clear(); }
            return true;
        }, nullptr, 2.0f);
    };
    // A card let go on one of your own monsters that it fuses with (PLAYS:87): the square is lit for it, the drop is a
    // Summon, and the rules fuse the card into the monster.
    auto try_field_fuse = [&](int idx, const WarlokCore::FPiece& pc, const std::string& where) {
        bot_use_hand(pick_hand());
        const int x = pc.X, y = pc.Y;
        const FString id = hand[idx].Id, mon = pc.Id;
        const std::string name = label(idx), on = ui::fstr_to_utf8(pc.Name.ToUpper());
        auto st8 = std::make_shared<Lost>();
        BotStep reach;
        reach.what = "pick " + name;
        reach.make = [pick_keys, id]() { return pick_keys(id); };
        BotStep carry;
        carry.what = "carry it over " + on;
        carry.ready = [this]() { return dragging_card_idx_ >= 0; };
        carry.max_wait = 0.6f;
        carry.make = [this, x, y]() {
            std::vector<BotKey> k{ { card_hold_over_square(x, y, 0.10f), false, true, false, 0.0f, false, 0.55f } };
            k[0].track = [this, x, y]() { return card_hold_over_square(x, y, 0.10f); };
            return k;
        };
        BotStep face;
        face.what = "face-up, if the square wants it so";
        face.make = [this, x, y]() {
            const glm::vec3 o = card_hold_over_square(x, y, 0.10f);
            if (hovered_bx_ == x && hovered_by_ == y) return std::vector<BotKey>{ { o, false, true, false, 0.0f, false, 0.1f } };
            return std::vector<BotKey>{ { o, false, true, false, -1.0f, false, 0.25f }, { o, false, true, false, 1.0f, false, 0.25f },
                                        { o, false, true, false, 0.0f, false, 0.15f } };
        };
        BotStep drop;
        drop.what = "let it go on " + on;
        drop.make = [this, st8, x, y, still]() {
            st8->held_mid = hovered_bx_ == x && hovered_by_ == y && carry_target_kind(x, y) == 2;   // the monster's square takes it, as a fusion
            still("field_fuse");
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.3f } };
        };
        bot_begin("wrong: fuse " + name + " into " + on, { reach, carry, face, drop }, [this, st8, hand_idx, id, mon, where, name, on, x, y, hand_n, tidy]() {
            const auto* at = WarlokCore::PieceAt(duel_, x, y);
            const bool gone = hand_idx(id) < 0;
            const bool fused = gone && at && at->Owner == 0 && duel_.Players[0].Hand.Num() <= hand_n;
            std::string left;
            if (dragging_card_idx_ >= 0 || dragging_bundle_) left = "the card is still held";
            const bool ok = st8->held_mid && fused && left.empty();
            bot_wrong_result(ok, where + ": " + name + " carried over your " + on + " at (" + std::to_string(x) + ", " + std::to_string(y) + "): " +
                                     (st8->held_mid ? "its square was lit for a fusion" : "its square did not take it") +
                                     (fused ? ", let go it fused into the monster (now " + ui::fstr_to_utf8(at->Name.ToUpper()) + ")" : ", let go it did not fuse") +
                                     (left.empty() ? "; nothing held" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.5f);
    };

    // The turntable (WarlokXRDuelControls.cpp 719-934): a pinch on it, off the squares, takes it; dragged round the centre
    // it follows the hand; let go while the hand still moves it coasts on with the flick; a hand resting on it brakes it to
    // a stop; a halo on the felt lights while it turns and its pockets tick. A fist there takes nothing (DCU:557). It is left
    // turned: the turn is ended on it, and the top of this function checks it is home when the next turn of yours begins.
    auto try_wheel = [&](const std::string& where) {
        const int hnd = fan_hand();   // the hand on the side the wheel is free on (the hourglass and the drawer are on the other)
        bot_use_hand(hnd);
        const float side = side_sign();
        const float r = 0.50f, z = 0.76f;                                   // table metres: out on the wheel's rim, 2 cm over the hub
        const float phi0 = std::atan2(-0.45f, 0.22f * side);                // front, on the fan hand's side
        const float omega = glm::radians(200.0f) * side;                    // the flick, round the centre
        auto at = [this, r](float phi, float zz) { return tm_world({ r * std::cos(phi), r * std::sin(phi), zz }); };
        struct Wheel {
            float t0 = 0.0f, t_rel = 0.0f;
            bool fist_took = false, taken = false, lost_drag = false;
            float yaw_rel = 0.0f, vel_rel = 0.0f, glow = 0.0f;
            int ticks0 = 0, brakes0 = 0;
        };
        auto w = std::make_shared<Wheel>();
        w->ticks0 = wheel_ticks_;
        BotStep fist;
        fist.what = "a fist on the turntable's rim";
        fist.make = [at, phi0, z]() {
            const glm::vec3 p = at(phi0, z);
            return std::vector<BotKey>{ { p, false, false, false, 0.0f, false, 0.5f }, { p, false, false, true, 0.0f, false, 0.16f },
                                        { p, false, false, false, 0.0f, false, 0.16f } };
        };
        BotStep pinch;
        pinch.what = "pinch it there";
        pinch.make = [this, w, at, phi0, z]() {
            w->fist_took = wheel_hand_ >= 0 || std::fabs(turntable_angle_) > 1e-4f;
            const glm::vec3 p = at(phi0, z);
            return std::vector<BotKey>{ { p, false, true, false, 0.0f, false, 0.14f } };
        };
        BotStep drag;
        drag.what = "drag it round the centre, 200 deg/s";
        drag.ready = [this, hnd]() { return wheel_hand_ == hnd; };
        drag.max_wait = 0.6f;
        drag.make = [this, w, at, phi0, z, omega, hnd]() {
            w->taken = wheel_hand_ == hnd;
            w->t0 = elapsed_sec_;
            BotKey k{ at(phi0, z), false, true, false, 0.0f, false, 0.26f };
            k.track = [this, w, at, phi0, z, omega]() { return at(phi0 + omega * (elapsed_sec_ - w->t0), z); };
            return std::vector<BotKey>{ k };
        };
        BotStep let_go;
        let_go.what = "let go while the hand still moves, and lift it off the wheel";
        let_go.make = [this, w, at, phi0, omega, still, hnd]() {
            w->lost_drag = wheel_hand_ != hnd;
            w->yaw_rel = glm::degrees(turntable_angle_);
            w->vel_rel = glm::degrees(turntable_vel_);
            w->glow = wheel_glow_;
            w->t_rel = elapsed_sec_;
            w->brakes0 = wheel_brakes_;
            still("wheel");
            const float phi = phi0 + omega * (elapsed_sec_ - w->t0 + 0.06f);
            return std::vector<BotKey>{ { at(phi, 0.92f), false, false, false, 0.0f, false, 0.14f } };
        };
        BotStep rest;
        rest.what = "set the hand back down on the wheel and hold it still";
        rest.make = [this, at, phi0, omega, w, z]() {
            const float phi = phi0 + omega * (w->t_rel - w->t0 + 0.06f);
            return std::vector<BotKey>{ { at(phi, z), false, false, false, 0.0f, false, 0.14f }, { at(phi, z), false, false, false, 0.0f, false, 0.45f } };
        };
        bot_begin("wrong: flick the turntable", { fist, pinch, drag, let_go, rest }, [this, w, where, hnd, side, acted, hand_n]() {
            if (bot_tracker_ && w->lost_drag && !w->fist_took && std::fabs(w->yaw_rel) < 5.0f && wheel_hand_ < 0) {
                WARLOK_LOG_INFO("PLAYBOT TRACKER turntable drag dropped by a > 0.35 s tracker loss: retrying flick");
                turntable_angle_ = 0.0f;
                turntable_vel_ = 0.0f;
                bot_wrong_.free_wheel = false;
                return true;
            }
            const float yaw = glm::degrees(turntable_angle_), vel = glm::degrees(turntable_vel_);
            const float t = elapsed_sec_ - w->t_rel;
            // left alone it would still be turning: dv/dt = -(70 + 0.9 v) from the speed it was let go at (DCU:913-915)
            const float free_now = (std::fabs(w->vel_rel) + 70.0f / 0.9f) * std::exp(-0.9f * t) - 70.0f / 0.9f;
            const bool followed = w->taken && w->yaw_rel * side > 20.0f && w->yaw_rel * side < 80.0f;
            const bool flicked = std::fabs(w->vel_rel) > 100.0f;
            const bool coasted = (yaw - w->yaw_rel) * side > 3.0f;
            const int brakes = wheel_brakes_ - w->brakes0;
            const bool braked = brakes > 0 && vel == 0.0f && free_now > 20.0f;
            const int ticks = wheel_ticks_ - w->ticks0;
            std::string left;
            if (wheel_hand_ >= 0) left = "the wheel is still held";
            else if (dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty()) left = "something else was picked up";
            else if (duel_action_count_ != acted || duel_.Players[0].Hand.Num() != hand_n) left = "an action went through";
            const bool ok = !w->fist_took && followed && flicked && coasted && braked && w->glow > 0.8f && ticks > 0 && left.empty();
            char b[560];
            std::snprintf(b, sizeof(b),
                          ": the turntable's rim, off the squares: a fist %s; a pinch by hand %d %s, it followed the hand %.0f deg (halo %.2f, %d ticks), "
                          "let go at %.0f deg/s it coasted on %.0f deg, a resting hand %s (braked on %d frames; left alone it would still turn at %.0f deg/s); "
                          "now %.0f deg%s",
                          w->fist_took ? "TOOK IT" : "took nothing", hnd, w->taken ? "took it" : "did NOT take it", w->yaw_rel, w->glow, ticks,
                          w->vel_rel, yaw - w->yaw_rel, braked ? "stopped it" : "did NOT stop it", brakes, std::max(0.0f, free_now), yaw,
                          left.empty() ? ", in no hand, nothing played" : ("; " + left).c_str());
            bot_wrong_result(ok, where + b);
            if (wheel_hand_ >= 0) release_wheel();
            bot_wrong_.wheel_wait = 1;
            bot_wrong_.wheel_turn = duel_.Turn;
            bot_wrong_.wheel_node = run_.Node;
            bot_wrong_.wheel_left_deg = yaw;
            return true;
        }, nullptr, 2.0f);
    };

    // The MENU plaque pinched: the pause menu comes up and the duel's world stands still under it (Unreal: SetPause,
    // WarlokPlayerController.cpp:297): its clock, a toast's time, the hourglass and the fan where they were, while the hand that
    // opened it moves on. The bot's next step presses RESUME.
    auto try_pause = [&](const std::string& where) {
        bot_use_hand(pick_hand());
        struct Held { float world = 0.0f, real = 0.0f, toast = 0.0f, hg = 0.0f; glm::vec3 fan{ 0.0f }; bool opened = false; };
        auto st8 = std::make_shared<Held>();
        BotStep tap = bot_tap_step([this]() { return menu_plaque_world(); });
        tap.what = "pinch the MENU plaque";
        BotStep hold;
        hold.what = "the pause menu is up: move the hand about for 0.8 s";
        hold.ready = [this]() { return pause_open_; };
        hold.max_wait = 0.8f;
        hold.make = [this, st8]() {
            st8->opened = pause_open_;
            st8->world = world_sec_;
            st8->real = elapsed_sec_;
            st8->toast = toast_t_;
            st8->hg = hg_angle_;
            st8->fan = fan_.pivot;
            return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.06f, 0.10f, 0.0f), false, false, false, 0.0f, false, 0.4f },
                                        { bot_.tip + glm::vec3(-0.04f, 0.14f, 0.02f), false, false, false, 0.0f, false, 0.4f } };
        };
        BotStep look;
        look.what = "look at the table";
        look.make = [this, still]() {
            still("paused");
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.1f } };
        };
        bot_begin("wrong: pause at the MENU plaque", { tap, hold, look }, [this, st8, where]() {
            const float real = elapsed_sec_ - st8->real, world = world_sec_ - st8->world;
            const bool still_world = st8->opened && pause_open_ && real > 0.6f && world < 0.02f && std::fabs(toast_t_ - st8->toast) < 0.02f &&
                                     std::fabs(hg_angle_ - st8->hg) < 0.01f && glm::length(fan_.pivot - st8->fan) < 1e-4f;
            char b[260];
            std::snprintf(b, sizeof(b), "%s: the MENU plaque pinched %s; in %.2f s under it the duel's clock moved %.3f s, a toast's time %.3f s, the "
                          "hourglass %.2f deg, the fan %.1f mm", where.c_str(), st8->opened ? "opened the pause menu" : "did not open the pause menu",
                          real, world, std::fabs(toast_t_ - st8->toast), std::fabs(hg_angle_ - st8->hg), glm::length(fan_.pivot - st8->fan) * 1000.0f);
            bot_wrong_result(still_world, b);
            return true;
        }, nullptr, 2.0f);
    };

    // One of your monsters carried onto a square where a rival's trap fires (a set card you step on, or an attack beside a
    // guard trap): the trap's scene plays (GM:1553-1559, 2640-2716): the lunge, the card sprung at 0.4 s, the board catching up
    // at 1.65 s, the end at 2.85 s, and the table is yours again.
    auto try_trap = [&](const WarlokCore::FPiece& pc, int tx, int ty, const std::string& where) {
        bot_use_hand(pick_hand());
        const int fx = pc.X, fy = pc.Y;
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        struct Seen { bool began = false, sprung = false, landed_mid = false; float t0 = 0.0f, world0 = 0.0f; };
        auto st8 = std::make_shared<Seen>();
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, fx, fy]() {
            const glm::vec3 a = over_square(fx, fy, 0.03f);
            return std::vector<BotKey>{ { a, false, false, false, 0.0f, false, 0.45f }, { a, false, true, false, 0.0f, false, 0.14f } };
        };
        BotStep carry;
        carry.what = "carry it onto (" + std::to_string(tx) + ", " + std::to_string(ty) + ") and let go";
        carry.ready = [this]() { return !dragging_piece_id_.empty(); };
        carry.max_wait = 0.6f;
        carry.make = [over_square, tx, ty]() {
            const glm::vec3 o = over_square(tx, ty, 0.05f);
            return std::vector<BotKey>{ { o, false, true, false, 0.0f, false, 0.5f }, { o, false, true, false, 0.0f, false, 0.15f },
                                        { o, false, false, false, 0.0f, false, 0.1f } };
        };
        BotStep watch;
        watch.what = "the trap's scene begins";
        watch.ready = [this]() { return battle_.active && battle_.trap; };
        watch.max_wait = 1.0f;
        watch.make = [this, st8]() {
            st8->began = battle_.active && battle_.trap && battle_.fight;
            st8->world0 = world_sec_ - battle_.t;
            return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.05f, 0.06f, 0.04f), false, false, false, 0.0f, false, 0.6f } };
        };
        BotStep sprung;
        sprung.what = "sprung at 0.4 s";
        sprung.make = [this, st8]() {
            st8->sprung = battle_.trap && battle_.cue >= 1 && !battle_.landed;
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 1.3f } };
        };
        BotStep landed;
        landed.what = "the board has caught up, the scene still on";
        landed.make = [this, st8]() {
            st8->landed_mid = battle_.trap && battle_.landed && battle_.active;
            return std::vector<BotKey>{ { bot_.tip, false, false, false, 0.0f, false, 0.2f } };
        };
        bot_begin("wrong: " + name + " onto the rival's trap at (" + std::to_string(tx) + ", " + std::to_string(ty) + ")", { grab, carry, watch, sprung, landed },
                  [this, st8, where, name, tx, ty]() {
            if (battle_.active) return false;   // until the scene is over
            const float took = world_sec_ - st8->world0;
            std::string left;
            if (!dragging_piece_id_.empty()) left = "a piece is still held";
            const bool ok = st8->began && st8->sprung && st8->landed_mid && took > 2.75f && took < 3.05f && left.empty();
            char b[320];
            std::snprintf(b, sizeof(b), "%s: %s set down on (%d, %d): %s, %s, %s, over %.2f s after it began (Unreal: 2.85)%s", where.c_str(), name.c_str(), tx, ty,
                          st8->began ? "the trap's scene began" : "no trap scene", st8->sprung ? "sprung by 0.6 s" : "not sprung by 0.6 s",
                          st8->landed_mid ? "the board caught up before its end" : "the board did not catch up before its end", took,
                          left.empty() ? "; nothing held" : ("; " + left).c_str());
            bot_wrong_result(ok, b);
            return true;
        }, nullptr, 5.0f);
    };

    // --- Round 3 (W1): what the earlier tries don't do -------------------------------------------------------------------
    auto bkey = [](const glm::vec3& at, bool pinch, bool grasp, float dur, float facing = 0.0f, bool free_pinch = false) {
        return BotKey{ at, false, pinch, grasp, facing, free_pinch, dur };
    };
    // The point a hand's fingertip goes to so that its palm (8 cm behind the fingertip, back toward the shoulder) is at `palm`.
    auto tip_for_palm = [this](int h, const glm::vec3& palm) {
        glm::vec3 r = last_head_right_;
        r.y = 0.0f;
        r = glm::length(r) > 1e-4f ? glm::normalize(r) : glm::vec3(1, 0, 0);
        const glm::vec3 shoulder = bot_.eye + r * (h == xr::kHandRight ? 0.18f : -0.18f) - glm::vec3(0.0f, 0.22f, 0.0f);
        glm::vec3 tip = palm;
        for (int i = 0; i < 3; ++i) tip = palm + glm::normalize(tip - shoulder + glm::vec3(0, 0, 1e-5f)) * 0.08f;
        return tip;
    };

    // Your piece lifted and held: its card opens raised over the board's far edge (Inspect(Piece, true), PC:2655-2668), its tag
    // says what you can do with it (SelectedPieceHint, PC:2750-2792); set back down on its square the card goes (PC:3176).
    auto try_carry_card = [&](const WarlokCore::FPiece& pc, const std::string& where) {
        bot_use_hand(pick_hand());
        const int x = pc.X, y = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(pc.Name.ToUpper());
        struct S { bool shown = false, raised = false, closed = false, stays = false; std::string hint, tag; };
        auto st8 = std::make_shared<S>();
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, x, y, bkey]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ bkey(a, false, false, 0.45f), bkey(a, true, false, 0.14f) };
        };
        BotStep hold;
        hold.what = "lift it 7 cm and hold it";
        hold.ready = [this, pid]() { return dragging_piece_id_ == pid; };
        hold.max_wait = 0.6f;
        hold.make = [this, bkey]() {
            const glm::vec3 up = bot_.tip + glm::vec3(0.0f, 0.07f, 0.0f);
            return std::vector<BotKey>{ bkey(up, true, false, 0.3f), bkey(up, true, false, 0.3f) };
        };
        BotStep put;
        put.what = "set it back down on its square";
        put.make = [this, st8, pid, over_square, x, y, bkey, still]() {
            st8->shown = inspecting(pid) && inspect_a_ > 0.5f;
            st8->raised = inspect_raised_;
            st8->hint = selected_piece_hint();
            still("carried_card");
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ bkey(a, true, false, 0.3f), bkey(a, false, false, 0.12f), bkey(a, false, false, 0.3f) };
        };
        BotStep after;
        after.what = "its card goes; the tag over it";
        after.make = [this, st8, pid, bkey]() {
            st8->closed = !inspect_active_;
            st8->stays = selected_piece_id_ == pid && dragging_piece_id_.empty();
            st8->tag = tag_shown_;
            return std::vector<BotKey>{ bkey(bot_.tip + glm::vec3(0.0f, 0.06f, 0.0f), false, false, 0.25f) };
        };
        bot_begin("lift " + name + ", hold it, set it back", { grab, hold, put, after }, [this, st8, stuck, tidy, where, name]() {
            const std::string left = stuck();
            const bool tagged = st8->hint.empty() ? !st8->tag.empty() : st8->tag.find(st8->hint.substr(0, st8->hint.find('\n'))) != std::string::npos;
            const bool ok = st8->shown && st8->raised && st8->closed && st8->stays && tagged && left.empty();
            std::string h = st8->hint;
            std::replace(h.begin(), h.end(), '\n', '/');
            bot_wrong_result(ok, where + ": " + name + " lifted and held: " + (st8->shown ? "its card open" : "its card NOT open") +
                                     (st8->raised ? ", raised over the board's far edge" : ", not raised") +
                                     (st8->closed ? "; set back down, the card went" : "; set back down, the card stayed open") +
                                     (st8->stays ? ", still picked" : ", not picked") + "; its tag " + (tagged ? "says \"" + h + "\"" : "has no hint") +
                                     (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            selected_piece_id_.clear();
            return true;
        }, nullptr, 2.0f);
    };

    // A rival's card read (a quick pinch), then put away by any pinch: in empty air (PC:2495-2499), or picking up a card
    // (BeginHold, CH:1747). The duel goes on under it: no page, no button.
    auto try_read_close = [&](const WarlokCore::FPiece& rv, bool by_card, const std::string& where) {
        bot_use_hand(pick_hand());
        const int x = rv.X, y = rv.Y;
        const std::string pid = ui::fstr_to_utf8(rv.Id);
        int ci = -1;
        for (int i = 0; i < hand.Num(); ++i) if (staged_slot(hand[i].Id) < 0) { ci = i; break; }
        const FString cid = ci >= 0 ? hand[ci].Id : FString();
        struct S { bool read = false, closed = false, held = false, back = false; };
        auto st8 = std::make_shared<S>();
        BotStep tap;
        tap.what = "a quick pinch at the rival's piece";
        tap.make = [this, over_square, x, y, bkey]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            // quick as the game reads it (under 0.3 s, PC:400, 3164): settle at the piece first so a tracked hand stops coasting before the tap
            std::vector<BotKey> k{ bkey(a, false, false, 0.45f), bkey(a, true, false, bot_tracker_ ? 0.04f : 0.12f), bkey(a, false, false, 0.3f) };
            if (bot_tracker_) k.insert(k.begin() + 1, bkey(a, false, false, 0.16f));
            return k;
        };
        std::vector<BotStep> steps{ tap };
        if (!by_card) {
            BotStep air;
            air.what = "pinch in empty air, 22 cm over the board";
            air.ready = [this, pid]() { return inspecting(pid); };
            air.max_wait = 0.6f;
            air.make = [this, st8, pid, over_square, bkey, still]() {
                st8->read = inspecting(pid);
                still("read_open");
                const glm::vec3 a = over_square(3, 3, 0.22f);
                return std::vector<BotKey>{ bkey(a, false, false, 0.4f), bkey(a, true, false, 0.12f), bkey(a, false, false, 0.25f) };
            };
            steps.push_back(air);
        } else {
            BotStep pick;
            pick.what = "pick a card from the fan";
            pick.ready = [this, pid]() { return inspecting(pid); };
            pick.max_wait = 0.6f;
            pick.make = [this, st8, pid, pick_keys, cid]() {
                st8->read = inspecting(pid);
                return pick_keys(cid);
            };
            steps.push_back(pick);
            BotStep up;
            up.what = "lift it and let go in the air";
            up.make = [this, st8, bkey]() {
                st8->held = dragging_card_idx_ >= 0;
                st8->closed = !inspect_active_;
                const glm::vec3 a = bot_.tip + glm::vec3(0.0f, 0.06f, 0.0f);
                return std::vector<BotKey>{ bkey(a, true, false, 0.25f), bkey(a, false, false, 0.1f), bkey(a, false, false, 0.3f) };
            };
            steps.push_back(up);
        }
        bot_begin(std::string("read the rival's card, then ") + (by_card ? "pick a card" : "pinch the air"), steps,
                  [this, st8, by_card, stuck, tidy, where, x, y]() {
            if (!by_card) st8->closed = !inspect_active_;
            const std::string left = stuck();
            const bool ok = st8->read && st8->closed && (!by_card || st8->held) && left.empty();
            bot_wrong_result(ok, where + ": the rival's card at (" + std::to_string(x) + ", " + std::to_string(y) + ") " +
                                     (st8->read ? "opened with a quick pinch" : "did NOT open") +
                                     (by_card ? (st8->held ? "; a card picked up" : "; no card picked up") : "; a pinch in empty air") +
                                     (st8->closed ? " put it away" : " left it open") + (left.empty() ? "; nothing held, nothing played" : "; " + left));
            if (!ok) { tidy(); inspect_piece(nullptr, false); }
            return true;
        }, nullptr, 2.0f);
    };

    // Your cards set down on the felt pad (UpdateRest, CH:1204-1216): the fan hand held low over the pad for 0.3 s. Raised over
    // the board they stay on the pad; back at the pad the line says how to take them back, and a pinch there does
    // (TakeCardsBack, CH:1218-1234; CH:2504).
    auto try_pad = [&](const std::string& where) {
        const int fh = fan_hand();
        bot_use_hand(fh);
        struct S { bool set = false, stays = false, taken = false; std::string line; };
        auto st8 = std::make_shared<S>();
        auto pad_at = [this](float up_m) { return tm_world({ 0.385f * side_sign(), -0.543f, 0.63f }) + glm::vec3(0.0f, up_m, 0.0f); };
        BotStep lower;
        lower.what = "lower the fan hand onto the felt pad";
        lower.make = [this, fh, pad_at, tip_for_palm, bkey]() {
            const glm::vec3 t = tip_for_palm(fh, pad_at(0.035f));
            return std::vector<BotKey>{ bkey(t, false, false, 0.5f), bkey(t, false, false, 0.55f) };
        };
        BotStep raise;
        raise.what = "reach over the board with it";
        raise.make = [this, st8, over_square, bkey, still]() {
            st8->set = rest_set_;
            still("pad_set");
            const glm::vec3 a = over_square(2, 2, 0.18f);
            return std::vector<BotKey>{ bkey(a, false, false, 0.5f), bkey(a, false, false, 0.35f) };
        };
        BotStep back;
        back.what = "back to the pad";
        back.make = [this, st8, fh, pad_at, tip_for_palm, bkey]() {
            st8->stays = rest_set_ && !fan_in_hand_ && rest_rho(fan_.pivot) < 1.6f;
            const glm::vec3 t = tip_for_palm(fh, pad_at(0.06f));
            return std::vector<BotKey>{ bkey(t, false, false, 0.5f), bkey(t, false, false, 0.35f) };
        };
        BotStep pinch;
        pinch.what = "pinch at the pad";
        pinch.make = [this, st8, pad_at, bkey]() {
            st8->line = fan_pad_line_shown_;
            const glm::vec3 t = pad_at(0.04f);
            return std::vector<BotKey>{ bkey(t, false, false, 0.25f), bkey(t, true, false, 0.14f), bkey(t, false, false, 0.12f) };
        };
        BotStep lift;
        lift.what = "lift the hand";
        lift.make = [this, st8, bkey]() {
            st8->taken = !rest_set_;
            return std::vector<BotKey>{ bkey(bot_.tip + glm::vec3(0.0f, 0.15f, 0.05f), false, false, 0.35f) };
        };
        bot_begin("set the cards down on the felt pad, and take them back", { lower, raise, back, pinch, lift }, [this, st8, stuck, tidy, where]() {
            const std::string left = stuck();
            const bool ok = st8->set && st8->stays && st8->line == "PINCH: TAKE YOUR CARDS BACK" && st8->taken && left.empty();
            bot_wrong_result(ok, where + ": the fan hand held low over the felt pad " + (st8->set ? "set the cards down" : "did NOT set the cards down") +
                                     (st8->stays ? "; raised over the board, they stayed on the pad" : "; raised over the board, they did NOT stay on the pad") +
                                     "; back at the pad the line read \"" + st8->line + "\"" + (st8->taken ? ", a pinch there took them back" : ", a pinch there did NOT take them back") +
                                     (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // A card taken by a fist (PickPressed by GrabPressed, CH:1593; PC:2568): the hover ticks as the hand comes onto it
    // (CH:1552-1556); it settles into the hand in 0.10 s (AttachSec); the hand turned over turns it over in 0.18 s
    // (FlipAnimSec); the other hand's pinch turns it sideways for DEF; over a square the snap ticks (CH:2240-2244); let go
    // in the air it goes back with the return's sound (CH:1879), the fist's opening letting it go (bHoldGrip).
    auto try_held = [&](int idx, int sx, int sy, const std::string& where) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        const int hover0 = fan_hover_ticks_, snap0 = snap_ticks_, ret0 = return_sounds_;
        struct S { bool fist = false, flipped = false, def = false, def_first = false; float settle = -1, flip = -1, deft = -1; bool down0 = false; };
        auto st8 = std::make_shared<S>();
        BotStep reach;
        reach.what = "a fist on " + name;
        reach.make = [this, pick_keys, id]() {
            bot_hands_.fist_palm = true;   // aim the palm directly at the card before closing the fist
            auto k = pick_keys(id);
            if (!k.empty()) { k.back().pinch = false; k.back().grasp = true; }
            return k;
        };
        BotStep up;
        up.what = "hold it up";
        up.ready = [this]() { return dragging_card_idx_ >= 0; };
        up.max_wait = 0.6f;
        up.make = [this, st8, bkey]() {
            st8->fist = card_fist_ && dragging_card_idx_ >= 0;
            st8->down0 = place_face_down_;
            const glm::vec3 a = bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f);
            return std::vector<BotKey>{ bkey(a, false, true, 0.3f) };
        };
        // Face-down as it comes up (a monster off the rails): the other hand's pinch turns it sideways for DEF first, then the
        // hand turned over turns it face-up (and it comes back square). Face-up: turned over first, then sideways.
        auto stance_keys = [this, bkey](bool def_now) {
            const glm::vec3 a = bot_.tip;
            if (def_now) return std::vector<BotKey>{ bkey(a, false, true, 0.1f), bkey(a, false, true, 0.12f, 0.0f, true), bkey(a, false, true, 0.35f) };
            return std::vector<BotKey>{ bkey(a, false, true, 0.2f, -1.0f), bkey(a, false, true, 0.35f, 1.0f) };
        };
        BotStep turn;
        turn.what = "the other hand's pinch, or the hand turned over";
        turn.make = [this, st8, stance_keys]() {
            st8->settle = held_settle_took_;
            st8->def_first = place_face_down_;
            return stance_keys(place_face_down_);
        };
        BotStep side;
        side.what = "the hand turned over, or the other hand's pinch";
        side.make = [this, st8, stance_keys, still]() {
            if (st8->def_first) { st8->def = place_def_; st8->deft = held_def_took_; }
            else { st8->flipped = place_face_down_ != st8->down0; st8->flip = held_flip_took_; }
            still("held_card");
            return stance_keys(!st8->def_first);
        };
        BotStep over;
        over.what = "over (" + std::to_string(sx) + ", " + std::to_string(sy) + ")";
        over.make = [this, st8, sx, sy, bkey]() {
            if (st8->def_first) { st8->flipped = place_face_down_ != st8->down0; st8->flip = held_flip_took_; }
            else { st8->def = place_def_; st8->deft = held_def_took_; }
            const glm::vec3 o = card_hold_over_square(sx, sy, 0.12f);
            return std::vector<BotKey>{ bkey(o, false, true, 0.45f), bkey(o, false, true, 0.2f) };
        };
        BotStep away;
        away.what = "back up over the fan and let go";
        away.make = [this, bkey]() {
            const glm::vec3 a = fan_.pivot + glm::vec3(0.0f, 0.22f, 0.0f) + glm::normalize(bot_.eye - fan_.pivot) * 0.05f;
            return std::vector<BotKey>{ bkey(a, false, true, 0.45f), bkey(a, false, false, 0.1f), bkey(a, false, false, 0.35f) };
        };
        bot_begin("a fist on " + name + ": hold it, turn it, set it sideways, let it go", { reach, up, turn, side, over, away },
                  [this, st8, stuck, tidy, where, name, hover0, snap0, ret0]() {
            const std::string left = stuck();
            const bool hovered = fan_hover_ticks_ > hover0, snapped = snap_ticks_ > snap0, returned = return_sounds_ > ret0;
            const bool settle_ok = st8->settle > 0.05f && st8->settle < 0.2f;
            const bool allow_down = WarlokCore::GAllowFaceDown != 0;
            // In Run v2 (GAllowFaceDown == 0), twisting the wrist or pinching with the other hand must keep a monster face-up ATK.
            const bool flip_ok = allow_down ? (st8->flipped && st8->flip >= 0.17f && st8->flip < 0.3f) : (!st8->flipped && !st8->down0);
            const bool def_ok = allow_down ? (st8->def && st8->deft > 0.1f && st8->deft < 0.3f) : !st8->def;
            const bool ok = st8->fist && hovered && settle_ok && flip_ok && def_ok && snapped && returned && left.empty();
            char b[420];
            if (!allow_down) {
                std::snprintf(b, sizeof(b), "%s: %s %s; hover ticked %s; settled in %.2f s (Unreal 0.10); Run v2 wrist-twist & free-pinch kept it face-up ATK %s; "
                              "over a square the snap ticked %s; let go in the air it went back %s%s",
                              where.c_str(), name.c_str(), st8->fist ? "taken by a fist" : "NOT taken by a fist", hovered ? "yes" : "NO", st8->settle,
                              (flip_ok && def_ok) ? "yes" : "NO (flipped!)",
                              snapped ? "yes" : "NO", returned ? "with the return's sound" : "WITHOUT the return's sound",
                              left.empty() ? "; nothing played" : ("; " + left).c_str());
            } else {
                std::snprintf(b, sizeof(b), "%s: %s %s; the hover ticked %s; settled into the hand in %.2f s (Unreal 0.10); turned over %s in %.2f s (Unreal 0.18); "
                              "%s; over a square the snap ticked %s; let go in the air it went back %s%s",
                              where.c_str(), name.c_str(), st8->fist ? "taken by a fist" : "NOT taken by a fist", hovered ? "yes" : "NO", st8->settle,
                              st8->flipped ? "" : "(NOT)", st8->flip, st8->def ? ("turned sideways for DEF in " + std::to_string(st8->deft).substr(0, 4) + " s (Unreal: at once; eased here)").c_str() : "NOT turned sideways for DEF",
                              snapped ? "yes" : "NO", returned ? "with the return's sound" : "WITHOUT the return's sound", left.empty() ? "; nothing played" : ("; " + left).c_str());
            }
            bot_wrong_result(ok, b);
            if (!ok) tidy();
            return true;
        }, nullptr, 2.0f);
    };

    // The fused stack, start to end (CH:3676-3745, 1593-1615, 1871-1877, 2084-2128): the drawer pulled with a flick carries on
    // open; a card laid in a bed has left the fan, which closes over its gap (B8); pushed shut while held it latches (the hand
    // lets go) and the stack rises; a fist takes the stack (a lone J / Q / A comes up by its kind); held, the squares it can be
    // played on light (B13); brought back over the fan it goes into the hand.
    auto try_stack = [&](int idx, const std::string& where) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        const bool spell = WarlokCore::IsSpellCard(hand[idx]), trap = WarlokCore::IsTrapCard(hand[idx]);
        struct S { bool flicked = false, staged = false, closed_gap = false, latched = false, fist = false, kind_ok = false, back = false, cast_anywhere = false; int lit = -1, n = 0; float vel = 0; };
        auto st8 = std::make_shared<S>();
        auto u_world = [this]() { const float a = glm::radians(-125.0f); return tm_dir({ std::cos(a) * side_sign(), std::sin(a), 0.0f }); };
        auto t0 = std::make_shared<float>(-1.0f);
        auto pull0 = std::make_shared<glm::vec3>(0.0f);
        BotStep take;
        take.what = "pinch the drawer's pull";
        take.make = [this, bkey, pull0, t0]() {
            const glm::vec3 at = drawer_pull_world();
            *pull0 = at;
            *t0 = -1.0f;
            return std::vector<BotKey>{ bkey(at, false, false, 0.4f), bkey(at, true, false, 0.12f) };
        };
        BotStep flick;
        flick.what = "pull it out fast and let go while it moves";
        flick.ready = [this]() { return drawer_hand_ >= 0; };
        flick.max_wait = 0.5f;
        flick.make = [this, bkey, pull0, t0, u_world]() {
            // the hand moves on at 0.6 m/s along the drawer: the let-go comes while it moves
            auto moving = [this, pull0, t0, u_world]() {
                if (*t0 < 0.0f) *t0 = bot_.run_time;
                return *pull0 + u_world() * (0.6f * (bot_.run_time - *t0));
            };
            BotKey a = bkey(*pull0, true, false, 0.15f);
            a.track = moving;
            BotKey b = bkey(*pull0, false, false, 0.12f);
            b.track = moving;
            return std::vector<BotKey>{ a, b, bkey(*pull0 + u_world() * 0.16f + glm::vec3(0.0f, 0.12f, 0.0f), false, false, 0.3f) };
        };
        BotStep pick;
        pick.what = "pick " + name;
        pick.ready = [this]() { return drawer_open_ && drawer_slide_ > 0.92f; };
        pick.max_wait = 1.5f;
        pick.make = [this, st8, pick_keys, id]() {
            st8->flicked = drawer_open_ && drawer_slide_ > 0.92f;
            return pick_keys(id);
        };
        BotStep lay;
        lay.what = "lay it in a bed";
        lay.ready = [this]() { return dragging_card_idx_ >= 0; };
        lay.max_wait = 0.6f;
        lay.make = [this, bkey]() {
            const glm::vec3 b = bed_card_quad(std::min(static_cast<int>(drawer_card_ids_.size()), 4)).center + glm::vec3(0.0f, 0.02f, 0.0f);
            return std::vector<BotKey>{ bkey(b, true, false, 0.45f), bkey(b, false, false, 0.1f), bkey(b + glm::vec3(0.0f, 0.1f, 0.0f), false, false, 0.4f) };
        };
        BotStep push;
        push.what = "take the pull and push it shut, held";
        push.ready = [this, id]() { return staged_slot(id) >= 0; };
        push.max_wait = 0.6f;
        push.make = [this, st8, id, bkey, u_world, still]() {
            st8->staged = staged_slot(id) >= 0;
            // the fan closed over its gap: every card in the fan at its slot among the fan's own
            bool closed = true;
            const auto& h = duel_.Players[0].Hand;
            int nf = 0;
            for (int i = 0; i < h.Num(); ++i) if (staged_slot(h[i].Id) < 0) ++nf;
            const float sc = nf > 5 ? glm::mix(1.0f, 5.4f / static_cast<float>(nf), 0.85f) : 1.0f;
            int fi = 0;
            for (int i = 0; i < h.Num() && i < static_cast<int>(hand_vis_.size()); ++i) {
                if (staged_slot(h[i].Id) >= 0) continue;
                closed = closed && std::fabs(hand_vis_[static_cast<size_t>(i)].fan_u - (fi - (nf - 1) * 0.5f) * sc) < 0.06f;
                ++fi;
            }
            st8->closed_gap = closed;
            still("fan_closed");
            const glm::vec3 at = drawer_pull_world();
            const glm::vec3 in = at - u_world() * 0.42f;
            return std::vector<BotKey>{ bkey(at, false, false, 0.4f), bkey(at, true, false, 0.12f), bkey(in, true, false, 0.7f), bkey(in, true, false, 0.2f) };
        };
        BotStep let;
        let.what = "let go of the pull";
        let.make = [this, st8, bkey]() {
            st8->latched = drawer_hand_ < 0 && !drawer_open_ && drawer_slide_ <= 0.01f && bot_.pinch;
            return std::vector<BotKey>{ bkey(bot_.tip, false, false, 0.1f), bkey(bot_.tip + glm::vec3(0.0f, 0.1f, 0.0f), false, false, 0.3f) };
        };
        BotStep fist;
        fist.what = "a fist on the stack";
        fist.ready = [this]() { return fusion_stack_ready_; };
        fist.max_wait = 1.5f;
        fist.make = [this, bkey]() {
            const glm::vec3 s = fusion_stack_quad(0, static_cast<int>(drawer_card_ids_.size())).center;
            return std::vector<BotKey>{ bkey(s, false, false, 0.45f), bkey(s, false, true, 0.14f) };
        };
        BotStep hold;
        hold.what = "hold it up";
        hold.ready = [this]() { return dragging_bundle_; };
        hold.max_wait = 0.6f;
        hold.make = [this, st8, spell, trap, bkey]() {
            st8->fist = dragging_bundle_ && card_fist_;
            st8->n = static_cast<int>(drawer_card_ids_.size());
            // a lone card comes up by its kind; more (the hovering hand's fill may lay its partner beside it, CH:3322) as a stack
            st8->kind_ok = place_face_down_ == (st8->n == 1 ? WarlokCore::PlayStartsFaceDown(duel_, false, trap, spell, false)
                                                             : WarlokCore::PlayStartsFaceDown(duel_, false, false, false, true));
            return std::vector<BotKey>{ bkey(bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f), false, true, 0.35f), bkey(bot_.tip + glm::vec3(0.0f, 0.08f, 0.0f), false, true, 0.2f) };
        };
        BotStep home;
        home.what = "bring it back over the fan and let go";
        home.make = [this, st8, bkey, still]() {
            int lit = 0;
            for (const int8_t v : held_plan()) lit += v >= 0 ? 1 : 0;
            st8->lit = lit;
            {
                const auto& h = duel_.Players[0].Hand;
                for (const auto& c : h) {
                    if (drawer_card_ids_.size() == 1 && ui::fstr_to_utf8(c.Id) == drawer_card_ids_[0]) {
                        // PlanPlays (WarlokPlays.cpp:133-135): Q/A cast anywhere, and a face-up J with no monster of yours
                        // casts anywhere (no effect) rather than lighting squares.
                        st8->cast_anywhere = !place_face_down_ &&
                            (c.Rank == 12 || c.Rank == 14 || (c.Rank == 11 && WarlokCore::MonstersOf(duel_, 0).Num() == 0));
                    }
                }
            }
            still("stack_lit");
            const glm::vec3 c = fan_.pivot + fan_.u * 0.086f;
            const glm::vec3 a = c - glm::vec3(0.0f, 0.09f * 1024.0f / 734.0f * 0.5f, 0.0f) + glm::normalize(bot_.eye - c) * 0.03f;   // its centre at the fan's middle
            return std::vector<BotKey>{ bkey(a, false, true, 0.55f), bkey(a, false, true, 0.15f), bkey(a, false, false, 0.1f), bkey(a + glm::vec3(0.0f, 0.1f, 0.0f), false, false, 0.35f) };
        };
        bot_begin("the drawer, " + name + " laid in it, the stack by a fist, back to the fan", { take, flick, pick, lay, push, let, fist, hold, home },
                  [this, st8, id, hand_idx, stuck, tidy, where, name, spell, trap]() {
            const int i = hand_idx(id);
            st8->back = drawer_card_ids_.empty() && !fusion_stack_ready_ && !dragging_bundle_ && i >= 0 && staged_slot(id) < 0;
            const std::string left = stuck();
            const bool anywhere = st8->cast_anywhere;   // a lone Q / A face-up goes off wherever it is let go: nothing to light
            const bool lit_ok = anywhere ? st8->lit == 0 : st8->lit > 0;
            const bool ok = st8->flicked && st8->staged && st8->closed_gap && st8->latched && st8->fist && st8->kind_ok && lit_ok && st8->back && left.empty();
            char b[480];
            std::snprintf(b, sizeof(b), "%s: the drawer pulled with a flick %s; %s laid in a bed %s, the fan %s; pushed shut, held, it %s; a fist %s the stack "
                          "(%s, it came up %s); held, %d squares lit%s; brought back over the fan it %s%s",
                          where.c_str(), st8->flicked ? "carried on open" : "did NOT carry on open", name.c_str(), st8->staged ? "lay there" : "was NOT staged",
                          st8->closed_gap ? "closed over its gap" : "did NOT close over its gap", st8->latched ? "latched, the hand let go" : "did NOT latch",
                          st8->fist ? "took" : "did NOT take", st8->n > 1 ? "with its partner laid beside it by the hovering hand" : spell ? "a lone spell" : trap ? "a lone trap" : "a lone number",
                          st8->kind_ok ? (st8->n > 1 ? "as a stack" : "by its kind") : "NOT by its kind",
                          st8->lit, anywhere ? " (a lone Q / A face-up is cast wherever it goes: nothing to light, CH:2096-2098)" : "",
                          st8->back ? "went back into the hand" : "did NOT go back into the hand", left.empty() ? "; nothing played" : ("; " + left).c_str());
            bot_wrong_result(ok, b);
            if (!ok) { tidy(); drawer_card_ids_.clear(); fusion_stack_ready_ = false; dragging_bundle_ = false; }
            if (drawer_open_) drawer_open_ = false;
            return true;
        }, nullptr, 3.0f);
    };

    // The drawer by its side handle (DrawerSidePoint, CH:3616-3623; playtest 18), drawn out: taken there and pushed shut. And a
    // free hand's fist takes the drawer while the other holds a card (CH:1596).
    auto try_drawer_hands = [&](int idx, const std::string& where) {
        bot_use_hand(pick_hand());
        const FString id = hand[idx].Id;
        const std::string name = label(idx);
        struct S { bool side = false, shut = false, free_fist = false, held = false, back = false; };
        auto st8 = std::make_shared<S>();
        BotStep open = bot_tap_step([this]() { return drawer_pull_world(); });
        open.what = "tap the pull";
        BotStep side;
        side.what = "pinch the side handle";
        side.ready = [this]() { return drawer_open_ && drawer_slide_ > 0.9f; };
        side.max_wait = 1.5f;
        side.make = [this, bkey]() {
            const glm::vec3 at = drawer_side_world();
            return std::vector<BotKey>{ bkey(at + glm::vec3(0.0f, 0.06f, 0.0f), false, false, 0.4f), bkey(at, false, false, 0.2f), bkey(at, true, false, 0.12f) };
        };
        BotStep push;
        push.what = "push it shut by the side handle";
        push.ready = [this]() { return drawer_hand_ >= 0; };
        push.max_wait = 0.5f;
        push.make = [this, st8, bkey]() {
            st8->side = drawer_hand_ >= 0 && drawer_took_side_;
            const float a = glm::radians(-125.0f);
            const glm::vec3 u = tm_dir({ std::cos(a) * side_sign(), std::sin(a), 0.0f });
            const glm::vec3 in = bot_.tip - u * 0.27f;
            return std::vector<BotKey>{ bkey(in, true, false, 0.6f), bkey(in, false, false, 0.1f), bkey(in + glm::vec3(0.0f, 0.1f, 0.0f), false, false, 0.3f) };
        };
        BotStep pick;
        pick.what = "pick " + name;
        pick.ready = [this]() { return drawer_slide_ < 0.05f; };
        pick.max_wait = 1.5f;
        pick.make = [this, st8, pick_keys, id]() {
            st8->shut = !drawer_open_ && drawer_slide_ < 0.05f;
            return pick_keys(id);
        };
        BotStep lift;
        lift.what = "hold it up while the other hand's fist takes the drawer's pull";
        lift.ready = [this]() { return dragging_card_idx_ >= 0; };
        lift.max_wait = 0.6f;
        lift.make = [this, bkey]() {
            const glm::vec3 a = fan_.pivot + glm::vec3(0.0f, 0.24f, 0.0f) + glm::normalize(bot_.eye - fan_.pivot) * 0.06f;
            const glm::vec3 pull = drawer_pull_world();
            BotKey k1 = bkey(a, true, false, 0.45f);
            BotKey k2 = bkey(a, true, false, 0.45f);
            k2.free_at = true;
            k2.free_tip = pull;
            BotKey k3 = bkey(a, true, false, 0.2f);
            k3.free_at = true;
            k3.free_tip = pull;
            k3.free_grasp = true;
            return std::vector<BotKey>{ k1, k2, k3 };
        };
        BotStep let;
        let.what = "open the fist, then let the card go in the air";
        let.make = [this, st8, bkey]() {
            st8->free_fist = drawer_hand_ == fan_hand() && dragging_card_idx_ >= 0;
            st8->held = dragging_card_idx_ >= 0;
            BotKey k1 = bkey(bot_.tip, true, false, 0.1f);
            k1.free_at = true;
            k1.free_tip = drawer_pull_world();
            return std::vector<BotKey>{ k1, bkey(bot_.tip, false, false, 0.1f), bkey(bot_.tip + glm::vec3(0.0f, 0.05f, 0.0f), false, false, 0.35f) };
        };
        BotStep shut;
        shut.what = "shut the drawer again";
        shut.make = [this, bkey]() {
            const glm::vec3 at = drawer_pull_world();
            if (!drawer_open_) return std::vector<BotKey>{ bkey(bot_.tip, false, false, 0.05f) };
            std::vector<BotKey> k{ bkey(at, false, false, 0.4f), bkey(at, true, false, 0.12f), bkey(at, false, false, 0.18f) };
            for (auto& kk : k) kk.track = [this]() { return drawer_pull_world(); };
            return k;
        };
        bot_begin("the drawer by its side handle; a free fist at it while a card is held", { open, side, push, pick, lift, let, shut },
                  [this, st8, id, hand_idx, stuck, tidy, where, name]() {
            const int i = hand_idx(id);
            st8->back = dragging_card_idx_ < 0 && i >= 0 && i < static_cast<int>(hand_vis_.size()) && staged_slot(id) < 0;
            const std::string left = stuck();
            const bool ok = st8->side && st8->shut && st8->free_fist && st8->held && st8->back && left.empty();
            bot_wrong_result(ok, where + ": the drawn-out drawer " + (st8->side ? "taken by its side handle" : "NOT taken by its side handle") +
                                     (st8->shut ? " and pushed shut" : ", NOT shut") + "; " + name + (st8->held ? " held" : " NOT held") +
                                     (st8->free_fist ? ", the other hand's fist took the drawer's pull" : ", the other hand's fist did NOT take the drawer") +
                                     (st8->back ? "; let go in the air the card went back to the fan" : "; the card did not go back") + (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            return true;
        }, nullptr, 3.0f);
    };

    // A set card of yours carried off and let go where it can't go: it says why (PC:3178-3196; playtests 10, 16, 18).
    auto try_set_toast = [&](const WarlokCore::FPiece& pc, const std::string& where) {
        bot_use_hand(pick_hand());
        const int x = pc.X, y = pc.Y;
        const std::string pid = ui::fstr_to_utf8(pc.Id);
        const std::string name = ui::fstr_to_utf8(WarlokCore::RoyalCardName(pc.Card).ToUpper());
        auto said = std::make_shared<std::string>();
        BotStep grab;
        grab.what = "take " + name;
        grab.make = [over_square, x, y, bkey]() {
            const glm::vec3 a = over_square(x, y, 0.03f);
            return std::vector<BotKey>{ bkey(a, false, false, 0.45f), bkey(a, true, false, 0.14f) };
        };
        BotStep off;
        off.what = "carry it off the board, toward you, and let go";
        off.ready = [this, pid]() { return dragging_piece_id_ == pid; };
        off.max_wait = 0.6f;
        off.make = [this, x, bkey]() {
            const glm::vec3 r0 = board_square_world(x, 0, 0.0f), r1 = board_square_world(x, 1, 0.0f);
            const glm::vec3 a = r0 - (r1 - r0) * 1.6f + glm::vec3(0.0f, 0.1f, 0.0f);
            return std::vector<BotKey>{ bkey(a, true, false, 0.5f), bkey(a, false, false, 0.12f), bkey(a + glm::vec3(0.0f, 0.04f, 0.0f), false, false, 0.25f) };
        };
        BotStep read;
        read.what = "read the toast";
        read.make = [this, said, bkey]() {
            *said = toast_text_;
            return std::vector<BotKey>{ bkey(bot_.tip, false, false, 0.2f) };
        };
        bot_begin("carry " + name + " off and let go", { grab, off, read }, [this, said, stuck, tidy, where, name, pid]() {
            const std::string left = stuck();
            const auto* p = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(pid));
            const bool ok = said->find(name) != std::string::npos && p && left.empty();
            bot_wrong_result(ok, where + ": the set card " + name + " carried off and let go " + (ok ? "said \"" + *said + "\"" : "said nothing of its own (\"" + *said + "\")") +
                                     (p ? ", back on its square" : ", NOT on the board") + (left.empty() ? "" : "; " + left));
            if (!ok) tidy();
            selected_piece_id_.clear();
            return true;
        }, nullptr, 2.0f);
    };

    // Off the rails, once each: a rival's piece lifted to look at, a rival's card read with a quick pinch, a pick dropped
    // by a pinch in the air, a face-down monster flipped in the hand, a monster's stance switched by the other hand, a card
    // fused into a monster on the board, a card laid in the drawer comes back out the same way, and the turntable flicked
    // (when all that is left of the turn is to end it).
    if (!rails_on()) {
        if (bot_wrong_.key < 0) return false;
        const std::string free_where = "off the rails (turn " + std::to_string(duel_.Turn) + ")";
        if (!bot_wrong_.free_trap && settings_.battle_scenes && !settings_.reduced_motion) {
            for (const auto& pc : duel_.Pieces) {
                if (bot_wrong_.free_trap) break;
                if (pc.Owner != 0 || pc.X < 0 || pc.Kind != WarlokCore::EPieceKind::Monster || !can_select_piece(pc)) continue;
                for (const auto& q : legal_moves_for(pc)) {
                    const auto r = WarlokCore::ApplyAction(duel_, WarlokCore::FAction::MoveTo(pc.Id, q.X, q.Y));
                    bool fires = false;
                    for (const auto& e : r.Events) fires = fires || (e.Kind == WarlokCore::EEventKind::Trap && !e.bTrapFizzled);
                    if (!r.Ok() || !fires) continue;
                    bot_wrong_.free_trap = true;
                    try_trap(pc, q.X, q.Y, free_where);
                    return true;
                }
            }
        }
        // Round 3's, each once, while the table allows it.
        const bool table_quiet = drawer_card_ids_.empty() && !fusion_stack_ready_ && !drawer_open_ && drawer_slide_ < 0.02f && !battle_.active;
        if (!bot_wrong_.free_carry_card && table_quiet) {
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner != 0 || pc.X < 0 || pc.Kind != WarlokCore::EPieceKind::Monster || !can_select_piece(pc)) continue;
                bot_wrong_.free_carry_card = true;
                try_carry_card(pc, free_where);
                return true;
            }
        }
        if ((!bot_wrong_.free_read_air || !bot_wrong_.free_read_pick) && table_quiet) {
            const WarlokCore::FPiece* rival = nullptr;
            for (const auto& pc : duel_.Pieces) if (pc.Owner == 1 && pc.X >= 0 && pc.Kind != WarlokCore::EPieceKind::Leader) rival = &pc;
            if (rival && hand.Num() > 0) {
                const bool by_card = bot_wrong_.free_read_air;
                (by_card ? bot_wrong_.free_read_pick : bot_wrong_.free_read_air) = true;
                try_read_close(*rival, by_card, free_where);
                return true;
            }
        }
        if (!bot_wrong_.free_pad && table_quiet && hand.Num() > 0) {
            bot_wrong_.free_pad = true;
            try_pad(free_where);
            return true;
        }
        if (!bot_wrong_.free_held && table_quiet && hand.Num() > 0 && !duel_.Players[0].bCardPlayed) {   // a square must take it
            int ci = -1, sx = -1, sy = -1;
            for (int i = 0; i < hand.Num() && ci < 0; ++i) if (WarlokCore::IsNumber(hand[i])) ci = i;
            for (const auto& q : WarlokCore::SummonSquares(duel_, 0)) if (!WarlokCore::PieceAt(duel_, q.X, q.Y)) { sx = q.X; sy = q.Y; break; }
            if (ci >= 0 && sx >= 0) {
                bot_wrong_.free_held = true;
                try_held(ci, sx, sy, free_where);
                return true;
            }
        }
        if (!bot_wrong_.free_stack_fist && table_quiet && hand.Num() > 1) {
            int ci = -1;   // a lone J / Q / A shows the stack coming up by its kind; else a number
            for (int i = 0; i < hand.Num() && ci < 0; ++i) if (WarlokCore::IsSpellCard(hand[i])) ci = i;
            for (int i = 0; i < hand.Num() && ci < 0; ++i) if (WarlokCore::IsNumber(hand[i])) ci = i;
            if (ci >= 0) {
                bot_wrong_.free_stack_fist = bot_wrong_.free_stack_back = bot_wrong_.free_drawer_push = true;
                try_stack(ci, free_where);
                return true;
            }
        }
        if (!bot_wrong_.free_drawer_fist && table_quiet && hand.Num() > 0 && !bot_tracker_) {
            bot_wrong_.free_drawer_fist = true;
            try_drawer_hands(0, free_where);
            return true;
        }
        if (!bot_wrong_.free_set_toast && table_quiet) {
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner != 0 || pc.X < 0 || !WarlokCore::IsSetCard(pc) || !can_select_piece(pc) || !pc.bHasCard) continue;
                bot_wrong_.free_set_toast = true;
                try_set_toast(pc, free_where);
                return true;
            }
        }
        if (!bot_wrong_.free_pause && drawer_card_ids_.empty() && !fusion_stack_ready_ && !drawer_open_) {
            bot_wrong_.free_pause = true;
            try_pause(free_where);
            return true;
        }
        if (!bot_wrong_.free_wheel && wheel_hand_ < 0 && turntable_angle_ == 0.0f && drawer_card_ids_.empty() && !fusion_stack_ready_ &&
            bot_next_duel_action().Type == WarlokCore::EActionType::End) {
            bot_wrong_.free_wheel = true;
            try_wheel(free_where);
            return true;
        }
        if (!bot_wrong_.free_flip || !bot_wrong_.free_switch) {
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner != 0 || pc.X < 0 || pc.Kind != WarlokCore::EPieceKind::Monster || !can_select_piece(pc)) continue;
                if (!bot_wrong_.free_flip && pc.bFaceDown && WarlokCore::ApplyAction(duel_, WarlokCore::FAction::Flip(pc.Id)).Ok()) {
                    bot_wrong_.free_flip = true;
                    try_turn(pc, true, free_where);
                    return true;
                }
                if (!bot_wrong_.free_switch && !pc.bFaceDown && WarlokCore::ApplyAction(duel_, WarlokCore::FAction::Toggle(pc.Id)).Ok()) {
                    bot_wrong_.free_switch = true;
                    try_turn(pc, false, free_where);
                    return true;
                }
            }
        }
        if (!bot_wrong_.free_fuse && !duel_.Players[0].bCardPlayed && drawer_card_ids_.empty() && !fusion_stack_ready_) {
            for (int i = 0; i < hand.Num(); ++i) {
                for (const auto& pc : duel_.Pieces) {
                    if (pc.Owner != 0 || pc.X < 0 || pc.Kind != WarlokCore::EPieceKind::Monster) continue;
                    const auto r = WarlokCore::ApplyAction(duel_, WarlokCore::FAction::Summon(hand[i].Id, pc.X, pc.Y, false, WarlokCore::EStance::Atk));
                    bool fused = false, failed = false;
                    for (const auto& e : r.Events) { fused = fused || e.Kind == WarlokCore::EEventKind::Fusion; failed = failed || e.bFusionFailed; }
                    if (!r.Ok() || !fused || failed) continue;
                    bot_wrong_.free_fuse = true;
                    try_field_fuse(i, pc, free_where);
                    return true;
                }
            }
        }
        if (!bot_wrong_.free_look || !bot_wrong_.free_read) {
            const WarlokCore::FPiece* rival = nullptr;
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner == 1 && pc.X >= 0 && (!rival || (rival->Kind != WarlokCore::EPieceKind::Monster && pc.Kind == WarlokCore::EPieceKind::Monster))) rival = &pc;
            }
            if (rival) {
                const bool tap = bot_wrong_.free_look;
                (tap ? bot_wrong_.free_read : bot_wrong_.free_look) = true;
                try_look(*rival, tap, free_where);
                return true;
            }
        }
        if (!bot_wrong_.free_deselect) {
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner != 0 || pc.X < 0 || !can_select_piece(pc)) continue;
                bot_wrong_.free_deselect = true;
                try_deselect(pc, free_where);
                return true;
            }
        }
        if (bot_wrong_.free_unstage || duel_.Players[0].bCardPlayed || !drawer_card_ids_.empty() || fusion_stack_ready_) return false;
        for (int i = 0; i < hand.Num(); ++i) {
            if (!WarlokCore::IsNumber(hand[i])) continue;
            bot_wrong_.free_unstage = true;
            try_unstage(i, "off the rails (turn " + std::to_string(duel_.Turn) + ")", true);
            return true;
        }
        return false;
    }

    const auto st = rail_step();
    if (!st.IsLesson()) return false;
    const int key = st.Turn * 100 + static_cast<int>(st.Lesson);
    if (key != bot_wrong_.key) {
        bot_wrong_.key = key;
        bot_wrong_.stage = 0;
    }
    using L = WarlokCore::ERailLesson;
    const std::string where = "turn " + std::to_string(st.Turn + 1) + ", " + ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(st)));
    const bool drawer_lesson = st.Lesson == L::Burn || st.Lesson == L::Fusion;
    auto not_lesson_card = [&]() {
        for (int i = 0; i < hand.Num(); ++i) if (!st.Cards.Contains(i) && staged_slot(hand[i].Id) < 0) return i;
        return -1;
    };
    while (bot_wrong_.stage < 11) {
        const int stage = bot_wrong_.stage++;
        if (stage == 8) {
            // the tracker loses the hand while it holds the lesson's card (a one-card lesson)
            if (!st.IsCardLesson() || drawer_lesson || st.Cards.Num() == 0) continue;
            try_lose_card(st.Cards[0], where);
            return true;
        }
        if (stage == 9) {
            // ... while it carries the step's piece
            if (!st.IsMoveLesson()) continue;
            const auto* pc = WarlokCore::PieceAt(duel_, st.From.X, st.From.Y);
            if (!pc) continue;
            try_lose_piece(*pc, where);
            return true;
        }
        if (stage == 10) {
            // ... while it holds the drawer lesson's stack
            if (!drawer_lesson || st.Cards.Num() < 2 || fusion_stack_ready_) continue;
            TArray<FString> ids;
            for (const int32 ci : st.Cards) if (ci >= 0 && ci < hand.Num()) ids.Add(hand[ci].Id);
            try_lose_stack(ids, where);
            return true;
        }
        if (stage == 7) {
            // the hourglass turned before the step is done: the turn must not end (the rules' own check at the action, GM:1453-1463)
            if (st.Lesson == L::EndTurn) continue;
            bot_use_hand(((bot_wrong_.oks + bot_wrong_.leaks) / 2) % 2 == 1 ? fan_hand() : pick_hand());
            auto said = std::make_shared<std::string>();
            BotStep tap = bot_tap_step([this]() { return hourglass_world(); });
            tap.what = "tap the hourglass early";
            BotStep after;
            after.what = "read the toast";
            after.make = [this, said, recent_toast]() {
                *said = recent_toast();
                return std::vector<BotKey>{ { bot_.tip + glm::vec3(0.0f, 0.04f, 0.0f), false, false, false, 0.0f, false, 0.3f } };
            };
            bot_begin("wrong: end the turn early (the hourglass)", { tap, after }, [this, said, stuck, tidy, where]() {
                const std::string left = duel_.Current != 0 ? std::string("the turn ended") : stuck();
                const bool ok = left.empty();
                bot_wrong_result(ok, where + ": the hourglass tapped before the step was done " +
                                         (ok ? "did not end the turn, toast \"" + *said + "\"" : "went wrong: " + left));
                if (!ok) tidy();
                return true;
            }, nullptr, 2.0f);
            return true;
        }
        if (stage == 0) {
            // a card the step doesn't want (a burn: a weak card before the strong one)
            const bool weak_first = st.Lesson == L::Burn && st.Cards.Num() > 1 && drawer_card_ids_.empty();
            const int wrong = weak_first ? st.Cards[1] : not_lesson_card();
            if (wrong < 0) continue;
            try_pick(wrong, where, weak_first ? "a weak card before the strong one" : st.IsCardLesson() ? "not the lesson's card" : "the step plays no card");
            return true;
        }
        if (stage == 1) {
            if (st.Lesson != L::Burn) continue;   // a burn: also a card that isn't the lesson's at all
            const int wrong = not_lesson_card();
            if (wrong < 0) continue;
            try_pick(wrong, where, "not one of the lesson's cards");
            return true;
        }
        if (stage == 2) {
            // one of your pieces the step doesn't move (a monster first, else your leader), by a pinch or, every other step, a fist
            const WarlokCore::FPiece* wrong = nullptr;
            for (const auto& pc : duel_.Pieces) {
                if (pc.Owner != 0 || (st.IsMoveLesson() && pc.X == st.From.X && pc.Y == st.From.Y)) continue;
                if (!wrong || (wrong->Kind == WarlokCore::EPieceKind::Leader && pc.Kind == WarlokCore::EPieceKind::Monster)) wrong = &pc;
            }
            if (!wrong) continue;
            try_lift(*wrong, (bot_wrong_.oks + bot_wrong_.leaks) % 2 == 1, where, st.IsMoveLesson() ? "not the step's piece" : "the step moves no piece");
            return true;
        }
        if (stage == 3) {
            // the lesson's card on a square that isn't its play: another square the rules would take it on; a drawer lesson's
            // single card on the lesson's own square
            if (!st.IsCardLesson() || st.Cards.Num() == 0 || !drawer_card_ids_.empty()) continue;
            int wx = st.To.X + (st.To.X < 6 ? 1 : -1), wy = st.To.Y;
            std::string why_wrong = "not the lesson's square";
            if (drawer_lesson) {
                wx = st.To.X;
                wy = st.To.Y;
                why_wrong = "one card of the lesson's stack on its square";
            } else if (st.Lesson == L::Spell) {
                for (const auto& pc : duel_.Pieces) {
                    if (pc.Owner == 0 && pc.Kind == WarlokCore::EPieceKind::Monster && !(pc.X == st.To.X && pc.Y == st.To.Y)) { wx = pc.X; wy = pc.Y; why_wrong = "another monster of yours"; break; }
                }
            } else {
                // Pick the empty summon square farthest from st.To so tracker tremble at release doesn't drift into st.To's 0.75-tile snap halo.
                int best_d2 = -1;
                for (const auto& q : WarlokCore::SummonSquares(duel_, 0)) {
                    if (WarlokCore::PieceAt(duel_, q.X, q.Y) || (q.X == st.To.X && q.Y == st.To.Y)) continue;
                    const int d2 = (q.X - st.To.X) * (q.X - st.To.X) + (q.Y - st.To.Y) * (q.Y - st.To.Y);
                    if (d2 > best_d2) { best_d2 = d2; wx = q.X; wy = q.Y; why_wrong = "a summon square that isn't the lesson's"; }
                }
            }
            try_drop(st.Cards[0], wx, wy, where, why_wrong);
            return true;
        }
        if (stage == 4) {
            // the face-up lesson's card, still face-down as it comes off the fan, on the lesson's own square
            if (st.Lesson != L::Summon || st.Cards.Num() == 0 || !WarlokCore::PlayStartsFaceDown(duel_, true, false, false, false)) continue;
            try_drop(st.Cards[0], st.To.X, st.To.Y, where, "the lesson's square, the card not turned face-up yet");
            return true;
        }
        if (stage == 5) {
            // a drawer lesson's first card laid in a bed and taken back out
            if (!drawer_lesson || st.Cards.Num() == 0 || !drawer_card_ids_.empty() || fusion_stack_ready_) continue;
            try_unstage(st.Cards[0], where, false);
            return true;
        }
        if (stage == 6) {
            // the step's own piece to a square the rules allow that isn't the step's
            if (!st.IsMoveLesson()) continue;
            const auto* pc = WarlokCore::PieceAt(duel_, st.From.X, st.From.Y);
            if (!pc) continue;
            int wx = -1, wy = -1;
            for (const auto& q : WarlokCore::LegalMoves(duel_, *pc)) {
                if (!(q.X == st.To.X && q.Y == st.To.Y) && !WarlokCore::PieceAt(duel_, q.X, q.Y)) { wx = q.X; wy = q.Y; break; }
            }
            if (wx < 0) continue;
            try_piece_drop(*pc, wx, wy, where);
            return true;
        }
    }
    return false;
}

} // namespace warlok::game
