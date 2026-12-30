#include "game/warlok_xr_game.h"
#include "core/cvar.h"
#include "core/log.h"
#include "core/worker.h"
#include "render/asset_io.h"
#include "rules/rules_cvars.h"
#include "xr/hand_filter.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace warlok::game {

bool WarlokXrGame::init(render::Renderer* renderer,
                        render::TextureManager* tex_mgr,
                        render::MeshManager* mesh_mgr,
                        audio::AudioEngine* audio,
                        xr::IXrSession* xr_session) {
    renderer_ = renderer;
    tex_mgr_ = tex_mgr;
    mesh_mgr_ = mesh_mgr;
    audio_ = audio;
    xr_session_ = xr_session;

    // Single active ruleset in engine/: Run v2 (`warlok.Preset v2`, 13-card A..K draft, free win pick,
    // face-up-only monsters, diagonal movement, free spells, Straight+ burst, v2 rails, 2-talisman cashier, deck grid).
    warlok::rules::register_balance_cvars();
    warlok::rules::apply_run_v2_preset();
    WARLOK_LOG_INFO("WARLOK_PRESET v2 (Run v2 active)");

    if (!fonts_.init()) {
        WARLOK_LOG_WARN("FontBank init had missing faces");
    }
    loc_.load_po("zh-Hans", "loc/zh-Hans.po");
    card_faces_.init(tex_mgr_, &fonts_);

    // Retained dirty-flagged world-space UI panels (0 GPU work when clean)
    // Unreal's lid canvas (ULidScreenWidget::Width x Height): the glass's own 44.8 x 24 cm shape.
    lid_canvas_.init(tex_mgr_, &fonts_, 1680, 900);
    // The lid's other depths (its glass, its words, the rival's portrait): the same size, one quad each.
    lid_glass_canvas_.init(tex_mgr_, &fonts_, 1680, 900);
    lid_words_canvas_.init(tex_mgr_, &fonts_, 1680, 900);
    lid_float_canvas_.init(tex_mgr_, &fonts_, 1680, 900);
    // WARLOK_LID_FLAT=1 (a development switch, for a before / after on one build): no layers, the whole page painted on
    // the one canvas as it was before the layered glass; with WARLOK_LID_DEPTH="0 0 0" it is drawn where it was.
    if (!std::getenv("WARLOK_LID_FLAT")) lid_canvas_.set_layer_targets(&lid_glass_canvas_, &lid_words_canvas_, &lid_float_canvas_);
    tablet_canvas_.init(tex_mgr_, &fonts_, 1120, 720);
    placer_canvas_.init(tex_mgr_, &fonts_, 960, 300);
    menu_plaque_canvas_.init(tex_mgr_, &fonts_, 320, 120);
    inspect_canvas_.init(tex_mgr_, &fonts_, 800, 900);   // UpdateInspect's details widget
    detail_canvas_.init(tex_mgr_, &fonts_, 640, 860);    // UWarlokXRDetailWidget beside a held card
    vs_canvas_.init(tex_mgr_, &fonts_, 1920, 1080);      // the run widget's VS page on the near tablet
    lid_solid_canvas_.init(tex_mgr_, &fonts_, 4, 4);     // a white block the lid's overlays tint (carets, the road, the guide)
    lid_solid_canvas_.clear(ui::Color::rgba(255, 255, 255, 255));
    lid_solid_canvas_.commit();
    lid_stamp_canvas_.init(tex_mgr_, &fonts_, 128, 60);  // the floor map's WON stamp (64 x 30 on the lid, at 2 x)
    lid_stamp_canvas_.clear(ui::Color::hex(0x39FF88));
    {
        const ui::TextMask m = fonts_.render_text_mask(ui::FontRole::Pixel, 36, "WON", 3.0f, 0);
        lid_stamp_canvas_.draw_text_mask(m, (128 - m.w) / 2, (60 - m.h) / 2, ui::Color::hex(0x010402));
    }
    lid_stamp_canvas_.commit();
    blink_canvas_.init(tex_mgr_, &fonts_, 64, 64);       // the speech plate's diamond (FCanvas::Diamond, GoldHi)
    for (int dy = -30; dy <= 30; ++dy) {
        const int half = 30 - std::abs(dy);
        blink_canvas_.fill_rect({ 32 - half, 32 + dy, half * 2 + 1, 1 }, ui::Color::hex(0xF0D890));
    }
    blink_canvas_.commit();
    pause_canvas_.init(tex_mgr_, &fonts_, 1920, 1080);   // the XR pause menu page
    result_canvas_.init(tex_mgr_, &fonts_, 1920, 1080);  // a lost run's result pages
    start_page_painter();

    load_settings_and_records();
    // Unreal slot materials must be known before any mesh loads (MeshManager assigns them per primitive).
    if (mat_lib_.load("materials.json")) {
        // START's face on the shut title case (BriefcaseMenu Tick): an M_WarlokGlow MID, pure green, its Glow pulsed.
        render::MaterialDef glow;
        glow.path = "runtime:START_glow";
        glow.family_name = "M_WarlokGlow";
        glow.unlit = true;
        glow.two_sided = true;
        glow.vectors["Color"] = glm::vec4(0.05f, 1.0f, 0.03f, 1.0f);
        glow.scalars["Glow"] = 1.0f;
        const int start_glow = mat_lib_.add_runtime_material(std::move(glow));
        case_start_glow_ = { -1, start_glow }; // SM_Brief_StartButton slots: Gold, Lacquer (the face)
        build_board_materials();
        mesh_mgr_->set_material_library(&mat_lib_);
        renderer_->set_material_library(&mat_lib_);
    }
    // From here the frame thread hands its loading to two threads (docs/XR_PORT_AUDIT.md E4, E7, E8, E16): the asset loader's
    // worker reads, decodes and paints, and its results are committed a few a frame (game/asset_loader.h); the saves' file
    // writes and the log's sync to storage go to the file-writing thread (core/worker.h). The worker starts here and works
    // alongside the start-up loads below.
    start_asset_loader();
    load_core_assets();
    load_level_set();
    load_case();
    load_board();
    request_title_assets();

    // Dynamic 26-joint articulated glass hands + gold teacher hand (procedural, 0 UE EULA assets)
    for (int h = 0; h < 2; ++h) {
        std::array<glm::vec3, xr::kHandJointCount> j{};
        std::array<float, xr::kHandJointCount> r{};
        xr::synthesize_hand_joints(h, {0, 0, 0}, glm::quat(1, 0, 0, 0), 0.0f, 0.0f, j, r);
        render::build_procedural_hand_mesh(j, r, hand_verts_scratch_, hand_idx_scratch_);
        m_hand_mesh_[h] = mesh_mgr_->create_mesh(hand_verts_scratch_, hand_idx_scratch_, {}, true);
    }
    {
        std::array<glm::vec3, xr::kHandJointCount> j{};
        std::array<float, xr::kHandJointCount> r{};
        xr::synthesize_hand_joints(xr::kHandRight, {0, 0, 0}, glm::quat(1, 0, 0, 0), 0.2f, 0.0f, j, r);
        render::build_procedural_hand_mesh(j, r, hand_verts_scratch_, hand_idx_scratch_);
        m_teacher_hand_mesh_ = mesh_mgr_->create_mesh(hand_verts_scratch_, hand_idx_scratch_, {}, true);
    }

    // Apply persisted settings
    loc_.set_language(settings_.language);
    audio_->set_master_volume(settings_.master_vol);
    audio_->set_sfx_volume(settings_.sfx_vol);
    audio_->set_music_volume(settings_.music_vol);
    if (xr_session_) xr_session_->set_passthrough(settings_.passthrough);
    passthrough_asked_ = settings_.passthrough;

    // What a kept run opens on is asked for now, so CONTINUE finds its map, its cashier or the middle of its duel in.
    if (save_store_.has_saved_run()) {
        WarlokRun::FRunSave kept;
        if (save_store_.load_run(kept)) request_assets_for_run(kept.Run, &kept);
    }

    set_screen(XrScreen::Title);
    WARLOK_LOG_INFO("WarlokXrGame initialized (screen=%s, savedRun=%d, leftHand=%d)",
                    screen_name(), save_store_.has_saved_run() ? 1 : 0, settings_.left_handed ? 1 : 0);
    return true;
}

void WarlokXrGame::shutdown() {
    loader_.shutdown();
    {
        // What the pages' paints cost over the run (the direct ones are counted under WARLOK_PAINT_LOG only).
        auto log_paints = [this](const char* name, const ui::UiCanvas::PaintStats& st, bool deferred) {
            if (st.records == 0) return;
            if (!deferred) {   // WARLOK_PAINT_OFF with WARLOK_PAINT_LOG: the page as it was painted before
                WARLOK_LOG_INFO("WARLOK_PAINT total %s: painted %d times on the frame thread (%.1f ms in all, longest %.2f ms)",
                                name, st.records, st.record_ms, st.record_ms_max);
                return;
            }
            WARLOK_LOG_INFO("WARLOK_PAINT total %s: built %d times on the frame thread (%.1f ms in all, longest %.2f ms); painted %d times off it "
                            "(%.0f ms in all, longest %.1f ms): %d whole pages and %d rectangles, %.1f Mpx; taken in %.1f ms in all on the frame thread "
                            "(longest %.2f ms); a changed part was on screen the next frame %d times of %d (at the latest %d frames on), a whole "
                            "page %.1f frames on (at the latest %d)%s",
                            name, st.records, st.record_ms, st.record_ms_max, st.jobs, st.worker_ms, st.worker_ms_max, st.whole, st.rects,
                            st.px / 1e6, st.apply_ms, st.apply_ms_max, st.part_next, st.part_n, st.part_frames_max,
                            st.whole_n ? static_cast<double>(st.whole_frames_sum) / st.whole_n : 0.0, st.whole_frames_max,
                            page_painter_.verify() ? (st.verify_bad ? "; VERIFY FAILED" : "; verify: every rectangle matched the page painted whole") : "");
        };
        for (ui::UiCanvas* c : painted_canvases()) log_paints(c->name(), c->paint_stats(), c->deferred());
        for (const ui::UiCanvas* c : { &lid_glass_canvas_, &lid_words_canvas_, &lid_float_canvas_ }) log_paints(c->name(), c->paint_stats(), c->deferred());
        ui::UiCanvas::PaintStats all{};   // the duel's signs, together
        bool signs_deferred = false;
        for (const XrSign* sg : signs_) {
            const auto& st = sg->canvas.paint_stats();
            signs_deferred = signs_deferred || sg->canvas.deferred();
            all.records += st.records; all.jobs += st.jobs; all.whole += st.whole; all.rects += st.rects;
            all.record_ms += st.record_ms; all.worker_ms += st.worker_ms; all.apply_ms += st.apply_ms;
            all.record_ms_max = std::max(all.record_ms_max, st.record_ms_max);
            all.worker_ms_max = std::max(all.worker_ms_max, st.worker_ms_max);
            all.apply_ms_max = std::max(all.apply_ms_max, st.apply_ms_max);
            all.px += st.px; all.verify_bad += st.verify_bad;
            all.part_n += st.part_n; all.part_next += st.part_next; all.part_frames_max = std::max(all.part_frames_max, st.part_frames_max);
            all.whole_n += st.whole_n; all.whole_frames_sum += st.whole_frames_sum; all.whole_frames_max = std::max(all.whole_frames_max, st.whole_frames_max);
        }
        log_paints("the duel's signs", all, signs_deferred);
        if (const auto d = ui::UiCanvas::direct_totals(); d.n > 0) {
            WARLOK_LOG_INFO("WARLOK_PAINT total drawn on the frame thread, whole, where it is called (%s): %d times, %.1f ms in all, longest %.2f ms",
                            page_painter_.running() ? "the canvases with no painter" : "every canvas",
                            d.n, d.ms, d.ms_max);
        }
        page_painter_.stop();
    }
    telemetry_.stop_csv();
    save_store_.save_settings(settings_);
    core::io_worker().stop();   // every save asked for is on disk before the app goes; writes after this run in place
    card_faces_.shutdown();
    fonts_.shutdown();
}

void WarlokXrGame::load_settings_and_records() {
    const bool had_settings = save_store_.load_settings(settings_);
    // First-launch master volume: 0.5 per PICO Store PXRC R2001 (Playtest 29 decision; MUSIC 0.2, SOUND 1.0).
    // Read once on a launch with no settings saved yet; WARLOK_FIRST_MASTER_VOLUME overrides for a test launch.
    {
        static float first_master = 0.5f;
        if (const char* env = std::getenv("WARLOK_FIRST_MASTER_VOLUME")) first_master = std::clamp(static_cast<float>(std::atof(env)), 0.0f, 1.0f);
        core::CVarRegistry::instance().register_float("warlok.Audio.FirstLaunchMaster", first_master,
            "The master volume a first launch starts at (no settings saved yet): 0.5 = PICO store checklist (PXRC R2001).",
            &first_master);
        if (!had_settings) {
            settings_.master_vol = first_master;
            WARLOK_LOG_INFO("WARLOK_AUDIO first launch: master %.2f, music %.2f, sound %.2f (warlok.Audio.FirstLaunchMaster)", settings_.master_vol,
                            settings_.music_vol, settings_.sfx_vol);
        }
    }
    WARLOK_LOG_INFO("WARLOK_COACH loaded: %d of %d turns done, tips %s, the first match's rails %s%s", settings_.coach_turns, kCoachTurnsToLearn,
                    settings_.tips_enabled ? "on" : "off", settings_.tutorial_done ? "walked" : "not walked yet", had_settings ? "" : " (no settings saved yet)");
    // First launch: the game speaks the system's language when it has it (PICO Store PXRC R9007: the default language is the
    // system's). English and Simplified Chinese today; a saved choice always wins.
    if (!had_settings && !system_language_.empty()) {
        const std::string l = system_language_;
        if (l.rfind("zh", 0) == 0 && l.find("TW") == std::string::npos && l.find("HK") == std::string::npos && l.find("Hant") == std::string::npos) {
            settings_.language = "zh-Hans";
        }
        WARLOK_LOG_INFO("WARLOK_LOCALE first launch: the system's language is %s, the game's %s", l.c_str(), settings_.language.c_str());
    }
    // A kept table is the felt's height over the real floor and how far back you sit (Unreal's KEEP, WarlokXRPawn.cpp:806-816),
    // and the seat goes by it at every launch (xr/seat.h). The table itself never moves in the world: an offset saved by an
    // older build (it could hold the table 1.2 m away, out of reach at every launch; playtest 27's first session) is dropped.
    if (settings_.table_offset != glm::vec3(0.0f) || settings_.table_yaw_deg != 0.0f) {
        WARLOK_LOG_INFO("WARLOK_XRPLACE an older save's table offset (%.2f, %.2f, %.2f) m, turned %.0f, is dropped: place the table again",
                        settings_.table_offset.x, settings_.table_offset.y, settings_.table_offset.z, settings_.table_yaw_deg);
        settings_.table_offset = glm::vec3(0.0f);
        settings_.table_yaw_deg = 0.0f;
    }
    if (settings_.desk_felt_m < 0.30f || settings_.desk_felt_m > 1.40f) settings_.desk_felt_m = settings_.desk_back_m = 0.0f;
    settings_.desk_back_m = std::clamp(settings_.desk_back_m, -0.28f, 0.08f);
    if (xr_session_) xr_session_->set_desk({ settings_.desk_felt_m, settings_.desk_back_m });
    // EYE HEIGHT (warlok.XR.SeatEyeCm, loaded at BeginPlay from XRSeatEyeCm, WarlokXRPlayerController.cpp:593-596): 100-160 cm
    // in 5s, applied from the first seat, so a kept setting is the eye you sit at (the session starts at the game's 125).
    settings_.seat_height_m = std::clamp(std::round(settings_.seat_height_m * 20.0f) / 20.0f, 1.00f, 1.60f);
    if (xr_session_ && std::fabs(settings_.seat_height_m - 1.25f) > 0.001f) {
        xr_session_->adjust_eye_height(settings_.seat_height_m - 1.25f);
        WARLOK_LOG_INFO("WARLOK_XR_SEAT eye height %.0f cm (saved), applied", settings_.seat_height_m * 100.0f);
    }
    if (settings_.desk_felt_m > 0.0f) {
        WARLOK_LOG_INFO("WARLOK_XRPLACE the last session's table: the felt %.1f cm over the floor, the eye %.1f cm further back than the game's seat",
                        settings_.desk_felt_m * 100.0f, settings_.desk_back_m * 100.0f);
    }
    records_.Empty();
    if (!save_store_.load_records(records_) || records_.Num() < WarlokRun::NumStarterDecks) {
        records_.SetNum(WarlokRun::NumStarterDecks);
    }
}

void WarlokXrGame::load_core_assets() {
    // Gothic Hall3D & Tabletop Environment
    m_hall3d_       = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/Hall3D/SM_XRHall3D.glb");
    m_hall3d_props_ = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/Hall3D/SM_XRHall3DProps.glb");
    m_hall3d_glow_  = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/Hall3D/SM_XRHall3DGlow.glb");
    m_table_        = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRTable.glb");
    m_chair_        = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRChair.glb");
    m_armillary_    = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRArmillary.glb");
    m_fusion_drawer_= mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRFusionDrawer.glb");
    m_card_rest_    = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRCardRest.glb");

    // 3D Briefcase Hub props
    m_brief_base_    = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Base.glb");
    m_brief_lid_     = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Lid.glb");
    m_brief_start_   = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_StartButton.glb");
    m_brief_shutter_ = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_CashierShutter.glb");
    m_brief_map_     = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Map.glb");
    m_brief_stamp_   = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_MapStamp.glb");
    m_brief_deck_    = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Deck.glb");

    // Croupier chips & Hourglass
    m_chips_[0] = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Chip25.glb");
    m_chips_[1] = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Chip10.glb");
    m_chips_[2] = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Chip5.glb");
    m_chips_[3] = mesh_mgr_->load_glb("meshes/WarlokChess/Menu/Briefcase/SM_Brief_Chip1.glb");
    m_hg_plate_ = mesh_mgr_->load_glb("meshes/WarlokChess/Props/SM_PR_HgPlate.glb");
    m_hg_post_  = mesh_mgr_->load_glb("meshes/WarlokChess/Props/SM_PR_HgPost.glb");

    // All 11 Tiles3D terrain meshes
    static const char* kTileNames[WarlokCore::NumTerrainKinds] = {
        "SM_Tile_Normal", "SM_Tile_Mountain", "SM_Tile_Sea", "SM_Tile_Wasteland",
        "SM_Tile_Volcano", "SM_Tile_Labyrinth", "SM_Tile_Forest", "SM_Tile_Meadow",
        "SM_Tile_Dark", "SM_Tile_Toon", "SM_Tile_Crush"
    };
    for (int i = 0; i < WarlokCore::NumTerrainKinds; ++i) {
        m_tile_meshes_[i] = mesh_mgr_->load_glb(std::string("meshes/WarlokChess/Terrain/Tiles3D/") + kTileNames[i] + ".glb");
    }

    // Core PBR Textures (automatically prefer hardware ASTC .ktx2 when cooked!)
    t_hall_lightmap_ = tex_mgr_->load("textures/WarlokChessXR/Environment/Hall3D/LM_XRHall3D.png", false);
    t_duel_backdrop_ = tex_mgr_->load("textures/WarlokChess/Props/T_PR_DuelBackdrop.png", true);
    t_duel_floor_    = tex_mgr_->load("textures/WarlokChessXR/Environment/T_XRSet_Marble.png", true);
    t_table_wood_    = tex_mgr_->load("textures/WarlokChessXR/Environment/T_XRSet_TableTop.png", true);
    t_baize_         = tex_mgr_->load("textures/WarlokChess/Props/T_PR_Baize_D.png", true);
    t_brass_         = tex_mgr_->load("textures/WarlokChess/Props/T_PR_Brass_D.png", true);
    t_leather_       = tex_mgr_->load("textures/WarlokChess/Props/T_PR_Leather_D.png", true);
}

void WarlokXrGame::preload_duel_assets() {
    // This was up to 28 card faces painted and 28 rigs read, decoded and uploaded inside the PLAY press: the 6 s with no
    // frame as a duel loaded (docs/XR_PORT_AUDIT.md E4). Now it reads, paints and uploads nothing. What the duel shows
    // was asked of the asset loader when the run's map came up (request_run_assets); asking again here costs a lookup for
    // what is in or on its way, covers a run that changed since, and returns at once. The VS splash holds until the
    // duel's first pieces and cards are in (tick_and_render_impl).
    if (loader_.running()) {
        request_run_assets();
        return;
    }
    // The loader is switched off (WARLOK_LOAD_OFF, start_asset_loader): the preload as it was, for measuring against.
    auto warm_deck = [&](const TArray<WarlokCore::FCard>& deck) {
        const int cap = std::min<int>(deck.Num(), 14);
        for (int i = 0; i < cap; ++i) {
            card_faces_.get_card_face(deck[i]);
            if (WarlokCore::IsNumber(deck[i])) {
                const std::string rig = ui::monster_rig_id_for_card(deck[i]);
                mesh_mgr_->load_glb("meshes/WarlokChess/Monsters/" + rig + "/SK_Mon_" + rig + ".glb");
            }
        }
    };
    warm_deck(run_.Deck);
    warm_deck(WarlokRun::RivalDeck(run_));
}

// ---- Loads off the frame thread: what to ask for, and when (game/asset_loader.h) ----------------------------------------
//
// What is asked for, and no more than that (everything asked for is memory held to the end of the session, and most
// cards in a hand are fused or never played: they never stand on the board as themselves):
//   your card's face    when the card is in your hand or among your next draws (the old preload painted 14 of your deck);
//   a card's figure     (its rig or statue, that figure's textures and its clips) when the card is about to be played:
//                       yours when your hand has it (picked up, or chosen), the rival's when its next move plays it;
//   the rival's cards   stay face down in its hand: a face, a figure, a fused card's art only for what its next move
//                       plays (the rival's move is worked out a step ahead: top_up_duel_requests);
//   a fusion            its face and its figure when the drawer starts to shut on the cards laid in it;
//   a piece's figure    when the piece is on the board (a kept duel, the leaders of a new one);
//   the board           the slabs of the table's own map, the props, the duel room: when the run's map comes up;
//   a page's images     when the run reaches the page before it;
//   a page of ten faces or a pack's cards: when the button that opens them is pointed at.

namespace {

// The tip a hand touches with: the index fingertip, or a controller's own point.
glm::vec3 fingertip_world(const warlok::xr::HandState& h) { return h.joints_valid ? h.index_tip : h.pinch_pos; }
constexpr int kDeckAheadAtStart = 9;   // with a hand of 5, the 14 cards a deck the old preload warmed
// During a duel: the faces of the next draws, a whole hand's worth. The hand is drawn back up to full every turn (playtest 26),
// so a turn that spent five cards (a fusion, a burn) draws five, and with only 2 ahead the other three were painted on the frame
// thread as they were dealt (40 to 48 ms frames in the 2026-12-05 bot run).
int deck_ahead_in_duel() { return std::max(2, static_cast<int>(WarlokCore::GHandSize)); }
constexpr float kAskBudgetMs = 0.3f;   // the frame thread's own share of asking (looking a card's files up), a frame

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}

void WarlokXrGame::start_asset_loader() {
    // WARLOK_LOAD_OFF=1 (a development switch, for a before / after on one build): no worker and no file-writing thread;
    // every load, upload, save and log sync runs on the frame thread and waits, and the duel preloads inside the PLAY
    // press, all as before this loader.
    if (std::getenv("WARLOK_LOAD_OFF")) {
        tex_mgr_->set_defer_uploads(false);
        WARLOK_LOG_WARN("WARLOK_LOAD off (WARLOK_LOAD_OFF): everything loads on the frame thread, as it did before the asset loader");
        return;
    }
    core::io_worker().start();
    loader_.init({ tex_mgr_, mesh_mgr_, mat_lib_.loaded() ? &mat_lib_ : nullptr, &card_faces_, &fonts_, xr_session_ });
}

// True when this was asked for before (with hold, if hold is wanted now): nothing to do again.
bool WarlokXrGame::asked_before(const std::string& key, bool hold) {
    auto it = asked_.find(key);
    if (it != asked_.end() && (it->second || !hold)) return true;
    asked_[key] = hold;
    return false;
}

// Asking for a card or a piece means looking its files up (which figure it wears, whether its art exists): a few file
// probes each, on the frame thread. A screen change asks for dozens at once, so they are queued here and worked off a
// little a frame (drain_asks), the ones a screen waits for first.
void WarlokXrGame::queue_ask(bool now, bool hold, std::function<void()> fn) {
    if (hold) ++asks_held_;
    (now ? asks_now_ : asks_later_).push_back({ std::move(fn), hold });
}

void WarlokXrGame::drain_asks() {
    if (asks_now_.empty() && asks_later_.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    while (!asks_now_.empty() || !asks_later_.empty()) {
        auto& q = !asks_now_.empty() ? asks_now_ : asks_later_;
        LoadAsk a = std::move(q.front());
        q.pop_front();
        a.run();                                    // its requests are with the loader (and held there) ...
        if (a.hold && asks_held_ > 0) --asks_held_; // ... before it stops counting here
        if (ms_since(t0) >= kAskBudgetMs) break;
    }
    ask_ms_max_ = std::max(ask_ms_max_, ms_since(t0));
}

// The figure a piece wears, by piece_look's own choice of files. A set spell or trap is placed with a figure it never
// shows (it is drawn as a card's back): the mesh alone, without its materials' textures.
void WarlokXrGame::request_figure(const WarlokRun::FRunState& run, const WarlokCore::FPiece& p, AssetLoader::Pri pri, bool hold) {
    const PieceFigure f = piece_figure(p, run);
    const bool shown = !WarlokCore::IsSetCard(p);
    if (f.rigged) {
        if (shown) loader_.request_rig(f.rig_id, pri, hold);
        else loader_.request_mesh(f.rig_path, pri, hold, false);
    } else if (!f.statue.empty()) {
        loader_.request_mesh(f.statue, pri, hold, shown);
    }
}

// A piece on the board: its figure, and its card's face for its details and its battle.
void WarlokXrGame::ask_piece_assets(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FPiece& p, AssetLoader::Pri pri, bool hold) {
    std::string key = "p:" + std::to_string(static_cast<int>(p.Kind)) + ":" + std::to_string(p.Owner) + ":";
    if (p.Kind == WarlokCore::EPieceKind::Leader) key += std::to_string(run->Node) + ":" + std::to_string(static_cast<int>(run->Starter));
    if (p.bHasCard) key += ui::CardFaceCache::face_key(p.Card);
    if (p.bFusion) for (const auto& c : p.FusionCards) key += "+" + ui::CardFaceCache::face_key(c);
    if (asked_before(key, hold)) return;
    queue_ask(pri == AssetLoader::Pri::Now, hold, [this, run, p, pri, hold] {
        request_figure(*run, p, pri, hold);
        if (p.bHasCard) loader_.request_card_face(p.Card, AssetLoader::Pri::Soon, false);
        if (p.bFusion && p.FusionCards.Num() >= 2) loader_.request_fusion_face(p.FusionCards, AssetLoader::Pri::Soon, false);
    });
}

// A card in a hand or among the next draws: its face.
void WarlokXrGame::ask_card_assets(const WarlokCore::FCard& card, AssetLoader::Pri pri, bool hold) {
    if (asked_before("c:" + ui::CardFaceCache::face_key(card), hold)) return;
    queue_ask(pri == AssetLoader::Pri::Now, hold, [this, card, pri, hold] { loader_.request_card_face(card, pri, hold); });
}

// A card about to be played: the figure of the piece it becomes, as the rules make that piece (a number card a monster,
// a royal a set spell or trap).
void WarlokXrGame::ask_card_figure(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FCard& card, int owner, AssetLoader::Pri pri) {
    if (asked_before("f:" + std::to_string(owner) + ":" + ui::CardFaceCache::face_key(card), false)) return;
    queue_ask(pri == AssetLoader::Pri::Now, false, [this, run, card, owner, pri] {
        WarlokCore::FPiece p;
        p.Owner = owner;
        p.bHasCard = true;
        p.Card = card;
        if (WarlokCore::IsNumber(card)) {
            p.Kind = WarlokCore::EPieceKind::Monster;
            p.Moves = WarlokCore::CardMoveSet(card);
            p.Element = WarlokCore::CardElement(card);
        } else {
            p.Kind = WarlokCore::IsTrapCard(card) ? WarlokCore::EPieceKind::Trap : WarlokCore::EPieceKind::Spell;
            p.Moves = WarlokCore::MoveSets::None;
            p.bFaceDown = true;
        }
        request_figure(*run, p, pri, false);
    });
}

// A fusion being laid out: its face (the stack over the drawer shows it) and the figure the fused monster will wear.
void WarlokXrGame::request_fusion_assets(const TArray<WarlokCore::FCard>& cards, int owner, AssetLoader::Pri pri) {
    WarlokCore::FFusionResult fr;
    if (cards.Num() < 2 || !WarlokCore::FusionResult(cards, fr)) return;
    loader_.request_fusion_face(cards, pri, false);
    WarlokCore::FPiece p;
    p.Owner = owner;
    p.Kind = WarlokCore::EPieceKind::Monster;
    p.Name = fr.Name;
    p.BaseAtk = fr.Atk;
    p.BaseDef = fr.Def;
    p.Moves = fr.Moves;
    p.Element = fr.Element;
    p.bFusion = true;
    p.FusionHand = fr.Hand;
    p.FusionCards = cards;
    request_figure(run_, p, pri, false);
}

// Start-up, in the background: the textures of the materials every mesh loaded so far is drawn with, which were loaded
// inside each mesh's first draw before (the open case, the chips, the duel's props; the title's first frame still loads
// what it shows itself, as it always did: nothing is on show before it). Not the board's slabs: those depend on the map
// (request_board_assets). And the level's own material lists, the case's felts, START's glow, the duel room's dome and
// floor, and the images the lid's pages show.
void WarlokXrGame::request_title_assets() {
    if (!loader_.running()) return;
    using Pri = AssetLoader::Pri;
    // Skipped in the sweep: the slabs (per map), and the level's meshes (asked for below with the level's own lists,
    // which replace some of their slots).
    std::vector<render::MeshId> skip;
    for (const auto& kind : board_.tile) for (render::MeshId t : kind) skip.push_back(t);
    for (const auto& ld : level_draws_) skip.push_back(ld.mesh);
    for (size_t id = 1; id < mesh_mgr_->mesh_count(); ++id) {
        if (std::find(skip.begin(), skip.end(), static_cast<render::MeshId>(id)) != skip.end()) continue;
        loader_.request_mesh_materials(static_cast<render::MeshId>(id), nullptr, Pri::Soon, false);
        if (const render::Mesh* m = mesh_mgr_->get(static_cast<render::MeshId>(id))) {
            for (const auto& sm : m->submeshes) board_materials_.push_back(sm.material);
        }
    }
    for (const auto& ld : level_draws_) loader_.request_mesh_materials(ld.mesh, ld.src ? &ld.src->materials : nullptr, Pri::Soon, false);
    for (const auto& felt : case_felt_mat_) for (int m : felt) loader_.request_material(m, Pri::Soon, false);
    for (int m : case_start_glow_) loader_.request_material(m, Pri::Soon, false);
    for (int m : duel_dome_mat_) loader_.request_material(m, Pri::Soon, false);
    for (int m : duel_floor_mat_) loader_.request_material(m, Pri::Soon, false);
    for (const std::string& path : menu_page_images()) loader_.request_image(path, Pri::Soon, false);

    // What a duel's props draw with, kept for request_board_assets: the same meshes' materials, the duel room's, and
    // every material made at runtime (a variant exists because something draws with it: the markers, the rings, the ghosts).
    for (int m : duel_dome_mat_) board_materials_.push_back(m);
    for (int m : duel_floor_mat_) board_materials_.push_back(m);
    board_materials_.push_back(props_.gold_mat);
    board_materials_.push_back(card_core_mat_);
    for (size_t i = 0; i < mat_lib_.size(); ++i) {
        const render::MaterialDef* d = mat_lib_.get(static_cast<int>(i));
        if (d && d->path.rfind("runtime:", 0) == 0) board_materials_.push_back(static_cast<int>(i));
    }
    std::sort(board_materials_.begin(), board_materials_.end());
    board_materials_.erase(std::unique(board_materials_.begin(), board_materials_.end()), board_materials_.end());
}

// The board a duel draws, for the map it is played on: each square's slab as render_board picks and dresses it, and
// everything else a duel draws with (asked for at start-up; here it goes ahead of the queue, and the duel waits for it).
// Also the two things a duel's battles show that no card or piece names: the face of "no card" (a leader's side of a
// battle) and the battle's glow.
void WarlokXrGame::request_board_assets(const WarlokCore::FState& s, AssetLoader::Pri pri, bool hold) {
    if (!loader_.running()) return;
    for (int y = 0; y < 7; ++y) {
        for (int x = 0; x < 7; ++x) {
            std::string path;
            const render::MeshId m = board_tile_mesh_in(s, x, y, &path);
            const bool dark = ((x + y) % 2) == 0;
            auto ov = tile_overrides_.find(path);
            loader_.request_mesh_materials(m, ov != tile_overrides_.end() ? &ov->second[dark ? 1 : 0] : nullptr, pri, hold);
        }
    }
    for (int m : board_materials_) loader_.request_material(m, pri, hold);
    loader_.request_card_face(WarlokCore::FCard{}, AssetLoader::Pri::Soon, false);
    loader_.request_texture("ui_art/DS/radial.png", true, AssetLoader::Pri::Soon, false);
}

// A page of a deck as the lid's "your cards" page lays it out (BuildCards: by suit, then rank, ten a page): its faces.
void WarlokXrGame::request_deck_page_faces(const TArray<WarlokCore::FCard>& deck, int page, AssetLoader::Pri pri) {
    if (!loader_.running() || page < 0) return;
    std::vector<int> order(static_cast<size_t>(deck.Num()));
    for (int i = 0; i < deck.Num(); ++i) order[static_cast<size_t>(i)] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return deck[a].Suit != deck[b].Suit ? static_cast<int>(deck[a].Suit) < static_cast<int>(deck[b].Suit) : deck[a].Rank < deck[b].Rank;
    });
    const int per = 10, first = page * per, last = std::min(static_cast<int>(order.size()), first + per);
    for (int i = first; i < last; ++i) {
        const WarlokCore::FCard card = deck[order[static_cast<size_t>(i)]];
        if (asked_before("c:" + ui::CardFaceCache::face_key(card), false)) continue;
        queue_ask(pri == AssetLoader::Pri::Now, false, [this, card, pri] { loader_.request_card_face(card, pri, false); });
    }
}

// The menus, every frame. A page that shows ten faces at once, or a pack's cards, is known a moment before it opens: when
// the button that opens it is pointed at (the press comes after). Only then: a face is 3 MB twice (its texture and the
// copy the lid's pages draw) and is never given back.
void WarlokXrGame::top_up_menu_requests() {
    if (!loader_.running()) return;
    const std::string& hov = hovered_btn_id_;
    std::string sig;
    if (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward) {
        sig = std::string(screen_ == XrScreen::Draft ? "draft:" : "reward:") + std::to_string(run_.DraftRound) + ":" +
              std::to_string(run_.PickOffer.Num()) + ":" + std::to_string(run_.Deck.Num());
        if (sig != menu_req_sig_) {
            for (const auto& c : run_.PickOffer) loader_.request_card_face(c, AssetLoader::Pri::Now, false);
            for (const auto& c : run_.Deck) loader_.request_card_face(c, AssetLoader::Pri::Now, false);
        }
    } else if (screen_ == XrScreen::DeckPick) {
        // Preload page 0 of the highlighted deck (or default deck 0 as soon as DeckPick opens) so DeckPick -> DeckView never stalls.
        const int idx = (hov.rfind("deck_open_", 0) == 0) ? std::atoi(hov.c_str() + 10) : 0;
        sig = "pick:" + std::to_string(idx);
        if (sig != menu_req_sig_) {
            auto decks = WarlokRun::PlayerStarterDecks();
            if (idx >= 0 && idx < decks.Num()) request_deck_page_faces(WarlokRun::ThemedDeck(decks[idx], TEXT("p0")), 0, AssetLoader::Pri::Now);
        }
    } else if (screen_ == XrScreen::DeckView || screen_ == XrScreen::Shop || screen_ == XrScreen::Map) {
        const bool burn_page = screen_ == XrScreen::Shop && burn_mode_;
        const bool on_cards = screen_ == XrScreen::DeckView || burn_page;
        // The cards page's own source (briefcase_screens.cpp BuildCards): the picked deck, the duel's draw pile, or the run's deck.
        auto source = [&]() -> TArray<WarlokCore::FCard> {
            auto decks = WarlokRun::PlayerStarterDecks();
            const bool pickable = !burn_page && screen_ == XrScreen::DeckView && deck_view_from_pick_ && decks.Num() > 0;
            if (pickable) return WarlokRun::ThemedDeck(decks[std::clamp(selected_deck_idx_, 0, decks.Num() - 1)], TEXT("p0"));
            return return_screen_ == XrScreen::Duel && screen_ == XrScreen::DeckView ? duel_.Players[0].Deck : run_.Deck;
        };
        if (on_cards) {
            if (!burn_page && !deck_view_from_pick_) {
                // Run v2 whole-deck 4x13 grid shows every card at once: preload all deck faces asynchronously.
                const auto src = source();
                sig = "deckgrid:" + std::to_string(src.Num());
                if (sig != menu_req_sig_) {
                    for (const auto& c : src) loader_.request_card_face(c, AssetLoader::Pri::Now, false);
                }
            } else {
                const int turn = hov == "deck_next" ? 1 : hov == "deck_prev" ? -1 : 0;
                sig = "cards:" + std::to_string(burn_page) + ":" + std::to_string(deck_view_from_pick_ ? selected_deck_idx_ : -1) + ":" +
                      std::to_string(deck_view_page_ + turn);
                if (sig != menu_req_sig_) request_deck_page_faces(source(), deck_view_page_ + turn, AssetLoader::Pri::Now);
            }
        } else if (hov == "deck_view") {
            sig = "deckhover:" + std::to_string(run_.Deck.Num());
            if (sig != menu_req_sig_) {
                for (const auto& c : run_.Deck) loader_.request_card_face(c, AssetLoader::Pri::Now, false);
            }
        } else if (screen_ == XrScreen::Shop && hov == "shop_burn_toggle") {
            sig = "burn";
            if (sig != menu_req_sig_) request_deck_page_faces(run_.Deck, 0, AssetLoader::Pri::Now);
        } else if (screen_ == XrScreen::Shop && hov.rfind("shop_sel_pack_", 0) == 0) {
            sig = hov;
            const int idx = std::atoi(hov.c_str() + 14);
            if (sig != menu_req_sig_ && idx >= 0 && idx < run_.Packs.Num()) {
                for (const auto& c : run_.Packs[idx].Cards) loader_.request_card_face(c, AssetLoader::Pri::Now, false);
            }
        }
    }
    menu_req_sig_ = sig;
}

// A duel as it stands. What its first frame shows goes first and, with hold_start, is what the VS splash waits for: the
// pieces on the board and your hand's faces. Then the faces of your next draws. (The rival's hand is face down.)
void WarlokXrGame::request_duel_state_assets(const std::shared_ptr<const WarlokRun::FRunState>& run, const WarlokCore::FState& s, bool hold_start,
                                             int deck_ahead) {
    if (!loader_.running()) return;
    using Pri = AssetLoader::Pri;
    for (int32 i = 0; i < s.Pieces.Num(); ++i) ask_piece_assets(run, s.Pieces[i], Pri::Now, hold_start);
    for (const auto& c : s.Players[0].Hand) ask_card_assets(c, Pri::Now, hold_start);
    for (int k = 0; k < deck_ahead && k < s.Players[0].Deck.Num(); ++k) ask_card_assets(s.Players[0].Deck[k], Pri::Soon, false);
}

// The images the run's tablet pages draw (the VS splash, the boss's words, a result, the ending): decoded ahead of the
// page that shows them, since FontBank::load_cpu_image inside a page repaint is a decode on the frame thread (E8).
void WarlokXrGame::request_page_images(const WarlokRun::FRunState& run) {
    if (!loader_.running()) return;
    // Ahead of the queue: the page is a press away, and it can't wait as the duel behind the VS splash can.
    for (const std::string& path : run_page_images(run)) loader_.request_image(path, AssetLoader::Pri::Now, false);
}

// The cashier's cards: their faces are on the lid's page and in the case the moment it opens. A pack stays sealed (a
// card's back) until it is bought, and your deck's burn page is a press away: both are asked for when pointed at
// (top_up_menu_requests).
void WarlokXrGame::request_shop_assets(const WarlokRun::FRunState& run) {
    if (!loader_.running()) return;
    for (const auto& o : run.Offers) loader_.request_card_face(o.Card, AssetLoader::Pri::Now, false);
}

// A run on its map, at its cashier, or kept in the middle of a duel (kept: the save it was read from).
void WarlokXrGame::request_assets_for_run(const WarlokRun::FRunState& run, const WarlokRun::FRunSave* kept) {
    if (!loader_.running() || !WarlokRun::IsRunActive(run)) return;
    const auto t0 = std::chrono::steady_clock::now();
    const size_t before = loader_.pending() + asks_now_.size() + asks_later_.size();
    request_page_images(run);
    const auto shared = std::make_shared<const WarlokRun::FRunState>(run);
    if (kept && kept->bHasDuel && kept->Duel.Node == run.Node && !kept->Duel.State.IsOver()) {
        request_board_assets(kept->Duel.State, AssetLoader::Pri::Now, true);
        request_duel_state_assets(shared, kept->Duel.State, true, kDeckAheadAtStart);
    } else {
        if (run.Phase == WarlokRun::EPhase::Shop) request_shop_assets(run);
        const bool duel_ahead = run.Phase == WarlokRun::EPhase::Map || run.Phase == WarlokRun::EPhase::Dialogue ||
                                run.Phase == WarlokRun::EPhase::Duel || run.Phase == WarlokRun::EPhase::Shop;
        if (duel_ahead && run.Node >= 0 && run.Node < WarlokRun::NumNodes()) {
            // The deal the next duel opens with: MakeDuel is a function of the run alone (its seed, its deck, its table), so
            // this is the deal begin_current_node_duel will make, lessons included. At the cashier the deck can still change:
            // nothing is held for it there, and the map asks again.
            WarlokCore::FState preview = WarlokRun::MakeDuel(run);
            if (settings_.tips_enabled && !settings_.tutorial_done && run.Node == 0 && !handsim_mode_) WarlokCore::RailDeal(preview);
            const bool hold = run.Phase != WarlokRun::EPhase::Shop;
            request_board_assets(preview, AssetLoader::Pri::Now, hold);
            request_duel_state_assets(shared, preview, hold, kDeckAheadAtStart);
        }
    }
    const size_t after = loader_.pending() + asks_now_.size() + asks_later_.size();
    if (after > before) {
        WARLOK_LOG_INFO("WARLOK_LOAD asked for a run's assets in %.2f ms on the frame thread: %zu new requests (%zu cards and pieces still to look up, %.1f ms a frame)",
                        ms_since(t0), after - before, asks_now_.size() + asks_later_.size(), kAskBudgetMs);
    }
}

void WarlokXrGame::request_run_assets() {
    request_assets_for_run(run_, nullptr);
}

// A duel just ended: what follows it is known now, a few seconds before it is shown (the result plays first). The
// cashier's stock comes from RecordDuel, a function of the run and the finished duel: worked out on a copy of the run.
void WarlokXrGame::request_after_duel_assets() {
    if (!loader_.running() || !WarlokRun::IsRunActive(run_) || !duel_.IsOver()) return;
    WARLOK_LOG_INFO("WARLOK_LOAD this duel: the rival's next move worked out a step ahead in %.2f ms at the longest; looking up cards and pieces took %.2f ms of a frame at the longest",
                    rival_peek_ms_max_, ask_ms_max_);
    rival_peek_ms_max_ = 0.0f;
    ask_ms_max_ = 0.0f;
    WarlokRun::FRunState after = run_;
    WarlokRun::RecordDuel(after, duel_, duel_player_fusions_, duel_player_best_hand_);
    request_page_images(after);
    if (after.Phase == WarlokRun::EPhase::Shop) request_shop_assets(after);
    if (after.Phase == WarlokRun::EPhase::Summary) {
        // The ending's stats page shows your five strongest monsters (run_screens.cpp: the deck by attack, royals last).
        std::vector<WarlokCore::FCard> best(after.Deck.begin(), after.Deck.end());
        const auto score = [](const WarlokCore::FCard& k) { return WarlokCore::IsRoyal(k) ? -1 : WarlokCore::MonsterAtk(k); };
        std::stable_sort(best.begin(), best.end(), [&](const auto& a, const auto& b) { return score(a) > score(b); });
        for (int i = 0; i < 5 && i < static_cast<int>(best.size()); ++i) loader_.request_card_face(best[static_cast<size_t>(i)], AssetLoader::Pri::Soon, false);
    }
}

// Every frame of a duel, what the next moment will show:
//   when a hand, a deck or the board changed: the new pieces' figures, the drawn cards' faces and those of the next draws;
//   when a square's terrain changed: its new slab;
//   the card your hand has (picked up, or chosen): the figure it becomes when played;
//   the fusion laid in the drawer, as the drawer starts to shut: its result card and the fused monster's figure;
//   on the rival's turn: what its next move plays. The rival acts 0.55 s after its last step with no other notice, and its
//   choice (WarlokCore::AINextAction, or the lessons' script) is a function of the duel as it stands: the same call a step
//   early names the card it plays: its face and its figure, a spell's face, or a fusion's result, figure and fused art.
void WarlokXrGame::top_up_duel_requests() {
    if (!loader_.running()) return;
    using Pri = AssetLoader::Pri;
    uint64_t sig = static_cast<uint64_t>(duel_.Pieces.Num()) * 1000003ull + static_cast<uint64_t>(duel_.NextId);
    for (int pl = 0; pl < 2; ++pl) {
        sig = sig * 131ull + static_cast<uint64_t>(duel_.Players[pl].Hand.Num()) * 64ull + static_cast<uint64_t>(duel_.Players[pl].Deck.Num());
    }
    uint64_t terrain = 1469598103934665603ull;
    for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) terrain = (terrain ^ static_cast<uint64_t>(WarlokCore::TerrainAt(duel_, x, y))) * 1099511628211ull;
    const bool changed = sig != duel_req_sig_ || terrain != duel_terrain_sig_;
    std::shared_ptr<const WarlokRun::FRunState> shared;
    auto run_now = [&]() -> const std::shared_ptr<const WarlokRun::FRunState>& {
        if (!shared) shared = std::make_shared<const WarlokRun::FRunState>(run_);
        return shared;
    };
    if (changed) {
        if (terrain != duel_terrain_sig_) request_board_assets(duel_, Pri::Now, false);
        request_duel_state_assets(run_now(), duel_, false, deck_ahead_in_duel());
        duel_req_sig_ = sig;
        duel_terrain_sig_ = terrain;
    }

    // The card your hand has: carrying it to a square takes longer than its figure takes to load.
    const auto& hand = duel_.Players[0].Hand;
    const int on_cards[2] = { dragging_card_idx_, selected_hand_idx_ };
    if (changed || on_cards[0] != hand_on_[0] || on_cards[1] != hand_on_[1]) {
        for (int k = 0; k < 2; ++k) {
            hand_on_[k] = on_cards[k];
            if (on_cards[k] >= 0 && on_cards[k] < hand.Num()) ask_card_figure(run_now(), hand[on_cards[k]], 0, Pri::Now);
        }
    }

    // The fusion's result card rises once the drawer has shut on the staged cards (about half a second after it is let
    // go), and the fused monster stands when the stack is played: asked for as the drawer starts to shut, not for every
    // card laid in on the way (each fusion's face is its own 3 MB twice).
    std::string tray_sig;
    if (!drawer_open_ && drawer_card_ids_.size() >= 2) for (const auto& id : drawer_card_ids_) tray_sig += id + ",";
    if (tray_sig != fusion_req_sig_) {
        fusion_req_sig_ = tray_sig;
        TArray<WarlokCore::FCard> tray;
        for (const auto& id : drawer_card_ids_) {
            for (const auto& c : hand) if (ui::fstr_to_utf8(c.Id) == id) tray.Add(c);
        }
        if (!tray_sig.empty() && tray.Num() >= 2) request_fusion_assets(tray, 0, Pri::Now);
    }

    // The rival's next move, a step ahead.
    if (screen_ == XrScreen::Duel && duel_.Current == 1 && !duel_.IsOver()) {
        const uint64_t step = (static_cast<uint64_t>(duel_.Turn) << 32) ^ (static_cast<uint64_t>(duel_action_count_) << 1) ^ 1ull;
        if (step != rival_peek_sig_) {
            rival_peek_sig_ = step;
            const auto t0 = std::chrono::steady_clock::now();
            WarlokCore::FAction act{};
            if (!rails_on() || !WarlokCore::RailRivalAction(duel_, act)) act = WarlokCore::AINextAction(duel_);
            rival_peek_ms_max_ = std::max(rival_peek_ms_max_, ms_since(t0));
            const auto& theirs = duel_.Players[1].Hand;
            auto card_of = [&](const FString& id) -> const WarlokCore::FCard* {
                for (const auto& c : theirs) if (c.Id == id) return &c;
                return nullptr;
            };
            using T = WarlokCore::EActionType;
            if (act.Type == T::Summon || act.Type == T::SetTrap || act.Type == T::SetSpell || act.Type == T::Spell) {
                if (const WarlokCore::FCard* c = card_of(act.CardId)) {
                    if (act.Type != T::Spell) ask_card_figure(run_now(), *c, 1, Pri::Now);
                    ask_card_assets(*c, Pri::Now, false);   // shown when it is played face up, or cast
                }
            } else if (act.Type == T::Fuse) {
                TArray<WarlokCore::FCard> cards;
                for (const auto& id : act.CardIds) if (const WarlokCore::FCard* c = card_of(id)) cards.Add(*c);
                if (cards.Num() >= 2) {
                    request_fusion_assets(cards, 1, Pri::Now);
                    // The fused cards fly in as their art (spawn_fusion_slam, duel_plates.cpp): no face of theirs was ever
                    // painted, so the art is not in the frame thread's bank yet.
                    for (const auto& c : cards) {
                        const ui::CardFaceCache::FaceSpec spec = card_faces_.face_spec(c);
                        if (!spec.art.empty() && io::asset_exists(spec.art)) loader_.request_image(spec.art, Pri::Now, false);
                        else ask_card_assets(c, Pri::Now, false);   // no art of its own: the slam shows its face
                    }
                }
            }
        }
    } else if (duel_.Current != 1) {
        rival_peek_sig_ = 0;
    }
}

// A page opened over another (Settings, Credits, a deck's cards, placement) remembers where it came from, and so does a
// page opened from it: BACK goes one step, every time. One shared return screen made Settings -> Credits -> BACK ->
// BACK go round between the two for ever (docs/XR_PORT_AUDIT.md D3).
void WarlokXrGame::open_sub_screen(XrScreen s) {
    const bool sub = screen_ == XrScreen::Settings || screen_ == XrScreen::Credits || screen_ == XrScreen::DeckView ||
                     screen_ == XrScreen::TablePlacement;
    if (!sub) return_stack_.clear();                    // from a page of the game itself: a fresh trail
    else if (return_stack_.size() < 8) return_stack_.push_back(return_screen_);
    return_screen_ = screen_;
    set_screen(s);
}

void WarlokXrGame::close_sub_screen() {
    const XrScreen to = return_screen_;
    if (!return_stack_.empty()) { return_screen_ = return_stack_.back(); return_stack_.pop_back(); }
    set_screen(to);
}

const char* WarlokXrGame::screen_name() const {
    if (pause_open_) return "Pause";
    if (placing_over_) return "TablePlacement";   // the placement step over the screen under it
    switch (screen_) {
        case XrScreen::Title:          return "Title";
        case XrScreen::DeckPick:       return "DeckPick";
        case XrScreen::Draft:          return "Draft";
        case XrScreen::Reward:         return "Reward";
        case XrScreen::DeckView:       return "DeckView";
        case XrScreen::Map:            return "Map";
        case XrScreen::VsSplash:       return "VsSplash";
        case XrScreen::Dialogue:       return "Dialogue";
        case XrScreen::Duel:           return "Duel";
        case XrScreen::DuelResult:     return "DuelResult";
        case XrScreen::Shop:           return "Cashier";
        case XrScreen::PackReveal:     return "PackReveal";
        case XrScreen::Summary:        return "Summary";
        case XrScreen::Defeat:         return "Defeat";
        case XrScreen::Settings:       return "Settings";
        case XrScreen::Credits:        return "Credits";
        case XrScreen::TablePlacement: return "TablePlacement";
    }
    return "Unknown";
}

void WarlokXrGame::sync_music_for_screen() {
    if (!audio_) return;
    switch (screen_) {
        case XrScreen::Title:
        case XrScreen::DeckPick:
        case XrScreen::Draft:
        case XrScreen::DeckView:
        case XrScreen::Map:
        case XrScreen::Settings:
        case XrScreen::Credits:
        case XrScreen::TablePlacement:
            audio_->play_music("MUS_Title", 1.5f);
            break;
        case XrScreen::Reward:
        case XrScreen::Shop:
        case XrScreen::PackReveal:
            audio_->play_music("MUS_Cashier", 1.5f);
            break;
        case XrScreen::VsSplash:
        case XrScreen::Dialogue:
        case XrScreen::Duel:
        case XrScreen::DuelResult: {
            // Playtest 13 (warlok.Music.OneMatchTrack = 1): one calm track for every match (MUS_Match).
            audio_->play_music("MUS_Match", 1.5f);
            break;
        }
        case XrScreen::Summary:
        case XrScreen::Defeat:
            audio_->play_music("MUS_Match", 1.5f);
            break;
    }
}

void WarlokXrGame::set_screen(XrScreen next) {
    // (The near tablet is placed when it goes from hidden to shown, not on a page change while it stays up:
    // update_tablet_place, WarlokXRTable.cpp:738-745.)
    vs_dirty_ = true;
    // A new lid page types in (ShowPage bRetype): not the main menu nor pick pages (their cards slide in).
    if (next != screen_ && next != XrScreen::Title && next != XrScreen::DeckPick && next != XrScreen::Draft && next != XrScreen::Reward) {
        lid_retype_t_ = 0.2f; lid_page_new_ = true;
    }
    if (next == XrScreen::Draft || next == XrScreen::Reward) {
        pick_anim_t_ = settings_.reduced_motion ? 1.0f : 0.0f;
    }
    // Back on the title from a run, the case shuts (START opens it again); from the title's own pages (deck pick, a
    // deck's cards, settings, credits) it stays open on the main menu.
    if (next == XrScreen::Title && screen_ != XrScreen::DeckPick && screen_ != XrScreen::DeckView &&
        screen_ != XrScreen::Settings && screen_ != XrScreen::Credits && screen_ != XrScreen::Title) {
        title_case_open_ = false;
    }
    const std::string screen_was = screen_name();
    screen_ = next;
    // What this screen, and the ones it leads to, will show is asked of the loader now, not at the press that needs it
    // (game/asset_loader.h): the run's next duel from its map, its boss's words or its cashier; the cashier's stock and
    // the pages that follow a duel as soon as the duel is over. One line says what was still out at the change.
    loader_.note_screen(screen_was.c_str(), screen_name());
    if (next == XrScreen::Draft || next == XrScreen::Reward || next == XrScreen::Map || next == XrScreen::Dialogue || next == XrScreen::Shop) {
        request_run_assets();
    } else if (next == XrScreen::DuelResult) {
        request_after_duel_assets();
    }
    burn_mode_ = false;
    burn_sel_idx_ = -1;
    shop_sel_kind_ = 0;
    shop_sel_idx_ = -1;
    confirm_action_.clear();
    confirm_timer_ = 0.0f;
    inspect_active_ = false;
    lid_dirty_ = true;
    tablet_dirty_ = true;
    duel_hud_dirty_ = true;
    placer_dirty_ = true;
    menu_plaque_dirty_ = true;
    if (next == XrScreen::TablePlacement) open_placement();
    else if (!placing_over_) placer_.state = 0;   // a placement over the game outlives a screen change under it
    lid_notice_.clear();      // a notice stays until the page is next built (LidScreenWidget.cpp:1201)
    pack_clock_ = -1.0f;      // a pack's cards turn up once its page has typed in
    pack_turning_ = -1;
    sync_music_for_screen();
    if (next == XrScreen::Map || next == XrScreen::Shop) case_tip();   // CaseTip as the open case shows its page
}

void WarlokXrGame::start_new_run(WarlokRun::EStarterDeck deck, uint32_t seed) {
    if (seed == 0) seed = ++run_seed_counter_;
    const auto use_deck = WarlokRun::GMixedDecks > 0 ? WarlokRun::EStarterDeck::Mixed : deck;
    run_ = WarlokRun::StartRun(seed, use_deck);
    const int di = static_cast<int>(use_deck);
    if (di >= 0 && di < records_.Num()) {
        records_[di].Runs++;
        save_store_.save_records(records_);
    }
    settings_.first_launch_done = true;
    save_store_.save_settings(settings_);
    persist_run_save();
    set_screen(run_.Phase == WarlokRun::EPhase::Draft ? XrScreen::Draft : XrScreen::Map);
}

void WarlokXrGame::enter_vs_splash_for_node() {
    vs_splash_timer_ = settings_.reduced_motion ? 0.25f : 1.9f;   // RW:479-520: 1.9 s
    if (audio_) audio_->play_sfx("S_TurnChange", 0.8f);           // the splash comes up with a turn's sound (RW:486-493)
    set_screen(XrScreen::VsSplash);
    preload_duel_assets();
}

void WarlokXrGame::begin_current_node_duel() {
    // BACK TO THE DUEL: a duel kept for this table comes back as it stood; any other table is dealt.
    const bool kept_duel = duel_waiting_ && waiting_duel_.Node == run_.Node && !waiting_duel_.State.IsOver();
    duel_waiting_ = false;
    if (kept_duel) {
        duel_ = waiting_duel_.State;
        WarlokRun::ApplyRivalSkill(run_, duel_);
        duel_action_count_ = waiting_duel_.ActionCount;
        duel_player_fusions_ = waiting_duel_.PlayerFusions;
        duel_player_best_hand_ = waiting_duel_.PlayerBestHand;
    } else {
        duel_ = WarlokRun::MakeDuel(run_);
        duel_action_count_ = 0;
        duel_player_fusions_ = 0;
        duel_player_best_hand_ = -1;
    }
    selected_hand_idx_ = -1;
    selected_piece_id_.clear();
    dragging_card_idx_ = -1;
    dragging_piece_id_.clear();
    battle_preview_text_.clear();
    leader_crush_bx_ = leader_crush_by_ = -1;
    hovered_bx_ = hovered_by_ = -1;
    place_face_down_ = false;
    drawer_open_ = false;
    drawer_slide_ = 0.0f;
    drawer_card_ids_.clear();
    piece_vis_.clear();
    hand_vis_.clear();
    spent_cards_.clear();
    rest_set_ = false;   // the next duel's cards are in your hand (TickHand on hide, CH:3231-3233)
    rest_armed_ = true;
    rest_dwell_ = 0.0f;
    dragging_bundle_ = false;
    drawer_hand_ = -1;
    drawer_vel_ = 0.0f;
    drawer_shut_ = true;
    flying_chips_.clear();
    knocked_chips_.clear();
    seat_chips_[0] = seat_chips_[1] = SeatChips{};   // the racks fill for the new duel without a chip falling
    for (int o = 0; o < 2; ++o) loader_.request_face(leader_face_spec(o, 0, 0));   // the leaders' face-off cards (duel_battle.cpp)
    battle_ = {};
    shards_.clear();
    ai_step_timer_ = 0.0f;
    turntable_angle_ = 0.0f;
    turntable_vel_ = 0.0f;
    tt_home_t_ = -1.0f;   // AttachWheel (DCU:672-676): a new board is at home, still, in no hand
    wheel_hand_ = -1;
    wheel_pocket_ = 0;
    dragging_bundle_ = false;
    fusion_stack_ready_ = false;
    carry_over_bx_ = carry_over_by_ = -1;
    begin_rails(kept_duel);   // the first match on rails: its decks stacked for the lessons, or the deal it was kept with (GM:592-606)

    const auto& node = WarlokRun::CurrentNode(run_);
    duel_banner_text_ = "VS " + ui::fstr_to_utf8(FString(node.RivalName));
    duel_sub_text_ = ui::fstr_to_utf8(WarlokRun::NodeMapId(run_));
    duel_banner_timer_ = 2.4f;

    sync_duel_visuals(0.0f);
    persist_run_save();
    set_screen(XrScreen::Duel);
    if (audio_) audio_->play_sfx("S_TurnChange", 0.9f);
}

void WarlokXrGame::persist_run_save() {
    if (!WarlokRun::IsRunActive(run_)) return;
    WarlokRun::FRunSave sv;
    sv.Run = run_;
    sv.DialogueLine = dialogue_line_;
    sv.bHasDuel = (screen_ == XrScreen::Duel && !duel_.IsOver());
    if (sv.bHasDuel) {
        sv.Duel.Node = run_.Node;
        sv.Duel.State = duel_;
        sv.Duel.ActionCount = duel_action_count_;
        sv.Duel.PlayerFusions = duel_player_fusions_;
        sv.Duel.PlayerBestHand = duel_player_best_hand_;
    } else if (duel_waiting_ && waiting_duel_.Node == run_.Node) {
        // A duel waiting at the next table stays in the save until it is dealt back (or the run folds).
        sv.bHasDuel = true;
        sv.Duel = waiting_duel_;
    }
    save_store_.save_run(sv);
}

void WarlokXrGame::open_card_inspect(const WarlokCore::FCard& card, const std::string& extra_line) {
    inspect_active_ = true;
    inspect_card_ = card;
    inspect_extra_line_ = extra_line;
    inspect_piece_id_.clear();
    inspect_face_down_ = false;
    inspect_place_pending_ = true;
    inspect_dirty_ = true;
    if (audio_) audio_->play_sfx("S_CardPlace", 0.7f);
}

bool WarlokXrGame::apply_player_action(const WarlokCore::FAction& act) {
    if (screen_ != XrScreen::Duel || duel_.IsOver()) return false;
    // On rails only the step's own action goes through (GM:1453-1463). The hands are refused before this, where they reach
    // (the pick, the square, the piece: duel_controls.cpp); this is the rules' own check for what is left, the hourglass
    // turned early or a switch of stance, and it says what the step wants (the toast, as Unreal's).
    const bool was_on_rails = rails_on();
    if (was_on_rails) {
        FString why;
        if (!WarlokCore::RailAllows(duel_, act, why)) {
            const auto st = rail_step();
            std::string cards;
            for (int32 k : st.Cards) {
                if (!cards.empty()) cards += "+";
                cards += (k >= 0 && k < duel_.Players[0].Hand.Num()) ? ui::fstr_to_utf8(duel_.Players[0].Hand[k].Id) : std::to_string(k);
            }
            WARLOK_LOG_WARN("RAILS refused %s: %s (the step: lesson %d, cards %s, from (%d, %d) to (%d, %d), target '%s')",
                            ui::fstr_to_utf8(act.ToString()).c_str(), ui::fstr_to_utf8(why).c_str(), static_cast<int>(st.Lesson), cards.c_str(),
                            st.From.X, st.From.Y, st.To.X, st.To.Y, ui::fstr_to_utf8(st.TargetId).c_str());
            duel_banner_text_ = ui::fstr_to_utf8(why);
            duel_sub_text_.clear();
            duel_banner_timer_ = 2.0f;
            last_banner_.clear();   // the same words again are said again
            duel_hud_dirty_ = true;
            if (audio_) audio_->play_sfx("S_UIBack", 0.7f);
            return false;
        }
    }
    const bool had_last_stand = duel_.Players[0].Perks.bLastStand;
    const bool card_was_played = duel_.Players[0].bCardPlayed || duel_.Players[0].SpellsPlayed > 0;
    const WarlokCore::FRailStep rail_was = was_on_rails ? rail_step() : WarlokCore::FRailStep{};
    const int hand_before = duel_.Players[0].Hand.Num();

    WarlokCore::FResult res = WarlokCore::ApplyAction(duel_, act);
    if (!res.Ok()) {
        duel_banner_text_ = ui::fstr_to_utf8(res.Error);
        duel_sub_text_.clear();
        duel_banner_timer_ = 1.6f;
        duel_hud_dirty_ = true;
        if (audio_) audio_->play_sfx("S_UIBack", 0.7f);
        return false;
    }

    prev_duel_ = duel_;   // the pieces as they stood, for the presentation (a fallen one is gone after)
    duel_ = std::move(res.State);
    duel_action_count_++;
    leader_crush_bx_ = leader_crush_by_ = -1;
    battle_preview_text_.clear();

    if (had_last_stand && !duel_.Players[0].Perks.bLastStand && duel_.Players[0].LP == 1) {
        duel_banner_text_ = "LUCKY THREAD HOLDS: 1 CHIP LEFT!";
        duel_sub_text_ = "Your Talisman saved you from a lethal blow!";
        duel_banner_timer_ = 2.8f;
    }
    if (act.Type == WarlokCore::EActionType::End) hand_at_end_ = hand_before;   // for "YOU DRAW n" at your next turn (GM:1475)
    // A lesson done says what it won you (GM:1476-1522), and the fifth turn walked says the tutorial is over.
    if (rail_was.IsLesson()) {
        WARLOK_LOG_INFO("RAILS turn %d lesson done: %s", rail_was.Turn + 1, ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(rail_was))).c_str());
        switch (rail_was.Lesson) {
            case WarlokCore::ERailLesson::Summon:
                toast("HOME TERRAIN +" + std::to_string(WarlokCore::GTerrainBonus) + "!  3-STEP SPEED UNLOCKED");
                break;
            case WarlokCore::ERailLesson::MoveCaptain:
                toast("CAPTAIN ADVANCED  \xC2\xB7  SUMMON ZONE MOVED FORWARD");
                break;
            case WarlokCore::ERailLesson::Burn:
                toast("WEAK CARDS BURNED  \xC2\xB7  FRESH HAND NEXT TURN!");
                break;
            default: break;
        }
        if (duel_.Players[0].TurnsTaken >= WarlokCore::RailTurns) {
            std::string who = ui::fstr_to_utf8(FString(WarlokRun::CurrentNode(run_).RivalName));
            for (char& ch : who) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (who.rfind("THE ", 0) == 0) who = who.substr(4);
            if (const size_t sp = who.find(' '); sp != std::string::npos) who = who.substr(0, sp);
            toast("TUTORIAL COMPLETE  \xC2\xB7  FINISH " + (who.empty() ? std::string("HER") : who) + " TO WIN!");
        }
    }

    if (act.Type == WarlokCore::EActionType::Fuse) {
        duel_player_fusions_++;
        for (const auto& ev : res.Events) {
            if (ev.Kind == WarlokCore::EEventKind::Fusion) {
                duel_player_best_hand_ = std::max(duel_player_best_hand_, static_cast<int>(ev.Hand));
            }
        }
        drawer_card_ids_.clear();
        drawer_open_ = false;
    }
    if (act.Type == WarlokCore::EActionType::Summon || act.Type == WarlokCore::EActionType::Spell ||
        act.Type == WarlokCore::EActionType::SetTrap || act.Type == WarlokCore::EActionType::SetSpell) {
        selected_hand_idx_ = -1;
    }
    if (act.Type == WarlokCore::EActionType::Move) {
        selected_piece_id_.clear();
    }
    if (act.Type == WarlokCore::EActionType::End) {
        selected_hand_idx_ = -1;
        selected_piece_id_.clear();
        hourglass_flip_ = 1.0f;
        // The coach counts your turns ended with their card played, on the rails and after them (GM:1523-1525), and the
        // count is saved (WarlokTips::CoachTurnDone, WarlokTips.cpp:179-186): a restart mid-coach carries on from it.
        if (card_was_played && coach_on()) {
            ++settings_.coach_turns;
            save_store_.save_settings(settings_);
            WARLOK_LOG_INFO("WARLOK_COACH turn %d of %d done%s", settings_.coach_turns, kCoachTurnsToLearn,
                            settings_.coach_turns >= kCoachTurnsToLearn ? ": the coach steps back" : "");
        }
    }

    // The rails follow the rules core's own state: done when your five turns are walked (GM:1517-1521), never before.
    rails_after_action();

    process_duel_events(res.Events);
    duel_hud_dirty_ = true;
    persist_run_save();
    finish_duel_check();
    return true;
}

void WarlokXrGame::process_duel_events(const TArray<WarlokCore::FEvent>& events) {
    for (int32 i = 0; i < events.Num(); ++i) {
        const auto& ev = events[i];
        plates_on_event(ev);   // arrival, fusion reveal, spell card (duel_plates.cpp)
        switch (ev.Kind) {
            case WarlokCore::EEventKind::Summon:
                // The rival's summon holds a beat before its next step, so its monster rises and its name reads (GM:1132-1134).
                if (const auto* sp = WarlokCore::FindPiece(duel_, ev.PieceId); sp && sp->Owner == 1) ai_extra_delay_ = std::max(ai_extra_delay_, 0.55f);
                if (audio_) audio_->play_sfx("S_Summon", 0.9f);
                if (xr_session_) xr_session_->trigger_haptic(xr::kHandRight, 0.35f, 45.0f);
                break;
            case WarlokCore::EEventKind::Fusion:
                ai_extra_delay_ = std::max(ai_extra_delay_, 1.15f);   // a beat to read the plate before the rival's next step (GM:1247)
                if (audio_) audio_->play_sfx("S_Fusion", 1.0f);
                if (xr_session_) {
                    xr_session_->trigger_haptic(xr::kHandLeft, 0.7f, 90.0f);
                    xr_session_->trigger_haptic(xr::kHandRight, 0.7f, 90.0f);
                }
                spell_fx_timer_ = 1.3f;   // the reveal plate names the fusion (GM:1171-1262)
                spell_fx_pos_ = table_origin() + glm::vec3(0.0f, 0.16f, 0.0f);
                break;
            case WarlokCore::EEventKind::Spell:
                ai_extra_delay_ = std::max(ai_extra_delay_, 1.35f);   // GM:1436
                if (audio_) audio_->play_sfx("S_Heal", 0.9f);
                spell_fx_timer_ = 1.4f;   // spells don't toast: the cast card says it (GM:1263-1267)
                spell_fx_card_ = ev.Card;
                spell_fx_pos_ = table_origin() + glm::vec3(0.0f, 0.15f, 0.0f);
                break;
            case WarlokCore::EEventKind::Trap: {
                // A trap that fires plays its scene, which springs it at 0.4 s with its own sound and TRAP! (GM:1553-1559,
                // 2668-2679). One stepped on with no effect, or with battle scenes off, is said here, in Unreal's words
                // and its violet (PlayEvents, GM:1152-1162).
                WARLOK_LOG_INFO("WARLOK_TRAP %s fizzled=%d killed=%d : %s", ui::fstr_to_utf8(WarlokCore::RoyalCardName(ev.Card)).c_str(),
                                ev.bTrapFizzled ? 1 : 0, ev.bAttackerDied ? 1 : 0, ui::fstr_to_utf8(ev.Text).c_str());
                if (start_trap_scene(ev)) break;
                if (audio_) audio_->play_sfx("S_Trap", 0.95f);
                std::string royal = ui::fstr_to_utf8(WarlokCore::RoyalCardName(ev.Card));
                for (char& ch : royal) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                toast(ev.bTrapFizzled ? royal + (WarlokCore::IsSpellCard(ev.Card) ? " STEPPED ON \xE2\x80\x94 DESTROYED" : " STEPPED ON \xE2\x80\x94 NO EFFECT")
                                      : "TRAP!  " + royal,
                      ui::Color::hex(0xE1B3FF));
                break;
            }
            case WarlokCore::EEventKind::Effect: {
                // A monster's FLIP effect (PlayEvents, GM:1163-1170): its sound, a flash on it and on what it touched, FLIP! and
                // the line on its card.
                if (audio_) audio_->play_sfx(ev.bNoEffect ? "S_UIBack" : "S_Fusion", 0.75f);
                for (const FString* id : { &ev.PieceId, &ev.OtherId }) {
                    if (auto it = piece_vis_.find(ui::fstr_to_utf8(*id)); !id->IsEmpty() && it != piece_vis_.end()) it->second.flash_timer = 0.34f;
                }
                std::string line = ui::fstr_to_utf8(ev.Text);
                for (char& ch : line) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                toast("FLIP!  " + line);
                WARLOK_LOG_INFO("WARLOK_FLIP_EFFECT p=%d %s%s", ev.Player, ui::fstr_to_utf8(ev.Text).c_str(), ev.bNoEffect ? " (no effect)" : "");
                break;
            }
            case WarlokCore::EEventKind::Reveal:
                // Turned face-up (PlayEvents, GM:1171-1174): the summon's sound and its flash.
                if (audio_) audio_->play_sfx("S_Summon", 0.9f);
                if (auto it = piece_vis_.find(ui::fstr_to_utf8(ev.PieceId)); it != piece_vis_.end()) it->second.flash_timer = 0.34f;
                WARLOK_LOG_INFO("WARLOK_REVEAL %s turned face-up", ui::fstr_to_utf8(ev.PieceId).c_str());
                break;
            case WarlokCore::EEventKind::Move:
                if (audio_) audio_->play_sfx("S_Move", 0.75f);
                break;
            case WarlokCore::EEventKind::Battle: {
                if (xr_session_) xr_session_->trigger_haptic(xr::kHandRight, 0.65f, 75.0f);
                const std::string aid = ui::fstr_to_utf8(ev.PieceId);
                const std::string did = ui::fstr_to_utf8(ev.OtherId);
                start_battle_intro(ev);
                if (battle_.active && battle_.fight) {
                    // The fight plays the clips, the blows' clashes, the shards and the sink; the intro opens on a low
                    // clash (GM:2564), and the board's landing doesn't strike them again (GM:1281-1287).
                    if (audio_) audio_->play_sfx("S_Clash", 0.45f, 0.7f);
                    break;
                }
                if (audio_) audio_->play_sfx("S_Clash", 1.0f);
                if (auto it = piece_vis_.find(aid); it != piece_vis_.end()) {
                    it->second.animator.play(anim::FigureAnimState::Attack, 0.12f, settings_.battle_scenes ? 0.55f : 0.25f);
                }
                if (auto it = piece_vis_.find(did); it != piece_vis_.end()) {
                    it->second.animator.play(ev.bDefenderDied ? anim::FigureAnimState::Defeat : anim::FigureAnimState::Hit, 0.12f);
                    if (ev.bDefenderDied) {
                        it->second.is_dying = true;
                        it->second.death_timer = 0.0f;
                        for (int s = 0; s < 14; ++s) {
                            float ang = (6.28318f * s) / 14.0f;
                            DeathShard ds;
                            ds.pos = it->second.pos + glm::vec3(0, 0.03f, 0);
                            ds.vel = glm::vec3(std::cos(ang) * 0.25f, 0.32f + (s % 3) * 0.08f, std::sin(ang) * 0.25f);
                            ds.color = glm::vec3(0.85f, 0.26f, 0.20f);
                            shards_.push_back(ds);
                        }
                    }
                }
                break;
            }
            case WarlokCore::EEventKind::Direct:
                // A hit on a leader is a battle scene too (GM:1553-1559, the board path GM:2546): the two cards, the walk,
                // the blow, DIRECT HIT on the face-off plate. Unreal has no words over the table for it besides that plate.
                start_battle_intro(ev);
                if (battle_.active && battle_.fight) {
                    if (audio_) audio_->play_sfx("S_Clash", 0.45f, 0.7f);
                    break;
                }
                // Battle scenes off, or reduced motion (PlayEvents, GM:1301-1308): the clash and both flashes, at once.
                if (audio_) audio_->play_sfx("S_Clash", 1.0f);
                for (const FString* id : { &ev.PieceId, &ev.OtherId }) {
                    if (auto it = piece_vis_.find(ui::fstr_to_utf8(*id)); it != piece_vis_.end()) it->second.flash_timer = 0.34f;
                }
                duel_banner_text_ = "DIRECT HIT";
                duel_sub_text_ = ui::fstr_to_utf8(ev.Text);
                duel_banner_timer_ = 2.0f;
                break;
            case WarlokCore::EEventKind::Turn:
                if (audio_) audio_->play_sfx("S_TurnChange", 0.8f);
                // No turn words over the table: the hourglass and its sign say whose turn it is, and a "YOUR TURN" here
                // replaced whatever else was being said. Your refill says itself instead (OnTurnChanged, GM:1811-1826;
                // playtest 26: "like poker you always have a full hand of cards").
                if (ev.Player == 0 && hand_at_end_ >= 0) {
                    const int drawn = duel_.Players[0].Hand.Num() - hand_at_end_;
                    if (drawn >= 1 && audio_) audio_->play_sfx("S_CardPlace", 0.5f, 1.2f);
                    if (drawn >= 2) {
                        toast("YOU DRAW " + std::to_string(drawn) + ": BACK TO " + std::to_string(duel_.Players[0].Hand.Num()));
                        WARLOK_LOG_INFO("WARLOK_DUEL refill: drew %d, back to %d", drawn, duel_.Players[0].Hand.Num());
                    }
                }
                if (ev.Player == 0) hand_at_end_ = -1;
                // (The turntable eases all the way home when your turn starts: tick_turntable, duel_wheel.cpp; DCU:789-795.)
                break;
            default: break;
        }

        // Chips lost (PlayEvents, GM:1312-1324): the damage sound. The chips themselves are knocked out of the loser's rack
        // as its count drops (tick_seat_chips, duel_props.cpp; UpdateSeat, DC:1440-1556).
        for (int side = 0; side < 2; ++side) {
            if (ev.Damage[side] > 0) {
                if (audio_) audio_->play_sfx("S_Damage", 0.9f);
            }
        }
    }
}

void WarlokXrGame::step_ai_turn(float dt) {
    if (screen_ != XrScreen::Duel || pause_open_ || duel_.IsOver() || duel_.Current != 1) {
        ai_turn_ = -1;
        ai_previewed_ = false;
        ai_preview_piece_.clear();
        return;
    }
    // A new turn of the rival's (StartAutoTurnIfNeeded): 0.45 s to its first step, and whatever beat your last play asked for.
    if (ai_turn_ != duel_.Turn) {
        ai_turn_ = duel_.Turn;
        ai_steps_ = 0;
        ai_previewed_ = false;
        ai_preview_piece_.clear();
        ai_step_timer_ = 0.0f;
        ai_wait_ = 0.45f + ai_extra_delay_;
        ai_extra_delay_ = 0.0f;
    }
    if (battle_.active && !handsim_mode_) return;   // a battle scene is waited out, then the step's own wait goes on (GM:1869-1874)
    ai_step_timer_ += dt * std::clamp(settings_.game_speed, 0.5f, 2.5f);
    if (ai_step_timer_ < ai_wait_) return;
    ai_step_timer_ = 0.0f;
    ai_wait_ = 0.38f;

    const bool had_last_stand = duel_.Players[0].Perks.bLastStand;
    WarlokCore::FAction act{};
    // While the rails run the rival plays their scripted weak game; after your fifth turn the AI plays (GM:1878, RL:763-766).
    if (!rails_on() || !WarlokCore::RailRivalAction(duel_, act)) {
        act = WarlokCore::AINextAction(duel_);
    }
    if (++ai_steps_ > 40) act = WarlokCore::FAction::EndTurn();   // safety valve; the AI ends its turn well before this
    // A rival who ends the turn having done nothing says so, and the turn holds 1.1 s so it reads (GM:1883-1897). The choice
    // is a function of the duel as it stands, so the next step ends the turn as this one would.
    if (act.Type == WarlokCore::EActionType::End && ai_steps_ == 1 && !handsim_mode_) {
        std::string who = ui::fstr_to_utf8(FString(WarlokRun::CurrentNode(run_).RivalName));
        for (char& ch : who) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (who.rfind("THE ", 0) == 0) who = who.substr(4);
        if (const size_t sp = who.find(' '); sp != std::string::npos) who = who.substr(0, sp);
        toast((who.empty() ? std::string("RIVAL") : who) + " PASSES");
        WARLOK_LOG_INFO("WARLOK_DUEL rival passes (nothing played or moved)");
        ++ai_steps_;
        ai_wait_ = 1.1f;
        return;
    }
    // Before a move, that piece's squares light for 0.57 s (AIStepSeconds x 1.5; bShowAutoMoves, GM:1898-1914), so you see
    // what is about to move and where it could go. The same move is chosen again on the next step.
    if (!ai_previewed_ && act.Type == WarlokCore::EActionType::Move && !handsim_mode_) {
        if (WarlokCore::FindPiece(duel_, act.PieceId)) {
            ai_preview_piece_ = ui::fstr_to_utf8(act.PieceId);
            ai_previewed_ = true;
            --ai_steps_;
            ai_wait_ = 0.57f;
            return;
        }
    }
    ai_previewed_ = false;
    ai_preview_piece_.clear();
    WarlokCore::FResult res = WarlokCore::ApplyAction(duel_, act);
    if (!res.Ok()) {
        res = WarlokCore::ApplyAction(duel_, WarlokCore::FAction::EndTurn());
    }
    if (res.Ok()) {
        prev_duel_ = duel_;   // the pieces as they stood, for the presentation (a fallen one is gone after)
        duel_ = std::move(res.State);
        duel_action_count_++;
        if (had_last_stand && !duel_.Players[0].Perks.bLastStand && duel_.Players[0].LP == 1) {
            duel_banner_text_ = "LUCKY THREAD HOLDS: 1 CHIP LEFT!";
            duel_sub_text_ = "Your Talisman saved you from a lethal blow!";
            duel_banner_timer_ = 2.8f;
        }
        rails_after_action();
        process_duel_events(res.Events);
        ai_wait_ = 0.38f + ai_extra_delay_;   // AIStepSeconds + ConsumeExtraDelay()
        ai_extra_delay_ = 0.0f;
        duel_hud_dirty_ = true;
        finish_duel_check();
    }
}

void WarlokXrGame::finish_duel_check() {
    if (!duel_.IsOver()) return;
    // A duel that ends in a battle scene ends when the board catches up, not as the fight starts (CompleteAction at the
    // landing calls FinishMatch, GM:1604-1620): land_battle (duel_battle.cpp) comes back here.
    if (battle_.active && battle_.fight && !battle_.landed) {
        battle_.finish_pending = true;
        return;
    }
    duel_result_won_ = (duel_.Winner == 0);
    duel_result_reason_ = duel_.WinReason;
    duel_result_win_ = WarlokRun::Winnings(run_, duel_);
    duel_result_timer_ = 2.8f;
    duel_result_age_ = 0.0f;

    if (audio_) audio_->play_sfx(duel_result_won_ ? "S_Victory" : "S_Defeat", 1.0f);

    // Trigger losing leader Defeat animation + 14 sliding win-pot chips across the board (Step 9 / G1!)
    const int loser = duel_result_won_ ? 1 : 0;
    if (const auto* ldr = WarlokCore::LeaderOf(duel_, loser)) {
        if (auto it = piece_vis_.find(ui::fstr_to_utf8(ldr->Id)); it != piece_vis_.end()) {
            it->second.animator.play(anim::FigureAnimState::Defeat, 0.12f);
        }
    }
    if (duel_result_won_) {
        won_stamp_node_ = run_.Node;
        won_stamp_timer_ = 1.6f;
        // The pot (DC:1198-1277): 14 chips, values cycling, from spots on the rival's half (x +-0.16, y 0.05..0.24 table
        // metres) slide to your seat, 0.5 + 0.09 i s late, 0.75 s each; none with reduced motion.
        if (!settings_.reduced_motion) {
            uint32_t h = 2166136261u ^ static_cast<uint32_t>(duel_.Turn);
            auto rnd = [&h]() { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return (h % 10000) / 10000.0f; };
            const glm::vec3 seat = tm_world(glm::vec3(on_wheel({ 0.035f * side_sign(), -0.405f }), 0.739f + 0.02f));
            for (int c = 0; c < 14; ++c) {
                FlyingChip fc;
                const glm::vec2 from = on_wheel({ -0.16f + 0.32f * rnd(), 0.05f + 0.19f * rnd() });
                fc.start = tm_world(glm::vec3(from, 0.739f + 0.005f));
                fc.end = seat;
                fc.dur = 0.75f;
                fc.t = -(0.5f + 0.09f * c) / fc.dur;   // waits its delay
                fc.denom_idx = c % 4;
                flying_chips_.push_back(fc);
            }
        }
    }

    // Once the first game completes (win or loss), mark the tutorial done so distracting helper text stays hidden
    // in subsequent games (Playtest 29). Turning TIPS off and back on in Settings resets tutorial_done to replay it.
    if (!settings_.tutorial_done && !handsim_mode_) {
        settings_.tutorial_done = true;
        settings_.coach_turns = std::max(settings_.coach_turns, kCoachTurnsToLearn);
        save_store_.save_settings(settings_);
        WARLOK_LOG_INFO("TUTORIAL done (first game finished); helper text hidden for future games");
    }

    set_screen(XrScreen::DuelResult);
}

void WarlokXrGame::proceed_after_duel_result() {
    WarlokRun::RecordDuel(run_, duel_, duel_player_fusions_, duel_player_best_hand_);
    const int di = static_cast<int>(run_.Starter);
    if (di >= 0 && di < records_.Num()) {
        records_[di].BestTables = std::max<int32>(records_[di].BestTables, run_.DuelsWon);
        if (run_.Phase == WarlokRun::EPhase::Summary) records_[di].Wins++;
        save_store_.save_records(records_);
    }

    if (run_.Phase == WarlokRun::EPhase::Reward) {
        persist_run_save();
        set_screen(XrScreen::Reward);
    } else if (run_.Phase == WarlokRun::EPhase::Shop) {
        persist_run_save();
        set_screen(XrScreen::Shop);
    } else if (run_.Phase == WarlokRun::EPhase::Summary) {
        save_store_.clear_run();
        summary_page_ = 0;
        set_screen(XrScreen::Summary);
    } else {
        save_store_.clear_run();
        set_screen(XrScreen::Defeat);
    }
}

// Repaint and commit only the canvases whose content changed (no GPU work when nothing did), after the frame's input so a
// press shows the same frame.
void WarlokXrGame::refresh_canvases() {
    // WARLOK_PAINT_LOG=1: each repaint over 2 ms is logged (what a frame's CPU spike paid for).
    static const bool paint_log = std::getenv("WARLOK_PAINT_LOG") != nullptr;
    struct PaintTimer {
        const char* what; bool on; std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        ~PaintTimer() {
            if (!on) return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > 2.0) WARLOK_LOG_INFO("WARLOK_PAINT %s %.2f ms", what, ms);
        }
    };
    PaintTimer all{ screen_name(), paint_log };
    // What the painter's thread finished since the last frame goes into the pages' textures (ui/page_painter.h): a hovered
    // button's rectangle a frame after the hover, a new page a few frames after it was built.
    for (ui::UiCanvas* c : painted_canvases()) c->pump();
    for (XrSign* s : signs_) {   // the duel's signs, painted the same way (paint_sign)
        s->canvas.pump();
        if (s->unseen < 255) ++s->unseen;
    }
    if (run_page_shown()) {
        // The page repaints only when what it shows changes: the screen, her line, the ending's page, the hovered button.
        const std::string key = std::to_string(static_cast<int>(screen_)) + "/" + std::to_string(dialogue_line_) + "/" +
                                std::to_string(summary_page_) + "/" + std::to_string(using_hands_) + "/" + hovered_btn_id_;
        if (vs_dirty_ || key != run_page_key_) { PaintTimer t{ "run page", paint_log }; rebuild_run_page(); run_page_key_ = key; vs_dirty_ = false; }
    }
    if (lid_dirty_)         { PaintTimer t{ "lid", paint_log }; rebuild_lid_ui();         lid_canvas_.commit();         lid_dirty_ = false; }
    if (tablet_dirty_) {
        // The old tablet is only the pack's page without a case; the pause menu is its own page.
        if (screen_ == XrScreen::PackReveal && !case_ready_) { rebuild_tablet_ui(); tablet_canvas_.commit(); }
        if (pause_open_) { PaintTimer t{ "pause page", paint_log }; rebuild_pause_page(); }
        tablet_dirty_ = false;
    }
    if (result_page_shown() && (hovered_btn_id_ != last_result_hover_ || screen_ != last_result_screen_ || !result_painted_)) {
        PaintTimer t{ "result page", paint_log };
        rebuild_result_page();
        last_result_screen_ = screen_;
        last_result_hover_ = hovered_btn_id_;
        result_painted_ = true;
    }
    if (!result_page_shown()) result_painted_ = false;
    duel_hud_dirty_ = false;   // XR has no duel panel: the props, signs and plates say it all (nothing to repaint)
    if (placer_dirty_)      { rebuild_placer_ui();      placer_canvas_.commit();      placer_dirty_ = false; }
    if (menu_plaque_dirty_) { PaintTimer t{ "menu plaque", paint_log }; rebuild_menu_plaque_ui(); menu_plaque_canvas_.commit(); menu_plaque_dirty_ = false; }
    if (inspect_dirty_)     { PaintTimer t{ "inspect", paint_log }; rebuild_inspect_ui();     inspect_canvas_.commit();     inspect_dirty_ = false; }

    // A page that comes on show while its paint is still on the painter's thread shows nothing until that paint is in,
    // never the page its canvas held before: a tablet page as the tablet opens (render_tablet_body waits with it), the
    // details beside an inspected card, the lid's glass when a new page is typed in (the typing waits: tick_lid_motion).
    // A page already on show keeps its picture until the new one lands.
    const bool run_shown = run_page_shown(), pause_shown = pause_page_shown(), result_shown = result_page_shown();
    if (run_shown && !vs_was_shown_) vs_canvas_.hide_until_painted();
    if (pause_shown && !pause_was_shown_) pause_canvas_.hide_until_painted();
    if (result_shown && !result_was_shown_) result_canvas_.hide_until_painted();
    if (inspect_active_ && !inspect_was_shown_) inspect_canvas_.hide_until_painted();
    vs_was_shown_ = run_shown;
    pause_was_shown_ = pause_shown;
    result_was_shown_ = result_shown;
    inspect_was_shown_ = inspect_active_;
    if (lid_page_new_) { lid_canvas_.hide_until_painted(); lid_page_new_ = false; }
    // The hand sim and the stills do not run in real time: their pages are in when they look.
    if (handsim_mode_ || page_paints_wait_) finish_page_paints();
}

// The pages drawn on the painter's thread. WARLOK_PAINT_OFF=1 (a development switch, for a before / after on one build)
// leaves every canvas as it was: each call rasterises on the frame thread and a commit uploads the whole canvas.
void WarlokXrGame::start_page_painter() {
    if (std::getenv("WARLOK_PAINT_OFF")) {
        WARLOK_LOG_WARN("WARLOK_PAINT off (WARLOK_PAINT_OFF): pages are painted on the frame thread, whole, as they were before the page painter");
        // Named all the same, for the totals WARLOK_PAINT_LOG counts.
        lid_canvas_.set_painter(nullptr, "lid");
        lid_glass_canvas_.set_painter(nullptr, "lid glass");
        lid_words_canvas_.set_painter(nullptr, "lid words");
        lid_float_canvas_.set_painter(nullptr, "lid portrait");
        vs_canvas_.set_painter(nullptr, "run page");
        pause_canvas_.set_painter(nullptr, "pause page");
        result_canvas_.set_painter(nullptr, "result page");
        inspect_canvas_.set_painter(nullptr, "inspect");
        detail_canvas_.set_painter(nullptr, "card details");
        tablet_canvas_.set_painter(nullptr, "tablet");
        placer_canvas_.set_painter(nullptr, "placer");
        menu_plaque_canvas_.set_painter(nullptr, "menu plaque");
        return;
    }
    page_painter_.start(&fonts_);
    lid_canvas_.set_painter(&page_painter_, "lid");
    lid_glass_canvas_.set_painter(&page_painter_, "lid glass");      // the lid's other depths: pumped, hidden and
    lid_words_canvas_.set_painter(&page_painter_, "lid words");      // finished by lid_canvas_, the page's press layer
    lid_float_canvas_.set_painter(&page_painter_, "lid portrait");
    vs_canvas_.set_painter(&page_painter_, "run page");
    pause_canvas_.set_painter(&page_painter_, "pause page");
    result_canvas_.set_painter(&page_painter_, "result page");
    inspect_canvas_.set_painter(&page_painter_, "inspect");
    detail_canvas_.set_painter(&page_painter_, "card details");   // beside a held card (render_card_detail)
    tablet_canvas_.set_painter(&page_painter_, "tablet");
    placer_canvas_.set_painter(&page_painter_, "placer");
    menu_plaque_canvas_.set_painter(&page_painter_, "menu plaque");
    WARLOK_LOG_INFO("WARLOK_PAINT pages are painted off the frame thread%s", page_painter_.verify() ? " (WARLOK_PAINT_VERIFY: each rectangle checked against the page painted whole)" : "");
}

std::array<ui::UiCanvas*, 9> WarlokXrGame::painted_canvases() {
    return { { &lid_canvas_, &vs_canvas_, &pause_canvas_, &result_canvas_, &inspect_canvas_, &detail_canvas_, &tablet_canvas_, &placer_canvas_,
               &menu_plaque_canvas_ } };
}

void WarlokXrGame::finish_page_paints() {
    for (ui::UiCanvas* c : painted_canvases()) c->finish_paint();
}

bool WarlokXrGame::page_paint_pending() {
    for (const auto& p : active_panels()) {
        if (p.canvas && p.canvas->paint_pending()) return true;
    }
    return false;
}

bool WarlokXrGame::handsim_press(const std::string& id) {
    // What a press waits on is settled first: the case open with its lid lit, the tablet where you look, the pages painted.
    if (case_ready_ && case_wants_open()) { case_want_open_ = true; case_open_t_ = 1.4f; }
    lid_retype_t_ = 1.0f;
    update_tablet_place(0.0f);
    refresh_canvases();
    finish_page_paints();
    const glm::vec3 eye(0.0f, 1.25f, 0.75f);
    for (const auto& p : active_panels()) {
        for (const auto& b : p.canvas->buttons()) {
            if (b.id != id || !b.enabled) continue;
            const float u = (b.rect.x + b.rect.w * 0.5f) / static_cast<float>(p.canvas->width());
            const float v = (b.rect.y + b.rect.h * 0.5f) / static_cast<float>(p.canvas->height());
            const glm::vec3 at = p.quad.center + p.quad.right * ((u - 0.5f) * p.quad.width) + p.quad.up * ((0.5f - v) * p.quad.height);
            // The right index fingertip presses it as a player's does: up in front of the button, through the page, and
            // back off it (PokeHand: the push arms and presses, the coming away clicks). It used to point a ray from the
            // eye and pinch, which no headset player can do (docs/XR_PORT_AUDIT.md D1).
            const glm::vec3 n = p.quad.normal;
            auto frame = [&](float in_front) {
                xr::XrFrameInput in;
                in.dt = 1.0f / 72.0f;
                in.head.pos = eye;
                in.head.forward = glm::normalize(at - eye);
                auto& hs = in.hands[xr::kHandRight];
                hs.tracked = true;
                hs.joints_valid = true;
                hs.is_hand_tracking = true;
                hs.index_tip = hs.pinch_pos = at + n * in_front;
                hs.thumb_tip = hs.index_tip + glm::vec3(0.045f, 0.0f, 0.0f);
                hs.palm_pos = hs.wrist_pos = hs.index_tip + n * 0.09f;
                hs.aim_origin = hs.palm_pos;
                hs.aim_dir = -n;
                handle_input(in);
                refresh_canvases();
                finish_page_paints();
            };
            const std::string screen_before = std::to_string(static_cast<int>(screen_)) + (pause_open_ ? "p" : "");
            for (int i = 0; i < 30; ++i) frame(0.05f);                                   // up in front (a new page's quiet passes)
            for (int i = 1; i <= 12; ++i) frame(0.05f - 0.056f * (i / 12.0f));           // through the page
            for (int i = 0; i < 8; ++i) frame(-0.006f);
            for (int i = 1; i <= 12; ++i) frame(-0.006f + 0.056f * (i / 12.0f));         // and back off it: the click
            for (int i = 0; i < 6; ++i) frame(0.05f);
            poke_[xr::kHandRight].lose();
            (void)screen_before;
            return true;
        }
    }
    return false;
}

void WarlokXrGame::tick_and_render_impl(const xr::XrFrameInput& input) {
    const float dt = std::clamp(input.dt, 0.001f, 0.05f);
    elapsed_sec_ += dt;
    // The duel's world stands still while the pause menu is up, as Unreal's does under SetPause (WarlokPlayerController.cpp:297):
    // the figures, the fan, the props, a battle in flight, toasts and plates all hold; only the hands, their pokes and the
    // tablet go on (WarlokXRPlayerController.cpp:564, WarlokXRPawn.cpp:224-250, WarlokXRTable.cpp:647).
    const bool frozen = pause_open_ && screen_ == XrScreen::Duel;
    const float wdt = frozen ? 0.0f : dt;
    world_sec_ += wdt;
    // Stage 2 of the loads the worker finished since the last frame, within the frame's budget (game/asset_loader.h).
    loader_.pump();
    if (!page_wait_faces_.empty()) {
        for (auto it = page_wait_faces_.begin(); it != page_wait_faces_.end(); ) {
            if (card_faces_.has_face(it->key)) {
                if (it->dirty) *it->dirty = true;
                it = page_wait_faces_.erase(it);
            } else {
                ++it;
            }
        }
    }
    top_up_menu_requests();
    drain_asks();
    if (!io_thread_registered_ && input.session_running && xr_session_ && core::io_worker().started()) {
        // The file-writing thread, once the session runs: the runtime is told it is application work, not the frame thread.
        io_thread_registered_ = true;
        core::io_worker().post([xr = xr_session_] { xr->register_worker_thread(); });
    }
    if (!paint_thread_registered_ && input.session_running && xr_session_ && page_painter_.running()) {
        paint_thread_registered_ = true;
        page_painter_.run_on_thread([xr = xr_session_] { xr->register_worker_thread(); });
    }
    fan_eye_ = input.head.pos;
    last_head_forward_ = input.head.forward;
    last_head_right_ = input.head.right;
    if (inspect_active_ && inspect_place_pending_) { place_inspect(); inspect_place_pending_ = false; }
    last_seat_ = input.seat;
    last_raw_head_pos_ = input.raw_head_pos;
    last_raw_head_rot_ = input.raw_head_rot;
    last_seat_valid_ = input.seat_valid;
    if (input.passthrough_available != last_passthrough_available_) { last_passthrough_available_ = input.passthrough_available; placer_dirty_ = true; }
    // The headset back on a head, on the desktop (warlok.XR.HeadsetBack): the window the headset's session runs before it
    // says seated_now again (xr/seat.h HeadSettle; OpenXrSession::begin_frame).
    bool seated_now = input.seated_now, head_settling = input.head_settling;
    if (resume_sim_.waiting) {
        head_settling = true;
        if (resume_sim_.step(input.dt, true, input.raw_head_pos.y > 0.0f ? input.raw_head_pos.y : input.head.pos.y)) {
            seated_now = true;
            head_settling = false;
            WARLOK_LOG_INFO("WARLOK_XR_RECENTER headset back (stood in for): head %.0f cm over the floor, settled after %.2f s",
                            resume_sim_.settled_y * 100.0f, resume_sim_.t);
        }
    }
    if (seated_now) tablet_placed_ = false;   // the tablet opened at the old eye (XT:760-764, RequestTabletReplace)
    // Once a session, when the headset first seats you and before the title is played, you place the table and say KEEP
    // (playtests 21 and 22; WarlokXRPlayerController.cpp:1664-1670, OpenPlacement("launch")). Only a headset seats anyone:
    // the desktop preview and its scripted runs have no room to place a table in.
    if (seated_now && !place_asked_ && screen_ == XrScreen::Title && !briefcase_opening_ && !handsim_mode_) {
        place_asked_ = true;
        open_placement_over("launch");   // over the title's shut case, as Unreal's placer (PC:1664-1670)
    }
    // Seated standing, then sat down (WarlokXRPlayerController.cpp:1675-1689): the eye under 18 cm over the board for a
    // second refits the height alone; the table stays where it stands. Not while placing, and not at a table the player
    // moved themselves (Unreal: never at a kept desk).
    // Nor while the head settles after the headset came back: Unreal's refit is the other branch of that wait, and its
    // clock starts again at the re-seat (PC:1656-1662, 1675); PICO's first heights after a warm resume can be the old ones.
    if (xr_session_ && input.should_render && !placing() && settings_.desk_felt_m <= 0.0f && !head_settling && !seated_now) {
        const float eye_over_board = input.head.pos.y - board_square_world(3, 3).y;
        low_eye_time_ = eye_over_board < 0.18f ? low_eye_time_ + input.dt : 0.0f;
        if (low_eye_time_ > 1.0f) {
            low_eye_time_ = 0.0f;
            if (xr_session_->refit_height()) {
                tablet_placed_ = false;
                WARLOK_LOG_INFO("WARLOK_XR_RECENTER the eye was %.0f cm over the board: the height again", eye_over_board * 100.0f);
            }
        }
    } else {
        low_eye_time_ = 0.0f;
    }
    update_tablet_place(dt);
    tick_placer_visuals(dt);   // the placement step's words and plaques fade in and out, and the words follow the gaze
    if (pause_open_ && pause_reset_asked_ > 0.0f && elapsed_sec_ - pause_reset_asked_ >= 3.0f) { pause_reset_asked_ = -100.0f; tablet_dirty_ = true; }
    tick_lid_motion(dt);
    tick_case_deal(dt);       // DEAL ME IN's 1.7 s (case_hands.cpp)
    tick_case_tip(dt);
    tick_pack_reveal(dt);
    tick_duel_tips(dt);       // the duel's first-time tips (duel_tips.cpp)

    // Detect Hands vs Controller input dynamically (G14!)
    const bool any_hand_joints = (input.hands[0].tracked && input.hands[0].joints_valid) ||
                                 (input.hands[1].tracked && input.hands[1].joints_valid);
    if (any_hand_joints != using_hands_) {
        using_hands_ = any_hand_joints;
        lid_dirty_ = tablet_dirty_ = placer_dirty_ = true;
    }

    // Confirm-once countdown
    if (confirm_timer_ > 0.0f) {
        confirm_timer_ = std::max(0.0f, confirm_timer_ - dt);
        if (confirm_timer_ == 0.0f) {
            confirm_action_.clear();
            lid_dirty_ = tablet_dirty_ = true;
        }
    }

    // The gold hand at the shut case's START after 10 s untouched, once ever (StartHandShown; WarlokXRDuelControls.cpp:1763-1775):
    // it stays until the case opens, and never comes again (not when the case shuts for a duel).
    if (screen_ == XrScreen::Title && !title_case_open_ && settings_.tips_enabled && (!settings_.start_hand_shown || title_idle_timer_ > 10.0f)) {
        const bool was_on = title_idle_timer_ > 10.0f;
        title_idle_timer_ += dt;
        if (!was_on && title_idle_timer_ > 10.0f && !settings_.start_hand_shown) {
            settings_.start_hand_shown = true;
            save_store_.save_settings(settings_);
            WARLOK_LOG_INFO("WARLOK_TIP the gold hand at START (once ever)");
        }
    } else {
        title_idle_timer_ = 0.0f;
    }

    // The briefcase's 1.4 s storyboard (Unreal's board A4): START, the hasps, the lid, the lid screen booting.
    {
        // The duel room closes in once a run begins and opens back out on the title (warlok.XR.RoomFadeSec 1.4).
        const float want = hall_visible() ? 0.0f : 1.0f;
        // Towards `want` and no further: stepping away from it once there (the old "+dt or -dt") left the blend at 1 on
        // one frame and just under it on the next, so through every duel the whole hall (about 200,000 triangles, 30
        // draws) was drawn on alternate frames, and showed wherever the dome didn't cover it.
        // Your own room shows while the table is being placed, and for the whole game once you pick IN ROOM
        // (warlok.XR.Passthrough 1, WarlokXRPlayerController.cpp:1041-1044): you place the table over the desk you can see.
        const bool want_room = settings_.passthrough || placing();
        if (want_room != passthrough_asked_) {
            passthrough_asked_ = want_room;
            if (xr_session_) xr_session_->set_passthrough(want_room);
            WARLOK_LOG_INFO("WARLOK_XR_PASSTHROUGH %s (%s)", want_room ? "on: the player's room shows, the hall hidden" : "off: the hall",
                            placing() ? "placing the table" : settings_.passthrough ? "they play in their room" : "they play in the hall");
        }
        const float room_step = dt / 1.4f;
        room_blend_ = settings_.reduced_motion ? want
                    : want > room_blend_ ? std::min(want, room_blend_ + room_step) : std::max(want, room_blend_ - room_step);
    }
    if (case_ready_) {
        const bool was_lit = lid_screen_power() > 0.0f;
        tick_case(dt);
        if (!was_lit && lid_screen_power() > 0.0f) lid_dirty_ = true;
        if ((screen_ == XrScreen::Draft || screen_ == XrScreen::Reward) && lid_screen_power() >= 1.0f && pick_anim_t_ < 1.0f) {
            pick_anim_t_ = settings_.reduced_motion ? 1.0f : std::min(1.0f, pick_anim_t_ + dt / 0.24f);
            lid_dirty_ = true;
        }
    } else if (briefcase_opening_) {
        briefcase_opening_t_ += dt / (settings_.reduced_motion ? 0.05f : 0.85f);
        briefcase_lid_open_ = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, std::clamp(briefcase_opening_t_, 0.0f, 1.0f));
        if (briefcase_opening_t_ >= 1.0f) {
            briefcase_opening_ = false;
            set_screen(briefcase_open_dest_);
        }
    } else {
        const float lid_target = (screen_ == XrScreen::Title || screen_ == XrScreen::VsSplash) ? 0.05f : 1.0f;
        briefcase_lid_open_ = warlok::motion::exp_approach(briefcase_lid_open_, lid_target, dt, 0.65f, settings_.reduced_motion);
    }

    // VS Splash 1.8 s timer -> enters Duel cleanly
    if (screen_ == XrScreen::VsSplash) {
        vs_splash_timer_ -= dt;
        if (vs_splash_timer_ <= 0.0f) {
            // The splash is a still page. If the duel's first pieces and cards are not all in yet (they were asked for
            // when the map came up), it stays a little longer rather than start the duel into a blocking load: 6 s at the
            // most, then the duel starts and loads what is missing the old way. The hand sim does not tick in real time.
            const size_t out = handsim_mode_ ? 0 : loader_.held_pending() + asks_held_;
            const auto now = std::chrono::steady_clock::now();
            if (out > 0 && !vs_holding_) {
                vs_holding_ = true;
                vs_hold_t0_ = now;
                WARLOK_LOG_INFO("WARLOK_LOAD the VS splash holds: %zu of the duel's first assets still out", out);
            }
            const float held_s = vs_holding_ ? std::chrono::duration<float>(now - vs_hold_t0_).count() : 0.0f;
            if (out == 0 || held_s >= 6.0f) {
                if (vs_holding_) WARLOK_LOG_INFO("WARLOK_LOAD the VS splash held %.2f s (%zu still out)", held_s, out);
                vs_holding_ = false;
                begin_current_node_duel();
            }
        }
    }

    // Pack Reveal sequential 0.6 s card turn-over (the old tablet's; the case's lid turns them in tick_pack_reveal)
    if (screen_ == XrScreen::PackReveal && !case_ready_ && pack_reveal_shown_ < last_pack_cards_.Num()) {
        pack_reveal_timer_ += dt;
        if (pack_reveal_timer_ >= 0.60f) {
            pack_reveal_timer_ = 0.0f;
            pack_reveal_shown_++;
            if (audio_) audio_->play_sfx("S_CardPlace", 0.85f);
            tablet_dirty_ = true;
            lid_dirty_ = true; // the pack's cards turn up on the lid (Unreal's Pack page)
        }
    }

    if (won_stamp_timer_ > 0.0f) {
        won_stamp_timer_ = std::max(0.0f, won_stamp_timer_ - dt);
        if (won_stamp_timer_ == 0.0f && screen_ == XrScreen::Map) lid_dirty_ = true;
    }

    const float drawer_target = drawer_open_ ? 1.0f : 0.0f;
    if (!frozen && drawer_hand_ < 0) drawer_slide_ = warlok::motion::exp_approach(drawer_slide_, drawer_target, dt, 0.24f, settings_.reduced_motion);   // a hand that has it moves it

    if (hourglass_flip_ > 0.0f) hourglass_flip_ = std::max(0.0f, hourglass_flip_ - wdt * 2.2f);
    if (spell_fx_timer_ > 0.0f) spell_fx_timer_ = std::max(0.0f, spell_fx_timer_ - wdt);
    if (duel_banner_timer_ > 0.0f && !frozen) {
        duel_banner_timer_ = std::max(0.0f, duel_banner_timer_ - dt);
        if (duel_banner_timer_ == 0.0f) duel_hud_dirty_ = true;
    }

    // The turntable in time: held, coasting, braked, eased home (duel_wheel.cpp; UpdateWheel, DCU:759-934).
    if (!frozen) tick_turntable(dt);

    // Input & Gameplay
    if ((screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult) && !frozen) {
        update_fan(input, input.dt);
        tick_props(input.dt);
    }
    handle_input(input);
    update_duel_inspect(wdt);   // a duel piece's card in the air follows its piece, and fades in and out
    if (screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult) {
        if (screen_ == XrScreen::Duel) step_ai_turn(dt);
        top_up_duel_requests();   // the next draws' and a fusion's assets, asked of the loader ahead of their first frame
        // Paused, the board is drawn as it stood: no figure animates, nothing glides, a battle holds its frame.
        if (!(pause_open_ && screen_ == XrScreen::Duel)) sync_duel_visuals(dt);
    }
    // A run's won duel moves on by itself after 4.5 s (HandleContinueAfterMatch); a loss shows its result after 2.8 s.
    if (screen_ == XrScreen::DuelResult) {
        duel_result_age_ += dt;
        if (duel_result_won_ && duel_result_age_ >= 4.5f && !handsim_mode_) proceed_after_duel_result();
    }

    refresh_canvases();

    // Render full stereo/mono 3D frame
    render::SceneLighting light{};
    apply_level_lighting(light);
    light.shadow_focus = table_origin() + glm::vec3(0.0f, 0.02f, 0.0f);
    light.spot_pos = table_origin() + glm::vec3(0.0f, 1.15f, 0.05f);
    if (auto* cv = core::CVarRegistry::instance().find("warlok.FigureRoughMin")) light.figure_rough_min = cv->get_float();
    if (auto* cv = core::CVarRegistry::instance().find("warlok.FigureMetalScale")) light.figure_metal_scale = cv->get_float();

    renderer_->begin_frame(input.camera, light);
    tick_perf_probe(dt);
    render_environment(input);
    if (pause_open_ && screen_ == XrScreen::Duel) {
        // Paused: the duel's own renderers (plates, signs, the teacher's hand) keep clocks of their own, and get no time.
        xr::XrFrameInput still = input;
        still.dt = 0.0f;
        render_duel_tabletop(still);
        renderer_->set_draw_category(render::Renderer::kCatPanels);
        render_world_panels(input);
        renderer_->set_draw_category(render::Renderer::kCatHands);
        render_teacher_hand(still);
    } else {
        if (screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult) {
            render_duel_tabletop(input);
        } else {
            render_briefcase_and_hub(input);
        }
        renderer_->set_draw_category(render::Renderer::kCatPanels);
        render_world_panels(input);
        renderer_->set_draw_category(render::Renderer::kCatHands);
        render_teacher_hand(input);
    }
    render_hands(input);
    renderer_->set_draw_category(render::Renderer::kCatOther);

    auto hand_code = [](const xr::HandState& h) { return !h.tracked ? 0 : h.joints_valid ? 2 : 1; };   // 2 = finger joints
    telemetry_.record_frame(dt, renderer_->last_frame_stats(), screen_name(),
                            hand_code(input.hands[0]), hand_code(input.hands[1]), input.passthrough_active);
}

std::vector<WarlokXrGame::ActivePanel> WarlokXrGame::active_panels() {
    std::vector<ActivePanel> panels;
    // A duel piece's card read in the air is no page (CH:2990-3128): it takes no presses, and any pinch puts it away
    // (duel_hands.cpp). The lid's and the shop's inspect are pages.
    if (inspect_active_ && inspect_piece_id_.empty()) {
        panels.push_back({ 5, inspect_card_quad(), &inspect_canvas_ });
    } else if (placing()) {
        // The placement step is up: no page takes a poke (PC:2087); its plaques are pressed by their own rule (tick_placer_plaques).
    } else if (pause_page_shown()) {
        panels.push_back({ 1, tablet_quad(1080.0f / 1920.0f), &pause_canvas_ });
    } else if (result_page_shown()) {
        panels.push_back({ 1, tablet_quad(1080.0f / 1920.0f), &result_canvas_ });
    } else if (run_page_shown()) {
        panels.push_back({ 1, tablet_quad(1080.0f / 1920.0f), &vs_canvas_ });
    } else if (pause_open_ || (screen_ == XrScreen::PackReveal && !case_ready_)) {
        panels.push_back({ 1, near_tablet_quad(), &tablet_canvas_ });
    } else if (screen_ == XrScreen::Duel) {
        // The duel's controls are the props (duel_controls.cpp): no panel takes presses.
    } else {
        // The lid screen takes presses once it is lit (its boot, 0.9-1.4 s into the opening).
        // Nothing on it is pressable until it has typed in (ULidScreenWidget::GetActionAt).
        // While DEAL ME IN shuts the case every lid press is dropped (RunWidgetCase.cpp:402).
        if (case_deal_t_ >= 0.0f) return panels;
        if (!case_ready_ || lid_typed() >= 0.999f) panels.push_back({ 0, lid_screen_quad(), &lid_canvas_ });
        if (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward || screen_ == XrScreen::Map || screen_ == XrScreen::Shop) {
            // Brass MENU plaque stays out in Hub/Draft/Reward/Cashier too (G6!)
            panels.push_back({ 4, menu_plaque_quad(), &menu_plaque_canvas_ });
        }
    }
    // A tablet carried by its bar takes no pokes (PC:2074, !Table->IsTabletHeld()).
    if (tablet_held()) panels.erase(std::remove_if(panels.begin(), panels.end(), [](const ActivePanel& p) { return p.slot == 1; }), panels.end());
    return panels;
}

void WarlokXrGame::handle_input(const xr::XrFrameInput& input) {
    // The system menu or a dialog took input, or the headset came off (PICO's focus awareness: pause, take no input). A duel
    // pauses, so the rival's turn and the animations don't play out behind the menu; the pause page is there when you're back.
    if ((!input.focused || !input.user_present) && screen_ == XrScreen::Duel && !pause_open_ && !duel_.IsOver()) {
        pause_open_ = true;
        pause_sub_ = 0;
        tablet_placed_ = false;
        tablet_dirty_ = true;
        WARLOK_LOG_INFO("WARLOK_XR_FOCUS the duel paused (%s)", !input.user_present ? "the headset came off" : "the game lost input");
    }
    if (!input.focused) return;
    if (input.key_pause || input.hands[xr::kHandLeft].menu_pressed) {
        if (inspect_active_) {
            inspect_active_ = false;
            return;
        }
        if (screen_ == XrScreen::Duel || screen_ == XrScreen::Draft || screen_ == XrScreen::Reward || screen_ == XrScreen::Map || screen_ == XrScreen::Shop) {
            pause_open_ = !pause_open_;
            pause_sub_ = 0;
            tablet_placed_ = false;
            tablet_dirty_ = true;
            if (audio_) audio_->play_sfx(pause_open_ ? "S_UIConfirm" : "S_UIBack", 0.8f);
        } else if (screen_ == XrScreen::Settings || screen_ == XrScreen::Credits || screen_ == XrScreen::DeckView) {
            close_sub_screen();
            if (audio_) audio_->play_sfx("S_UIBack", 0.8f);
        }
    }

    if (input.key_toggle_passthrough) {
        settings_.passthrough = !settings_.passthrough;   // the tick applies it
        lid_dirty_ = tablet_dirty_ = placer_dirty_ = true;
    }
    if (input.key_toggle_placement) {
        if (placing_over_) { placing_over_ = false; placer_.state = 0; }
        else if (screen_ == XrScreen::TablePlacement) close_sub_screen();
        else open_placement_over("the desktop's key");
    }

    // The pages a hand can press. Hands-native, as Unreal on a headset (warlok.XR.Lasers 0; UseLasers,
    // WarlokXRPlayerController.cpp:538-541, 2397): a fingertip (or a controller's tip) pressed through the page is the only
    // press, with either hand. An aim ray and a pinch press nothing: playtest 27's lid fired whichever button a hand's
    // ray crossed whenever the player pinched (docs/XR_PORT_AUDIT.md A7, D1, D4). Only the desktop preview's mouse keeps
    // the ray (input.pointer_rays).
    std::string new_hover;
    int new_hover_slot = -1;
    int new_hover_hand = -1;
    std::string fired_btn;

    // The case in your hands (case_hands.cpp): a pinch pulls a lid card, a pinch or a fist lifts a part of the case. First
    // in a pinch's and a fist's order (SelectPressed, GrabPressed: PC:2316, 2566), and a hand holding one pokes nothing.
    update_case_hands(input);
    // A fist at the tablet's gold bar carries it (tablet_carry.cpp). Asked after the case's parts and the duel's own fist
    // picks (GrabPressed's order, PC:2563-2611); a held tablet is then left out of the faces below.
    update_tablet_carry(input);
    const std::vector<ActivePanel> panels = active_panels();
    constexpr int kStartPadSlot = 7;
    std::vector<PokeFace> faces;
    faces.reserve(panels.size() + 1);
    for (const auto& p : panels) faces.push_back({ p.slot, p.quad });
    // The case's START pad on the title: pressed like any button, shut or open, and not while the case is moving (IsSettled:
    // the storyboard at 0 or 1.4 s) nor while dealing in (RunWidgetCase.cpp:402-420).
    const bool start_settled = case_open_t_ <= 0.0f || (case_want_open_ && case_open_t_ >= 1.4f && lid_typed() >= 0.999f);
    if (screen_ == XrScreen::Title && !briefcase_opening_ && case_ready_ && start_settled && case_deal_t_ < 0.0f && !placing() &&
        (title_case_open_ ? case_open_t_ > 0.0f : case_open_t_ <= 0.0f)) {
        faces.push_back({ kStartPadSlot, case_start_quad() });
    }
    auto canvas_of = [&](int slot) -> ui::UiCanvas* {
        for (const auto& p : panels) if (p.slot == slot) return p.canvas;
        return nullptr;
    };
    // A new page takes no press meant for the one before it (UpdateTabletScreen: 0.35 s, and a fresh approach).
    const int page_key = static_cast<int>(screen_) * 16 + (pause_open_ ? 8 : 0) + (inspect_active_ && inspect_piece_id_.empty() ? 4 : 0) +
                         (pause_open_ ? pause_sub_ & 3 : 0);
    if (page_key != poke_page_key_) {
        poke_page_key_ = page_key;
        poke_quiet_ = 0.35f;
        poke_[0].armed = poke_[1].armed = false;
    }
    poke_quiet_ = std::max(0.0f, poke_quiet_ - input.dt);

    for (int h = 0; h < 2; ++h) {
        const auto& hand = input.hands[h];
        if (!hand.tracked || case_holding(h)) { poke_[h].lose(); continue; }   // a hand holding a lid card or a part pokes nothing (PC:2087)
        // A fingertip, or a controller's tip (its pinch point), as the props take a controller.
        const glm::vec3 poke_tip = hand.joints_valid ? hand.index_tip : hand.pinch_pos;
        const PokeHand::Result pk = poke_[h].update(poke_tip, faces.data(), static_cast<int>(faces.size()), input.dt, poke_quiet_ > 0.0f);
        ui::UiCanvas* over = pk.over ? canvas_of(pk.slot) : nullptr;
        if (over) {
            const std::string bid = over->hit_test(pk.u, pk.v);
            // The main menu lights a line only from 5 cm: START does the lit line, and a hand on its way down to START passes QUIT.
            const bool lights = screen_ != XrScreen::Title || pk.depth < 0.05f;
            if (!bid.empty() && lights) { new_hover = bid; new_hover_slot = pk.slot; new_hover_hand = h; }
        }
        const bool pick_touch_read = !input.pointer_rays && !bot_.active && !handsim_mode_ &&
                                     (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward);
        if (pk.ev == PokeHand::Event::Press) {
            const std::string press_bid = over ? over->hit_test(pk.u, pk.v) : std::string();
            const bool suppress_pick_poke = pick_touch_read && press_bid.rfind("pick_card_", 0) == 0;
            // The press itself, as the finger goes down: a click the hand can hear (hands feel no buzz) and a tap a controller
            // can feel (PC:2159-2166: UITick at 0.5 and pitch 1.35; haptics 0.5 for 30 ms).
            if (!suppress_pick_poke) {
                if (audio_) audio_->play_sfx("S_UITick", 0.5f, 1.35f);
                if (xr_session_) xr_session_->trigger_haptic(h, 0.5f, 30.0f);
            }
            if (pk.slot == kStartPadSlot) {
                // The pad acts as it goes down (UBriefcaseStartPad). Shut, it opens the case; open on the main menu, it does the
                // lit item, or with NEW GAME's confirm up the confirm's lit button (RunWidgetCase.cpp:410-414; LSH:216-217).
                if (!title_case_open_) fired_btn = "title_start";
                else if (confirm_action_ == "menu_new") fired_btn = menu_conf_sel_ == 0 ? "menu_new_confirm" : "menu_cancel";
                else {
                    const auto ids = menu_item_ids();
                    fired_btn = ids[static_cast<size_t>(std::clamp(menu_sel_, 0, static_cast<int>(ids.size()) - 1))];
                }
            }
            if (pk.slot == 0 && bot_.active && !bot_press_plane_logged_) {
                // The play bot's proof of the press plane: where the fingertip went down, off the glass (Unreal: 0.03 + 1.6 cm).
                bot_press_plane_logged_ = true;
                const WorldQuad g = lid_glass_quad(), pq = lid_screen_quad();
                WARLOK_LOG_INFO("PLAYBOT PRESS PLANE: the fingertip went down %.2f cm in front of the lid's glass; the press layer is %.2f cm off it",
                                glm::dot(poke_[h].f - g.center, g.normal) * 100.0f, glm::dot(pq.center - g.center, g.normal) * 100.0f);
            }
            if (bot_.active) WARLOK_LOG_INFO("INPUT poke down, hand %d, face %d at (%.2f, %.2f): '%s'", h, pk.slot, pk.u, pk.v,
                                             over ? over->hit_test(pk.u, pk.v).c_str() : (pk.slot == kStartPadSlot ? "title_start" : ""));
        } else if (pk.ev == PokeHand::Event::Click && over) {
            // A page's button acts as the finger comes back off it, where it went down (Slate's down-and-up click).
            // On Draft / Reward with real hands, touching is dedicated to reading the card; tapping fingers together selects it.
            const std::string bid = over->hit_test(pk.u, pk.v);
            if (!bid.empty() && !(pick_touch_read && bid.rfind("pick_card_", 0) == 0)) fired_btn = bid;
        }

        if (!input.pointer_rays) continue;
        // The desktop preview's pointer: the mouse's ray hovers a button and a click presses it.
        for (const auto& p : panels) {
            Ray r{ hand.aim_origin, hand.aim_dir };
            float t = 0, u = 0, v = 0;
            if (!ray_intersect_quad(r, p.quad, 3.0f, t, u, v)) continue;
            const std::string bid = p.canvas->hit_test(u, v);
            if (bid.empty()) continue;
            new_hover = bid;
            if (hand.pinch_pressed) fired_btn = bid;
        }
    }

    draft_hover_hand_ = new_hover_hand;
    if (!capture_hover_id_.empty()) new_hover = capture_hover_id_;   // a still's pointer (lid_preview_for_capture)
    if (new_hover != hovered_btn_id_) {
        hovered_btn_id_ = new_hover;
        // A hover's tick on the tablet's pages, plus a crisp tactile tick when touching a Draft/Reward card to read it.
        if (!hovered_btn_id_.empty() && audio_) {
            if (new_hover_slot == 1) audio_->play_sfx("S_UITick", 0.3f, 1.4f);
            else if (hovered_btn_id_.rfind("pick_card_", 0) == 0) audio_->play_sfx("S_UITick", 0.28f, 1.45f);
        }
        // The main menu's light moves to the item last pointed at and stays there (LidScreenWidget.cpp:3232-3240): START does it.
        if (screen_ == XrScreen::Title && title_case_open_ && !hovered_btn_id_.empty()) {
            if (confirm_action_ == "menu_new") {
                if (hovered_btn_id_ == "menu_new_confirm") menu_conf_sel_ = 0;
                else if (hovered_btn_id_ == "menu_cancel") menu_conf_sel_ = 1;
            } else {
                const auto ids = menu_item_ids();
                for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == hovered_btn_id_) menu_sel_ = static_cast<int>(i);
            }
        }
        lid_dirty_ = tablet_dirty_ = duel_hud_dirty_ = placer_dirty_ = menu_plaque_dirty_ = true;
        if (inspect_active_) inspect_dirty_ = true;
    }

    // The play bot's input trace: each let-go in a duel, where, and what was held over which square.
    if (bot_.active && screen_ == XrScreen::Duel && (input.hands[xr::kHandRight].pinch_released || input.hands[xr::kHandRight].grasp_released) &&
        (dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty())) {
        const auto& t = input.hands[xr::kHandRight];
        const glm::vec3 tp = t.joints_valid ? t.index_tip : t.pinch_pos;
        WARLOK_LOG_INFO("INPUT let go at (%.3f, %.3f, %.3f): card %d stack %d piece '%s', square under it (%d, %d) [last frame's]",
                        tp.x, tp.y, tp.z, dragging_card_idx_, dragging_bundle_ ? 1 : 0, dragging_piece_id_.c_str(), hovered_bx_, hovered_by_);
    }
    // The play bot's input trace: where each pinch in a duel was and what took it.
    if (bot_.active && screen_ == XrScreen::Duel && (input.hands[xr::kHandRight].pinch_pressed || input.hands[xr::kHandRight].grasp_pressed)) {
        const auto& t = input.hands[xr::kHandRight];
        const glm::vec3 tp = t.joints_valid ? t.index_tip : t.pinch_pos;
        WARLOK_LOG_INFO("INPUT %s at (%.3f, %.3f, %.3f): button '%s', pause %d, inspect %d, pull %.3f m, hourglass %.3f m, stack %d",
                        t.pinch_pressed ? "pinch" : "fist", tp.x, tp.y, tp.z, fired_btn.c_str(), pause_open_ ? 1 : 0, inspect_active_ ? 1 : 0,
                        glm::length(tp - drawer_pull_world()), glm::length(tp - hourglass_world()), fusion_stack_ready_ ? 1 : 0);
    }
    if (!fired_btn.empty()) {
        handle_ui_button(fired_btn);
        return;
    }

    // (The case's START pad is one of the faces above, pressed as any button is.) Without the case's mesh the old
    // nearness test stands in for it.
    if (screen_ == XrScreen::Title && !briefcase_opening_ && !title_case_open_ && !case_ready_) {
        const glm::vec3 start_btn_pos = table_origin() + glm::vec3(0.0f, 0.06f, 0.13f);
        for (int h = 0; h < 2; ++h) {
            if (!input.hands[h].tracked) continue;
            const glm::vec3 tp = input.hands[h].joints_valid ? input.hands[h].index_tip : input.hands[h].pinch_pos;
            if (glm::length(tp - start_btn_pos) < 0.055f) {
                handle_ui_button("title_start");
                return;
            }
        }
    }

    if (placing()) {
        handle_placement_input(input);   // the placement step, alone or over a duel (pokes, pinches and fists are its own then)
    } else if (screen_ == XrScreen::Duel && !pause_open_ && !(inspect_active_ && inspect_piece_id_.empty())) {
        handle_duel_input(input);
    } else if (screen_ == XrScreen::Duel && pause_open_ && fired_btn.empty()) {
        // The MENU plaque again resumes, as the pause page says (the plaque toggles: XT:907-912, PC:2375-2384). The duel's
        // own input sleeps under the pause, so the plaque is looked at here.
        for (int h = 0; h < 2; ++h) {
            const auto& hs = input.hands[h];
            if (!hs.tracked || !hs.pinch_pressed) continue;
            const glm::vec3 dd = fingertip_world(hs) - (menu_plaque_world() - glm::vec3(0.0f, 0.0035f, 0.0f));
            if (glm::length(glm::vec2(dd.x, dd.z)) < 0.07f && std::fabs(dd.y) < 0.045f) { handle_ui_button("duel_pause"); break; }
        }
    }
}

void WarlokXrGame::handle_ui_button(const std::string& id) {
    // Each press makes its own sound (ui_sound_for: S_UITick for picks, tabs and BACK, S_UIConfirm for what moves the game on;
    // a refusal plays S_UIBack in its handler). The press itself was heard and felt by the hand that made it (handle_input).
    if (const std::string snd = ui_sound_for(id); audio_ && !snd.empty()) audio_->play_sfx(snd, 0.8f);
    if (pause_open_) tablet_dirty_ = true;   // the pause page shows what a press changed (it repaints after the input, this frame)
    if (!lid_notice_.empty()) { lid_notice_.clear(); lid_dirty_ = true; }   // a press builds the page again; a notice it posts comes after
    auto refuse = [&](const std::string& notice) {   // S_UIBack and the notice (a page with no ticker shows none)
        if (audio_) audio_->play_sfx("S_UIBack", 0.8f);
        ++ui_refusals_;
        if (!notice.empty()) lid_notice(notice);
        WARLOK_LOG_INFO("WARLOK_XRCASE refused: %s (%s)", id.c_str(), notice.c_str());
    };

    // Ask once (FOLD, QUIT, RESET, QUIT TO TITLE): a second press within 3 s does it (RunWidgetCase.cpp:527-533, 752-757,
    // 928-934). The button keeps its words; the ask is an amber notice on the lid's ticker, and a tick.
    auto need_confirm = [&](const std::string& key, const char* notice = nullptr) -> bool {
        if (confirm_action_ == key && confirm_timer_ > 0.0f) {
            confirm_action_.clear();
            confirm_timer_ = 0.0f;
            return false; // confirmed!
        }
        confirm_action_ = key;
        confirm_timer_ = 3.0f;
        lid_dirty_ = tablet_dirty_ = true;
        if (audio_) audio_->play_sfx("S_UITick", 0.8f);
        if (notice) lid_notice(notice);
        return true;
    };

    if (id == "inspect_close") {
        inspect_active_ = false;
    } else if (id == "title_start") {
        if (case_ready_) {
            // Unreal: START opens the case on the title; its lid screen boots into the main menu (Playtest 4), the first item
            // lit (CONTINUE with a run kept, else NEW GAME; LSH:216). CaseOpen plays S_UIConfirm (RunWidgetCase.cpp:446).
            title_case_open_ = true;
            menu_sel_ = 0;
            menu_built_ = false;   // its items rise in again once the screen is lit
            lid_dirty_ = true;
        } else {
            briefcase_opening_ = true;
            briefcase_opening_t_ = 0.0f;
            briefcase_open_dest_ = XrScreen::DeckPick;
        }
        if (audio_) audio_->play_sfx("S_UIConfirm", 0.8f);
    } else if (id == "title_resume") {
        WarlokRun::FRunSave sv;
        if (save_store_.load_run(sv)) {
            run_ = sv.Run;
            // The case's next table comes first: DEAL ME IN, or BACK TO THE DUEL with a duel kept, which then comes back as
            // it was. A boss scene starts over: her lines play again before her duel (LoadRun, WarlokRunSubsystem.cpp:95-102).
            // The duel used to start inside this press, under the finger that had just poked CONTINUE.
            dialogue_line_ = 0;
            duel_waiting_ = sv.bHasDuel && sv.Duel.Node == run_.Node && !sv.Duel.State.IsOver();
            if (duel_waiting_) waiting_duel_ = sv.Duel;
            if (run_.Phase == WarlokRun::EPhase::Dialogue || run_.Phase == WarlokRun::EPhase::Duel) run_.Phase = WarlokRun::EPhase::Map;
            WARLOK_LOG_INFO("WARLOK_SAVE loaded: node %d, phase %d, %s", run_.Node, static_cast<int>(run_.Phase),
                            duel_waiting_ ? "a duel waiting at the next table" : "no duel kept");
            const XrScreen dest = run_.Phase == WarlokRun::EPhase::Draft  ? XrScreen::Draft
                                : run_.Phase == WarlokRun::EPhase::Reward ? XrScreen::Reward
                                : run_.Phase == WarlokRun::EPhase::Shop   ? XrScreen::Shop
                                                                          : XrScreen::Map;
            set_screen(dest);
            // CaseContinue (RunWidgetCase.cpp:607-613): the run's page types in with WELCOME BACK on its ticker.
            lid_notice(duel_waiting_ ? "WELCOME BACK · YOUR DUEL WAITS, TURN " + std::to_string(WarlokCore::TurnShown(waiting_duel_.State)) : std::string("WELCOME BACK"));
        }
    } else if (id == "menu_continue") {
        // The lid's main menu (Unreal Playtest 4): CONTINUE brings the kept run back.
        handle_ui_button("title_resume");
        return;
    } else if (id == "menu_new") {
        // Run v2 (GMixedDecks = 1): NEW GAME opens the 13-round draft straight away; with a run kept it asks first.
        if (save_store_.has_saved_run()) {
            confirm_action_ = "menu_new";
            confirm_timer_ = 1e9f; // stays up until answered
            menu_conf_sel_ = 1;    // BACK lit to begin with (LSH:217): START on it goes back
            lid_dirty_ = true;
            return;
        }
        start_new_run(WarlokRun::EStarterDeck::Samurai);
    } else if (id == "menu_new_confirm") {
        // Ends the kept run as FOLD does and starts a fresh Run v2 draft.
        confirm_action_.clear();
        confirm_timer_ = 0.0f;
        duel_waiting_ = false;
        save_store_.clear_run();
        start_new_run(WarlokRun::EStarterDeck::Samurai);
    } else if (id.rfind("pick_card_", 0) == 0) {
        const int idx = std::atoi(id.c_str() + 10);
        const bool was_draft = (run_.Phase == WarlokRun::EPhase::Draft);
        const int round_was = WarlokRun::DraftRoundOnShow(run_);
        const std::string card_name = (idx >= 0 && idx < run_.PickOffer.Num())
            ? ui::fstr_to_utf8(WarlokCore::MonsterName(run_.PickOffer[idx])) : std::string();
        if (WarlokRun::PickCard(run_, idx)) {
            if (audio_) audio_->play_sfx("S_UIConfirm", 0.75f, 1.05f);
            persist_run_save();
            pick_anim_t_ = settings_.reduced_motion ? 1.0f : 0.0f;
            lid_pv_.key.clear();
            lid_pv_.a = 0.0f;
            draft_read_id_.clear();
            WARLOK_LOG_INFO("%s picked slot %d (%s): deck %d cards, next phase %d",
                            was_draft ? "WARLOK_DRAFT" : "WARLOK_REWARD", idx, card_name.c_str(),
                            run_.Deck.Num(), static_cast<int>(run_.Phase));
            if (run_.Phase == WarlokRun::EPhase::Draft) {
                lid_dirty_ = true;
            } else if (run_.Phase == WarlokRun::EPhase::Map) {
                set_screen(XrScreen::Map);
                lid_notice("DECK DRAFTED · " + std::to_string(run_.Deck.Num()) + " CARDS");
            } else if (run_.Phase == WarlokRun::EPhase::Shop) {
                set_screen(XrScreen::Shop);
                lid_notice("ADDED " + card_name + " · " + std::to_string(run_.Deck.Num()) + " CARDS");
            }
            (void)round_was;
        } else {
            refuse("PICK A CARD ON SHOW");
        }
    } else if (id == "menu_cancel") {
        confirm_action_.clear();
        confirm_timer_ = 0.0f;
        lid_dirty_ = true;
    } else if (id.rfind("deck_open_", 0) == 0) {
        // The deck pick (Unreal Nov 19 2026): a deck's picture opens its cards, where PICK THIS DECK starts the run.
        selected_deck_idx_ = std::atoi(id.c_str() + 10);
        handle_ui_button("deck_pick_cards");
        return;
    } else if (id == "deck_quick") {
        // A first run's one press: PLAY the first deck (Unreal QuickPick).
        selected_deck_idx_ = 0;
        handle_ui_button("deck_begin");
        return;
    } else if (id == "title_settings") {
        pause_open_ = false;
        open_sub_screen(XrScreen::Settings);
    } else if (id == "title_credits") {
        open_sub_screen(XrScreen::Credits);
    } else if (id == "title_place") {
        pause_open_ = false;
        open_placement_over("PLACE TABLE");
    } else if (id == "deck_pick_cards") {   // before the deck_pick_ prefix, which would take it for deck "cards"
        deck_view_from_pick_ = true;
        deck_view_page_ = 0;
        open_sub_screen(XrScreen::DeckView);
    } else if (id.rfind("deck_pick_", 0) == 0) {
        selected_deck_idx_ = std::atoi(id.c_str() + 10);
        lid_dirty_ = true;
    } else if (id == "deck_begin") {
        auto decks = WarlokRun::PlayerStarterDecks();
        int idx = std::clamp(selected_deck_idx_, 0, std::max<int>(0, decks.Num() - 1));
        start_new_run(decks.IsEmpty() ? WarlokRun::EStarterDeck::Samurai : decks[idx]);
    } else if (id == "deck_view" && pause_open_ && screen_ == XrScreen::Duel) {
        pause_sub_ = 3;   // the duel's deck on the tablet (BuildDeckPage)
        pause_deck_page_ = 0;
    } else if (id == "pause_deck_prev") {
        pause_deck_page_ = std::max(0, pause_deck_page_ - 1);
    } else if (id == "pause_deck_next") {
        ++pause_deck_page_;
    } else if (id == "deck_view") {
        deck_view_from_pick_ = false;
        deck_view_page_ = 0;
        pause_open_ = false;
        open_sub_screen(XrScreen::DeckView);
    } else if (id == "deck_prev") {
        deck_view_page_ = std::max(0, deck_view_page_ - 1);
        lid_dirty_ = true;
    } else if (id == "deck_next") {
        deck_view_page_++;
        lid_dirty_ = true;
    } else if (id.rfind("deck_inspect_", 0) == 0) {
        if (case_ready_) return;   // on the lid a card is pinched off the glass to read it (D7), not pressed
        int idx = std::atoi(id.c_str() + 13);
        TArray<WarlokCore::FCard> src = deck_view_from_pick_
            ? WarlokRun::ThemedDeck(WarlokRun::PlayerStarterDecks()[std::clamp(selected_deck_idx_, 0, 4)], TEXT("p0"))
            : (return_screen_ == XrScreen::Duel ? duel_.Players[0].Deck : run_.Deck);
        if (idx >= 0 && idx < src.Num()) open_card_inspect(src[idx]);
    } else if (id == "back_to_prev") {
        close_sub_screen();
    } else if (id == "back_to_title") {
        if (pause_open_ && need_confirm("back_to_title")) return;
        if (!pause_open_ && screen_ == XrScreen::Map && WarlokRun::IsRunActive(run_)) {
            // LEAVE THE HOUSE (CaseLeave, RunWidgetCase.cpp:494-514): the run kept in its save for CONTINUE, the case shut, and
            // the run out of memory (the title's case shows a new run's chips again).
            if (audio_) audio_->play_sfx("S_UITick", 0.8f);
            persist_run_save();
            pause_open_ = false;
            set_screen(XrScreen::Title);
            run_ = {};
            duel_waiting_ = false;
            WARLOK_LOG_INFO("WARLOK_CASE leave: the run kept for CONTINUE");
            return;
        }
        if (audio_) audio_->play_sfx("S_UIConfirm", 0.8f);
        pause_open_ = false;
        set_screen(XrScreen::Title);
    } else if (id == "map_fold") {
        if (need_confirm("map_fold", "FOLD AGAIN TO END THIS RUN")) return;
        if (audio_) audio_->play_sfx("S_UIConfirm", 0.8f);
        duel_waiting_ = false;
        save_store_.clear_run();
        run_ = {};
        set_screen(XrScreen::Title);
    } else if (id == "map_play") {
        // DEAL ME IN (RunWidgetCase.cpp:450-491): the screen collapses to a line, the lid comes down, and 1.7 s after the press
        // the duel deals (tick_case_deal); every lid and START press is dropped meanwhile. The hand sim deals at once.
        if (case_deal_t_ >= 0.0f) return;
        if (case_ready_ && !handsim_mode_) {
            case_deal_t_ = 0.0f;
            lid_dirty_ = true;
            WARLOK_LOG_INFO("WARLOK_XRCASE deal me in: the case shuts, the duel in 1.7 s");
            return;
        }
        WarlokRun::EnterNode(run_);
        if (run_.Phase == WarlokRun::EPhase::Dialogue) {
            dialogue_line_ = 0;
            set_screen(XrScreen::Dialogue);
        } else {
            enter_vs_splash_for_node();
        }
    } else if (id == "vs_skip") {
        // The splash ends now, and the duel starts at the next tick if its first assets are in (the hold in
        // tick_and_render_impl), not inside this press with whatever is missing loaded on the frame thread.
        if (screen_ == XrScreen::VsSplash) vs_splash_timer_ = 0.0f;
        else begin_current_node_duel();
    } else if (id == "dlg_next") {
        const auto& node = WarlokRun::CurrentNode(run_);
        if (dialogue_line_ == 0 && node.Dialogue[1] && node.Dialogue[1][0]) {
            dialogue_line_ = 1;
            tablet_dirty_ = true;
        } else {
            WarlokRun::FinishDialogue(run_);
            enter_vs_splash_for_node();
        }
    } else if (id == "result_continue") {
        proceed_after_duel_result();
    } else if (id.rfind("shop_sel_card_", 0) == 0) {
        shop_sel_kind_ = 1;
        shop_sel_idx_ = std::atoi(id.c_str() + 14);
        lid_dirty_ = true;
    } else if (id.rfind("shop_sel_pack_", 0) == 0) {
        shop_sel_kind_ = 2;
        shop_sel_idx_ = std::atoi(id.c_str() + 14);
        lid_dirty_ = true;
    } else if (id == "shop_sel_talisman") {
        shop_sel_kind_ = 3;
        shop_sel_idx_ = 0;
        lid_dirty_ = true;
    } else if (id == "shop_sel_talisman_2") {
        shop_sel_kind_ = 4;
        shop_sel_idx_ = 1;
        lid_dirty_ = true;
    } else if (id == "shop_inspect") {
        if (shop_sel_kind_ == 1 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run_.Offers.Num()) {
            open_card_inspect(run_.Offers[shop_sel_idx_].Card, "Cashier Offer");
        }
    } else if (id == "shop_buy_selected") {
        // BUY (RunWidgetCase.cpp:1086-1166): S_Coin for every buy; nothing picked, sold, or too dear is refused with S_UIBack
        // and a notice (the cashier's page has no ticker in XR: the sound alone is seen).
        auto chips_left = [&] { return ui::fstr_to_utf8(WarlokCore::ChipsText(run_.Tokens)) + " LEFT"; };
        if (shop_sel_kind_ == 1 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run_.Offers.Num()) {
            const std::string name = ui::fstr_to_utf8(WarlokCore::MonsterName(run_.Offers[shop_sel_idx_].Card));
            if (WarlokRun::BuyOffer(run_, shop_sel_idx_)) {
                if (audio_) audio_->play_sfx("S_Coin", 0.9f);
                shop_sel_kind_ = 0;
                persist_run_save();
                lid_dirty_ = true;
                lid_notice("BOUGHT " + name + " · " + chips_left());
            } else {
                refuse(run_.Offers[shop_sel_idx_].bSold ? "SOLD ALREADY" : "NOT ENOUGH CHIPS: YOU KEEP 1");
            }
        } else if (shop_sel_kind_ == 2 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run_.Packs.Num()) {
            auto pack_copy = run_.Packs[shop_sel_idx_];
            if (WarlokRun::BuyPack(run_, shop_sel_idx_)) {
                if (audio_) audio_->play_sfx("S_Coin", 0.9f);
                last_pack_name_ = ui::fstr_to_utf8(pack_copy.Name);
                last_pack_cards_ = pack_copy.Cards;
                // On the case's lid every card starts face down and they turn up once the page has typed in (TickPack).
                pack_reveal_shown_ = case_ready_ ? 0 : 1;
                pack_reveal_timer_ = 0.0f;
                shop_sel_kind_ = 0;
                persist_run_save();
                set_screen(XrScreen::PackReveal);
                lid_notice("OPENED " + last_pack_name_ + " · " + chips_left());
            } else {
                refuse(pack_copy.bSold ? "SOLD ALREADY" : "NOT ENOUGH CHIPS: YOU KEEP 1");
            }
        } else if (shop_sel_kind_ == 3) {
            if (WarlokRun::BuyTalisman(run_, 0)) {
                if (audio_) audio_->play_sfx("S_Coin", 0.9f);
                shop_sel_kind_ = 0;
                persist_run_save();
                lid_dirty_ = true;
            } else {
                refuse("NOT ENOUGH CHIPS: YOU KEEP 1");
            }
        } else if (shop_sel_kind_ == 4) {
            if (WarlokRun::BuyTalisman(run_, 1)) {
                if (audio_) audio_->play_sfx("S_Coin", 0.9f);
                shop_sel_kind_ = 0;
                persist_run_save();
                lid_dirty_ = true;
            } else {
                refuse("NOT ENOUGH CHIPS: YOU KEEP 1");
            }
        } else {
            refuse("PICK A PACK OR A TALISMAN FIRST");
        }
    } else if (id == "shop_reroll") {
        // REROLL (RunWidgetCase.cpp:996-1014): S_Coin at 0.7, pitch 0.85; too dear, S_UIBack and the notice.
        if (WarlokRun::Reroll(run_)) {
            if (audio_) audio_->play_sfx("S_Coin", 0.7f, 0.85f);
            shop_sel_kind_ = 0;
            persist_run_save();
            lid_dirty_ = true;
            lid_notice(std::string(WarlokRun::GShopGoods ? "NEW GOODS · " : "NEW CARDS · ") + ui::fstr_to_utf8(WarlokCore::ChipsText(run_.Tokens)) + " LEFT");
        } else {
            refuse("NOT ENOUGH CHIPS: YOU KEEP 1");
        }
    } else if (id == "shop_burn_toggle") {
        // BURN A CARD (RunWidgetCase.cpp:1016-1035): only when you can (CanBurn: once a cashier, the price, the deck over its
        // floor); else S_UIBack, and the reason as a notice. BACK from the burn page is S_UITick.
        if (!burn_mode_ && !WarlokRun::CanBurn(run_)) {
            refuse(run_.BurnNode == run_.Node ? std::string("ONE BURN A CASHIER")
                   : (run_.Deck.Num() <= WarlokRun::GBurnAbove ? "YOUR DECK KEEPS MORE THAN " + std::to_string(WarlokRun::GBurnAbove) + " CARDS"
                                                              : std::string("NOT ENOUGH CHIPS: YOU KEEP 1")));
            return;
        }
        if (audio_) audio_->play_sfx("S_UITick", 0.8f);
        burn_mode_ = !burn_mode_;
        burn_sel_idx_ = -1;
        deck_view_page_ = 0;
        lid_dirty_ = true;
    } else if (id.rfind("shop_burn_sel_", 0) == 0) {
        int idx = std::atoi(id.c_str() + 14);
        burn_sel_idx_ = (burn_sel_idx_ == idx) ? -1 : idx;
        lid_dirty_ = true;
    } else if (id == "shop_burn_confirm") {
        // The burn's confirm (RunWidgetCase.cpp:1046-1073): no pick, S_UIBack and the notice; burned, S_Damage and back to the
        // cashier; refused by the rules, S_UIBack.
        if (burn_sel_idx_ < 0 || burn_sel_idx_ >= run_.Deck.Num()) {
            refuse("PRESS A CARD TO BURN FIRST");
        } else {
            const auto card = run_.Deck[burn_sel_idx_];
            const std::string name = ui::fstr_to_utf8(WarlokCore::MonsterName(card));
            if (WarlokRun::BurnCard(run_, card.Suit, card.Rank)) {
                if (audio_) audio_->play_sfx("S_Damage", 0.85f);
                burn_mode_ = false;
                burn_sel_idx_ = -1;
                persist_run_save();
                lid_dirty_ = true;
                lid_notice("BURNED " + name + " · " + std::to_string(run_.Deck.Num()) + " CARDS · " +
                           ui::fstr_to_utf8(WarlokCore::ChipsText(run_.Tokens)) + " LEFT");
                WARLOK_LOG_INFO("WARLOK_XRCASE burned %s: %d cards", name.c_str(), run_.Deck.Num());
            } else {
                refuse("CAN'T BURN NOW");
            }
        }
    } else if (id == "shop_leave") {
        WarlokRun::LeaveShop(run_);
        persist_run_save();
        set_screen(XrScreen::Map);
    } else if (id == "pack_reveal_all") {
        reveal_pack_now();
    } else if (id.rfind("pack_inspect_", 0) == 0) {
        if (case_ready_) return;   // on the lid a card is pinched off the glass to read it (D7), not pressed
        int idx = std::atoi(id.c_str() + 13);
        if (idx >= 0 && idx < last_pack_cards_.Num()) open_card_inspect(last_pack_cards_[idx], last_pack_name_);
    } else if (id == "pack_close") {
        // BACK TO THE CASHIER (RunWidgetCase.cpp:817-831): while the pack's cards are still turning up it shows the rest at
        // once and stays; the next press goes back to the cashier.
        if (pack_reveal_shown_ < last_pack_cards_.Num()) { reveal_pack_now(); ++pack_back_reveals_; return; }
        if (audio_) audio_->play_sfx("S_UITick", 0.8f);
        set_screen(XrScreen::Shop);
    } else if (id == "summary_next") {
        summary_page_ = std::min(4, summary_page_ + 1);
        tablet_dirty_ = true;
    } else if (id == "defeat_main_menu") {
        set_screen(XrScreen::Title);   // a lost run's MAIN MENU: back to the title's case
    } else if (id == "defeat_retry_deck") {
        start_new_run(run_.Starter);
    } else if (id == "summary_new_run") {
        start_new_run(WarlokRun::EStarterDeck::Samurai);
    } else if (id == "duel_end_turn") {
        if (duel_.Current == 0) apply_player_action(WarlokCore::FAction::EndTurn());
    } else if (id == "duel_drawer") {
        drawer_open_ = !drawer_open_;
        duel_hud_dirty_ = true;
    } else if (id == "duel_facedown") {
        if (WarlokCore::GAllowFaceDown) {
            place_face_down_ = !place_face_down_;
            duel_hud_dirty_ = true;
        }
    } else if (id == "duel_fuse_confirm") {
        if (drawer_card_ids_.size() >= 2 && duel_.Current == 0) {
            TArray<FString> cids;
            for (const auto& s : drawer_card_ids_) cids.Add(ui::utf8_to_fstr(s));
            auto sqs = WarlokCore::SummonSquares(duel_, 0);
            if (!sqs.IsEmpty()) {
                const bool down = WarlokCore::GAllowFaceDown != 0 && place_face_down_;
                apply_player_action(WarlokCore::FAction::Fuse(cids, sqs[0].X, sqs[0].Y, down,
                                                              (down && place_def_) ? WarlokCore::EStance::Def : WarlokCore::EStance::Atk));
            }
        }
    } else if (id == "duel_pause") {
        pause_open_ = !pause_open_;
        tablet_placed_ = false;
        pause_sub_ = 0;
        tablet_dirty_ = true;
    } else if (id == "pause_resume") {
        pause_open_ = false;
        pause_sub_ = 0;
        tablet_dirty_ = true;
    } else if (id == "pause_rules") {
        pause_sub_ = 2;   // RULES & HANDS on the tablet (BuildRulesPage)
        rules_tab_ = 0;
    } else if (id == "rules_tab_0" || id == "rules_tab_1") {
        rules_tab_ = id.back() - '0';
    } else if (id == "pause_settings") {
        pause_sub_ = 1;   // SETTINGS on the tablet (BuildSettingsPage); a duel stays where it is
    } else if (id == "pause_back") {
        pause_sub_ = 0;
    } else if (id == "pause_set_reset") {
        // RESET puts the open tab back; it asks once (RESET: SURE? for 3 s).
        if (elapsed_sec_ - pause_reset_asked_ > 3.0f) { pause_reset_asked_ = elapsed_sec_; return; }
        pause_reset_asked_ = -100.0f;
        reset_settings_tab(settings_tab_);
    } else if (id == "pause_recenter") {
        // RECENTER VIEW (PauseMenuWidget.cpp:92-93, WarlokXRPlayerController.cpp:1954-1959; the lid's SEAT row, RunWidgetCase.cpp
        // :919-922): a re-seat facing the board, the tablet back in front of the eye, and on a headset the placement step, where
        // the table is moved by hand and kept (playtests 21 and 22). Over a duel the placer opens on the live duel; elsewhere
        // as the placement step, back to the page it came from on KEEP. Not for the desktop preview's mouse or the hand sim.
        const bool from_lid = !pause_open_;
        if (xr_session_) xr_session_->recenter();
        tablet_placed_ = false;
        pause_open_ = false;
        pause_sub_ = 0;
        if (from_lid) lid_notice("VIEW RECENTERED");
        if (!handsim_mode_ && !last_pointer_rays_) {
            open_placement_over("asked: RECENTER VIEW");   // over whatever is up: the duel, the map, the lid's settings
        }
    } else if (id == "pause_forfeit") {
        pause_sub_ = 4;   // FORFEIT? asks first (BuildForfeitPage)
    } else if (id == "forfeit_confirm") {
        pause_open_ = false;   // the pause goes first, so the loss plays out on the board
        pause_sub_ = 0;
        duel_.Winner = 1;
        duel_.WinReason = WarlokCore::EWinReason::Forfeit;
        finish_duel_check();
    } else if (id.rfind("set_tab_", 0) == 0) {
        settings_tab_ = std::clamp(std::atoi(id.c_str() + 8), 0, 3);
        lid_dirty_ = true;
    } else if (id == "set_battle_on" || id == "set_battle_off") {
        settings_.battle_scenes = id == "set_battle_on";
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_text_0" || id == "set_text_1") {
        settings_.large_text = id == "set_text_1";
        save_store_.save_settings(settings_);
        lid_dirty_ = tablet_dirty_ = true;
    } else if (id == "set_tips_on" || id == "set_tips_off") {
        set_tips(id == "set_tips_on");
        lid_dirty_ = duel_hud_dirty_ = true;
    } else if (id == "set_hand_left" || id == "set_hand_right") {
        // CARD HAND: the hand that holds your fan of cards (warlok.XR.HandSide; LEFT = 0). left_handed puts the fan in the
        // right hand (duel_hands.cpp), so RIGHT is left_handed.
        settings_.left_handed = id == "set_hand_right";
        save_store_.save_settings(settings_);
        lid_dirty_ = menu_plaque_dirty_ = true;
    } else if (id == "set_voice_up" || id == "set_voice_dn") {
        settings_.voice_vol = std::clamp(settings_.voice_vol + (id == "set_voice_up" ? 0.2f : -0.2f), 0.0f, 1.0f);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_battle_scenes") {
        settings_.battle_scenes = !settings_.battle_scenes;
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id.rfind("set_game_speed_", 0) == 0) {
        // The lid's GAME SPEED choices (Unreal GameSpeed0-2): NORMAL, FAST, FASTER.
        const int i = std::clamp(std::atoi(id.c_str() + 15), 0, 2);
        settings_.game_speed = i == 0 ? 1.0f : (i == 1 ? 1.5f : 2.0f);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_game_speed") {
        settings_.game_speed = (settings_.game_speed < 1.3f) ? 1.5f : (settings_.game_speed < 1.8f ? 2.0f : 1.0f);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_text_size") {
        settings_.large_text = !settings_.large_text;
        save_store_.save_settings(settings_);
        lid_dirty_ = tablet_dirty_ = true;
    } else if (id == "set_vol_up") {
        settings_.master_vol = std::min(1.0f, settings_.master_vol + 0.20f);
        audio_->set_master_volume(settings_.master_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_vol_dn") {
        settings_.master_vol = std::max(0.0f, settings_.master_vol - 0.20f);
        audio_->set_master_volume(settings_.master_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_mus_up") {
        settings_.music_vol = std::min(1.0f, std::round((settings_.music_vol + 0.20f) * 5.0f) / 5.0f);   // in fifths (SetMusicVolume)
        audio_->set_music_volume(settings_.music_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_mus_dn") {
        settings_.music_vol = std::max(0.0f, std::round((settings_.music_vol - 0.20f) * 5.0f) / 5.0f);
        audio_->set_music_volume(settings_.music_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_sfx_up") {
        settings_.sfx_vol = std::min(1.0f, std::round((settings_.sfx_vol + 0.20f) * 5.0f) / 5.0f);   // in fifths (SetSoundVolume)
        audio_->set_sfx_volume(settings_.sfx_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_sfx_dn") {
        settings_.sfx_vol = std::max(0.0f, std::round((settings_.sfx_vol - 0.20f) * 5.0f) / 5.0f);
        audio_->set_sfx_volume(settings_.sfx_vol);
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_lang") {
        settings_.language = (settings_.language == "en") ? "zh-Hans" : "en";
        loc_.set_language(settings_.language);
        save_store_.save_settings(settings_);
        lid_dirty_ = tablet_dirty_ = duel_hud_dirty_ = true;
    } else if (id == "set_reduced_motion") {
        settings_.reduced_motion = !settings_.reduced_motion;
        save_store_.save_settings(settings_);
        lid_dirty_ = true;
    } else if (id == "set_handedness") {
        settings_.left_handed = !settings_.left_handed;
        save_store_.save_settings(settings_);
        lid_dirty_ = menu_plaque_dirty_ = true;
    } else if (id == "set_eye_up" || id == "set_eye_dn") {
        // EYE HEIGHT (WarlokSettings::NudgeSeatEye, WarlokSettings.cpp:204-207): 100-160 cm in 5s, saved, and felt at once: the
        // seat taken again facing the board (warlok.XR.Recenter).
        const float want = std::clamp(settings_.seat_height_m + (id == "set_eye_up" ? 0.05f : -0.05f), 1.00f, 1.60f);
        if (xr_session_) xr_session_->adjust_eye_height(want - settings_.seat_height_m);
        settings_.seat_height_m = want;
        save_store_.save_settings(settings_);
        if (xr_session_) xr_session_->recenter();
        WARLOK_LOG_INFO("WARLOK_XR_SEAT eye height %.0f cm, saved and applied", want * 100.0f);
        lid_dirty_ = true;
    } else if (id == "set_tips") {
        set_tips(!settings_.tips_enabled);
        lid_dirty_ = duel_hud_dirty_ = true;
    } else if (id == "set_reset") {
        if (need_confirm("set_reset", "PRESS RESET AGAIN TO PUT THIS TAB BACK")) return;
        if (audio_) audio_->play_sfx("S_UIConfirm", 0.8f);
        reset_settings_tab(settings_tab_);   // the open tab (WarlokSettings::ResetTab)
        lid_notice("THIS TAB IS BACK TO ITS DEFAULTS");
    } else if (id == "app_quit") {
        if (need_confirm("app_quit", "PRESS QUIT AGAIN TO CLOSE THE GAME")) return;
        if (xr_session_) xr_session_->request_quit();
    } else if (id == "set_passthrough" || id == "placer_room") {
        settings_.passthrough = !settings_.passthrough;
        save_store_.save_settings(settings_);   // the tick applies it (and keeps the room on while the table is placed)
        lid_dirty_ = placer_dirty_ = true;
    } else if (id == "placer_reset") {
        // RESET (AWarlokXRPlacer::Press, SolveHeadSeat(true)): the game's own seat, straight ahead of where you look, and the
        // table you kept is forgotten until the next KEEP.
        if (placer_.state == 1 && last_seat_valid_) {
            settings_.desk_felt_m = settings_.desk_back_m = 0.0f;
            if (xr_session_) xr_session_->set_desk({});
            save_store_.save_settings(settings_);
            placer_glide_to(xr::seat_ahead(last_seat_, last_raw_head_pos_, last_raw_head_rot_, true), "RESET");
        }
    } else if (id == "placer_center") {
        // CENTER: the table straight ahead of where you look, at the height and distance it has.
        if (placer_.state == 1 && last_seat_valid_) {
            placer_glide_to(xr::seat_ahead(last_seat_, last_raw_head_pos_, last_raw_head_rot_, false), "CENTER");
        }
    } else if (id == "placer_keep") {
        if (placer_.state == 1) placer_keep("KEEP");
    }
}

// --- Table placement (WarlokXRPlacer.cpp) -----------------------------------------------------------------------------------

const ui::CpuImage* WarlokXrGame::card_face_for_page(const WarlokCore::FCard& card, bool& dirty_flag) {
    const std::string key = ui::CardFaceCache::face_key(card);
    if (loader_.running() && !page_paints_wait_ && !handsim_mode_ && !card_faces_.has_face(key)) {
        loader_.request_card_face(card, AssetLoader::Pri::Now, false);
        bool listed = false;
        for (const auto& w : page_wait_faces_) {
            if (w.key == key && w.dirty == &dirty_flag) { listed = true; break; }
        }
        if (!listed) page_wait_faces_.push_back({ key, &dirty_flag });
        return card_faces_.card_back_image();
    }
    return card_faces_.get_card_face_image(card);
}

void WarlokXrGame::open_placement() {
    placer_ = TablePlacer{};
    placer_.state = 1;
    placer_.cool_t = 0.35f;   // a beat before a flat hand starts moving the table (Open, PlaceCoolT)
    placer_dirty_ = true;
}

void WarlokXrGame::placer_glide_to(const xr::SeatTransform& to, const char* what) {
    placer_.from = last_seat_;
    placer_.to = to;
    placer_.state = 2;
    placer_.state_t = 0.0f;
    placer_.hand = -1;
    placer_.dwell = 0.0f;
    placer_.cool_t = 0.45f;
    placer_.arm_after_t = placer_.open_t + 0.85f;
    placer_.seen[0] = placer_.seen[1] = false;
    placer_.ready[0] = placer_.ready[1] = false;
    placer_.offered[0] = placer_.offered[1] = false;
    placer_.ghost_valid = placer_.prev_valid = false;
    placer_.anchor_valid = false;   // the row comes back in front of where the head now looks
    const xr::SeatPlace at = xr::seat_describe(to, last_raw_head_pos_);
    WARLOK_LOG_INFO("WARLOK_XRPLACE %s: the felt %.1f cm over the floor, the eye %.1f cm from the board's centre", what, at.felt * 100.0f,
                    at.eye_to_board * 100.0f);
}

// KEEP, or a palm held still (Press(Keep), TickOneHand's lock; KeepSeatAsMine): the seat as it is becomes your table for this
// session and the next launches.
void WarlokXrGame::placer_keep(const char* how) {
    if (xr_session_) {
        const xr::SeatDesk desk = xr_session_->keep_seat_as_desk();
        settings_.desk_felt_m = desk.felt;
        settings_.desk_back_m = desk.back;
    }
    save_store_.save_settings(settings_);
    const xr::SeatPlace at = xr::seat_describe(last_seat_, last_raw_head_pos_);
    WARLOK_LOG_INFO("WARLOK_XRPLACE kept by %s: the felt %.1f cm over the floor, the eye %.1f cm from the board's centre (the game's seat is 46), saved",
                    how, at.felt * 100.0f, at.eye_to_board * 100.0f);
    // The palm's lock is heard (UIConfirm 0.7 at pitch 1.1, PLC:526); a plaque's KEEP is silent (PLC:337-347).
    if (audio_ && std::string(how).find("palm") != std::string::npos) audio_->play_sfx("S_UIConfirm", 0.7f, 1.1f);
    placer_.state = 3;
    placer_.state_t = 0.0f;
    placer_.hand = -1;
    placer_.dwell = 0.0f;
    if (placer_.words != 3) { placer_.words = 3; placer_dirty_ = true; }
    tablet_placed_ = false;
}

// The plaques' row (TickPlaques): 30 cm ahead of the head and 18 cm under it, never less than 18 cm over the felt. It stays
// where it is in the room while the head only shifts a little, so a plaque doesn't slide away from a reaching finger, and
// follows once the head has really moved (14 cm, or 35 degrees). Kept in tracking space: the table moving doesn't move it.
void WarlokXrGame::update_placer_anchor(const xr::XrFrameInput& input) {
    auto& pl = placer_;
    const glm::vec3 f3 = input.raw_head_rot * glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec3 fwd(f3.x, 0.0f, f3.z);
    fwd = glm::length(fwd) > 1e-3f ? glm::normalize(fwd) : pl.anchor_fwd;
    glm::vec3 want = input.raw_head_pos + fwd * 0.30f - glm::vec3(0.0f, 0.18f, 0.0f);
    const float floor_y = xr::seat_describe(input.seat, input.raw_head_pos).felt + 0.18f;
    want.y = std::max(want.y, floor_y);
    if (pl.anchor_valid) pl.anchor.y = std::max(pl.anchor.y, floor_y);   // at once: a plaque under the felt can't be pressed
    bool busy = false;
    if (pl.anchor_valid) busy = pl.near_plaque[0] || pl.near_plaque[1];   // a finger within 8 cm of a plaque: the row holds still
    if (!pl.anchor_valid) {
        pl.anchor = want;
        pl.anchor_fwd = fwd;
        pl.anchor_valid = true;
        pl.anchor_moving = false;
    } else if (!busy && (glm::length(want - pl.anchor) > 0.14f || glm::dot(fwd, pl.anchor_fwd) < 0.82f)) {
        pl.anchor_moving = true;
    }
    if (pl.anchor_moving && !busy) {
        const float k = settings_.reduced_motion ? 1.0f : std::min(1.0f, 4.0f * input.dt);
        pl.anchor = glm::mix(pl.anchor, want, k);
        pl.anchor_fwd = glm::normalize(glm::mix(pl.anchor_fwd, fwd, k) + glm::vec3(0.0f, 0.0f, -1e-5f));
        if (glm::length(pl.anchor - want) < 0.015f) pl.anchor_moving = false;
    }
}

void WarlokXrGame::handle_placement_input(const xr::XrFrameInput& input) {
    auto& pl = placer_;
    const float dt = input.dt;
    if (pl.state == 0) open_placement();
    pl.state_t += dt;
    pl.open_t += dt;
    // The desktop preview's wheel still turns the table for a look (it has no hands to turn it with).
    if (input.pointer_rays && std::fabs(input.scroll_delta) > 0.01f) settings_.table_yaw_deg += input.scroll_delta * 6.0f;
    if (!xr_session_ || !input.seat_valid) return;
    auto set_words = [&](int w) { if (pl.words != w) { pl.words = w; placer_dirty_ = true; } };
    auto wrap = [](float a) { return std::remainder(a, glm::two_pi<float>()); };

    // RESET / CENTER: the table glides there (GlideSec 0.28: a fast start and a soft landing), then placing goes on.
    if (pl.state == 2) {
        const float u = settings_.reduced_motion ? 1.0f : std::clamp(pl.state_t / 0.28f, 0.0f, 1.0f);
        const float e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        xr::SeatTransform s;
        s.yaw = pl.from.yaw + wrap(pl.to.yaw - pl.from.yaw) * e;
        s.shift = glm::mix(pl.from.shift, pl.to.shift, e);
        xr_session_->set_seat(s);
        if (u >= 1.0f) { pl.state = 1; pl.state_t = 0.0f; pl.cool_t = 0.35f; }
        return;
    }
    // "TABLE SET" stays 1.2 s (DoneSec), then the game goes on from where placement was opened.
    if (pl.state == 3) {
        if (pl.state_t > 1.2f) {
            pl.state = 0;
            if (placing_over_) { placing_over_ = false; placer_dirty_ = true; }   // over a duel: the duel is all there is again
            else close_sub_screen();
        }
        return;
    }
    update_placer_anchor(input);
    // The plaques first (Step: TickPlaques, then TickOneHand): a press may glide the table or keep it.
    tick_placer_plaques(input);
    if (pl.state != 1) return;

    // --- One flat hand (TickOneHand, Heavenly Hollow's placeByHand) ---
    const xr::SeatTransform seat = input.seat;
    const glm::quat inv_turn = glm::inverse(seat.turn());
    auto to_track = [&](const glm::vec3& world) { return inv_turn * (world - seat.shift); };
    pl.cool_t = std::max(0.0f, pl.cool_t - dt);
    for (int h = 0; h < 2; ++h) {
        const auto& hs = input.hands[h];
        if (!(hs.tracked && hs.joints_valid)) {   // a bare hand only: a controller has no palm to lay flat
            // Keep seen/first_track/ready across brief tracker drop-outs so a hand resting in a lap doesn't fake a fresh entry and hijack the table.
            pl.offered[h] = false;
            pl.off_t[h] = 0.0f;
            continue;
        }
        // A hand already resting in a lap when the mode opened isn't one: until it has moved 4 cm, or come into view later.
        const glm::vec3 palm_t = to_track(hs.palm_pos);
        if (!pl.seen[h]) {
            pl.seen[h] = true;
            pl.first_track[h] = palm_t;
            if (pl.open_t > pl.arm_after_t) pl.ready[h] = true;
        } else if (!pl.ready[h] && glm::length(palm_t - pl.first_track[h]) >= 0.04f) {
            pl.ready[h] = true;
        }
        // A hand reaching for a plaque (within 18 cm of one: GrabClearCm, TickPlaques) isn't placing.
        const bool can = pl.ready[h] && !pl.reach_plaque[h];
        const float down = -(hs.palm_rot * glm::vec3(0.0f, -1.0f, 0.0f)).y;   // 1: the palm faces the floor
        const bool raw = can && down >= 0.55f && !hs.grasp_down && !hs.pinch_down && hs.palm_pos.y < input.head.pos.y - 0.12f;
        const bool off = !can || down < 0.45f || hs.grasp_down || hs.pinch_down || hs.palm_pos.y >= input.head.pos.y - 0.08f;
        if (raw) { pl.offered[h] = true; pl.off_t[h] = 0.0f; }
        else if (off) { pl.off_t[h] += dt; if (!can || pl.off_t[h] > 0.06f) pl.offered[h] = false; }
    }
    if (pl.hand >= 0 && !pl.offered[pl.hand]) {
        pl.gone_t += dt;
        if (pl.gone_t > 0.35f) { pl.hand = -1; pl.prev_valid = pl.ghost_valid = false; }
    } else {
        pl.gone_t = 0.0f;
    }
    if (pl.hand < 0 && pl.cool_t <= 0.0f && !pl.reach_plaque[0] && !pl.reach_plaque[1]) {
        for (int h : { xr::kHandRight, xr::kHandLeft }) {   // the right hand when both come together
            if (!pl.offered[h]) continue;
            pl.hand = h;
            pl.dwell = 0.0f;
            pl.speed = 1.0f;
            pl.prev_valid = pl.ghost_valid = false;
            break;
        }
    }
    if (pl.hand < 0 || !pl.offered[pl.hand]) {
        pl.dwell = std::max(0.0f, pl.dwell - dt * 2.0f);
        set_words(pl.hand >= 0 ? (pl.dwell > 0.12f ? 2 : 1) : 0);
        return;
    }

    const auto& hs = input.hands[pl.hand];
    const glm::vec3 palm_t = to_track(hs.palm_pos);
    float lowest = palm_t.y - 0.01f;   // the hand's lowest point: the table's felt comes up under it
    for (int j = 0; j < xr::kHandJointCount; ++j) lowest = std::min(lowest, to_track(hs.joints[j]).y - hs.radii[j]);
    // How still the hand is: how far the palm is from where it rested (a point easing after it over 0.25 s), over those 0.25 s,
    // eased at 10/s. Unreal and Heavenly Hollow take it from one frame to the next on the palm's x/z with the hand's lowest
    // point, a minimum over 26 joints; that takes on each joint's own tremble, and in the PICO hand-tracker model a flat palm
    // held still read 4.5 cm/s there (3.7 frame to frame on the palm) and never locked against 3.5 cm/s. Measured this way it
    // reads 0.6 cm/s, and a hand gliding at 5 cm/s still never locks (pico_hand_model_test). Unreal's own two-hand placement
    // measures drift from such a resting point (WarlokXRPlacer.cpp TickFlat). The height still comes from the lowest point.
    if (pl.prev_valid && dt > 1e-4f) {
        pl.rest = glm::mix(pl.rest, palm_t, 1.0f - std::exp(-dt / 0.25f));
        const float inst = glm::length(palm_t - pl.rest) / 0.25f;
        pl.speed += (inst - pl.speed) * std::min(1.0f, dt * 10.0f);
    } else {
        pl.rest = palm_t;
    }
    pl.prev_valid = true;
    pl.disc_pos = seat.point(glm::vec3(palm_t.x, lowest, palm_t.z));

    xr::SeatTransform target;
    if (!xr::seat_palm(input.raw_head_pos, input.raw_head_rot, palm_t, lowest, 0.015f, target)) {
        pl.dwell = std::max(0.0f, pl.dwell - dt * 2.0f);
        return;
    }
    if (!pl.ghost_valid) { pl.ghost = seat; pl.ghost_valid = true; }
    // The table follows the hand quickly while it moves and settles as it holds still (Lerp(12, 2.5, dwell)).
    const float k = settings_.reduced_motion ? 1.0f : 1.0f - std::exp(-dt * glm::mix(12.0f, 2.5f, pl.dwell));
    pl.ghost.shift = glm::mix(pl.ghost.shift, target.shift, k);
    pl.ghost.yaw += wrap(target.yaw - pl.ghost.yaw) * k;
    xr_session_->set_seat(pl.ghost);

    const bool still = pl.speed < 0.035f;   // warlok.XR.PlaceStillCm 3.5 cm/s
    pl.dwell = still ? std::min(1.0f, pl.dwell + dt / 1.3f) : std::max(0.0f, pl.dwell - dt * 2.0f);   // PlaceHoldSec 1.3
    // Once a second while a hand places: how still it reads, so a headset session's log says why a palm did or didn't lock.
    pl.slowest = std::min(pl.slowest, pl.speed);
    pl.log_t += dt;
    if (pl.log_t >= 1.0f) {
        WARLOK_LOG_INFO("WARLOK_XRPLACE %s palm: %.1f cm/s (slowest %.1f in the last second, still under 3.5), held %.0f %% of 1.3 s%s",
                        pl.hand == xr::kHandRight ? "right" : "left", pl.speed * 100.0f, pl.slowest * 100.0f, pl.dwell * 100.0f,
                        hs.lost_sec > 0.0f ? ", the tracker has lost it this frame" : "");
        pl.log_t = 0.0f;
        pl.slowest = 1.0f;
    }
    set_words(pl.dwell > 0.12f ? 2 : 1);
    if (pl.dwell >= 1.0f) {
        last_seat_ = pl.ghost;
        placer_keep(pl.hand == xr::kHandRight ? "the right hand's flat palm" : "the left hand's flat palm");
    }
}

// handle_duel_input: the duel's hands, both of them, live in duel_hands.cpp.

void WarlokXrGame::jump_to_screen_for_capture(XrScreen scr) {
    capture_hover_id_.clear();
    capture_hand_[0] = capture_hand_[1] = CaptureHand{};
    pause_open_ = false;
    inspect_active_ = false;
    capture_hover_card_ = -1;
    battle_ = {};
    briefcase_opening_ = false;
    briefcase_lid_open_ = (scr == XrScreen::Title || scr == XrScreen::VsSplash) ? 0.0f : 1.0f;
    title_case_open_ = false;
    if (scr == XrScreen::Draft || scr == XrScreen::Reward || scr == XrScreen::Map || scr == XrScreen::VsSplash || scr == XrScreen::Dialogue ||
        scr == XrScreen::Duel || scr == XrScreen::DuelResult || scr == XrScreen::Shop ||
        scr == XrScreen::Summary || scr == XrScreen::Defeat) {
        if (!WarlokRun::IsRunActive(run_) || scr == XrScreen::Draft) {
            run_ = WarlokRun::StartRun(42, WarlokRun::GMixedDecks > 0 ? WarlokRun::EStarterDeck::Mixed : WarlokRun::EStarterDeck::Samurai);
        }
        // Finish the opening draft for screens that sit after it (Map, Duel, Reward, Shop, etc.).
        if (scr != XrScreen::Draft) {
            while (run_.Phase == WarlokRun::EPhase::Draft && !run_.PickOffer.IsEmpty()) {
                WarlokRun::PickCard(run_, WarlokRun::AutoPickIndex(run_));
            }
        }
    }
    if (scr == XrScreen::Draft) {
        for (int k = 0; k < 5 && run_.Phase == WarlokRun::EPhase::Draft; ++k) {
            WarlokRun::PickCard(run_, WarlokRun::AutoPickIndex(run_));
        }
        set_screen(XrScreen::Draft);
        pick_anim_t_ = 1.0f;
    } else if (scr == XrScreen::Reward) {
        WarlokRun::EnterNode(run_);
        if (run_.Phase == WarlokRun::EPhase::Dialogue) WarlokRun::FinishDialogue(run_);
        auto sim_d = WarlokRun::MakeDuel(run_);
        sim_d.Winner = 0;
        sim_d.WinReason = WarlokCore::EWinReason::LP;
        WarlokRun::RecordDuel(run_, sim_d, 1, static_cast<int>(WarlokCore::EHand::Straight));
        set_screen(XrScreen::Reward);
        pick_anim_t_ = 1.0f;
    } else if (scr == XrScreen::Duel) {
        begin_current_node_duel();
        for (int s = 0; s < 2; ++s) {
            auto act = WarlokCore::AINextAction(duel_);
            auto r = WarlokCore::ApplyAction(duel_, act);
            if (r.Ok()) duel_ = r.State;
        }
        sync_duel_visuals(0.05f);
        duel_hud_dirty_ = true;
    } else if (scr == XrScreen::Shop) {
        WarlokRun::EnterNode(run_);
        if (run_.Phase == WarlokRun::EPhase::Dialogue) WarlokRun::FinishDialogue(run_);
        auto sim_d = WarlokRun::MakeDuel(run_);
        sim_d.Winner = 0;
        sim_d.WinReason = WarlokCore::EWinReason::LP;
        WarlokRun::RecordDuel(run_, sim_d, 1, static_cast<int>(WarlokCore::EHand::Straight));
        if (run_.Phase == WarlokRun::EPhase::Reward && !run_.PickOffer.IsEmpty()) {
            WarlokRun::PickCard(run_, WarlokRun::AutoPickIndex(run_));
        }
        set_screen(XrScreen::Shop);
        handle_ui_button("shop_sel_talisman_2"); // Show 2-step selection bar populated!
    } else if (scr == XrScreen::VsSplash) {
        enter_vs_splash_for_node();
        vs_splash_timer_ = 5.0f; // Stay on VS Splash through capture warmup frames
    } else if (scr == XrScreen::DuelResult) {
        begin_current_node_duel();
        duel_.Winner = 0;
        duel_.WinReason = WarlokCore::EWinReason::LP;
        finish_duel_check();
    } else if (scr == XrScreen::Summary) {
        summary_page_ = 1;
        set_screen(XrScreen::Summary);
    } else {
        set_screen(scr);
    }
    // A capture shows each screen settled: the case open or shut, the shutter up or down, the lid screen lit, the room; no
    // first-time tip over it (56_lid_tip has its own), nothing in a hand.
    lid_tip_ = -1;
    lid_tip_a_ = 0.0f;
    lid_pull_.out = false;
    for (auto& hold : part_hold_) hold = CasePartHold{};
    for (auto& st : case_parts_) st = CasePartState{};
    case_deal_t_ = -1.0f;
    placing_over_ = false;
    room_blend_ = hall_visible() ? 0.0f : 1.0f;
    case_want_open_ = case_wants_open();
    case_open_t_ = case_want_open_ ? 1.4f : 0.0f;
    case_shutter_t_ = (screen_ == XrScreen::Shop || screen_ == XrScreen::PackReveal) ? 1.0f : 0.0f;
}

// The still's own hand gets a pair (its second number card takes the first's rank) when it holds no fusion.
static void give_pair_for_capture(WarlokCore::FState& d) {
    auto& hand = d.Players[0].Hand;
    if (WarlokCore::BestFusionPicks(hand, {}).Num() >= 2) return;
    int a = -1, b = -1;
    for (int32 i = 0; i < hand.Num(); ++i) {
        if (!WarlokCore::IsNumber(hand[i])) continue;
        if (a < 0) a = i;
        else if (hand[i].Suit != hand[a].Suit) { b = i; break; }
    }
    if (a >= 0 && b >= 0) hand[b].Rank = hand[a].Rank;
}

void WarlokXrGame::drawer_for_capture(bool shut) {
    jump_to_screen_for_capture(XrScreen::Duel);
    give_pair_for_capture(duel_);
    const auto& hand = duel_.Players[0].Hand;
    drawer_card_ids_.clear();
    for (const int32 i : WarlokCore::BestFusionPicks(hand, {})) if (i >= 0 && i < hand.Num()) drawer_card_ids_.push_back(ui::fstr_to_utf8(hand[i].Id));
    if (drawer_card_ids_.size() < 2) {   // no hand: two cards anyway, to show the label's failed-stack words
        drawer_card_ids_.clear();
        for (int32 i = 0; i < hand.Num() && i < 2; ++i) drawer_card_ids_.push_back(ui::fstr_to_utf8(hand[i].Id));
    }
    drawer_open_ = !shut;
    drawer_slide_ = shut ? 0.0f : 1.0f;
    fusion_stack_ready_ = false;
}

void WarlokXrGame::slam_for_capture() {
    jump_to_screen_for_capture(XrScreen::Duel);
    give_pair_for_capture(duel_);
    const auto& hand = duel_.Players[0].Hand;
    TArray<FString> ids;
    for (const int32 i : WarlokCore::BestFusionPicks(hand, {})) if (i >= 0 && i < hand.Num()) ids.Add(hand[i].Id);
    const auto sqs = WarlokCore::SummonSquares(duel_, 0);
    duel_.Players[0].bCardPlayed = false;   // the still's duel has its play left
    if (ids.Num() >= 2 && sqs.Num() > 0 && duel_.Current == 0) {
        apply_player_action(WarlokCore::FAction::Fuse(ids, sqs[0].X, sqs[0].Y, false, WarlokCore::EStance::Atk));
        // The still lands mid-slam: 0.67 s of warm-up later each card is 0.2 s into its 0.45 s.
        for (auto& sc : slam_) sc.age = 0.2f - 40.0f / 60.0f;
        reveal_ = {};
    }
}

void WarlokXrGame::badges_for_capture() {
    jump_to_screen_for_capture(XrScreen::Duel);
    const auto& hand = duel_.Players[0].Hand;
    int idx = -1;
    for (int32 i = 0; i < hand.Num(); ++i) {
        if (WarlokCore::IsNumber(hand[i]) && WarlokCore::CardElement(hand[i]) != WarlokCore::EElement::None) { idx = i; break; }
    }
    if (idx < 0) return;
    // The still's own board: two of the card's squares its home, one the rival element's (the duel isn't played on).
    const auto e = WarlokCore::CardElement(hand[idx]);
    const auto sqs = WarlokCore::SummonSquares(duel_, 0);
    WarlokCore::FPiece probe;
    probe.Element = e;
    WarlokCore::ETerrainKind rival = WarlokCore::ETerrainKind::Normal;
    for (int k = 1; k <= 4; ++k) {
        const auto home = WarlokCore::ElementHome(static_cast<WarlokCore::EElement>(k));
        if (WarlokCore::TerrainMod(probe, home) < 0) rival = home;
    }
    for (int32 i = 0; i < sqs.Num() && i < 3; ++i) duel_.Terrain[sqs[i].Y][sqs[i].X] = i < 2 ? WarlokCore::ElementHome(e) : rival;
    selected_hand_idx_ = idx;
}

void WarlokXrGame::lid_motion_for_capture(bool beat) {
    jump_to_screen_for_capture(XrScreen::Map);
    if (!beat) {
        lid_retype_t_ = 0.55f - 1.8f * 40.0f / 60.0f;   // half typed in at the still (0.67 s on)
        return;
    }
    // Two tables won: the floor map's beat for the third, the stamp down and the road half run at the still.
    run_.Node = 2;
    run_.DuelsWon = 2;
    map_beat_.node = -1;
    lid_retype_t_ = 1.0f;
    lid_dirty_ = true;
    refresh_canvases();
    map_beat_.t = 0.96f - 40.0f / 60.0f;
}

void WarlokXrGame::lid_preview_for_capture() {
    open_cards_for_capture();
    lid_dirty_ = true;
    refresh_canvases();
    if (lid_card_spots_.size() > 6) capture_hover_id_ = lid_card_spots_[6].id;   // a card on the second row
}

void WarlokXrGame::dialogue_for_capture(int line) {
    jump_to_screen_for_capture(XrScreen::Map);
    run_.Node = WarlokRun::NumNodes() - 1;   // the boss's table
    WarlokRun::EnterNode(run_);
    dialogue_line_ = std::clamp(line, 0, 1);
    set_screen(XrScreen::Dialogue);
    hovered_btn_id_.clear();
}

void WarlokXrGame::run_end_for_capture(int page) {
    jump_to_screen_for_capture(XrScreen::Map);
    // A won run's numbers for the still (the capture's own run; nothing is saved).
    run_.DuelsWon = WarlokRun::NumNodes();
    run_.TotalTurns = 87;
    run_.Fusions = 6;
    run_.BestHand = static_cast<int>(WarlokCore::EHand::Flush);
    run_.CardsBought = 5;
    summary_page_ = std::clamp(page, 0, 4);
    set_screen(XrScreen::Summary);
    hovered_btn_id_.clear();
}

void WarlokXrGame::open_title_menu_for_capture() {
    jump_to_screen_for_capture(XrScreen::Title);
    title_case_open_ = true;
    menu_sel_ = 0;
    case_want_open_ = true;
    case_open_t_ = 1.4f;
    lid_dirty_ = true;
}

void WarlokXrGame::title_confirm_for_capture() {
    open_title_menu_for_capture();
    confirm_action_ = "menu_new";   // as NEW GAME with a run kept asks (handle_ui_button "menu_new")
    menu_conf_sel_ = 1;             // BACK lit to begin with (LSH:217)
}

void WarlokXrGame::open_pack_for_capture() {
    jump_to_screen_for_capture(XrScreen::Shop);
    handle_ui_button("shop_sel_pack_0");
    handle_ui_button("shop_buy_selected");
    handle_ui_button("pack_reveal_all");
    case_open_t_ = 1.4f;
    case_shutter_t_ = 1.0f;
    lid_dirty_ = true;
}

void WarlokXrGame::open_cards_for_capture() {
    jump_to_screen_for_capture(XrScreen::Map);
    handle_ui_button("deck_view");
    case_want_open_ = true;
    case_open_t_ = 1.4f;
    lid_dirty_ = true;
}

void WarlokXrGame::open_card_pulled_for_capture() {
    // A deck's card pinched off the lid and held up to read (Unreal's 0011_lid_card_pulled): the pinching hand 18 cm out from
    // its slot, the card standing over its fingertips, its details beside it, its slot dimmed on the glass.
    open_cards_for_capture();
    rebuild_lid_ui();
    if (lid_card_spots_.empty()) return;
    const LidCardSpot& sp = lid_card_spots_[0];
    lid_pull_.out = true;
    lid_pull_.hand = xr::kHandRight;
    lid_pull_.ending = false;
    lid_pull_.id = sp.id;
    lid_pull_.card = sp.card;
    if (!lid_pull_slot(lid_pull_.pos, lid_pull_.rot, lid_pull_.wcm)) return;
    paint_detail(detail_canvas_, detail_for_card(sp.card, false));
    detail_id_ = "lid:" + sp.id;
    detail_canvas_.finish_paint();
    const WorldQuad q = lid_screen_quad();
    capture_hand_[xr::kHandRight] = { true, lid_pull_.pos + q.normal * 0.18f - q.up * 0.02f, true };
    lid_dirty_ = true;
}

void WarlokXrGame::case_part_for_capture() {
    // The case's deck lifted in a hand (Unreal's 0013_case_part_lifted): taken at its top, carried 12 cm up and toward you,
    // its label over it.
    jump_to_screen_for_capture(XrScreen::Map);
    glm::vec3 mn, mx;
    if (!case_part_box(kPartDeck, mn, mx)) return;
    const glm::mat4 w = case_to_engine(case_part_home_ue(kPartDeck));
    const float sc = glm::length(glm::vec3(w[0]));
    auto& st = case_parts_[kPartDeck];
    st.cur.pos = glm::vec3(w[3]);
    st.cur.rot = glm::normalize(glm::quat_cast(glm::mat3(glm::vec3(w[0]) / sc, glm::vec3(w[1]) / sc, glm::vec3(w[2]) / sc)));
    st.lifted = true;
    const glm::vec3 took((mn.x + mx.x) * 0.5f, mx.y, (mn.z + mx.z) * 0.5f);
    part_hold_[xr::kHandRight] = { kPartDeck, false, { st.cur.pos - took, st.cur.rot } };
    part_last_held_ = xr::kHandRight;
    capture_hand_[xr::kHandRight] = { true, took + glm::vec3(0.0f, 0.12f, 0.0f) + glm::normalize(fan_eye_ - took) * 0.05f, true };
}

void WarlokXrGame::placer_for_capture() {
    jump_to_screen_for_capture(XrScreen::Map);
    open_placement_over("a still");
}

void WarlokXrGame::case_tip_for_capture() {
    // THE RUN's tip over the case, the first time the next table shows (Unreal's 0013 has it over the lid).
    jump_to_screen_for_capture(XrScreen::Map);
    settings_.tips_enabled = true;
    settings_.tips_seen = 0;
    case_tip();
    lid_tip_a_ = 1.0f;
    if (sign_tip_.ready) sign_tip_.canvas.finish_paint();
}

void WarlokXrGame::hover_card_for_capture(int idx) {
    jump_to_screen_for_capture(XrScreen::Duel);
    capture_hover_card_ = idx;
    if (idx >= 0 && idx < duel_.Players[0].Hand.Num()) detail_hover_id_ = ui::fstr_to_utf8(duel_.Players[0].Hand[idx].Id);
    detail_hover_dwell_ = 1.0f;
}

void WarlokXrGame::fight_for_capture() {
    jump_to_screen_for_capture(XrScreen::Duel);
    const auto* a = WarlokCore::LeaderOf(duel_, 0);
    const auto* d = WarlokCore::LeaderOf(duel_, 1);
    if (!a || !d) return;
    WarlokCore::FEvent ev;
    ev.Kind = WarlokCore::EEventKind::Battle;
    ev.PieceId = a->Id;
    ev.OtherId = d->Id;
    ev.AtkValue = 9;
    ev.DefValue = 7;
    prev_duel_ = duel_;
    start_battle_intro(ev);
    battle_.t = battle_.intro + battle_.walk_end * 0.3f;   // the walk under way; the capture's 40 frames carry it to the blow
}

// The benchmark's late duel (desktop_main --bench): the first duel after the rules' own AI has played both seats for
// ai_steps actions, so the board carries the pieces of a duel well under way. The same board every run (the run's seed and
// the AI are fixed); it stops early if someone wins.
void WarlokXrGame::late_duel_for_capture(int ai_steps) {
    jump_to_screen_for_capture(XrScreen::Duel);
    for (int s = 0; s < ai_steps && duel_.Winner == WarlokCore::NoWinner; ++s) {
        auto r = WarlokCore::ApplyAction(duel_, WarlokCore::AINextAction(duel_));
        if (!r.Ok()) r = WarlokCore::ApplyAction(duel_, WarlokCore::FAction::EndTurn());
        if (!r.Ok()) break;
        duel_ = r.State;
    }
    prev_duel_ = duel_;
    sync_duel_visuals(0.05f);
    duel_hud_dirty_ = true;
    WARLOK_LOG_INFO("late_duel_for_capture: %d pieces on the board after up to %d AI actions (turn %d)", duel_.Pieces.Num(), ai_steps, duel_.Turn);
}

void WarlokXrGame::pause_for_capture() {
    jump_to_screen_for_capture(XrScreen::Duel);
    handle_ui_button("duel_pause");
}

void WarlokXrGame::pause_page_for_capture(int sub, int tab) {
    pause_for_capture();
    pause_sub_ = sub;
    if (sub == 1) settings_tab_ = tab;
    if (sub == 2) rules_tab_ = tab;
    pause_deck_page_ = 0;
    hovered_btn_id_.clear();
    tablet_dirty_ = true;
}

void WarlokXrGame::battle_for_capture() {
    jump_to_screen_for_capture(XrScreen::Duel);
    const auto& hand = duel_.Players[0].Hand;
    if (hand.Num() < 2) return;
    battle_ = {};
    battle_.active = true;
    battle_.att = hand[0];
    battle_.def = hand[1];
    battle_.line = "ATK " + std::to_string(WarlokCore::MonsterAtk(hand[0])) + "    VS    DEF " + std::to_string(WarlokCore::MonsterDef(hand[1]));
    battle_.face = "FACE-OFF";
    place_inspect();
    battle_.at = inspect_at_;
    battle_.right = inspect_right_;
}

HandSimReport WarlokXrGame::run_automated_handsim(uint32_t seed) {
    HandSimReport rep;
    handsim_mode_ = true;
    // Verify WarlokRails Table 1 scripted tutorial deal + live XR prompt (Run v2)
    {
        auto rrun = WarlokRun::StartRun(seed, WarlokRun::GMixedDecks > 0 ? WarlokRun::EStarterDeck::Mixed : WarlokRun::EStarterDeck::Samurai);
        while (rrun.Phase == WarlokRun::EPhase::Draft && !rrun.PickOffer.IsEmpty()) {
            WarlokRun::PickCard(rrun, WarlokRun::AutoPickIndex(rrun));
        }
        auto rduel = WarlokRun::MakeDuel(rrun);
        WarlokCore::RailDeal(rduel);
        auto rstep = WarlokCore::RailStep(rduel);
        TArray<int32> picked;
        auto rprompt = WarlokCore::RailLivePrompt(rduel, rstep, picked, false, false, true, false, TEXT("HANA"));
        if (rstep.IsLesson() && !rprompt.Title.IsEmpty() && !rprompt.Action.IsEmpty()) {
            rep.features_verified++;
        }
    }
    auto audit_canvas = [&](const ui::UiCanvas& c, const WorldQuad& q) {
        for (const auto& b : c.buttons()) {
            const float bw_cm = (static_cast<float>(b.rect.w) / c.width()) * q.width * 100.0f;
            const float bh_cm = (static_cast<float>(b.rect.h) / c.height()) * q.height * 100.0f;
            rep.ui_buttons_audited++;
            rep.min_button_cm = std::min(rep.min_button_cm, std::min(bw_cm, bh_cm));
            if (std::min(bw_cm, bh_cm) < 2.2f) {
                WARLOK_LOG_WARN("HandSim small target: %s on %s, %.1f x %.1f cm", b.id.c_str(), screen_name(), bw_cm, bh_cm);
            }
        }
    };

    // Every menu press by hand (handsim_press: a pinch on the ray to the button's middle, through handle_input), each shown
    // page's targets audited first; a press no shown page offers falls back to the call and is counted against.
    int presses = 0, presses_by_hand = 0;
    auto audit_shown = [&]() {
        refresh_canvases();
        for (const auto& p : active_panels()) audit_canvas(*p.canvas, p.quad);
    };
    auto press = [&](const std::string& id) {
        ++presses;
        audit_shown();
        if (handsim_press(id)) { ++presses_by_hand; return; }
        WARLOK_LOG_WARN("HandSim: no shown page offers %s on %s", id.c_str(), screen_name());
        handle_ui_button(id);
    };

    // 1. Table Placement audit
    set_screen(XrScreen::TablePlacement);
    rebuild_placer_ui();
    audit_canvas(placer_canvas_, placer_bar_quad());
    rep.features_verified++;

    // 1b. The case's lid (2026-12-04): open the case on the title, then point from the seat at each main-menu item on the
    // lid's glass; the ray must land on that item (the glass quad follows the 3D lid, so this checks the two agree).
    if (case_ready_) {
        set_screen(XrScreen::Title);
        title_case_open_ = true;
        case_want_open_ = true;
        case_open_t_ = 1.4f;
        rebuild_lid_ui();
        const WorldQuad q = lid_screen_quad();
        const glm::vec3 eye(0.0f, 1.25f, 0.75f);
        bool all = !lid_canvas_.buttons().empty();
        for (const auto& b : lid_canvas_.buttons()) {
            const float u = (b.rect.x + b.rect.w * 0.5f) / lid_canvas_.width();
            const float v = (b.rect.y + b.rect.h * 0.5f) / lid_canvas_.height();
            const glm::vec3 target = q.center + q.right * ((u - 0.5f) * q.width) + q.up * ((0.5f - v) * q.height);
            Ray r{ eye, glm::normalize(target - eye) };
            float t = 0, hu = 0, hv = 0;
            const bool hit = ray_intersect_quad(r, q, 3.0f, t, hu, hv) && lid_canvas_.hit_test(hu, hv) == b.id;
            if (!hit) WARLOK_LOG_WARN("HandSim: the lid's %s didn't take a ray from the seat", b.id.c_str());
            all = all && hit;
        }
        if (all) rep.features_verified++;
        else rep.features_verified = 0;
        title_case_open_ = false;
    }

    // 2. The title: the fingertip on the case's START, then SETTINGS and its four tabs, CARD HAND both ways, BACK.
    set_screen(XrScreen::Title);
    if (case_ready_) {
        // START pushed as a player pushes it: the fingertip up in front of the pad, then through its face (it fires on the
        // press). One frame with the fingertip at the pad, as this used to do, is no press: nothing came from in front.
        const WorldQuad pad = case_start_quad();
        auto frame = [&](float in_front) {
            xr::XrFrameInput in;
            in.dt = 1.0f / 72.0f;
            auto& hs = in.hands[xr::kHandRight];
            hs.tracked = true;
            hs.joints_valid = true;
            hs.is_hand_tracking = true;
            hs.index_tip = hs.pinch_pos = pad.center + pad.normal * in_front;
            hs.thumb_tip = hs.index_tip + glm::vec3(0.045f, 0.0f, 0.0f);
            hs.palm_pos = hs.wrist_pos = hs.index_tip + pad.normal * 0.09f;
            handle_input(in);
        };
        auto opened = [&]() { return title_case_open_ || briefcase_opening_; };
        for (int i = 0; i < 30 && !opened(); ++i) frame(0.05f);
        for (int i = 1; i <= 12 && !opened(); ++i) frame(0.05f - 0.056f * (i / 12.0f));
        for (int i = 0; i < 8 && !opened(); ++i) frame(-0.006f);
        if (!opened()) WARLOK_LOG_WARN("HandSim: a fingertip pushed onto START didn't open the case");
        else rep.features_verified++;
        briefcase_opening_ = false;
        title_case_open_ = true;   // the storyboard's 1.4 s isn't waited for here
    } else {
        title_case_open_ = true;
    }
    press("title_settings");
    for (int t = 0; t < 4; ++t) press("set_tab_" + std::to_string(t));
    press("set_tab_2");
    press("set_handedness");   // left-handed: the mirror
    press("set_handedness");   // and back
    press("back_to_prev");
    rep.features_verified += 5;

    // 3. NEW GAME -> Run v2 13-round Draft by hand (audits every pick button and builds the 13-card mixed deck).
    press("menu_new");
    if (confirm_action_ == "menu_new") press("menu_new_confirm");
    if (screen_ == XrScreen::Draft) {
        start_new_run(WarlokRun::EStarterDeck::Mixed, seed);
        int draft_guard = 0;
        while (screen_ == XrScreen::Draft && draft_guard++ < 20) {
            pick_anim_t_ = 1.0f;
            press("pick_card_" + std::to_string(WarlokRun::AutoPickIndex(run_)));
        }
        if (screen_ == XrScreen::Map && run_.Deck.Num() == WarlokRun::DraftLength(run_)) rep.features_verified += 4;
        else WARLOK_LOG_WARN("HandSim: Run v2 draft ended on %s with %d cards", screen_name(), run_.Deck.Num());
    } else {
        press("deck_open_0");
        if (!case_ready_) press("deck_inspect_0");
        if (inspect_active_) press("inspect_close");
        press("back_to_prev");
        start_new_run(WarlokRun::EStarterDeck::Samurai, seed);
        rep.features_verified += 4;
    }
    audit_shown();

    // 4. Drive complete 6-table run (VS Splash -> Duel -> Pause/Deck/Rules -> DuelResult -> 2-step Cashier -> PackReveal -> Boss Dialogue -> Multi-Page Victory/Defeat!)
    bool tested_pause = false;
    bool tested_shop_2step = false;
    int guard = 0;
    while (screen_ != XrScreen::Summary && screen_ != XrScreen::Defeat && guard++ < 60) {
        if (screen_ == XrScreen::Map) {
            press("map_play");
        } else if (screen_ == XrScreen::VsSplash) {
            // The splash deals by itself after 1.9 s (the timer's own call).
            audit_shown();
            begin_current_node_duel();
            rep.features_verified++;
        } else if (screen_ == XrScreen::Dialogue) {
            press("dlg_next");
            if (screen_ == XrScreen::Dialogue) press("dlg_next");
            rep.features_verified++;
        } else if (screen_ == XrScreen::Duel) {
            // No floating panel in an XR duel (UNREAL_PLAY_SPEC.md 4): the props carry the controls.
            if (!tested_pause) {
                tested_pause = true;
                // The pause menu's pages by hand: RULES & HANDS (both tabs), SETTINGS (all four tabs, a choice on each),
                // your deck (a page on), FORFEIT? (KEEP PLAYING), RESUME.
                handle_ui_button("duel_pause");
                std::vector<std::string> walk = {
                    "pause_rules", "rules_tab_1", "rules_tab_0", "pause_back",
                    "pause_settings", "set_tab_0", "set_game_speed_1", "set_game_speed_0", "set_tab_1", "set_voice_dn", "set_voice_up",
                    "set_tab_2", "set_hand_left", "set_hand_right", "set_tab_3", "set_tips_off", "set_tips_on", "set_tab_0", "pause_back",
                    "deck_view" };
                if (duel_.Players[0].Deck.Num() > 12) walk.push_back("pause_deck_next");
                walk.insert(walk.end(), { "pause_back", "pause_forfeit", "pause_back", "pause_resume" });
                for (const auto& id : walk) press(id);
                if (pause_open_ || screen_ != XrScreen::Duel) WARLOK_LOG_WARN("HandSim: the pause walk didn't end back in the duel");
                else rep.features_verified += 3;
                // The W1 fan (duel_cards.cpp): from the default pose (left hand up, so the fan is in it) and from the
                // pad, every card faces the eye and sits within the picking hand's reach.
                xr::XrFrameInput fin;
                fin.hands[0].tracked = true;
                for (int pose = 0; pose < 2; ++pose) {
                    fin.hands[0].palm_pos = pose == 0 ? fin.head.pos + glm::vec3(-0.30f, -0.38f, -0.20f) : table_origin() - glm::vec3(0.0f, 0.3f, 0.0f);
                    fan_grip_init_ = false;
                    for (int k = 0; k < 40; ++k) update_fan(fin, 1.0f / 72.0f);
                    bool ok = duel_.Players[0].Hand.Num() > 0;
                    for (int i = 0; i < duel_.Players[0].Hand.Num(); ++i) {
                        const WorldQuad q = hand_card_quad(i, duel_.Players[0].Hand.Num(), 0.0f, false);
                        const glm::vec3 to_eye = fin.head.pos - q.center;
                        if (glm::length(to_eye) > 0.85f || glm::dot(glm::normalize(to_eye), q.normal) < 0.3f) {
                            WARLOK_LOG_WARN("HandSim fan: card %d out of reach or turned away (%s, %.2f m)", i,
                                            pose == 0 ? "hand" : "pad", glm::length(to_eye));
                            ok = false;
                        }
                    }
                    if (ok) rep.features_verified++;
                }
                // The props by hand (duel_controls.cpp), as a player would: pinches at the MENU plaque, the drawer's pull, a
                // fan card carried onto a lit square, and the hourglass. Each is a frame of input through handle_input.
                if (duel_.Current == 0) {
                    auto frame = [&](int hand, const glm::vec3& tip, const glm::vec3& aim_to, bool pressed, bool down, bool released) {
                        xr::XrFrameInput in;
                        in.dt = 1.0f / 72.0f;
                        in.head.pos = glm::vec3(0.0f, 1.25f, 0.75f);
                        for (int h = 0; h < 2; ++h) {
                            in.hands[h].tracked = true;
                            in.hands[h].joints_valid = true;
                            in.hands[h].palm_pos = in.hands[h].index_tip = in.hands[h].pinch_pos = glm::vec3(h ? 0.3f : -0.3f, 0.6f, 0.6f);
                            in.hands[h].aim_origin = in.head.pos;
                        }
                        auto& hs = in.hands[hand];
                        hs.index_tip = hs.pinch_pos = hs.palm_pos = tip;
                        hs.aim_origin = in.head.pos;
                        hs.aim_dir = glm::normalize(aim_to - in.head.pos);
                        hs.pinch_pressed = pressed;
                        hs.pinch_down = down;
                        hs.pinch_released = released;
                        hs.pinch_strength = down ? 1.0f : 0.0f;
                        handle_input(in);
                    };
                    // the pick hand: the settings pages pressed above may have set LEFT-HANDED, which swaps the hands (CH:713-721)
                    const int ph = pick_hand();
                    auto tap = [&](const glm::vec3& at) {
                        frame(ph, at, at, true, true, false);
                        frame(ph, at, at, false, false, true);
                    };
                    int ok_props = 0;
                    // MENU plaque: a pinch at it opens the pause menu.
                    const glm::vec3 plaque = menu_plaque_world() - glm::vec3(0.0f, 0.0035f, 0.0f);
                    frame(ph, plaque, plaque, true, true, false);
                    if (pause_open_) { ++ok_props; press("pause_resume"); }
                    else WARLOK_LOG_WARN("HandSim props: the MENU plaque didn't open the pause menu");
                    frame(ph, plaque, plaque, false, false, true);
                    // The drawer: a tap on the pull opens it, another shuts it.
                    tap(drawer_pull_world());
                    if (drawer_open_) ++ok_props; else WARLOK_LOG_WARN("HandSim props: a tap on the drawer's pull didn't open it");
                    drawer_slide_ = 1.0f;
                    tap(drawer_pull_world());
                    if (!drawer_open_) ++ok_props; else WARLOK_LOG_WARN("HandSim props: a second tap didn't shut the drawer");
                    drawer_slide_ = 0.0f;
                    // A card from the fan to a lit square.
                    const auto& hand = duel_.Players[0].Hand;
                    int pick = -1;
                    for (int i = 0; i < hand.Num(); ++i) if (WarlokCore::IsNumber(hand[i])) { pick = i; break; }
                    const auto sqs = WarlokCore::SummonSquares(duel_, 0);
                    if (pick >= 0 && sqs.Num() > 0) {
                        const int before = hand.Num();
                        const WorldQuad cq = hand_card_quad(pick, hand.Num(), 0.0f, false);
                        frame(ph, cq.center, cq.center, false, false, false);   // hover it first
                        frame(ph, cq.center, cq.center, true, true, false);
                        const glm::vec3 sq = board_square_world(sqs[0].X, sqs[0].Y, 0.0f);
                        frame(ph, sq + glm::vec3(0, 0.06f, 0), sq, false, true, false);
                        frame(ph, sq + glm::vec3(0, 0.06f, 0), sq, false, false, true);
                        if (duel_.Players[0].Hand.Num() < before) ++ok_props;
                        else WARLOK_LOG_WARN("HandSim props: the card carried to (%d, %d) wasn't played (picked %d)", sqs[0].X, sqs[0].Y, dragging_card_idx_);
                        dragging_card_idx_ = -1;
                    } else {
                        ++ok_props;
                    }
                    // The hourglass: a tap at its waist ends the turn.
                    if (duel_.Current == 0) {
                        tap(hourglass_world());
                        if (duel_.Current != 0) ++ok_props; else WARLOK_LOG_WARN("HandSim props: a tap on the hourglass didn't end the turn");
                    }
                    if (ok_props >= 5) rep.features_verified += 5;
                    WARLOK_LOG_INFO("HandSim props by hand: %d of 5", ok_props);
                }
            }
            int step_guard = 0;
            while (screen_ == XrScreen::Duel && !duel_.IsOver() && step_guard++ < 400) {
                WarlokCore::FAction act = WarlokCore::AINextAction(duel_);
                if (duel_.Current == 0) {
                    ++handsim_actions_;
                    if (handsim_play_by_hand(act)) ++handsim_hand_actions_;
                    else if (!apply_player_action(act)) apply_player_action(WarlokCore::FAction::EndTurn());
                } else {
                    auto res = WarlokCore::ApplyAction(duel_, act);
                    if (!res.Ok()) res = WarlokCore::ApplyAction(duel_, WarlokCore::FAction::EndTurn());
                    if (res.Ok()) {
                        duel_ = std::move(res.State);
                        finish_duel_check();
                    }
                }
                rep.actions_executed++;
            }
        } else if (screen_ == XrScreen::DuelResult) {
            // A win moves on by itself after 4.5 s; a loss shows its page after 2.8 s and waits for SEE RUN SUMMARY.
            if (duel_result_won_) proceed_after_duel_result();
            else { duel_result_age_ = 3.0f; press("result_continue"); }
            rep.features_verified++;
        } else if (screen_ == XrScreen::Reward) {
            pick_anim_t_ = 1.0f;
            press("pick_card_" + std::to_string(WarlokRun::AutoPickIndex(run_)));
            rep.features_verified++;
        } else if (screen_ == XrScreen::Shop) {
            rebuild_lid_ui();
            audit_canvas(lid_canvas_, lid_screen_quad());
            if (!tested_shop_2step) {
                tested_shop_2step = true;
                // Exercise Playtest 13 Cashier v2: Deck Grid view, 2nd Talisman selection, and Pack buy -> PackReveal!
                press("deck_view");
                audit_shown();
                press("back_to_prev");
                press("shop_sel_talisman_2");
                press("shop_sel_pack_0");
                press("shop_buy_selected");
                if (screen_ == XrScreen::PackReveal) {
                    if (pack_reveal_shown_ < last_pack_cards_.Num()) press("pack_close");
                    if (!case_ready_) press("pack_inspect_0");
                    if (inspect_active_) press("inspect_close");
                    press("pack_close");
                }
                rep.features_verified += 5;
            }
            WarlokRun::AutoShop(run_);
            press("shop_leave");
        } else {
            break;
        }
    }

    // 5. The run's end by hand: a loss's Defeat page (MAIN MENU), or a win's five pages to TITLE.
    const XrScreen run_end = screen_;
    if (screen_ == XrScreen::Summary) {
        for (int p = 0; p < 4; ++p) press("summary_next");
        press("back_to_title");
        rep.features_verified += 5;
    } else if (screen_ == XrScreen::Defeat) {
        press("defeat_main_menu");
        rep.features_verified += 2;
    }
    // 6. The other ending too, by hand: the boss's two lines on the speech plate, then a won run's five pages.
    {
        if (!WarlokRun::IsRunActive(run_)) {
            run_ = WarlokRun::StartRun(seed, WarlokRun::GMixedDecks > 0 ? WarlokRun::EStarterDeck::Mixed : WarlokRun::EStarterDeck::Samurai);
            while (run_.Phase == WarlokRun::EPhase::Draft && !run_.PickOffer.IsEmpty()) {
                WarlokRun::PickCard(run_, WarlokRun::AutoPickIndex(run_));
            }
        }
        run_.Node = WarlokRun::NumNodes() - 1;
        WarlokRun::EnterNode(run_);
        dialogue_line_ = 0;
        set_screen(XrScreen::Dialogue);
        press("dlg_next");
        press("dlg_next");
        const bool to_vs = screen_ == XrScreen::VsSplash;
        summary_page_ = 0;
        set_screen(XrScreen::Summary);
        for (int p = 0; p < 4; ++p) press("summary_next");
        const bool thanks = summary_page_ == 4;
        press("summary_new_run");
        if (to_vs && thanks && (screen_ == XrScreen::Draft || screen_ == XrScreen::DeckPick)) rep.features_verified += 2;
        else WARLOK_LOG_WARN("HandSim: the boss's words or the won run's pages didn't walk by hand (vs %d, thanks %d)", to_vs ? 1 : 0, thanks ? 1 : 0);
    }
    WARLOK_LOG_INFO("HandSim menu presses by hand: %d of %d", presses_by_hand, presses);
    if (presses > 0 && presses_by_hand == presses) rep.features_verified++;

    rep.tables_won = run_.DuelsWon;
    rep.passed = (run_end == XrScreen::Summary || run_end == XrScreen::Defeat) &&
                 rep.actions_executed > 20 && rep.features_verified >= 18 && rep.min_button_cm >= 2.2f;
    char sbuf[256];
    WARLOK_LOG_INFO("HandSim duel by hand: %d of %d player actions", handsim_hand_actions_, handsim_actions_);
    if (handsim_actions_ > 0 && handsim_hand_actions_ * 2 >= handsim_actions_) rep.features_verified++;
    std::snprintf(sbuf, sizeof(sbuf), "HandSim %s: end=%s tables=%d actions=%d features=%d buttons=%d min_btn=%.1fcm",
                  rep.passed ? "PASS" : "FAIL", run_end == XrScreen::Summary ? "Summary" : run_end == XrScreen::Defeat ? "Defeat" : "?", rep.tables_won,
                  rep.actions_executed, rep.features_verified, rep.ui_buttons_audited, rep.min_button_cm);
    rep.summary = sbuf;
    WARLOK_LOG_INFO("%s", rep.summary.c_str());
    handsim_mode_ = false;
    return rep;
}

void WarlokXrGame::exec_command(const std::string& cmd) {
    if (cmd.rfind("csvprofile start", 0) == 0) {
        telemetry_.start_csv(warlok::io::save_dir() + "/xr_profile.csv");
    } else if (cmd.rfind("csvprofile stop", 0) == 0) {
        telemetry_.stop_csv();
    } else if (cmd.rfind("warlok.XR.StressPieces ", 0) == 0) {
        stress_extra_pieces_ = std::clamp(std::atoi(cmd.c_str() + 23), 0, 32);
    } else if (cmd.rfind("warlok.XR.FoveationSubsampled ", 0) == 0) {
        // The eye images' subsampled layout is settled when the swapchain is made, before this console exists: the switch
        // is kept in the settings file and read at the next launch (android_main).
        settings_.foveation_subsampled = std::atoi(cmd.c_str() + 30) != 0;
        save_store_.save_settings(settings_);
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION subsampled switch: FoveationSubsampled=%d kept%s; it takes the next launch",
                        settings_.foveation_subsampled ? 1 : 0, save_store_.read_only() ? " in memory only (the saves are read-only)" : "");
    } else if (cmd.rfind("warlok.PerfProbe", 0) == 0) {
        if (cmd.find("stop") != std::string::npos) { probe_.active = false; renderer_->set_probe(0, false, 0); }
        else start_perf_probe("by command");
    } else if (cmd.rfind("warlok.PlayBot", 0) == 0) {
        if (cmd.find("stop") != std::string::npos) { if (bot_.active) bot_finish("stopped"); }
        else {
            start_play_bot(42, cmd.find("eyeray") != std::string::npos, cmd.find("controller") != std::string::npos);
            bot_.quick = cmd.find("quick") != std::string::npos;
            // "resume": CONTINUE the kept run at the title, not a new one. "saves": this run writes its saves (a start
            // makes them read-only, for a player's headset): for a save folder of the caller's own (--saves), to check
            // what a restart keeps.
            bot_.resume = cmd.find("resume") != std::string::npos;
            if (cmd.find("saves") != std::string::npos) save_store_.set_read_only(false);
            bot_.lose_at = cmd.find("lose") != std::string::npos ? 1 : -1;
            bot_.probe_stage = cmd.find("probe") != std::string::npos ? 1 : 0;
            bot_wrong_ = BotWrong{};   // "wrong": the first match's wrong moves before each step (play_bot.cpp)
            bot_wrong_.on = cmd.find("wrong") != std::string::npos;
            bot_hands_ = BotHands{};   // "left": LEFT-HANDED play, the fan in the right hand and the left hand picking
            bot_hands_.left = cmd.find("left") != std::string::npos;
            if (bot_hands_.left) settings_.left_handed = true;
            bot_hands_.hand = pick_hand();
            if (const auto d = cmd.find("deck"); d != std::string::npos && d + 4 < cmd.size()) bot_.deck = std::atoi(cmd.c_str() + d + 4);
            bot_tracker_mode(cmd);   // "tracker": the hands through a model of PICO's tracker (play_bot_tracker.cpp)
        }
    } else if (cmd.rfind("warlok.XR.HandTrace", 0) == 0) {
        if (xr_session_) xr_session_->trace_hands(cmd.size() > 20 ? static_cast<float>(std::atof(cmd.c_str() + 20)) : 60.0f);
    } else if (cmd == "warlok.XR.Recenter") {
        if (xr_session_) xr_session_->recenter();
    } else if (cmd.rfind("warlok.XR.HeadsetBack", 0) == 0) {
        // The headset back on a head, stood in for where no runtime says so (the desktop, the bot): the settle window
        // begins, and when it ends the game does what seated_now asks (the tablet back at the eye). With a number, a
        // tablet that is up is first set that many cm lower, as a page that opened at a stale eye height is.
        const float knock_cm = cmd.size() > 22 ? static_cast<float>(std::atof(cmd.c_str() + 22)) : 0.0f;
        if (knock_cm != 0.0f && tablet_shown_ && !tablet_held()) { tablet_glide_t_ = 1.0f; tablet_at_.y -= knock_cm * 0.01f; }
        resume_sim_.begin();
        low_eye_time_ = 0.0f;
        WARLOK_LOG_INFO("WARLOK_XR_RECENTER armed (headset back, stood in for): the kept seat, once the head has settled");
    } else if (cmd == "warlok.XR.TabletReset") {
        tablet_reset();
    } else if ((cmd == "warlok.Duel.Win" || cmd == "warlok.Duel.Lose") && screen_ == XrScreen::Duel) {
        duel_.Winner = cmd == "warlok.Duel.Win" ? 0 : 1;
        duel_.WinReason = WarlokCore::EWinReason::LP;
        finish_duel_check();
    } else {
        auto sp = cmd.find(' ');
        if (sp != std::string::npos) {
            std::string k = cmd.substr(0, sp);
            std::string v = cmd.substr(sp + 1);
            if (auto* cv = core::CVarRegistry::instance().find(k)) {
                cv->set_from_string(v);
                WARLOK_LOG_INFO("CVar %s = %s", k.c_str(), v.c_str());
            }
        }
    }
}

} // namespace warlok::game
