#pragma once

#include "anim/figure_animator.h"
#include "audio/audio_engine.h"
#include "core/motion.h"
#include "game/spatial_query.h"
#include "game/asset_loader.h"
#include "game/telemetry.h"
#include "render/mesh.h"
#include "render/renderer.h"
#include "render/texture.h"
#include "save/save_store.h"
#include "ui/card_face.h"
#include "ui/loc.h"
#include "ui/page_painter.h"
#include "ui/ui_canvas.h"
#include "xr/xr_session.h"

#include "WarlokRulesCore.h"
#include "WarlokRails.h"
#include "WarlokRun.h"
#include "WarlokRunSave.h"

#include <glm/glm.hpp>

#include <cstdlib>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <memory>
#include <unordered_map>
#include <vector>

namespace warlok::game {

// Top-level XR screen/flow modes for Run v2 (the single active ruleset in engine/).
enum class XrScreen {
    Title,          // Shut briefcase on table, glowing START + main menu on lid
    DeckPick,       // Legacy pre-v2 starter picker (kept only for --capture-all ref comparison)
    Draft,          // Run v2 opening 13-round A..K draft (pick 1 of 4, sorted deck row underneath)
    Reward,         // Run v2 post-win free pick (1 of 4 before the cashier)
    DeckView,       // Run v2 whole-deck 4x13 grid by suit & rank (pinch-pullable; 10/page when burning)
    Map,            // 6-table 3-castle floor map inside briefcase + slamming WON stamps + DEAL ME IN / FOLD / LEAVE
    VsSplash,       // 1.9 s XR-scaled VS splash on Near Tablet while briefcase shuts & duel preloads
    Dialogue,       // Boss pre-duel Near Tablet (Celestine's 2 lines)
    Duel,           // Live 7x7 XR Tabletop Duel (face-up monsters, diagonal steps, free spells, Straight+ burst)
    DuelResult,     // Win pot payout celebration (14 sliding chips + winnings banner) OR Defeat reason plate
    Shop,           // Run v2 Cashier: 2 talismans, 2 sealed packs, Reroll, Burn (> 12 cards), YOUR DECK button
    PackReveal,     // Sequential 0.6 s sealed pack card turn-over modal
    Summary,        // 5-page Boss Victory ending (Celestine closing -> Broke House -> Stats -> Credits -> Thank You)
    Defeat,         // "THE HOUSE WINS" defeat summary -> NEW RUN / MAIN MENU
    Settings,       // Full 4-tab Settings: GAME / SOUND / SEAT (Left-Handed & Eye Height) / HELP + QUIT
    Credits,        // Credits & Open-Source Attribution
    TablePlacement, // One-hand flat-palm + fist drag + RESET / CENTER / IN ROOM / KEEP plaques
};

struct AnimatedPieceVisual {
    std::string piece_id;
    std::string rig_id;
    render::MeshId mesh = render::kInvalidMesh;
    render::TextureId albedo = render::kInvalidTexture;
    render::TextureId orm = render::kInvalidTexture;
    anim::FigureAnimator animator;

    // Silky smooth cubic motion state (AGENTS.md: never teleports!)
    glm::vec3 pos{0.0f};
    glm::vec3 start_pos{0.0f};
    glm::vec3 target_pos{0.0f};
    float move_t = 1.0f;
    float move_dur = 0.24f;
    float yaw = 0.0f;
    float target_yaw = 0.0f;
    float lift = 0.0f;         // Hover/select lift (140 ms)
    float flip_angle = 0.0f;   // 0=face-up, PI=face-down
    float scale_cm = 60.0f;
    // Unreal's figure (ChessPiece BuildHCard / WarlokHArt::BuildCardFigure, duel_board.cpp piece_look):
    bool rigged = true;            // SK_Mon_<rig> with its idle loop, else a static SM_Fig_* statue
    float fig_scale = 1.8f;        // FigureBaseScale (warlok.XR.FigureScale 1.8; statues capped at 110 uu wide)
    float fit_scale = 1.0f;        // the rig child's S = H / imported height (statues: 1)
    glm::vec3 fit_off{0.0f};       // the mesh's (-centre.x, -centre.y, -min.z) in Unreal cm
    glm::vec4 tint{1.0f};          // a statue's team tint (Tint = lerp(white, Body x 4, 0.15 | 0.35))
    float arrive_t = 1.0f;         // PlayArrive: the figure grows 0.33 -> 1 over 0.32 s, cubic out
    float battle_scale = 1.0f;     // a battle's sink shrinks the loser to 0.02 (duel_battle.cpp)
    float duck = 0.0f;             // OcclusionDuck (ChessPiece.cpp:1110-1113): 0..1 at 7 a second while it stands in the
    bool duck_want = false;        // way of the square you aim at (PC:2981-3014); it shrinks out of the sight line
    float flash_timer = 0.0f;
    glm::vec3 flash_color{1.0f};
    bool is_dying = false;
    float death_timer = 0.0f;
};

struct FlyingChip {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f};
    float t = 0.0f;
    float dur = 0.45f;
    int denom_idx = 0; // 0=25, 1=10, 2=5, 3=1
};

struct DeathShard {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 color{0.8f, 0.25f, 0.2f};
    float life = 0.0f;
    float max_life = 0.65f;
    float size = 0.012f;
};

struct HandCardVisual {
    std::string card_id;
    float hover = 0.0f;
    float draw_t = 1.0f; // 0..1 smooth slide from deck into hand
    // A card let go where nothing takes it glides back to its place (the fan, a drawer bed, the fused stack) from where it
    // was, 0.26 s cubic out, as Unreal's cards ease to their rest (WarlokXRCardHand.cpp Layout); never a jump.
    WorldQuad ret_from{};
    float ret_t = 1.0f;
    bool ret_down = false;   // the face it showed in the hand
    float rim = 0.0f;        // the lesson's gold rim (CH:3505-3540 UpdateFusionTags): in 160 ms, out 120 ms
    // Its place in the fan, eased (Layout, CH:1324-1350, K 16): cards held or staged have left the fan and the rest close
    // over their gap, and a card coming back opens it again (B8). fan_u: the spread position (slot - (n - 1) / 2) x FanScale;
    // fan_k: the slot (each later card a hair nearer the eye).
    float fan_u = 0.0f, fan_k = 0.0f;
    bool fan_set = false;
};

// One of the duel's two hands as the duel reads it (duel_hands.cpp; Unreal: WarlokXRPlayerController.cpp UpdateHandInput,
// :3270-3487, which runs both hands through one path). A hand that drops out of tracking keeps its place and what it was
// doing for 0.35 s (warlok.XR.HandLostHoldSec, :3399-3406), then lets go of whatever it held (:3407-3411).
struct DuelHand {
    bool live = false;            // tracked, or lost for under 0.35 s and held where it was
    bool ctrl = false;            // a controller, not a bare hand: on a headset it touches as a hand does (PC:538-541)
    bool ray = false;             // the desktop preview's mouse: it plays by its pointer ray (Unreal's warlok.XR.Lasers; no headset)
    glm::vec3 tip{ 0.0f };        // the index fingertip (a controller's tip)
    glm::vec3 pinch{ 0.0f };      // where the thumb and the index meet
    glm::vec3 palm{ 0.0f };
    glm::quat palm_rot{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 aim_o{ 0.0f }, aim_d{ 0.0f, 0.0f, -1.0f };
    bool pinch_down = false, grasp_down = false;
    float pinch_s = 0.0f;         // how closed the pinch is, 0..1 (the filter's pinch_strength; a controller's trigger)
    bool pinch_pressed = false, grasp_pressed = false;   // this frame's edges
    float pinch_lag = 0.0f, grasp_lag = 0.0f;   // on the let-go frame: how long ago it really opened (HandState *_released_lag)
    float lost_t = 99.0f;         // seconds since it was last tracked
};

// The credits, as this build has them (the lid's CREDITS page and a won run's credits page share them): WarlokCredits.cpp's
// sections with the native engine's tools and libraries; Unreal's Fab packs and engine notice don't apply to this build,
// which ships neither. The first kCreditsLeft go in the left column.
struct CreditSection { const char* head; std::vector<std::string> lines; };
const std::vector<CreditSection>& credit_sections();
constexpr int kCreditsLeft = 2;
constexpr const char* kGameVersion = "V0.2.0";
// What does what in XR (WarlokSettings::ControlsHelp, the world-panel layout): the lid's and the pause menu's HELP tabs. A
// line's items are four spaces apart and wrap whole.
const std::vector<std::pair<std::string, std::vector<std::string>>>& controls_help();   // Config/DefaultGame.ini ProjectVersion (WarlokCredits::Version)

struct HandSimReport {
    bool passed = false;
    int tables_won = 0;
    int actions_executed = 0;
    int features_verified = 0;
    int ui_buttons_audited = 0;
    float min_button_cm = 999.0f;
    std::string summary;
};

class WarlokXrGame {
public:
    bool init(render::Renderer* renderer,
              render::TextureManager* tex_mgr,
              render::MeshManager* mesh_mgr,
              audio::AudioEngine* audio,
              xr::IXrSession* xr_session);
    void shutdown();

    void tick_and_render(const xr::XrFrameInput& input);

    // Direct screen jump & automated HandSim verification (used by desktop test suite)
    void jump_to_screen_for_capture(XrScreen scr);
    // Stills (--capture-all): every frame waits for its pages' paints, so a still is the same from run to run and never
    // shows a page a few frames behind. Not for play: the wait is the frame-thread time the page painter takes away.
    void set_page_paints_wait(bool on) { page_paints_wait_ = on; }
    // The title with the case opened on its main menu (START pressed), for a capture.
    void open_title_menu_for_capture();
    void title_confirm_for_capture();        // the main menu with NEW GAME's confirm up (a run kept)
    // A pack bought at the cashier and opened on the lid, its cards turned up; and a deck's cards from the next table.
    void open_pack_for_capture();
    // The duel room part-way closed (0..1), for a capture of the hall-to-room transition.
    void set_room_blend_for_capture(float b) { room_blend_ = b; }
    void open_cards_for_capture();
    void open_card_pulled_for_capture();     // a deck's card pulled off the lid (Unreal's 0011_lid_card_pulled)
    void case_part_for_capture();            // the case's deck lifted in a hand (Unreal's 0013_case_part_lifted)
    void case_tip_for_capture();             // a first-time tip over the open case
    void placer_for_capture();               // the placement step over the map: its words and plaques
    void hover_card_for_capture(int idx);    // the duel with a fan card's details up
    void battle_for_capture();               // the duel with a battle's intro up
    void pause_for_capture();                // the duel with the MENU plaque's pause menu open
    void fight_for_capture();                // the duel mid-fight (your leader's blow on the rival's)
    void late_duel_for_capture(int ai_steps); // the duel some turns in: the rules' AI has played both seats (the benchmark)
    void pause_page_for_capture(int sub, int tab);   // a pause page: 1 SETTINGS (tab), 2 RULES (tab), 3 deck, 4 forfeit
    void drawer_for_capture(bool shut);      // the fusion drawer with your best fusion in its beds, open or shut on it
    void slam_for_capture();                 // a fusion mid-slam
    void badges_for_capture();               // a card picked, its home and rival squares badged
    void teacher_for_capture(int step, float at);   // the first match's lesson with the gold hand `at` s into its loop (step: 0 card, 1 captain, 2 hourglass)
    void lid_motion_for_capture(bool beat);  // the lid typing in (false) or the floor map's beat after a win (true)
    void lid_preview_for_capture();          // the cards page with a card's hover preview up
    // Stills of the duel's smaller signs and marks (duel_details.cpp): 0 the drawer's bed tags and glows, 1 the fan's
    // fusion callout, 2 the terrain-shift preview, 3 a card's details stepping round a sign, 4 a piece ducking out of the
    // sight line, 5 the fingertip beads (idle, near, holding).
    void misc_for_capture(int which);
    std::string capture_hover_id_;           // a still's pointer: the button it rests on
    void dialogue_for_capture(int line);     // the boss's words on the speech plate (BuildDialogueI)
    void run_end_for_capture(int page);      // a won run's ending, page 0..4 (BuildSummaryI)
    HandSimReport run_automated_handsim(uint32_t seed = 42);
    // The play bot (play_bot.cpp): a scripted player through the real frame loop, its hands moving and pinching in time.
    void start_play_bot(uint32_t seed = 42, bool eye_ray = false, bool controller = false);
    bool play_bot_active() const { return bot_.active; }
    bool play_bot_finished() const { return bot_.finished; }
    bool play_bot_passed() const { return bot_.finished && bot_.failed == 0 && bot_.reach_fails == 0 && bot_wrong_.leaks == 0; }
    const std::string& play_bot_report() const { return bot_.report; }
    std::string play_bot_take_shot_name();   // a still is due this frame: its file name, else empty

    XrScreen screen() const { return screen_; }
    const char* screen_name() const;
    const WarlokRun::FRunState& run_state() const { return run_; }
    const WarlokCore::FState& duel_state() const { return duel_; }
    const XrTelemetry& telemetry() const { return telemetry_; }

    void exec_command(const std::string& cmd);

private:
    void tick_and_render_impl(const xr::XrFrameInput& input);

    // The perf probe (perf_probe.cpp, warlok.PerfProbe): on the headset, each part of the frame left out (or each foveation
    // level) for 4 s, the GPU time logged, to measure what each costs. Diagnostics only.
    struct PerfProbe {
        bool active = false;
        int cfg = -1;
        float t = 0.0f;
        double gpu_sum = 0.0, dt_sum = 0.0;
        float gpu_max = 0.0f;
        int n = 0, fov_before = 3;
        std::string where;
        std::vector<std::pair<std::string, float>> results;   // name, mean GPU ms
    } probe_;
    void start_perf_probe(const std::string& where);
    void tick_perf_probe(float dt);
    bool perf_probe_active() const { return probe_.active; }

    // The play bot's hand: keys it moves through (a fingertip or a ray's aim point), each over its own time.
    struct BotKey {
        glm::vec3 tip{ 0.0f };
        bool ray = false;          // point the ray at tip instead of touching it
        bool pinch = false;
        bool grasp = false;
        float facing = 0.0f;       // the palm toward (+1) or away from (-1) the eye
        bool free_pinch = false;   // the left hand's pinch
        float dur = 0.2f;
        std::function<glm::vec3()> track;   // a target that moves (the hourglass on the turntable): re-aimed every frame
        bool lost = false;         // the tracker loses the hand for this key: it is out of sight, with whatever it held
        int button = 0;            // a controller's face button down for this key: 1 = A/X (end the turn), 2 = B/Y (switch)
        // The other hand away from its rest, at free_tip (from its rest over the key, if the key before had it at rest), its
        // fist closed with free_grasp: a free hand's fist at the drawer while this hand holds a card (bot_key_extras).
        bool free_at = false, free_grasp = false;
        glm::vec3 free_tip{ 0.0f };
        bool retry = false;   // "tracker": the bot's repeat of a pinch or fist the game never got; dropped if it comes late
        bool hold_watch = false;   // "tracker": hold the gesture closed a beat longer so a delayed press arrives without dropping it
    };
    // A step makes its keys when it is reached (after ready(), at most max_wait s), so it aims where things are then.
    struct BotStep {
        std::string what;
        std::function<bool()> ready;
        float max_wait = 1.0f;
        std::function<std::vector<BotKey>()> make;
    };
    struct PlayBot {
        bool active = false, finished = false, run_started = false, bought = false, reach_logged = false, screen_shot = false, eye_ray = false, controller = false, quick = false;
        bool placed = false;   // the table has been placed with a flat palm this run
        bool resume = false;   // "resume": CONTINUE the kept run at the title instead of starting a new one
        bool unfocused_logged = false;   // the bot is waiting out a loss of input focus
        uint32_t seed = 42;
        std::string intent, report, shot;
        std::vector<BotStep> steps;
        size_t step_i = 0;
        float step_wait = 0.0f;
        std::vector<BotKey> keys;
        size_t key_i = 0;
        float key_t = 0.0f;
        glm::vec3 tip{ 0.0f, 0.8f, 0.6f }, from{ 0.0f, 0.8f, 0.6f }, eye{ 0.0f, 1.25f, 0.46f };
        bool ray = false, pinch = false, grasp = false, free_pinch = false;
        bool prev_pinch = false, prev_grasp = false, prev_free = false;
        int button = 0, prev_button = 0;   // a controller's face button held this frame (BotKey::button) and last frame
        bool prev_free_grasp = false;      // the other hand's fist last frame (BotKey::free_grasp)
        bool tried_wait = false;           // "wrong": a card picked on the rival's turn (bot_try_wait), once a run
        bool flight_seen = false;          // a played card seen flying to its square (spend_cards), once a run
        int turn_ends = 0;                 // turns the bot has set out to end (a controller's A on every other one)
        // "tracker": a pinch or fist is made once the hand the game shows is there (gate_wait, at most 1.5 s), and made again
        // once if the tracker lost the hand while it was made and the game never got it (key_saw: the game's press seen since
        // the key began; key_lost: the hand out of the tracker's sight meanwhile; step_retries: this step's repeats)
        float gate_wait = 0.0f;
        bool key_saw = false, key_lost = false;
        int closing = 0;   // the key now running closes a pinch (1) or a fist (2) the hand didn't have
        int watch = 0;     // the press watched for, from a closing key's start until its repeat is made or dropped
        int step_retries = 0, gate_waits = 0, retries = 0;
        float facing = 0.0f;
        std::function<bool()> expect;
        std::function<void()> fallback;
        float expect_left = 0.0f, settle = 0.0f, idle = 0.0f, run_time = 0.0f, screen_age = 0.0f, max_reach = 0.0f, intent_t = 0.0f;
        int intents = 0, ok = 0, failed = 0, reach_fails = 0, duel_actions = 0, shot_n = 0, lose_at = -1, duel_turns_played = 0, deck = 0, deck_tries = 0, probe_stage = 0;
        XrScreen last_screen = XrScreen::Title;
        std::vector<std::string> fails;
    } bot_;
    xr::XrFrameInput bot_frame_;
    void bot_drive(xr::XrFrameInput& in);
    void bot_key_extras(xr::XrFrameInput& in);   // a controller's button and the other hand's own place and fist, from the key
    bool bot_try_wait();                         // "wrong": a card picked on the rival's turn waits for yours (B14)
    void bot_plan();
    void bot_begin(const std::string& intent, std::vector<BotStep> steps, std::function<bool()> expect,
                   std::function<void()> fallback, float expect_sec = 4.0f);
    void bot_press(const std::string& id);
    BotStep bot_tap_step(std::function<glm::vec3()> where);
    void bot_play(const WarlokCore::FAction& act);
    WarlokCore::FAction bot_next_duel_action();
    void bot_fail(const std::string& why);
    void bot_finish(const char* how);
    bool bot_button_world(const std::string& id, glm::vec3& out, glm::vec3* normal = nullptr);
    bool bot_shows(const std::string& id);
    std::string bot_sig();
    // The bot's wrong moves ("warlok.PlayBot start wrong"): at each step of the first match's lessons it first tries what a
    // new player would (a card the step doesn't want, the lesson's card on a wrong square, a wrong piece, a staged card taken
    // back out, the hourglass early) and logs whether each was refused where the hand reached with nothing left stuck
    // (PLAYBOT WRONG ok / LEAK), then plays the step. A leak fails the run.
    struct BotWrong {
        bool on = false;
        int key = -1;          // the lesson step being tried (turn x 100 + lesson)
        int stage = 0;         // the next wrong move of that step
        int oks = 0, leaks = 0;
        bool free_unstage = false;   // the un-stage off rails, once after the lessons
        bool free_look = false, free_read = false, free_deselect = false;   // off rails, once each: a rival's piece lifted, its card read, a pick dropped
        bool free_flip = false, free_switch = false, free_fuse = false;     // ... a monster flipped in the hand, its stance switched, a card fused into one
        bool free_wheel = false;     // ... the turntable flicked, braked by a resting hand, and home again at the next turn
        bool free_pause = false;     // ... the pause menu opened at the MENU plaque: the duel's world stands still under it
        bool free_trap = false;      // ... one of your monsters carried onto a rival's set trap: its scene plays (GM:1553)
        // ... the fused stack taken by a fist; carried back over the fan it goes into the hand; the drawer pushed carries on
        // shut; a free hand's fist takes the drawer while a card is held; a card picked on the rival's turn waits for yours
        bool free_stack_fist = false, free_stack_back = false, free_drawer_push = false, free_drawer_fist = false, free_wait = false;
        // ... your piece lifted shows its card raised; a rival's card read, put away by a pinch in the air or by a card picked;
        // the cards set down on the felt pad and taken back; a card by a fist turned over and sideways; a set card let go off
        bool free_carry_card = false, free_read_air = false, free_read_pick = false, free_pad = false, free_held = false, free_set_toast = false;
        int wheel_wait = 0;          // 1: flicked and left turned; the next turn of yours checks it is home
        int wheel_turn = -1, wheel_node = -1;
        float wheel_left_deg = 0.0f; // where the flick left it
    } bot_wrong_;
    bool bot_wrong_move();
    // The bot's two hands: the one that acts (its fingertip at bot_.tip) and the other at rest by the table's edge. Cards
    // answer the pick hand only; pieces, the hourglass and the drawer are taken by either, turn about.
    struct BotHands {
        int hand = xr::kHandRight;   // the hand that acts
        bool lost = false;           // out of the tracker's sight this frame
        bool left = false;           // "left": LEFT-HANDED play, the fan in the right hand
        bool fist_palm = false;      // this intent made a fist: the palm is the point steered, and stays as the fist opens
        bool tracked[2]{ true, true };   // "tracker": last frame's tracked & not-coasting state per hand (for poking after a drop-out)
        glm::vec3 rest[2]{ { -0.2f, 0.77f, 0.24f }, { 0.2f, 0.77f, 0.24f } };
    } bot_hands_;
    void bot_use_hand(int h);
    void bot_front_approach(std::vector<BotKey>& keys, std::function<glm::vec3()> at);   // LEFT-HANDED: onto a fan card from the front
    std::function<glm::vec3()> bot_steer_track(std::function<glm::vec3()> want);         // "tracker": the shown fingertip onto a target
    glm::vec3 card_hold_over_square(int bx, int by, float up) const;   // the pinch point that puts a held card's centre over a square
    void bot_wrong_result(bool ok, const std::string& what);
    // "warlok.PlayBot start tracker" (play_bot_tracker.cpp): the bot's hands as real 26-joint hands through a model of PICO's hand
    // tracker (xr/pico_hand_model.h) and the headset's HandTrackerFilter, instead of written into the HandState directly.
    struct BotTracker;
    std::shared_ptr<BotTracker> bot_tracker_;
    void bot_tracker_mode(const std::string& cmd);    // the command's tracker options; none: off
    void bot_tracker_hands(xr::XrFrameInput& in, float dt);
    void bot_tracker_report();
    float bot_tracker_patience(bool key_pinch, bool key_grasp) const;   // extra seconds for a key that makes or lets go of a pinch / fist

    void load_core_assets();
    void load_settings_and_records();
    void preload_duel_assets();
    // Loads off the frame thread (game/asset_loader.h): what a run, a duel and its pages will show is asked for as soon as it
    // is known, and each of these returns at once. request_run_assets: the run's next duel (its leaders, both opening
    // hands, the top of both decks) from a preview of the deal, or the kept duel of a saved run; request_duel_state_assets:
    // a duel as it stands (hold_start marks what its first frame shows: the VS splash waits for those); top_up_duel_requests:
    // every frame of a duel, what the next draws and a fusion being laid out will need.
    void request_run_assets();
    void request_assets_for_run(const WarlokRun::FRunState& run, const WarlokRun::FRunSave* kept);
    void request_duel_state_assets(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FState& s, bool hold_start, int deck_ahead);
    void ask_card_assets(const WarlokCore::FCard& card, AssetLoader::Pri pri, bool hold);
    void ask_card_figure(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FCard& card, int owner, AssetLoader::Pri pri);
    void ask_piece_assets(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FPiece& p, AssetLoader::Pri pri, bool hold);
    void request_figure(const WarlokRun::FRunState& run, const WarlokCore::FPiece& p, AssetLoader::Pri pri, bool hold);
    void request_fusion_assets(const TArray<WarlokCore::FCard>& cards, int owner, AssetLoader::Pri pri);
    void queue_ask(bool now, bool hold, std::function<void()> fn);
    void drain_asks();
    void request_page_images(const WarlokRun::FRunState& run);
    std::vector<std::string> run_page_images(const WarlokRun::FRunState& run) const;   // run_screens.cpp, with the pages that draw them
    void request_shop_assets(const WarlokRun::FRunState& run);
    void request_after_duel_assets();
    void top_up_duel_requests();
    void top_up_menu_requests();
    void request_deck_page_faces(const TArray<WarlokCore::FCard>& deck, int page, AssetLoader::Pri pri);
    // Start-up: the loader's worker starts before the start-up loads. request_title_assets asks, in the background, for
    // the textures the start-up meshes are drawn with; request_board_assets for what a duel on this map draws (when a
    // run's map comes up: ahead of the queue, and the duel waits for it).
    void start_asset_loader();
    void request_title_assets();
    void request_board_assets(const WarlokCore::FState& s, AssetLoader::Pri pri, bool hold);
    render::MeshId board_tile_mesh_in(const WarlokCore::FState& s, int x, int y, std::string* path) const;
    std::vector<std::string> menu_page_images() const;   // briefcase_screens.cpp, with the pages that draw them
    bool asked_before(const std::string& key, bool hold);
    void persist_run_save();
    void sync_music_for_screen();
    void set_screen(XrScreen next);

    // Duel lifecycle & rules execution
    void start_new_run(WarlokRun::EStarterDeck deck, uint32_t seed = 0);
    void enter_vs_splash_for_node();
    void begin_current_node_duel();
    bool apply_player_action(const WarlokCore::FAction& act);
    void process_duel_events(const TArray<WarlokCore::FEvent>& events);
    void step_ai_turn(float dt);
    void sync_duel_visuals(float dt);
    void finish_duel_check();
    void proceed_after_duel_result();
    void open_card_inspect(const WarlokCore::FCard& card, const std::string& extra_line = {});

    // Input & interaction
    void handle_input(const xr::XrFrameInput& input);
    void handle_ui_button(const std::string& btn_id);
    void handle_duel_input(const xr::XrFrameInput& input);
    void handle_placement_input(const xr::XrFrameInput& input);

    // Retained UI builders (only redraw canvases when dirty!)
    void rebuild_lid_ui();
    void rebuild_tablet_ui();
    void rebuild_placer_ui();
    void rebuild_menu_plaque_ui();
    void rebuild_inspect_ui();

    // 3D Scene submission
    void render_environment(const xr::XrFrameInput& input);
    void render_level_set(const xr::XrFrameInput& input);
    void render_briefcase_and_hub(const xr::XrFrameInput& input);
    void render_duel_tabletop(const xr::XrFrameInput& input);
    void render_hands(const xr::XrFrameInput& input);
    void render_teacher_hand(const xr::XrFrameInput& input);
    void render_world_panels(const xr::XrFrameInput& input);

    // Board coordinate helpers (metric meters; 40 cm board on 77 cm tabletop)
    float side_sign() const { return settings_.left_handed ? -1.0f : 1.0f; }
    glm::vec3 table_origin() const;
    glm::vec3 board_square_world(int bx, int by, float y_offset = 0.0f) const;
    bool world_to_board_square(const glm::vec3& wp, int& out_bx, int& out_by) const;
    WorldQuad lid_screen_quad() const;
    WorldQuad near_tablet_quad() const;
    WorldQuad duel_hud_quad() const;
    WorldQuad placer_bar_quad() const;
    WorldQuad menu_plaque_quad() const;
    WorldQuad inspect_card_quad() const;
    WorldQuad hand_card_quad(int idx, int total, float lift, bool selected) const;
    WorldQuad fan_rest_quad(int idx, int total) const;   // its place in the fan without the hover's lean (Unreal's V.Rest)
    WorldQuad fan_card_quad(int idx, int total, float hover) const;

    render::Renderer* renderer_ = nullptr;
    render::TextureManager* tex_mgr_ = nullptr;
    render::MeshManager* mesh_mgr_ = nullptr;
    audio::AudioEngine* audio_ = nullptr;
    xr::IXrSession* xr_session_ = nullptr;

    ui::FontBank fonts_;
    ui::LocStore loc_;
    ui::CardFaceCache card_faces_;
    AssetLoader loader_;              // loads off the frame thread; pumped once a frame (tick_and_render_impl)
    // Pages are drawn on the painter's thread (ui/page_painter.h): a page built on the frame thread is a list of what was
    // drawn, and only the rectangles where it differs from the page before are painted and uploaded (refresh_canvases).
    ui::PagePainter page_painter_;
    void start_page_painter();
    std::array<ui::UiCanvas*, 9> painted_canvases();   // asked every frame: no allocation
    void finish_page_paints();        // waits for every page's paint (the hand sim's presses act at once)
    bool page_paint_pending();        // a page on show is still on its way from the painter: not there to read yet
    bool page_paints_wait_ = false;   // set_page_paints_wait
    struct PageFaceWait { std::string key; bool* dirty = nullptr; };
    std::vector<PageFaceWait> page_wait_faces_;
    const ui::CpuImage* card_face_for_page(const WarlokCore::FCard& card, bool& dirty_flag);
    bool lid_page_new_ = false;       // the lid's page changed with a retype: blank until the new page is in
    bool vs_was_shown_ = false, pause_was_shown_ = false, result_was_shown_ = false, inspect_was_shown_ = false;
    bool paint_thread_registered_ = false;
    uint64_t duel_req_sig_ = 0;       // top_up_duel_requests: the duel's hands, decks and pieces as last asked for
    std::string fusion_req_sig_;      // ... and the fusion tray
    std::unordered_map<std::string, bool> asked_;   // a card's or a piece's assets were asked for (true: with hold)
    std::vector<int> board_materials_;   // what a duel draws with besides its slabs: the start-up meshes' materials, the duel room's, the runtime ones
    uint64_t duel_terrain_sig_ = 0;   // top_up_duel_requests: the board's terrain as last asked for
    uint64_t rival_peek_sig_ = 0;     // ... and the rival's step its next move was last worked out for
    int hand_on_[2]{ -1, -1 };        // ... and the cards your hand had (held, chosen)
    float rival_peek_ms_max_ = 0.0f;  // the longest that took (logged when the duel ends)
    struct LoadAsk { std::function<void()> run; bool hold = false; };
    std::deque<LoadAsk> asks_now_, asks_later_;   // cards and pieces whose files are still to be looked up (drain_asks)
    size_t asks_held_ = 0;
    float ask_ms_max_ = 0.0f;
    std::string menu_req_sig_;        // top_up_menu_requests: the deck page last asked for
    bool io_thread_registered_ = false;
    bool vs_holding_ = false;         // the VS splash is waiting for the duel's first assets (tick_and_render_impl)
    std::chrono::steady_clock::time_point vs_hold_t0_{};
    save::SaveStore save_store_;
    save::UserSettings settings_;
    XrTelemetry telemetry_;

    // Unreal's materials, the XR_Tabletop level and its sky light (assets_cooked/materials.json, 2026-12-04)
    render::MaterialLibrary mat_lib_;
    struct LevelDraw { render::MeshId mesh; const render::LevelMesh* src; bool hall; };
    std::vector<LevelDraw> level_draws_;
    render::TextureId env_tex_ = render::kInvalidTexture;
    glm::vec4 env_sh9_[9]{};
    uint32_t env_mips_ = 1;
    void load_level_set();

    // The briefcase as Unreal builds it (briefcase_case.cpp; BriefcaseMenu.cpp): parts on the exported sockets, the
    // 1.4 s storyboard (START, hasps, lid, the screen's boot), the lid screen on the glass.
    struct CaseParts {
        render::MeshId base = render::kInvalidMesh, lid = render::kInvalidMesh, glass = render::kInvalidMesh,
                       start = render::kInvalidMesh, hasp_l = render::kInvalidMesh, hasp_r = render::kInvalidMesh,
                       chip[4]{}, deck = render::kInvalidMesh, hero = render::kInvalidMesh, map = render::kInvalidMesh,
                       felt = render::kInvalidMesh, stamp = render::kInvalidMesh, glow = render::kInvalidMesh,
                       cage = render::kInvalidMesh, goods = render::kInvalidMesh, shutter = render::kInvalidMesh;
    } case_;
    bool case_ready_ = false;
    std::vector<int> case_felt_mat_[3];
    std::vector<int> case_goods_override_;
    std::vector<int> case_start_glow_;
    float case_open_t_ = 0.0f;      // seconds along the storyboard: 0 shut .. 1.4 open
    bool case_want_open_ = false;
    float case_shutter_t_ = 0.0f;   // 0 down .. 1 rolled up
    bool title_case_open_ = false;  // the title with the case opened to its main menu (Unreal's lid Menu page)
    int menu_sel_ = 0;              // the main menu's lit item
    void load_case();
    void tick_case(float dt);
    void render_case(const xr::XrFrameInput& input);
    bool case_wants_open() const;
    glm::mat4 case_place() const;
    glm::mat4 case_base_ue() const;
    glm::mat4 case_lid_ue() const;
    glm::mat4 case_to_engine(const glm::mat4& ue) const;
    WorldQuad lid_glass_quad() const;
    // A depth of the lid's layered glass: 0 the glass, 1 the words, 2 what you press, 3 the rival's portrait, each that
    // far in front of the glass (warlok.Briefcase.LidDepth, cm; Unreal's ApplyLidDepth). lid_screen_quad() is depth 2.
    WorldQuad lid_layer_quad(int depth) const;
    float lid_screen_power() const;
    glm::vec3 case_start_world() const;
    WorldQuad case_start_quad() const;   // the START pad as a pressable face, 7 x 5 cm (UBriefcaseStartPad)
    // The duel room Unreal builds once a run begins (EnsureDuelRoom): a smoke dome and a fading marble floor.
    render::MeshId m_duel_dome_ = render::kInvalidMesh;
    float room_blend_ = 0.0f;       // 0 the hall .. 1 the duel room closed (TickDuelRoom's RoomBlend)
    float room_far_r_ = 6.0f;       // the dome's radius when it starts closing: just outside the whole hall (m)
    std::vector<int> duel_dome_mat_, duel_floor_mat_;
    void apply_level_lighting(render::SceneLighting& light) const;
    bool hall_visible() const;

    // The duel board as Unreal builds it (duel_board.cpp; ChessBoard.cpp): each tile mesh's slots with the shared
    // instances ApplyTileLook makes under look 1 (ivory / nebula tops, dark / light tints, polished gold trim).
    std::unordered_map<std::string, std::array<std::vector<int>, 2>> tile_overrides_; // tile mesh -> [light, dark]
    void build_board_materials();
    struct BoardMeshes {
        render::MeshId wheel_base = render::kInvalidMesh, wheel_head = render::kInvalidMesh,
                       surround = render::kInvalidMesh, select_ring = render::kInvalidMesh;
        std::array<std::array<render::MeshId, 4>, WarlokCore::NumTerrainKinds> tile{};     // [kind][_A, _B, _C, base]
        std::array<std::array<std::string, 4>, WarlokCore::NumTerrainKinds> tile_path{};
    } board_;
    // Highlight looks (ShowMoveHighlights): marker planes on M_FX_BoardHighlight, bar frames on M_WarlokGlow.
    // Kinds: 0 normal, 1 attack, 2 warn, 3..6 home terrain Wind / Water / Earth / Fire, 7 rival terrain, 8 fuse,
    // 9 rival turn; frames also 10 your outline, 11 rival outline, 12 ready.
    struct BoardFx {
        int marker[10]{};
        int frame[13]{};
        int cursor = -1;
        int team[2]{ -1, -1 };
    } board_fx_;
    float board_lit_[49]{};          // ApplyLitFade's LitT per square (in 0.16 s, out 0.12 s)
    int board_lit_kind_[49]{};       // the kind a fading square keeps
    // The floating badges over lit squares (ChessBoard.cpp:1076-1128, 548-576): +N over a mover's home terrain, -N over the
    // rival's, FUSE! over a field fusion's host; each its own small plate, painted once per text and colour.
    std::unordered_map<std::string, std::unique_ptr<ui::UiCanvas>> badge_canvas_;
    float badge_hide_[49]{};         // a card held over the square sends its badge away (about 160 ms)
    void render_badges(float t, float dt);
    float board_cursor_a_ = 0.0f;    // CursorA
    int board_cursor_sq_ = -1;
    float board_sel_a_ = 0.0f;       // SelectA
    int board_sel_sq_ = -1;
    float board_last_t_ = -1.0f;
    std::unordered_map<int, std::vector<int>> single_mat_;
    const std::vector<int>* single_mat(int mat);
    glm::mat4 set_place() const;     // Unreal's set space (uu, via ue::to_engine) to the engine's table placement
    glm::mat4 board_ue() const;      // the board actor in Unreal's world: the turntable's yaw about the board centre
    glm::mat4 board_to_world() const;
    render::MeshId board_tile_mesh(int x, int y, std::string* path) const;
    void load_board();
    void render_board();
    int empower_mat_[5]{ -1, -1, -1, -1, -1 };   // by EElement: the empower ring (MI_FX_Highlight_Empower, element colour, Glow 3)
    render::TextureId card_back_w1_ = render::kInvalidTexture;
    void piece_look(const WarlokCore::FPiece& p, AnimatedPieceVisual& v);
    // The files a piece's figure comes from: piece_look's choice, and what request_piece_assets asks for ahead of it.
    struct PieceFigure { std::string rig_id, rig_path, statue; float rig_h = 0.0f, fscale = 1.0f; bool rigged = false; };
    PieceFigure piece_figure(const WarlokCore::FPiece& p, const WarlokRun::FRunState& run) const;
    void render_pieces(const std::string& active_pid);

    // The cards in XR (duel_cards.cpp; WarlokXRCardHand.cpp): a 9 x 12.56 cm card of two faces round a card-stock core,
    // fanned in the left hand while it is up, else on the felt pad.
    struct FanFrame {
        glm::vec3 pivot{ 0.0f }, u{ 0.0f, 1.0f, 0.0f }, r{ 1.0f, 0.0f, 0.0f }, n{ 0.0f, 0.0f, 1.0f };
        float open = 0.0f;
        float spread_deg = 15.0f;
    };
    FanFrame fan_{};
    FanFrame fan_from_{};
    float fan_blend_ = 1.0f;        // 0 -> 1 over a switch between the hand and the pad (layout eases, never jumps)
    bool fan_in_hand_ = false;
    float fan_open_ = 0.0f;
    glm::vec3 fan_grip_{ 0.0f };
    bool fan_grip_init_ = false;
    glm::vec3 fan_eye_{ 0.0f, 1.25f, 0.75f };
    int card_core_mat_ = -1;        // M_WarlokGlow card stock (0.42, 0.36, 0.27)
    struct TableProps {
        render::MeshId card_rest = render::kInvalidMesh, hourglass = render::kInvalidMesh, hg_plate = render::kInvalidMesh,
                       hg_post = render::kInvalidMesh, rack = render::kInvalidMesh, chip[4]{}, menu_base = render::kInvalidMesh,
                       drawer = render::kInvalidMesh, ring = render::kInvalidMesh;
        int gold_mat = -1;          // MI_Tile_Gold (the hourglass pins)
    } props_;
    // Unreal's XR labels (UWarlokXRLabelWidget, WarlokXRCardHand.cpp:292-484): a dark rounded plaque with a brass rim and
    // Poppins SemiBold, real size, turned to the eye (duel_props.cpp).
    struct XrSign {
        ui::UiCanvas canvas;
        bool ready = false;
        std::string text;
        uint32_t color = 0;
        float wcm = 10.0f;        // real width of the whole widget
        int font_px = 40, draw_w = 600, draw_h = 200;
        float plate_alpha = 0.954f;
        int wrap_px = 0;          // its words wrap at this width (0: DrawW - 40 less the plate's padding); Unreal's labels: DrawW - 40
        float alpha = 0.0f;       // its fade (in 150 ms after being hidden)
        uint8_t unseen = 255;     // frames since draw_sign last drew it (1: last frame; 255: long ago)
        glm::vec3 at{ 0.0f };     // where draw_sign last stood it, and its plaque's size in canvas px (paint_sign): what a
        int plate_w = 0, plate_h = 0;   // card's details keep clear of (CH:2815-2899)
    };
    std::vector<XrSign*> signs_;  // every sign init_sign made: pumped each frame (their words are painted off the frame thread)
    XrSign sign_dial_, sign_turn_, sign_chip_num_[2], sign_chip_sub_[2], sign_menu_, sign_toast_, sign_tip_, sign_tag_;
    float hg_angle_ = 0.0f;       // HgAngle: 0 upright on your turn, 180 on the rival's
    float hg_ring_ = 0.0f;        // the hourglass ring's Intensity
    bool hg_hover_ = false, menu_hover_ = false;
    std::string toast_text_;
    float toast_t_ = 0.0f;
    ui::Color toast_col_ = ui::Color::hex(0xF0D890);   // DuelControls::Toast(Text, Color): gold unless the callout has its own
    void init_sign(XrSign& s, float wcm, int font_px, int w, int h, float plate_alpha = 0.954f);
    void paint_sign(XrSign& s, const std::string& text, ui::Color col);
    void draw_sign(XrSign& s, const glm::vec3& at, float alpha);
    glm::vec2 on_wheel(const glm::vec2& home_tm) const;     // a table-metre spot on the turntable, turned with it
    glm::vec3 tm_ue(const glm::vec2& xy, float z) const;     // table metres -> Unreal world uu
    glm::vec3 hourglass_world() const;                       // the hourglass's waist (for hands)
    glm::vec3 menu_plaque_world() const;                     // the MENU plaque's top (for hands)
    std::string turn_sign_text(bool* rival) const;
    void tick_props(float dt);
    void render_props();
    void render_prop_signs();
    // The duel's end in XR (GM:2051-2104, 3667-3764; DC:1198-1277): YOU WIN in display capitals over the board with the
    // reason on the face-off plate and the pot sliding to your seat, then the case after 4.5 s; YOU LOSE for 3 s, then
    // the result on the near tablet.
    XrSign sign_display_, sign_face_;
    float duel_result_age_ = 0.0f;
    void paint_display_sign(XrSign& s, const std::string& text, ui::Color col);
    void render_duel_end();
    // A battle's intro in XR (DC:1085-1168; GM:2382-2394, 2554-2565): both cards 55 table cm out along your gaze, the
    // attacker's on your left, sliding in over 0.3 s, held, then out; "ATK a VS DEF d" under them; the face-off plate.
    WarlokCore::FState prev_duel_;
    struct BattleIntro {
        bool active = false;
        float t = 0.0f;
        WarlokCore::FCard att{}, def{};
        bool def_hidden = false, def_leader = false, att_leader = false;
        std::string line, face;
        glm::vec3 at{ 0.0f }, right{ 1.0f, 0.0f, 0.0f };
        // The fight on the board after the intro (GM:2897-3110, BattleBlows 0): the walk, the blows, the resolve.
        bool fight = false;
        glm::vec3 att_ue{ 0.0f }, def_ue{ 0.0f };   // the squares in board space (they turn with the wheel)
        float frame_from = 0.0f, frame_to = 0.0f;   // the wheel's framing: the attacker on your left (DC:1170-1196)
        std::string att_id, def_id;
        glm::vec3 att_from{ 0.0f }, def_at{ 0.0f };
        bool att_died = false, def_died = false;
        float walk_end = 0.7f, hit1 = 0.0f, hit2 = -1.0f, resolve = 0.0f, land = 0.0f, end = 0.0f;
        int cue = 0;               // the cues fired so far
        float skip_hold = 0.0f;    // a pinch held to skip (0.5 s after the intro)
        // A hit on a leader is a board battle too (GM:1553, 2944): no one falls, a red burst at the resolve, the attacker
        // walks home. A sprung trap is the short scene (GM:2640-2716): no intro, the intruder's lunge, the set card turned up
        // under a violet pillar, the face-off plate, the board catching up 0.9 s after the plate.
        bool direct = false, trap = false;
        float intro = 1.5f;             // seconds of the two cards before the fight (0 for a trap)
        float face_from = 1.55f;        // the face-off plate shows from here on the battle's clock ...
        float face_until = 0.0f;        // ... to here: it outlasts the fight by 0.7 s (ShowFaceOff's Seconds + 0.4, PC:1895)
        bool landed = false;            // the board has caught up (CompleteAction, GM:1604): the pieces are the board's again
        bool finish_pending = false;    // the duel ended in this fight: its end waits for the landing (GM:1617)
        glm::vec3 strike_ue{ 0.0f };    // a trap: where the intruder lunges (the trap's square, or a guard trap's ward)
        int trap_x = -1, trap_y = -1;
        std::string trap_toast;
        std::string kind = "battle";    // for the log
        int shots = -1;                 // the play bot's stills of this scene: -1 undecided, else the ones taken (bits)
        std::string att_face_key, def_face_key;   // a leader's card in the intro (leader_face_spec): drawn once its face is in
        render::TextureId att_tex = render::kInvalidTexture, def_tex = render::kInvalidTexture;   // a fusion's own face (FaceFromPiece)
    } battle_;
    ui::CardFaceCache::FaceSpec leader_face_spec(int owner, int atk, int def) const;
    void begin_battle_fight(const WarlokCore::FEvent& ev, const WarlokCore::FPiece& a, const WarlokCore::FPiece& d);
    bool start_trap_scene(const WarlokCore::FEvent& ev);
    void land_battle();
    glm::vec3 battle_face_at() const;
    void tick_battle(float dt);
    void end_battle();
    void render_battle_fx();
    XrSign sign_battle_;
    void start_battle_intro(const WarlokCore::FEvent& ev);
    void render_battle_intro(float dt);
    // The plates a duel's events raise in XR (duel_plates.cpp; UNREAL_PLAY_SPEC.md 1.6, 2.8, 3.5, 3.6): the arrival plate
    // over a new piece, the fusion's reveal plate, a spell's cast card with its line and reveal plate, the piece tag.
    struct TimedPlate {
        bool active = false;
        float t = 0.0f, hold = 1.7f;
        std::string text, piece_id;
        ui::Color col{};
        float lift_m = 0.0f;
    };
    TimedPlate arrive_, reveal_;
    struct SpellCast {
        bool active = false;
        float t = 0.0f;
        WarlokCore::FCard card{};
        std::string line;
        ui::Color col{};
        glm::vec3 at{ 0.0f };
    } spell_;
    XrSign sign_arrive_, sign_reveal_, sign_spell_;
    void plates_on_event(const WarlokCore::FEvent& ev);
    void render_plates(float dt);
    // Pillars of light (GM:3561-3578): an unlit column on a square narrowing from 0.9 to 0.05 and rising to H over 0.7 s.
    // The fusion's slam (WarlokDuelGameMode.cpp:3580-3627, TickVfx 3629-3661): each fused card stood up over the square
    // (spread 120 uu, 60 toward you, 220 up), sliding into mid-figure in 0.45 s (quad ease-out) as it shrinks; the monster
    // hidden until the last lands, then its flash (0.34 s punch) and a gold pillar.
    struct SlamCard { render::TextureId art = render::kInvalidTexture; glm::vec3 from{ 0.0f }, to{ 0.0f }; float age = 0.0f; };
    std::vector<SlamCard> slam_;
    std::string slam_piece_;
    std::unordered_map<std::string, render::TextureId> slam_art_;   // a card's art, uploaded once
    void spawn_fusion_slam(const WarlokCore::FPiece& result);
    void render_slam(float dt);
    struct Pillar { glm::vec3 ue{ 0.0f }; glm::vec3 col{ 1.0f }; float h = 5.0f; float t = 0.0f; };
    std::vector<Pillar> pillars_;
    void add_pillar(int x, int y, const glm::vec3& col, float h, float delay = 0.0f);
    XrSign sign_target_, sign_hint_, sign_marker_;
    XrSign sign_tray_;               // the drawer's label (CH:2353-2436 UpdateTrayLabel): what its cards make, and what to do
    XrSign sign_bed_[5];             // each bed's number, the fusion order (CH:854-869, 2456-2479): 3 table cm, repainted on a colour change
    float bed_glow_[5]{};            // each bed's slot glow (CH:2436-2455), eased
    bool card_near_tray_ = false;    // NearTray (CH:1899-1915): a single held card, or its hand, within 14 cm of a bed of the drawn-out drawer
    std::string fan_callout_;        // the fusion callout over the fan (CH:2569-2599), worked out when the table changes
    uint32_t fan_callout_col_ = 0;
    uint64_t fan_callout_key_ = ~0ull;
    float fan_callout_a_ = 0.0f;
    // WARLOK_DRAW_SHUT_DRAWER: the shut drawers drawn anyway, as before (=1), or in flat unlit magenta (=magenta) so a still shows
    // any pixel of them that reaches the screen (duel_props.cpp).
    int skip_shut_drawer_off_ = std::getenv("WARLOK_DRAW_SHUT_DRAWER") == nullptr ? 0
                                : std::string(std::getenv("WARLOK_DRAW_SHUT_DRAWER")) == "magenta" ? 2
                                : std::string(std::getenv("WARLOK_DRAW_SHUT_DRAWER")) == "magenta_mine" ? 3
                                : std::string(std::getenv("WARLOK_DRAW_SHUT_DRAWER")) == "magenta_rival" ? 4 : 1;
    std::string fan_pad_line_shown_;   // the felt pad's line over the fan (CH:2499-2505), kept while it fades out
    float terrain_prev_a_ = 0.0f;    // the terrain-shift preview's frames (CH:2273-2288, ChessBoard.cpp:850-885), eased
    int terrain_prev_kind_ = -1;     // the frame colour of the terrain it would make
    std::vector<int> terrain_prev_sq_;
    float bead_state_[2]{};          // each fingertip bead: 0 ivory, 1 gold (near), 2 bright (holding) (WarlokXRPawn.cpp:572-587), eased
    void update_occlusion_duck();
    void render_move_marker();
    float teacher_t_ = 0.0f;         // the gold hand's clock: its 3.9 s loop and its pulses (TE:275-629)
    float teacher_aside_ = 0.0f;     // it steps aside for 6 s when your hand comes near its start or you hold something
    float teacher_hand_a_ = 0.0f;    // ... fading out over 120 ms and back in over 220 (TE:46-51 Fade, HandA)
    int teacher_gold_mat_ = -1;      // M_WarlokGlow in the teacher's gold (1, 0.66, 0.16): its card, disc, dots and halo (TE:114-119)
    int teacher_capture_frames_ = 0; // teacher_for_capture: frames the demonstration ignores the desk preview's hands for
    int teacher_shown_key_ = -1;     // the demonstration last logged (TE:352-360 Shown)
    bool teacher_duel(float dt, glm::vec3& pinch_at, glm::vec3& toward, float& pinch, float& alpha, float& roll);
    float ready_a_ = 0.0f;   // the ready marks' fade (in 160 ms, out 120 ms)
    // The near tablet (XT:96-101, 699-721): 42 cm wide, opened 38 cm ahead (level) and 20 cm below the eye, facing it, and
    // left there. The VS splash is Unreal's run widget page on it (RunWidgetI.cpp BuildVsI), 1920 x 1080 (run_screens.cpp).
    glm::vec3 tablet_at_{ 0.0f, 1.05f, 0.37f };
    glm::vec3 tablet_normal_{ 0.0f, 0.0f, 1.0f };
    glm::vec3 tablet_up_{ 0.0f, 1.0f, 0.0f };   // its own up: a carried tablet keeps the tilt and roll it is left with
    bool tablet_placed_ = false;                // false: something asked for it at the eye again (RequestTabletReplace)
    // Shown, placed and carried as Unreal's (WarlokXRTable.cpp UpdateTablet, TryGrabTablet, ReleaseTablet; tablet_carry.cpp):
    // it is placed when it goes from hidden to shown, again on a request while shown and not held, and a fist at its gold
    // bar carries it; where it is let go is where it opens for the rest of the session.
    bool tablet_shown_ = false;                 // a tablet page was on show last frame
    int tablet_hand_ = -1;                      // the hand whose fist carries it by the bar, or -1
    int tablet_grab_age_ = 0;                   // frames since that fist took it
    glm::mat4 tablet_in_grip_{ 1.0f };          // its pose in that hand's grip frame (TabletInGrip)
    bool tablet_user_ = false;                  // the player carried it somewhere: it stays there (GTabletUser)
    glm::vec3 tablet_user_at_{ 0.0f }, tablet_user_normal_{ 0.0f, 0.0f, 1.0f }, tablet_user_up_{ 0.0f, 1.0f, 0.0f };   // ... in the world: the table stands still in it
    float tablet_glide_t_ = 1.0f;               // a re-place while it is on show glides there (0.26 s), 1: arrived
    glm::vec3 tablet_from_at_{ 0.0f }, tablet_from_normal_{ 0.0f, 0.0f, 1.0f }, tablet_from_up_{ 0.0f, 1.0f, 0.0f };
    glm::vec3 tablet_to_at_{ 0.0f }, tablet_to_normal_{ 0.0f, 0.0f, 1.0f }, tablet_to_up_{ 0.0f, 1.0f, 0.0f };
    bool tablet_shown() const;                  // one of the tablet's pages is up (IsTabletShown)
    bool tablet_held() const { return tablet_hand_ >= 0; }   // IsTabletHeld: it takes no pokes meanwhile
    void update_tablet_place(float dt);         // the tick: hidden to shown, a re-place asked for, the glide
    void update_tablet_carry(const xr::XrFrameInput& input);   // a fist at the bar takes it, carries it, leaves it
    void tablet_reset();                        // warlok.XR.TabletReset: back to its own spot at the eye
    bool bot_plan_tablet();                     // the play bot carries it once, and brings the headset back once (tablet_carry.cpp)
    int bot_tablet_stage_ = 0;
    glm::vec3 bot_tablet_was_{ 0.0f };
    // What a hand is at or holds outside the duel's own hands (a lid card pulled, a part of the case lifted): 1 near,
    // 2 holding. Noted each frame by whoever knows (hand_note); the fingertip bead reads it (CaseHands->IsNear / IsHolding,
    // WarlokXRPlayerController.cpp:2219-2233) and a hand that holds something does not also take the tablet's bar.
    int hand_note_[2]{}, hand_note_prev_[2]{};
    void hand_note(int hand, int state) { if (hand >= 0 && hand < 2) hand_note_[hand] = std::max(hand_note_[hand], state); }
    // The headset back on a head, stood in for on the desktop (warlok.XR.HeadsetBack): the same window the headset's session
    // runs (xr/seat.h HeadSettle) and then the same seated_now.
    xr::HeadSettle resume_sim_;

    // The case in your hands (case_hands.cpp; Unreal's AWarlokXRCaseHands, Source/WarlokChessXR/WarlokXRCaseHands.cpp, and
    // ABriefcaseMenu's liftable parts, Source/WarlokChess/BriefcaseMenu.cpp:255-342). A pinch at a lid card pulls it off
    // the glass at reading size and it flies back when let go (its slot dimmed to 0.15 meanwhile); a pinch within 5 cm or
    // a fist within 8 cm of the deck, the leader, a chip stack or the floor map lifts it, and it eases home when let go.
    enum CasePart { kPartNone = 0, kPartDeck, kPartLeader, kPartChips25, kPartChips10, kPartChips5, kPartChips1, kPartMap, kPartCount };
    struct RigidPose { glm::vec3 pos{ 0.0f }; glm::quat rot{ 1.0f, 0.0f, 0.0f, 0.0f }; };
    struct CasePartState { bool lifted = false; float back_t = 0.0f; RigidPose cur, from; };
    CasePartState case_parts_[kPartCount];
    struct CasePartHold { int part = kPartNone; bool grab = false; RigidPose offset; };   // FHold: the part in the hand's frame
    CasePartHold part_hold_[2];
    int part_last_held_ = -1;
    struct LidPull {
        bool out = false;            // a card is off the glass: held, or flying back to its slot
        int hand = -1;               // the hand holding it; -1 once let go (it flies back)
        bool ending = false;         // back in its slot: drawn until the lid's page with the slot lit again is in
        std::string id;              // its spot on the page (lid_card_spots_)
        WarlokCore::FCard card{};
        glm::vec3 pos{ 0.0f };
        glm::quat rot{ 1.0f, 0.0f, 0.0f, 0.0f };
        float wcm = 4.0f;            // its width, cm
        float detail_a = 0.0f;       // its details beside it (in 160 ms, out 120 ms)
        int pulls = 0, returns = 0;  // counted for the play bot
    } lid_pull_;
    XrSign sign_part_;               // the label over a lifted part (AWarlokXRCaseHands::TickLabel)
    float part_label_a_ = 0.0f;
    int part_lifts_ = 0, part_homes_ = 0;   // counted for the play bot
    bool case_hands_active() const;
    bool case_holding(int hand) const { return lid_pull_.out && lid_pull_.hand == hand ? true : (hand >= 0 && hand < 2 && part_hold_[hand].part != kPartNone); }
    void update_case_hands(const xr::XrFrameInput& input);
    void tick_case_hands(float dt);
    void case_hands_let_go_all();
    void render_case_hands();
    glm::mat4 case_part_home_ue(int part) const;
    glm::mat4 case_part_world(int part, const glm::mat4& home_engine) const;   // where render_case draws a part (home, or in a hand)
    bool case_part_box(int part, glm::vec3& mn, glm::vec3& mx) const;           // its world bounds, as Unreal's Bounds
    int case_part_near(const glm::vec3& p, float radius_m) const;              // PartNear
    std::string case_part_label(int part) const;                                // PartLabel (briefcase_screens.cpp)
    bool lid_pull_slot(glm::vec3& at, glm::quat& rot, float& wcm) const;         // SlotPose
    int lid_card_at(const glm::vec3& tip, bool* on_target) const;               // CardAt: the spot under a fingertip at the glass
    // The lid's ticker notice (ULidScreenWidget::Notice, LidScreenWidget.cpp:3202-3210): amber, standing still, in place of the
    // footer's line until the page is next built; on the main menu, centred at its foot. A page with no ticker shows none.
    std::string lid_notice_;
    void lid_notice(const std::string& text);
    // DEAL ME IN (RunWidgetCase.cpp:450-491): the case shuts and the duel deals 1.7 s later; every lid and START press is
    // dropped meanwhile. -1: not dealing.
    float case_deal_t_ = -1.0f;
    void tick_case_deal(float dt);
    // First-time tips on the case (WarlokTips' Run, Chips and Cashier; RunWidgetCase.cpp:550-566 CaseTip, PC ShowLidTip):
    // a sign of its own fixed 6.5 cm over the lid's top edge, "TIP · <TITLE>" over its words in GoldHi, for 10 s; it counts
    // as seen once it shows (settings_.tips_seen). -1: none up.
    int lid_tip_ = -1;
    float lid_tip_t_ = 0.0f, lid_tip_a_ = 0.0f;
    bool draft_tip_active_ = false;
    void case_tip();
    void tick_case_tip(float dt);
    // The duel's first-time tips (duel_tips.cpp; TickTips, WarlokPlayerController.cpp:2397-2530): one new thing a turn off the
    // rails, on the coach's words plate for its reading time. -1: none up.
    int duel_tip_ = -1;
    float duel_tip_t_ = 0.0f, duel_tip_gap_ = 2.0f;
    std::string duel_tip_text_;
    int duel_tip_turn_ = -1;          // TipTurn: the turn whose lesson has been shown
    bool duel_tip_pulled_ = false;    // bTipPulled: opened by its card picked up
    bool duel_saw_battle_ = false;    // bSawBattle: this duel has had a battle
    int duel_tips_shown_ = 0;         // counted for the play bot
    void tick_duel_tips(float dt);
    // START on the open case's main menu (RunWidgetCase.cpp:402-420): the lit item's action; with NEW GAME's confirm up, the
    // confirm's lit button (BACK unless pointed at NEW GAME).
    int menu_conf_sel_ = 1;
    std::vector<std::string> menu_item_ids() const;
    // RECENTER VIEW from a duel's pause (PC:1954-1959): the placement step opens over the live duel, which goes on under it.
    bool placing_over_ = false;
    bool placing() const { return screen_ == XrScreen::TablePlacement || placing_over_; }
    bool last_pointer_rays_ = false;
    bool last_passthrough_available_ = false;   // the placer's ROOM plaque shows only where passthrough can work (PC:1047)
    // The pack's cards turn up one at a time once its page has typed in (LidScreenWidget.cpp:3107-3137 TickPack): card k from
    // 0.35 + 0.6 k s, a 0.32 s turn (width |cos pi U|), its face and its lines at half way. -1: the clock hasn't started.
    float pack_clock_ = -1.0f;
    int pack_turning_ = -1;
    std::vector<ui::Rect> pack_rects_;   // where the page put each card
    ui::UiCanvas pack_back_canvas_;      // the case's card back, for a card mid-turn
    void tick_pack_reveal(float dt);
    void reveal_pack_now();
    // The play bot's once-a-run tries of the case and its menus (case_hands.cpp): START on the open menu, a lid card pulled
    // and let go, a part lifted, RECENTER VIEW opening placement, BURN refused, the pack's BACK, DEAL ME IN's wait.
    bool bot_plan_case();
    int bot_case_stage_ = 0;
    int bot_case_done_ = 0;             // bits of the tries done this run
    int ui_refusals_ = 0;               // presses refused with S_UIBack (the play bot counts them)
    int pack_back_reveals_ = 0;         // the pack's BACK turned the rest up instead of leaving (the play bot counts them)
    bool bot_press_plane_logged_ = false;
    std::string ui_sound_for(const std::string& id) const;   // the sound a page press makes (RunWidgetCase.cpp, PauseMenuWidgetI.cpp)
    ui::UiCanvas vs_canvas_;          // the run widget's page on the tablet: the VS splash, the boss's words, a won run's ending
    bool vs_dirty_ = true;
    std::string run_page_key_;        // what the page shows (screen, line, page, hover): a repaint only when it changes
    ui::UiCanvas blink_canvas_;       // the speech plate's blinking diamond, its own small quad (no page repaint to blink)
    void place_tablet();
    WorldQuad tablet_quad(float aspect_h_over_w) const;
    WorldQuad tablet_sub_quad(int x, int y, int w, int h) const;   // a rect of the 1920 x 1080 page, just in front of it
    void render_tablet_body(const WorldQuad& page);                // its black-lacquer back and brass grab bar
    void rebuild_vs_page();
    // BuildDialogueI and BuildSummaryI (RunWidgetI.cpp:1255-1345, 1658-1785): her words on the speech plate, then a won run's
    // five pages (her last words, YOU BROKE THE HOUSE, RUN SUMMARY, the credits, THANK YOU FOR PLAYING).
    void rebuild_run_page();
    // The lid page's motion (LidScreenWidget.cpp:1169-1215, 2104-2122, 3288-3340): a page types in (RetypeT 0.2 -> 1 at 1.8 a
    // second, its groups one after another, nothing pressable till then), the 14 x 28 carets blink (1.06 s), the floor map's
    // beat after a win (the stamp down at 0.4-0.75 s, the road on at 0.75-1.15 s), the coach's pulse on the one thing to press.
    // Drawn over the glass, so the page itself is painted once.
    float lid_retype_t_ = 1.0f;
    std::vector<ui::Rect> lid_carets_;
    struct MapBeat { int node = -1; float t = -1.0f; ui::Rect stamp, road, caret; } map_beat_;
    ui::UiCanvas lid_stamp_canvas_, lid_solid_canvas_;
    float lid_typed() const { return std::min(lid_screen_power(), lid_retype_t_); }
    // The card under the pointer comes up large over the page (TickHoverPreview, FWarlokHoverPreview::Tick): 516 px wide,
    // centred on its card and kept 24 px in; after a 0.16 s rest; in 0.14 s from 0.92 and 14 px low, out 0.12 s, sliding to
    // another card (0.22 s), a new face fading in over the old (0.11 s).
    struct LidCardSpot { std::string id; WarlokCore::FCard card; ui::Rect rect; };
    std::vector<LidCardSpot> lid_card_spots_;
    // Draft / Reward offer cards rendered directly at full 734x1024 mipmapped GPU resolution on the lid (Playtest 29).
    struct LidOfferDraw { ui::Rect rect; WarlokCore::FCard card; uint8_t alpha = 255; bool pulled = false; };
    std::vector<LidOfferDraw> lid_offer_draws_;
    // Draft / Reward hand selection: touch to read (enlarged preview), tap fingers together (pinch) to select.
    bool pick_tap_down_[2] = { false, false };
    float pick_tap_cool_ = 0.0f;
    int draft_hover_hand_ = -1;
    std::string draft_read_id_;
    struct LidPreview {
        std::string hover_for, key;
        render::TextureId tex = render::kInvalidTexture, old_tex = render::kInvalidTexture;
        glm::vec2 at{ 0.0f }, slide{ 0.0f };
        float a = 0.0f, in = 0.0f, swap = 1.0f, dwell = 0.0f, linger = 0.0f;
    } lid_pv_;
    void tick_lid_motion(float dt);
    // What moves on the lid over one depth of its glass (1: the floor map's beat; 2: the carets, the coach's pulse, the
    // card preview), drawn on that depth's quad.
    void render_lid_motion(const WorldQuad& glass, float alpha, int depth);
    // The lid's glass drawn (BuildScreen, ApplyPower): the glass warming up, then the page's groups typing in one after another
    // in the order built (UiCanvas::groups), and on a close every depth squeezing to a bright line that shrinks to a dot.
    void render_lid_screen();
    // The footer's ticker when its line is wider than its bar (LidScreenWidget.cpp:1306-1322, 3307): the line twice over with
    // "   ·   " between, scrolling left at 90 px a second inside the bar; painted once into its own canvas and drawn over the
    // words' layer as the bar's window onto it (render_lid_motion), so the page isn't painted again to move it.
    struct LidTicker { bool scroll = false; std::string text; ui::Rect bar{}; float span = 0.0f; } lid_ticker_;
    // The main menu's motion (FWarlokMenuMotion, LidScreenWidget.cpp:610-752): the items' clock (it runs once the screen is
    // lit), the highlight sliding between items (as item indexes), the confirm coming up, and its own highlight.
    struct MenuMotion {
        float t = 0.0f;
        int items = 0;
        int sel = 0;
        float hi_from = 0.0f, hi_to = 0.0f, hi_t = 1.0f;
        int csel = 1;
        float chi_from = 1.0f, chi_to = 1.0f, chi_t = 1.0f;
        bool confirm = false;
        float c_from = 0.0f, c_to = 0.0f, c_t = 1.0f;
    } menu_mo_;
    bool menu_built_ = false;   // the last lid page built was the main menu: a new one begins its motion again
    bool collapse_logged_ = false;
    float coach_case_a_ = 0.0f; // the gold hand and its ring at the open case's next target (UpdateCase's HandA)
    void tick_menu_motion(float dt);
    ui::UiCanvas lid_ticker_canvas_;
    // The world panels that take presses this frame (the lid, the tablet's page, the MENU plaque, the inspect card...).
    struct ActivePanel { int slot; WorldQuad quad; ui::UiCanvas* canvas; };
    std::vector<ActivePanel> active_panels();
    void refresh_canvases();
    // The hand sim presses a shown button by hand: a pinch on the ray to its middle, through handle_input (false: no shown
    // panel has it).
    bool handsim_press(const std::string& id);
    bool run_page_shown() const {
        return !pause_open_ && (screen_ == XrScreen::VsSplash || screen_ == XrScreen::Dialogue || screen_ == XrScreen::Summary);
    }
    // The pause menu on the tablet in XR (PauseMenuWidgetI.cpp:129-177): a lacquer plate 800 x 1000 in the middle of the
    // 1920 x 1080 page, PAUSED, the live choices in two columns.
    ui::UiCanvas pause_canvas_;
    void rebuild_pause_page();
    bool pause_page_shown() const { return pause_open_; }
    // The pause menu's pages on the tablet (PauseMenuWidgetI.cpp): 0 the menu, 1 SETTINGS (BuildSettingsPage), 2 RULES & HANDS
    // (BuildRulesPage), 3 your deck (BuildDeckPage), 4 FORFEIT? (BuildForfeitPage).
    int pause_sub_ = 0;
    int rules_tab_ = 0;              // THE RULES, FUSION HANDS
    int pause_deck_page_ = 0;
    float pause_reset_asked_ = -100.0f;   // RESET asks once: RESET: SURE? for 3 s
    std::string pause_page_key_;     // what the page shows: a repaint only when it changes
    void paint_pause_settings(ui::UiCanvas& c);
    void paint_pause_rules(ui::UiCanvas& c);
    void paint_pause_deck(ui::UiCanvas& c);
    void reset_settings_tab(int tab);
    // A lost run's result on the tablet (GameOverWidgetI.cpp:44-196): "You Lose" with its rows, then "The House Wins".
    ui::UiCanvas result_canvas_;
    XrScreen last_result_screen_ = XrScreen::Title;
    std::string last_result_hover_;
    bool result_painted_ = false;
    void rebuild_result_page();
    bool result_page_shown() const {
        return !pause_open_ && ((screen_ == XrScreen::DuelResult && !duel_result_won_ && duel_result_age_ >= 2.8f) || screen_ == XrScreen::Defeat);
    }
    glm::vec3 tm_world(const glm::vec3& tm) const;   // table metres (set floor origin, +X your left, +Y away) -> engine
    glm::vec3 tm_dir(const glm::vec3& tm) const;
    void update_fan(const xr::XrFrameInput& input, float dt);
    // rim 0..1: the card-stock core grown into a 3.5 mm gold rim round the card (CH:90-101 CardCoreScale, CardRimGold).
    void draw_card_3d(const WorldQuad& q, render::TextureId face, bool face_down, float alpha = 1.0f, float rim = 0.0f);
    // A carried card over the board (WarlokXRCardHand.cpp:784-845, 2259-2328): the target ring, the ghost card and the
    // tether, gold / set / fuse / fail.
    int carry_ring_mat_[3]{ -1, -1, -1 };   // gold, fuse, fail (MI_XRRealm_Glow)
    int ghost_mat_[4]{ -1, -1, -1, -1 };    // gold, set, fuse, fail (M_WarlokGlow)
    WarlokCore::FAction card_drop_action(const WarlokCore::FCard& card, int bx, int by, bool* fuse) const;
    // The details plaque beside a held or hovered card, and the inspect view (duel_details.cpp; WarlokXRCardHand.cpp
    // UWarlokXRDetailWidget, CardDetail / DetailFor / DetailForPiece, Inspect).
    struct CardDetailInfo {
        std::string name, kind, stats, role, body, fuse;
        int atk = -1, def = -1, suit = -1;
        bool grid = false;
        std::vector<glm::ivec2> move;
    };
    CardDetailInfo detail_for_card(const WarlokCore::FCard& card, bool with_fuse) const;
    CardDetailInfo detail_for_piece(const WarlokCore::FPiece& p) const;
    void paint_detail(ui::UiCanvas& c, const CardDetailInfo& d);
    ui::UiCanvas detail_canvas_;
    std::string detail_id_;           // the card whose details are painted
    std::string detail_hover_id_;
    float detail_hover_dwell_ = 0.0f;
    float detail_a_ = 0.0f;           // eases in 180 ms, out 120 ms
    int detail_plate_px_ = 0;         // the painted plaque's height on its canvas (the words' plate, from the top)
    glm::vec3 detail_dodge_{ 0.0f };  // DetailDodge (CH:2900-2905): its place beside the card, eased over about 100 ms
    std::string detail_dodge_id_;     // the card that offset belongs to
    std::string detail_moved_id_;     // the card whose details last stepped round a sign (one log line each time)
    void render_card_detail(float dt);
    // Inspect: fixed where you looked when it opened (At = eye + 40 cm along the gaze, pitch held to -38..-12 deg).
    glm::vec3 inspect_at_{ 0.0f }, inspect_right_{ 1.0f, 0.0f, 0.0f };
    bool inspect_face_down_ = false;
    std::string inspect_piece_id_;     // a board piece's inspect (its details are the piece's)
    bool inspect_place_pending_ = false;  // placed on the next frame, from that frame's head
    // A piece's inspect in a duel (CH:2990-3128) is no page: it takes no presses, the duel goes on under it, and a pinch at
    // nothing, a card picked up or the piece set down puts it away (PC:2495-2499, 3168-3175; CH:1747).
    bool inspect_raised_ = false;         // a piece of yours in the hand: 12 deg down whatever the gaze, at 0.75 size (CH:3041)
    float inspect_a_ = 0.0f;              // how far it has come in, 0..1 (in over 140 ms, out over 120 ms)
    std::string inspect_key_;             // what is shown (id, stats, face, stance), so a change repaints it (CH:3084-3097)
    render::TextureId inspect_face_tex_ = render::kInvalidTexture;   // the face last drawn (kept while it fades out)
    bool piece_look_was_open_ = false;    // the rival's piece lifted was the one already open (bLookWasOpen, PC:2664)
    std::string hover_piece_id_;          // the piece a free hand is at: it wears the tag (PC:2238-2244)
    bool duel_inspect() const { return inspect_active_ && !inspect_piece_id_.empty(); }
    bool inspecting(const std::string& pid) const { return duel_inspect() && inspect_piece_id_ == pid; }
    void inspect_piece(const WarlokCore::FPiece* p, bool raised);   // Inspect (CH:2990): null puts it away
    void update_duel_inspect(float dt);                             // UpdateInspect (CH:3063)
    std::string selected_piece_hint() const;                        // SelectedPieceHint (PC:2750-2792)
    int capture_hover_card_ = -1;
    // A still's hands (misc_for_capture): each stands where it is put, pinching or not, for as long as the still is up.
    struct CaptureHand { bool on = false; glm::vec3 tip{ 0.0f }; bool pinch = false; bool gone = false; };   // gone: out of the tracker's sight
    CaptureHand capture_hand_[2];
    void pose_capture_hands(xr::XrFrameInput& in) const;
    glm::vec3 last_head_forward_{ 0.0f, -0.55f, -0.83f };
    glm::vec3 last_head_right_{ 1.0f, 0.0f, 0.0f };
    void place_inspect();
    void render_inspect();
    int carry_target_kind(int bx, int by) const;   // -1 off the board, 0 gold, 1 set, 2 fuse, 3 fail
    bool carry_action(int bx, int by, WarlokCore::FAction& out, bool* fuse) const;   // what letting go there does
    void draw_carry_target(const glm::vec3& card_foot);
    // Why the square under a held card won't take it (CH:2240-2248: said in red over the square before you let go): the
    // rules' own error, or on rails what the lesson wants first. Empty when it takes it.
    std::string carry_refusal(int bx, int by) const;
    int carry_over_bx_ = -1, carry_over_by_ = -1;   // the square a held card is over when no square that takes it is in reach
    // Where each hand card is drawn: held, in the fan, in a drawer bed, in the fused stack; and its glide between them.
    WorldQuad held_card_quad() const;
    WorldQuad bundle_card_quad(int k, int n) const;           // card k of the n in the stack carried in the hand
    WorldQuad bed_card_quad(int slot) const;
    int staged_slot(const FString& card_id) const;            // its bed in the drawer, else -1
    WorldQuad card_glide(int hand_idx, const WorldQuad& home) const;
    void card_return_from(int hand_idx, const WorldQuad& from, bool face_down);
    // The duel's controls on the props (duel_controls.cpp; docs/UNREAL_PLAY_SPEC.md sections 1-2): the hourglass ends the
    // turn, the MENU plaque pauses, the drawer stages and fuses, a held card turns over with the hand.
    int hg_hand_ = -1;               // the hand holding the hourglass
    float hg_hold_t_ = 0.0f, hg_ref_roll_ = 0.0f, hg_delta_ = 0.0f, hg_wobble_ = 0.0f;
    int drawer_hand_ = -1;           // the hand on the drawer's pull
    float fill_dwell_ = 0.0f;        // an empty hand over the open drawer's beds (0.35 s fills them)
    bool fill_armed_ = true;         // the hand has left the beds since it last filled them
    float drawer_hold_t_ = 0.0f, drawer_grab_open_ = 0.0f;
    bool drawer_grab_pinch_ = true;   // the drawer was taken by a pinch (the fingertip), not a fist (the palm)
    glm::vec3 drawer_grab_pos_{ 0.0f };
    float drawer_vel_ = 0.0f;         // table metres a second along its axis while a hand has it (CH:3704): a push or pull carries on
    bool drawer_shut_ = true;         // shut at 3 mm, open again past 15 mm (CH:3728): the clack as it shuts
    glm::vec3 drawer_side_world() const;   // the side handle, on the drawn-out drawer's wall that faces you (CH:3616-3623)
    bool fusion_stack_ready_ = false; // the drawer shut on staged cards: the stack floats over it, pinch it to play
    // The card a ready stack makes, rising over it until you take the stack (CH:3399-3461 UpdateResultCard).
    float result_a_ = 0.0f;
    render::TextureId result_tex_ = render::kInvalidTexture;
    float drawer_flash_ = 0.0f;
    bool dragging_bundle_ = false;   // carrying the fused stack
    bool place_def_ = false;         // the held card lands in DEF (face-down monsters only)
    float palm_away_t_ = 99.0f;      // since the holding hand's palm last faced away
    std::string last_banner_;
    XrSign sign_words_;              // the teacher's words plate (TE:26, 129-150)
    glm::vec3 words_pos_{ 0.0f };
    glm::vec3 rival_sign_top_{ 0.0f };   // the top of the rival's chip signs (the words plate keeps above it)
    bool words_init_ = false;
    float words_a_ = 0.0f;
    // Directional look arrow above the tutorial plate (Playtest 29): points toward the active tutorial target when off-gaze.
    ui::UiCanvas look_arrow_canvas_;
    bool look_arrow_ready_ = false;
    bool look_arrow_on_ = false;
    float look_arrow_a_ = 0.0f;
    glm::vec2 look_arrow_dir_{ 0.0f, -1.0f };
    void init_look_arrow();
    bool tutorial_look_target(glm::vec3& out_world) const;
    glm::vec3 engine_to_tm(const glm::vec3& p) const;
    glm::vec3 drawer_pull_world() const;
    WorldQuad fusion_stack_quad(int k, int n) const;
    // The duel's hands (duel_hands.cpp): both hands through one path, as Unreal's (PC:3270). What is held is held by a hand
    // and by the gesture that took it, and only that gesture lets it go (PC:2544, 3143; CH:1654); a hand lost to the tracker
    // for 0.35 s lets go where it is. The fan rides the off hand, the other picks its cards (CH:713-721); LEFT-HANDED swaps them.
    DuelHand dh_[2];
    int card_hand_ = xr::kHandRight;      // the hand holding the card or the stack (dragging_card_idx_ / dragging_bundle_)
    bool card_fist_ = false;              // taken by a fist (CH:1755 bHoldGrip): it rides the palm, and the fist's opening lets it go
    bool card_back_zone_ = false;         // the held card or stack is by the fan (NearFan, CH:1892-1898): let go, it goes back into the hand
    int card_snap_x_ = -1, card_snap_y_ = -1;   // the square the held card was snapped to last frame (the snap's tick, CH:2240-2244)
    std::string fan_hover_id_;            // the fan card the fingertip was on last frame (the hover's tick, CH:1555-1559)
    bool card_near_fan() const;
    // What the held card or stack can do on each square, lit as Unreal lights its plays (CH:2084-2128; duel_board.cpp): -1
    // nothing, 0 a play, 1 a play that fuses into a monster of yours, 2 a stack that makes no hand. Worked out when what is
    // held or the table changes, not each frame.
    std::string held_plan_key_;
    std::array<int8_t, 49> held_plan_{};
    const std::array<int8_t, 49>& held_plan();
    // The held card in motion (CH:1261-1304; Layout's bHeld, 1360-1371): it settles from where it was picked into the hand
    // over 0.10 s (AttachSec), turns over about its upright axis for 0.18 s after a flip (FlipAnimSec), and turns sideways
    // for a face-down DEF (eased, 150 ms: Unreal's pops). Reduced motion: at once.
    std::vector<WorldQuad> held_from_;    // where each held card was when it was picked
    // Where the held card was while the pinch was last firmly closed, and the palm then: opening fingers don't carry the card
    // (Unreal's card rides the grip, HoldXf CH:1268-1274; the pinch point moves as the tips part), so as the pinch weakens the
    // card goes on with the palm from there and is let go where the firm pinch had it.
    glm::vec3 card_firm_pos_{ 0.0f }, card_firm_palm_{ 0.0f };
    float held_attach_ = 1.0f;            // 0..1 over AttachSec
    float held_flip_t_ = 1.0f;            // seconds since the last flip (FlipT)
    float held_def_a_ = 0.0f;             // 0..1 turned sideways
    bool held_shown_down_ = false;        // the side the held card showed last frame
    WorldQuad held_pose(const WorldQuad& target, int k) const;
    void tick_held_card(float dt);
    void begin_card_hold(int h, bool fist, const std::vector<WorldQuad>& from);
    // What the play bot reads of the held card's motion and sounds (the last of each, seconds; counts): the settle into the
    // hand, a turn-over, a turn sideways; the hover's tick, the snap's tick, the return's sound.
    float held_settle_took_ = -1.0f, held_flip_took_ = -1.0f, held_def_took_ = -1.0f;
    float held_settle_t0_ = -1.0f, held_def_t0_ = -1.0f;
    int fan_hover_ticks_ = 0, snap_ticks_ = 0, return_sounds_ = 0;
    std::string tag_shown_;              // the piece tag's words as last drawn (duel_plates.cpp)
    std::string held_hint_shown_;        // the held card's hint line as last drawn
    bool drawer_took_side_ = false;      // the drawer was last taken by its side handle
    // A card played flies from the hand to its square, shrinking to a fifth (Layout's Spent, CH:1323-1328, 1840-1849), and
    // fades as it lands: 0.35 s.
    struct SpentCard {
        WorldQuad from{};
        glm::vec3 to{ 0.0f };
        render::TextureId face = render::kInvalidTexture;
        bool down = false;
        float t = 0.0f;
    };
    std::vector<SpentCard> spent_cards_;
    void spend_cards(const std::vector<WorldQuad>& from, const std::vector<render::TextureId>& faces, bool down, int bx, int by);
    // The felt pad (UpdateRest, TakeCardsBack; CH:1180-1234, 3283-3290): the fan hand held low over the pad for 0.3 s sets
    // your cards down there, and they stay until that hand pinches (or makes a fist) at the pad again.
    bool rest_set_ = false, rest_armed_ = true;
    float rest_dwell_ = 0.0f;
    float rest_rho(const glm::vec3& world) const;   // 1 = the pad's rim
    float tm_height(const glm::vec3& world) const;  // table metres over the set's floor
    bool take_cards_back(int h, bool fist);
    int piece_hand_ = xr::kHandRight;     // the hand carrying dragging_piece_id_
    bool piece_fist_ = false;             // carried in a fist (the palm), not a pinch (the fingertips)
    bool piece_look_ = false;             // a rival's piece, lifted to look at (PC:2440-2444): it goes back when let go
    bool piece_was_picked_ = false;       // it was the picked piece already when it was taken (a controller's second tap)
    glm::vec3 piece_offset_{ 0.0f };      // from the hand to the piece as it came up (PC:2654 CarryOffset)
    glm::vec3 piece_pick_at_{ 0.0f };     // where the hand took it (a quick tap on a rival's piece opens its card)
    glm::vec3 piece_firm_pos_{ 0.0f }, piece_firm_palm_{ 0.0f };   // as card_firm_pos_: opening fingers don't jerk a carried piece or break a quick tap
    float piece_held_t_ = 0.0f;
    glm::vec3 piece_f_{ 0.0f }, piece_df_{ 0.0f };   // the carried piece through its One Euro filter (PC:3034-3043): place, cm/s
    bool piece_filter_ = false;
    int piece_snap_x_ = -1, piece_snap_y_ = -1;   // the square under the carried piece that takes it
    int piece_turn_side_ = 0;             // the carrying hand's palm: toward you (1) or away (-1) (PC:3049-3062)
    float piece_turn_left_ = -1.0f;
    std::string pending_spell_id_;        // a set J turned over: the next pinch picks its monster (PC:2349-2373, 2794-2808)
    int wheel_hand_ = -1;                 // the hand turning the turntable
    bool wheel_fist_ = false, hg_fist_ = false;
    int fan_pick_idx_ = -1;               // the fan card a pinch of the pick hand would take now
    bool fan_pick_touch_ = false;
    float fan_pick_d_ = 99.0f;
    int fan_hand() const;                 // CH:713-716
    int pick_hand() const;                // CH:718-721
    void update_duel_hands(const xr::XrFrameInput& input);
    void update_card_carry(const xr::XrFrameInput& input);
    void let_go_card();
    void update_piece_carry(const xr::XrFrameInput& input);
    void begin_piece_carry(const WarlokCore::FPiece& p, int h, bool fist, bool look);
    void drop_carried_piece();
    const WarlokCore::FPiece* piece_at_hand(int h, bool fist, bool rival, bool* refused) const;   // PC:423-465 PickOwnPiece
    bool selected_piece_square(int h, int& x, int& y) const;                                       // PC:2684-2697, 2718-2734
    void update_prop_holds(const xr::XrFrameInput& input);
    void update_hover_fill(float dt);
    void update_fan_hover(const xr::XrFrameInput& input);
    bool try_take_drawer(int h, bool fist);
    bool try_take_hourglass(int h, bool fist);
    bool try_take_wheel(int h, bool fist);
    bool try_pick_card(int h, bool fist, const xr::XrFrameInput& input);
    void toggle_held_stance(int by_hand);
    void duel_hand_pressed(int h, bool fist, const xr::XrFrameInput& input);
    void controller_pressed(int h, const xr::XrFrameInput& input);
    bool hand_ray_square(int h, int& x, int& y, glm::vec3* hit) const;
    // A controller's face buttons in a duel (PC:2517-2529): A/X ends the turn (a battle's scene first), B/Y switches the
    // held card's way of landing or the picked piece. False: the press had nothing to do.
    bool duel_end_turn_button();
    bool duel_switch_button(int by_hand);
    int duel_buttons_ended_ = 0, duel_buttons_switched_ = 0;   // how often each did something (the play bot's report)
    // The hand sim playing an action by hand (pinches, carries, a turned hand, the hourglass) through handle_input; false
    // if the action isn't one a hand plays yet, or didn't take.
    bool handsim_play_by_hand(const WarlokCore::FAction& act);
    int handsim_hand_actions_ = 0, handsim_actions_ = 0;
    void toast(const std::string& text);
    void toast(const std::string& text, ui::Color col);
    void render_words_plate(float dt);
    void render_table_cards();

    // Core cooked 3D environment & prop meshes
    render::MeshId m_hall3d_ = render::kInvalidMesh;
    render::MeshId m_hall3d_props_ = render::kInvalidMesh;
    render::MeshId m_hall3d_glow_ = render::kInvalidMesh;
    render::MeshId m_table_ = render::kInvalidMesh;
    render::MeshId m_chair_ = render::kInvalidMesh;
    render::MeshId m_armillary_ = render::kInvalidMesh;
    render::MeshId m_brief_base_ = render::kInvalidMesh;
    render::MeshId m_brief_lid_ = render::kInvalidMesh;
    render::MeshId m_brief_start_ = render::kInvalidMesh;
    render::MeshId m_brief_shutter_ = render::kInvalidMesh;
    render::MeshId m_brief_map_ = render::kInvalidMesh;
    render::MeshId m_brief_stamp_ = render::kInvalidMesh;
    render::MeshId m_brief_deck_ = render::kInvalidMesh;
    render::MeshId m_fusion_drawer_ = render::kInvalidMesh;
    render::MeshId m_card_rest_ = render::kInvalidMesh;
    render::MeshId m_chips_[4]{}; // 25, 10, 5, 1
    render::MeshId m_hg_plate_ = render::kInvalidMesh;
    render::MeshId m_hg_post_ = render::kInvalidMesh;
    render::MeshId m_tile_meshes_[WarlokCore::NumTerrainKinds]{};
    render::TextureId t_hall_lightmap_ = render::kInvalidTexture;
    render::TextureId t_duel_backdrop_ = render::kInvalidTexture;
    render::TextureId t_duel_floor_ = render::kInvalidTexture;
    render::TextureId t_table_wood_ = render::kInvalidTexture;
    render::TextureId t_baize_ = render::kInvalidTexture;
    render::TextureId t_brass_ = render::kInvalidTexture;
    render::TextureId t_leather_ = render::kInvalidTexture;
    render::MeshId m_hand_mesh_[2]{ render::kInvalidMesh, render::kInvalidMesh };
    render::MeshId m_teacher_hand_mesh_ = render::kInvalidMesh;

    // Retained dirty-flagged world-space UI canvases (0 GPU work when clean)
    // The lid's glass is in layers (Unreal's layered glass, BriefcaseMenu.cpp:393-443): lid_canvas_ is what you press
    // (depth 2: the buttons, the tiles, the cards; it owns every button) and the others are its glass (0), its words
    // (1) and the rival's portrait (3), each drawn at its own depth in front of the glass (lid_layer_quad).
    ui::UiCanvas lid_canvas_;
    ui::UiCanvas lid_glass_canvas_, lid_words_canvas_, lid_float_canvas_;
    ui::UiCanvas tablet_canvas_;
    ui::UiCanvas placer_canvas_;
    ui::UiCanvas menu_plaque_canvas_;
    ui::UiCanvas inspect_canvas_;
    bool lid_dirty_ = true;
    bool tablet_dirty_ = true;
    bool duel_hud_dirty_ = true;
    bool placer_dirty_ = true;
    bool menu_plaque_dirty_ = true;
    bool inspect_dirty_ = false;

    // Run & Duel state (backed directly by WarlokRun & WarlokCore)
    XrScreen screen_ = XrScreen::Title;
    XrScreen return_screen_ = XrScreen::Title;
    std::vector<XrScreen> return_stack_;   // the pages under return_screen_ (open_sub_screen / close_sub_screen)
    void open_sub_screen(XrScreen s);
    void close_sub_screen();
    bool pause_open_ = false;
    int settings_tab_ = 0; // 0=GAME, 1=SOUND, 2=SEAT, 3=HELP
    int deck_view_page_ = 0;
    bool deck_view_from_pick_ = false;
    int summary_page_ = 0; // 0..4 multi-page Boss Victory ending

    // Ask-once confirmation state (FORFEIT, FOLD, QUIT, RESET)
    std::string confirm_action_;
    float confirm_timer_ = 0.0f;

    // 2-step Cashier selection & Burn safety (G2, G3)
    int shop_sel_kind_ = 0; // 0=none, 1=offer, 2=pack, 3=talisman 1, 4=talisman 2 (Run v2)
    int shop_sel_idx_ = -1;
    bool burn_mode_ = false;
    int burn_sel_idx_ = -1;
    float pick_anim_t_ = 1.0f;   // Run v2 Draft / Reward round slide-in (0 -> 1 over 0.24 s, cubic out)

    // Sequential Sealed Pack Reveal (0.6 s per card)
    TArray<WarlokCore::FCard> last_pack_cards_;
    std::string last_pack_name_;
    int pack_reveal_shown_ = 0;
    float pack_reveal_timer_ = 0.0f;

    // VS Splash & Duel Result transitions (G1, G12, G16)
    float vs_splash_timer_ = 0.0f;
    float duel_result_timer_ = 0.0f;
    bool duel_result_won_ = false;
    WarlokRun::FWinnings duel_result_win_{};
    WarlokCore::EWinReason duel_result_reason_ = WarlokCore::EWinReason::None;
    float won_stamp_timer_ = 0.0f;
    int won_stamp_node_ = -1;

    WarlokRun::FRunState run_;
    TArray<WarlokRun::FDeckRecord> records_;
    WarlokCore::FState duel_;
    int duel_action_count_ = 0;
    int duel_player_fusions_ = 0;
    int duel_player_best_hand_ = -1;
    int dialogue_line_ = 0;
    int selected_deck_idx_ = 0;

    // Duel interactive & hands-native drag state
    int selected_hand_idx_ = -1;
    std::string selected_piece_id_;
    int hovered_bx_ = -1, hovered_by_ = -1;
    int hovered_hand_idx_ = -1;
    bool place_face_down_ = false;
    int fan_approach_idx_ = -1;   // the fan card leaning out to a hand's fingertip (CH:1518-1534)
    bool drawer_open_ = false;
    float drawer_slide_ = 0.0f;
    std::vector<std::string> drawer_card_ids_;

    // Live 3D drag-and-drop for cards & pieces
    int dragging_card_idx_ = -1;
    glm::vec3 dragging_card_pos_{0.0f};
    bool card_palm_flipped_ = false;
    std::string dragging_piece_id_;
    glm::vec3 dragging_piece_pos_{0.0f};
    std::string battle_preview_text_;
    int leader_crush_bx_ = -1, leader_crush_by_ = -1;

    // 3D Card Inspection Plaque (rival pieces & pulled lid cards, G11)
    bool inspect_active_ = false;
    WarlokCore::FCard inspect_card_{};
    std::string inspect_extra_line_;

    // Spell / Burst visual effect
    float spell_fx_timer_ = 0.0f;
    WarlokCore::FCard spell_fx_card_{};
    glm::vec3 spell_fx_pos_{0.0f};

    // Turntable pinch-drag & coasting
    bool turntable_dragging_ = false;
    float turntable_drag_prev_ang_ = 0.0f;
    float briefcase_lid_open_ = 0.0f;
    float briefcase_opening_t_ = 0.0f;
    bool briefcase_opening_ = false;
    XrScreen briefcase_open_dest_ = XrScreen::DeckPick;
    float turntable_angle_ = 0.0f;
    float last_tt_angle_ = 0.0f;      // pieces turn rigidly with the wheel (sync_duel_visuals)
    float tt_home_from_ = 0.0f, tt_home_t_ = -1.0f, tt_home_dur_ = 0.5f;   // easing home at your turn's start and after a battle (DCU:789-795, 882-892, 1188-1196)
    // The turntable in time (duel_wheel.cpp, UpdateWheel DCU:759-934).
    int tt_turn_seen_ = -1;                              // WheelTurnSeen: whose turn it last saw
    bool tt_home_waited_ = false;                        // this turn home has waited on a moving piece (logged once)
    float wheel_prev_ang_ = 0.0f;                        // WheelPrevAngle: the holding hand's bearing last frame, degrees
    float wheel_glow_ = 0.0f;                            // the halo on the felt: 0.5 a free hand on it, 1.2 held or coasting
    int wheel_pocket_ = 0;                               // the pocket at the pointer; each one passing ticks
    float wheel_tick_gap_ = 0.0f;
    int wheel_ticks_ = 0;                                // ticks sounded (the play bot counts them)
    bool wheel_rest_on_[2]{}, wheel_rest_hold_[2]{};     // bBrushOn, bBrushHold: a free hand on the turning band
    float wheel_rest_prev_[2]{}, wheel_rest_vel_[2]{};   // its bearing and its speed about the centre, deg and deg/s
    int wheel_brakes_ = 0;                               // frames a resting hand braked the coast (the play bot counts them)
    glm::vec3 world_tm(const glm::vec3& world) const;    // a world point in table metres
    bool on_wheel_handle(const glm::vec3& world) const;  // OnWheelHandle: on the turntable, off the squares
    float wheel_angle_of(const glm::vec3& world) const;  // WheelAngleOf, Unreal degrees
    void release_wheel();
    void begin_wheel_return();
    void tick_turntable(float dt);
    float turntable_vel_ = 0.0f;
    float hourglass_flip_ = 0.0f;
    float ai_step_timer_ = 0.0f;
    // The rival's turn in time (AWarlokDuelGameMode::StartAutoTurnIfNeeded, StepAutoTurn): 0.45 s to its first step and 0.38 s
    // between steps, each longer by the beat the last event asked for (0.55 s a rival summon, 1.15 s a fusion, 1.35 s a spell);
    // a lit preview of a piece's squares for 0.57 s before it moves; "<NAME> PASSES" and 1.1 s when it does nothing.
    float ai_wait_ = 0.45f;          // seconds until the next step
    float ai_extra_delay_ = 0.0f;    // ExtraAutoDelay: the beat the next wait takes on, then it is spent
    int ai_steps_ = 0;               // AutoSteps this turn
    int hand_at_end_ = -1;           // your hand as you ended your turn: the refill at your next turn says "YOU DRAW n" (HandAtEnd)
    int ai_turn_ = -1;               // the duel turn the count belongs to
    bool ai_previewed_ = false;      // the move about to be made has had its preview
    std::string ai_preview_piece_;   // the rival's piece whose squares are lit (duel_board.cpp)
    float duel_banner_timer_ = 0.0f;
    std::string duel_banner_text_;
    std::string duel_sub_text_;
    std::string hovered_btn_id_;
    int stress_extra_pieces_ = 0;
    bool using_hands_ = true;

    // The first match on rails (Rules/WarlokRails.h; duel_controls.cpp). A locked script as Unreal's is: the pick is refused
    // (CH:1563-1591 RefuseRailPick), only the lesson's square takes the card (CH:1988-1992 RailFilterPlays), only the step's
    // piece lifts (GM:2128-2139 CanSelectPiece) and goes to the step's square (GM:2141-2157 GetLegalMovesFor).
    bool rails_active_ = false;      // this duel runs on rails (Unreal's bRails): decided at every duel start, new or resumed
    int rail_drawer_turn_ = -1;      // the rails turn whose drawer lesson slid the drawer open by itself (CH:3292-3307)
    // The coach is up for your first 8 turns ended with their card played, the rails' five among them (WarlokTips.cpp:22
    // CoachTurnsToLearn, :165-186). The count is settings_.coach_turns, saved at each turn, so a restart keeps it.
    static constexpr int kCoachTurnsToLearn = 8;
    void set_tips(bool on);          // TIPS on again starts the coach, the START hand and the rails from the beginning (WarlokTips.cpp:142-149)
    mutable bool rail_step_valid_ = false;   // rail_step's cache (GM:2225-2240): the step follows from the state alone
    mutable uint64_t rail_step_key_ = 0;
    mutable WarlokCore::FRailStep rail_step_cache_;
    void begin_rails(bool resumed);                 // GM:592-606
    bool rails_on() const;                          // GM:66 IsOnRails
    const WarlokCore::FRailStep& rail_step() const; // GM:2225 GetRailStep: None off the rails (copy it to keep it past an action)
    void rails_after_action();                      // GM:1517-1521: five turns walked, the rails are done
    bool helper_text_on() const { return settings_.tips_enabled && !settings_.tutorial_done; }
    bool coach_on() const { return helper_text_on() && settings_.coach_turns < kCoachTurnsToLearn; }
    TArray<int32> rail_picked(const WarlokCore::FRailStep& st, bool with_held) const;   // TE:299-321: the drawer's cards (and the held one)
    bool refuse_rail_pick(int hand_idx, int hand);  // CH:1582-1591: true when the lesson refuses the card, with its sound and words
    bool rail_refuses_drop(int bx, int by, const WarlokCore::FAction& act, std::string* why) const;   // RL:849-874
    bool can_select_piece(const WarlokCore::FPiece& p) const;                            // GM:2128-2139
    TArray<WarlokCore::FSquare> legal_moves_for(const WarlokCore::FPiece& p) const;      // GM:2141-2157
    bool handsim_mode_ = false;
    float title_idle_timer_ = 0.0f;

    // Piece visuals, hand visuals, flying chips, death shards
    std::unordered_map<std::string, AnimatedPieceVisual> piece_vis_;
    std::vector<HandCardVisual> hand_vis_;
    std::vector<FlyingChip> flying_chips_;
    // The chip racks as Unreal's seats keep them (DC:1440-1556 UpdateSeat): the chips shown in each groove, each new one
    // dropping into it, the engraved number counting to the real one, and the chips a hit knocks out of the back of a roll,
    // skidding toward the middle of the table, tumbling, and fading.
    struct SeatChips {
        int shown_lp = -1;
        float count_lp = 0.0f;
        std::vector<float> drop[4];   // per chip: cm still to fall into its groove
    } seat_chips_[2];
    struct KnockedChip { glm::vec3 pos{ 0.0f }, vel{ 0.0f }; float life = 0.0f; int denom = 0; glm::mat4 rot0{ 1.0f }; };
    std::vector<KnockedChip> knocked_chips_;
    void tick_seat_chips(float dt);
    std::vector<DeathShard> shards_;
    PokeHand poke_[2]{};          // each hand's fingertip press over the pages (spatial_query.h)
    float low_eye_time_ = 0.0f;   // seconds the eye has been under 18 cm over the board (the height refit)
    float poke_quiet_ = 0.0f;     // a new page takes no press for 0.35 s (UpdateTabletScreen, PokeQuietUntil)
    int poke_page_key_ = -1;
    std::vector<render::Vertex> hand_verts_scratch_;
    std::vector<uint32_t> hand_idx_scratch_;

    // Table placement (Unreal's AWarlokXRPlacer in its one-hand mode, WarlokXRPlacer.cpp): one flat hand, palm down, moves
    // the table's place, facing and height with it; held still 1.3 s it locks and is kept. The table stands still in the
    // world: placing it moves the seat (xr/seat.h), so every pose of the room moves the other way.
    struct TablePlacer {
        int state = 0;                 // 0 off, 1 placing, 2 gliding to RESET / CENTER, 3 "TABLE SET"
        float state_t = 0.0f, open_t = 0.0f;
        float arm_after_t = 0.45f;     // hands unseen until after this time arm immediately; re-set on RESET/CENTER glides
        int hand = -1;                 // the hand the table follows
        float gone_t = 0.0f, dwell = 0.0f, cool_t = 0.0f;
        float speed = 1.0f;            // the hand's smoothed speed, m/s
        float log_t = 0.0f;            // the once-a-second WARLOK_XRPLACE line while a hand places
        float slowest = 1.0f;          // the slowest smoothed speed since that line
        bool prev_valid = false, ghost_valid = false;
        glm::vec3 rest{0.0f};          // where the placing palm rests: a point easing after it over 0.25 s (tracking space)
        xr::SeatTransform ghost, from, to;
        bool seen[2] = { false, false }, ready[2] = { false, false }, offered[2] = { false, false };
        float off_t[2] = { 0.0f, 0.0f };
        glm::vec3 first_track[2] = { glm::vec3(0.0f), glm::vec3(0.0f) };
        glm::vec3 disc_pos{0.0f};      // under the placing palm, world
        int words = 0;                 // 0 ask, 1 move, 2 hold, 3 done
        bool anchor_valid = false, anchor_moving = false;
        glm::vec3 anchor{0.0f}, anchor_fwd{0.0f, 0.0f, -1.0f};   // the plaques' row: in tracking space, so it keeps its place in the room
        // The plaques (TickPlaques, WarlokXRPlacer.cpp:732-817): each a label of its own, pushed through by a fingertip that came
        // from clear of it, or pinched at; a finger near one grows it 8 % and brightens it, a press dips it 10 %.
        float hover[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, flash[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float finger_clear[2] = { 0.0f, 0.0f };
        bool armed[2] = { false, false };     // the fingertip came from clear of every face (0.2 s) and has not pressed since
        bool pinch_was[2] = { true, true };   // a pinch already held when the mode opens presses nothing
        bool near_plaque[2] = { false, false }, reach_plaque[2] = { false, false };
        float plaque_a = 0.0f;
        // The words' plate (PlaceWords): 55 cm along the gaze, its pitch held to +-12 degrees, following softly.
        glm::vec3 words_at{ 0.0f };
        bool words_placed = false;
        float words_a = 0.0f;
    } placer_;
    // The placer's words and plaques as labels (AWarlokXRPlacer::Init): RESET, CENTER, ROOM, KEEP.
    XrSign sign_placer_words_, sign_plaque_[4];
    void open_placement_over(const char* why);   // the placement step over whatever is up (Unreal's placer actor: OpenPlacement)
    bool placer_plaque_shown(int k) const;        // PlaqueSlot >= 0: CENTER hidden (PlaceOneHand 1), ROOM only with passthrough
    bool placer_plaque_world(int k, glm::vec3& at, glm::vec3& normal) const;
    void tick_placer_plaques(const xr::XrFrameInput& input);   // TickPlaques: hover, push-through and pinch presses
    void tick_placer_visuals(float dt);           // the words' follow and every fade
    void render_placer();
    bool place_asked_ = false;         // the placement step at launch has been shown this session (GWarlokXRPlaceAsked)
    // A duel kept by CONTINUE waits at the next table until BACK TO THE DUEL deals it again as it was
    // (UWarlokRunSubsystem::LoadRun, WarlokRunSubsystem.cpp:99-102).
    bool duel_waiting_ = false;
    WarlokRun::FDuelSnapshot waiting_duel_;
    bool passthrough_asked_ = false;   // what the session was last told: the room shows (the setting, or placing the table)
    xr::SeatTransform last_seat_;      // this frame's seat and the head before it (XrFrameInput), for the buttons
    glm::vec3 last_raw_head_pos_{0.0f, 1.2f, 0.0f};
    glm::quat last_raw_head_rot_{1.0f, 0.0f, 0.0f, 0.0f};
    bool last_seat_valid_ = false;
    void open_placement();
public:
    // The system's language, for a first launch (PICO's store: the app's default language is the system's, PXRC R9007). A
    // saved choice wins. Set before init.
    void set_system_language(const std::string& lang) { system_language_ = lang; }
private:
    std::string system_language_;
    void placer_keep(const char* how);
    void placer_glide_to(const xr::SeatTransform& to, const char* what);
    void update_placer_anchor(const xr::XrFrameInput& input);

    float elapsed_sec_ = 0.0f;
    float world_sec_ = 0.0f;   // the duel world's clock: it stops while the pause menu is up (SetPause, WarlokPlayerController.cpp:297)
    uint32_t run_seed_counter_ = 1001;
};

} // namespace warlok::game
