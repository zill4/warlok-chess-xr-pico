#include "audio/audio_engine.h"
#include "core/cvar.h"
#include "core/log.h"
#include "game/warlok_xr_game.h"
#include "render/asset_io.h"
#include "render/mesh.h"
#include "render/renderer.h"
#include "render/texture.h"
#include "render/vk_context.h"
#include "rules/rules_cvars.h"
#include "xr/desktop_xr_session.h"

#include <glm/gtc/matrix_transform.hpp>
#include "stb/stb_image_write.h"

#include <thread>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

void register_xr_cvars() {
    auto& reg = warlok::core::CVarRegistry::instance();
    reg.register_float("warlok.FigureRoughMin", 0.60f, "Minimum roughness clamp for monster figures (never shiny)");
    reg.register_float("warlok.FigureMetalScale", 0.25f, "Metallic scale clamp for monster figures");
    reg.register_float("warlok.XR.BoardCm", 40.0f, "XR tabletop board width in cm");
    reg.register_float("warlok.XR.RefreshHz", 72.0f, "Requested OpenXR display refresh rate");
    warlok::rules::register_balance_cvars();
}

} // namespace

int main(int argc, char** argv) {
    bool run_handsim = false;
    bool hidden = false;
    std::string capture_dir;
    std::string cooked_dir;
    std::string repo_dir = WARLOK_REPO_ROOT;
    uint32_t max_frames = 0;
    std::string perf_out;   // --perf <file>: each screen's frame cost (draws, triangles, CPU and GPU ms) as a table
    std::string playbot_dir;   // --playbot <dir>: the play bot plays a whole run in the window (play_bot.cpp)
    // --bench <file>: the headset-resolution benchmark (2592 x 2400 an eye, two eyes in one multiview pass, 2x MSAA): each
    // screen's workload and GPU time, and what each part of the frame costs, as tables. --bench-stills <dir> keeps each
    // screen's left eye; --bench-frames N the frames a figure (240); --bench-noparts only the totals; --bench-only <name>.
    std::string bench_out, bench_stills, bench_only;
    // --bench-overdraw <file>: the same screens through the fill counter (Renderer::set_overdraw_mode): what a GPU that tests
    // depth before it shades would shade, a pixel and a part, weighed by each shader's static cost from --bench-costs <file>
    // (lines "lib <family id> <instructions> <samples> <transcendental>", "pbr ...", "fx ...", "hand ..."). Heat maps go to
    // --bench-stills.
    std::string overdraw_out, bench_costs;
    bool bench_draws = false;   // --bench-draws: and every draw of each screen
    int bench_frames = 240;
    bool bench_parts = true;
    bool playbot_eye_ray = false;
    bool playbot_controller = false;
    std::string playbot_cmd;
    std::string saves_name;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--handsim") { run_handsim = true; hidden = true; }
        else if (a == "--hidden") { hidden = true; }
        else if (a == "--capture-all" && i + 1 < argc) { capture_dir = argv[++i]; hidden = true; }
        else if (a == "--assets" && i + 1 < argc) { cooked_dir = argv[++i]; }
        else if (a == "--frames" && i + 1 < argc) { max_frames = static_cast<uint32_t>(std::atoi(argv[++i])); }
        else if (a == "--perf" && i + 1 < argc) { perf_out = argv[++i]; hidden = true; }
        else if (a == "--playbot" && i + 1 < argc) { playbot_dir = argv[++i]; }   // a whole run by the play bot, its stills in <dir>
        else if (a == "--bench" && i + 1 < argc) { bench_out = argv[++i]; hidden = true; }
        else if (a == "--bench-stills" && i + 1 < argc) { bench_stills = argv[++i]; }
        else if (a == "--bench-only" && i + 1 < argc) { bench_only = argv[++i]; }
        else if (a == "--bench-frames" && i + 1 < argc) { bench_frames = std::max(16, std::atoi(argv[++i])); }
        else if (a == "--bench-noparts") { bench_parts = false; }
        else if (a == "--bench-overdraw" && i + 1 < argc) { overdraw_out = argv[++i]; bench_out = overdraw_out; hidden = true; }
        else if (a == "--bench-costs" && i + 1 < argc) { bench_costs = argv[++i]; }
        else if (a == "--bench-draws") { bench_draws = true; }
        else if (a == "--playbot-eyeray") { playbot_eye_ray = true; }   // the hand sim's old ray, from the eye, for comparison
        else if (a == "--playbot-controller") { playbot_controller = true; }   // the bot holds a controller instead of a tracked hand
        else if (a == "--playbot-cmd" && i + 1 < argc) { playbot_cmd = argv[++i]; }   // e.g. "warlok.PlayBot start quick lose"
        else if (a == "--saves" && i + 1 < argc) { saves_name = argv[++i]; }   // a save folder of the caller's own under engine/build, kept from run to run (a restart's check)
    }

    if (cooked_dir.empty()) {
        cooked_dir = (std::filesystem::path(repo_dir) / "engine" / "assets_cooked").string();
    }
    // Test runs keep their own saves, fresh each run (the hand sim and the captures never touch the play save).
    const char* save_name = run_handsim ? "user_saves_handsim" : !playbot_dir.empty() ? (playbot_controller ? "user_saves_playbot_ctrl" : "user_saves_playbot")
                          : !bench_out.empty() ? "user_saves_bench"
                          : (!capture_dir.empty() || !perf_out.empty() ? "user_saves_capture" : "user_saves");
    const std::string save_dir = (std::filesystem::path(repo_dir) / "engine" / "build" / (saves_name.empty() ? std::string(save_name) : saves_name)).string();
    {
        std::error_code ec;
        if (saves_name.empty() && (run_handsim || !capture_dir.empty() || !perf_out.empty() || !playbot_dir.empty() || !bench_out.empty())) std::filesystem::remove_all(save_dir, ec);
        std::filesystem::create_directories(save_dir, ec);
        warlok::log::set_file(save_dir + "/WarlokChess.log");
    }

    register_xr_cvars();
    warlok::io::init_desktop(cooked_dir, repo_dir, save_dir);

    warlok::render::VkContext vk_ctx;
    warlok::xr::DesktopXrSession xr_session;
    if (!xr_session.init(vk_ctx, 1280, 720, hidden)) {
        WARLOK_LOG_ERROR("Failed to initialize DesktopXrSession");
        return 1;
    }

    warlok::render::TextureManager tex_mgr;
    warlok::render::MeshManager mesh_mgr;
    warlok::render::Renderer renderer;
    warlok::audio::AudioEngine audio;

    if (!tex_mgr.init(&vk_ctx) ||
        !mesh_mgr.init(&vk_ctx, &tex_mgr) ||
        !(overdraw_out.empty() ? true : [&] {
              // the fill counter: every fragment shader is the counter's, summed into a float target at 1x MSAA
              std::vector<warlok::render::Renderer::ShaderCost> lib(32);
              warlok::render::Renderer::ShaderCost pbr{ 1.0f, 0.0f, 0.0f }, fxc = pbr, hand = pbr;
              std::ifstream in(bench_costs);
              std::string kind;
              while (in >> kind) {
                  int id = 0;
                  if (kind == "lib") in >> id;
                  warlok::render::Renderer::ShaderCost c;
                  in >> c.instr >> c.tex >> c.transc;
                  if (kind == "lib" && id >= 0 && id < 32) lib[static_cast<size_t>(id)] = c;
                  else if (kind == "pbr") pbr = c;
                  else if (kind == "fx") fxc = c;
                  else if (kind == "hand") hand = c;
              }
              renderer.set_overdraw_mode(true);
              renderer.set_overdraw_costs(lib, pbr, fxc, hand);
              return true;
          }()) ||
        !(bench_out.empty()
              ? renderer.init(&vk_ctx, &tex_mgr, &mesh_mgr, xr_session.color_format(),
                              xr_session.eye_width(), xr_session.eye_height(), 1, VK_SAMPLE_COUNT_1_BIT)
              // the benchmark draws the headset's frame: both eyes in one multiview pass at its eye size, 2x MSAA
              : !overdraw_out.empty()
              ? renderer.init(&vk_ctx, &tex_mgr, &mesh_mgr, VK_FORMAT_R16G16B16A16_SFLOAT, 2592, 2400, 2, VK_SAMPLE_COUNT_1_BIT)
              : renderer.init(&vk_ctx, &tex_mgr, &mesh_mgr, VK_FORMAT_R8G8B8A8_SRGB, 2592, 2400, 2, VK_SAMPLE_COUNT_2_BIT))) {
        WARLOK_LOG_ERROR("Failed to initialize Vulkan renderer");
        return 1;
    }
    audio.init(hidden);

    warlok::game::WarlokXrGame game;
    if (!game.init(&renderer, &tex_mgr, &mesh_mgr, &audio, &xr_session)) {
        WARLOK_LOG_ERROR("Failed to initialize WarlokXrGame");
        return 1;
    }

    int exit_code = 0;

    if (run_handsim) {
        auto rep = game.run_automated_handsim(42);
        std::cout << rep.summary << "\n";
        exit_code = rep.passed ? 0 : 1;
    }

    if (!capture_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(capture_dir, ec);
        renderer.wait_family_pipelines();   // every still drawn by the same pipelines, whatever the worker's pace
        game.set_page_paints_wait(true);   // a still's pages are painted before its frame is drawn, the same on every run

        struct ShotSpec {
            warlok::game::XrScreen screen;
            const char* filename;
            glm::vec3 cam_pos;
            float yaw_deg;
            float pitch_deg;
        };
        // Every still from Unreal's desk seat (DesktopXrSession::recenter), so it lines up with the hand sim's stills.
        const ShotSpec shots[] = {
            { warlok::game::XrScreen::Title,      "01_title.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Title,      "01b_menu.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Title,      "01c_menu_confirm.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },   // NEW GAME's confirm faded up
            { warlok::game::XrScreen::Draft,      "02_draft.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Map,        "03_map.png",        {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::VsSplash,   "04_vs_splash.png",  {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "05_duel.png",       {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::DuelResult, "06_win_pot.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Reward,     "06b_reward.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Shop,       "07_cashier.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Settings,   "08_settings.png",   {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Map,        "03b_room_closing.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::DeckView,   "10_cards.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::PackReveal, "11_pack.png",       {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Credits,    "12_credits.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::DeckView,   "13_card_pulled.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "14_card_detail.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "15_battle.png",     {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "16_pause.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "17_fight.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Defeat,     "18_defeat.png",     {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Dialogue,   "19_dialogue.png",   {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::DeckView,   "38_lid_preview.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Map,        "36_lid_typing.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Map,        "37_map_beat.png",   {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "32_drawer_open.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "33_drawer_shut.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "34_slam.png",       {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "35_badges.png",     {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "40_teach_card.png", {0.0f, 1.25f, 0.75f}, 22.0f, -40.0f },   // turned to the fan in the left hand
            { warlok::game::XrScreen::Duel,       "41_teach_turn.png", {0.0f, 1.25f, 0.75f}, 22.0f, -40.0f },
            { warlok::game::XrScreen::Duel,       "42_teach_move.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "43_teach_end.png",  {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "24_pause_game.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "25_pause_sound.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "26_pause_seat.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "27_pause_help.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "28_rules.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "29_hands.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "30_pause_deck.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "31_forfeit.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "50_bed_tags.png",   {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "51_fan_callout.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "52_terrain_preview.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "53_detail_clear.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "54_duck.png",       {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Duel,       "55_beads.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Map,        "56_part_lifted.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },   // the case's deck in a hand
            { warlok::game::XrScreen::Map,        "57_lid_tip.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },    // a first-time tip over the case
            { warlok::game::XrScreen::Map,        "58_placer.png",     {0.0f, 1.25f, 0.75f}, 0.0f, -20.0f },    // the placement step over the map
            { warlok::game::XrScreen::Summary,    "20_outro.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Summary,    "09_victory.png",    {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Summary,    "21_stats.png",      {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Summary,    "22_run_credits.png", {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
            { warlok::game::XrScreen::Summary,    "23_thanks.png",     {0.0f, 1.25f, 0.75f}, 0.0f, -33.2f },
        };

        // WARLOK_CAPTURE_ONLY=40,41: only the stills whose two-digit number is listed (a quick look at a few).
        const char* only_env = std::getenv("WARLOK_CAPTURE_ONLY");
        const std::string only = only_env ? only_env : "";
        for (const auto& s : shots) {
            if (!only.empty() && only.find(std::string(s.filename).substr(0, 2)) == std::string::npos) continue;
            if (std::string(s.filename) == "01b_menu.png") game.open_title_menu_for_capture();
            else if (std::string(s.filename) == "01c_menu_confirm.png") game.title_confirm_for_capture();
            else if (std::string(s.filename) == "10_cards.png") game.open_cards_for_capture();
            else if (std::string(s.filename) == "11_pack.png") game.open_pack_for_capture();
            else if (std::string(s.filename) == "13_card_pulled.png") game.open_card_pulled_for_capture();
            else if (std::string(s.filename) == "14_card_detail.png") game.hover_card_for_capture(2);
            else if (std::string(s.filename) == "15_battle.png") game.battle_for_capture();
            else if (std::string(s.filename) == "16_pause.png") game.pause_for_capture();
            else if (std::string(s.filename) == "17_fight.png") game.fight_for_capture();
            else if (std::string(s.filename) == "19_dialogue.png") game.dialogue_for_capture(0);
            else if (std::string(s.filename) == "38_lid_preview.png") game.lid_preview_for_capture();
            else if (std::string(s.filename) == "36_lid_typing.png") game.lid_motion_for_capture(false);
            else if (std::string(s.filename) == "37_map_beat.png") game.lid_motion_for_capture(true);
            else if (std::string(s.filename) == "32_drawer_open.png") game.drawer_for_capture(false);
            else if (std::string(s.filename) == "33_drawer_shut.png") game.drawer_for_capture(true);
            else if (std::string(s.filename) == "34_slam.png") game.slam_for_capture();
            else if (std::string(s.filename) == "35_badges.png") game.badges_for_capture();
            else if (std::string(s.filename) == "50_bed_tags.png") game.misc_for_capture(0);
            else if (std::string(s.filename) == "51_fan_callout.png") game.misc_for_capture(1);
            else if (std::string(s.filename) == "52_terrain_preview.png") game.misc_for_capture(2);
            else if (std::string(s.filename) == "53_detail_clear.png") game.misc_for_capture(3);
            else if (std::string(s.filename) == "54_duck.png") game.misc_for_capture(4);
            else if (std::string(s.filename) == "55_beads.png") game.misc_for_capture(5);
            else if (std::string(s.filename) == "56_part_lifted.png") game.case_part_for_capture();
            else if (std::string(s.filename) == "57_lid_tip.png") game.case_tip_for_capture();
            else if (std::string(s.filename) == "58_placer.png") game.placer_for_capture();
            else if (std::string(s.filename) == "40_teach_card.png") game.teacher_for_capture(0, 0.80f);   // the gold hand at the lesson's card, its halo
            else if (std::string(s.filename) == "41_teach_turn.png") game.teacher_for_capture(0, 1.25f);   // ... mid-carry, turned over
            else if (std::string(s.filename) == "42_teach_move.png") game.teacher_for_capture(1, 0.80f);   // the ring round the captain's square
            else if (std::string(s.filename) == "43_teach_end.png") game.teacher_for_capture(2, 1.60f);    // the hourglass, the hand twisting
            else if (std::string(s.filename) == "24_pause_game.png") game.pause_page_for_capture(1, 0);
            else if (std::string(s.filename) == "25_pause_sound.png") game.pause_page_for_capture(1, 1);
            else if (std::string(s.filename) == "26_pause_seat.png") game.pause_page_for_capture(1, 2);
            else if (std::string(s.filename) == "27_pause_help.png") game.pause_page_for_capture(1, 3);
            else if (std::string(s.filename) == "28_rules.png") game.pause_page_for_capture(2, 0);
            else if (std::string(s.filename) == "29_hands.png") game.pause_page_for_capture(2, 1);
            else if (std::string(s.filename) == "30_pause_deck.png") game.pause_page_for_capture(3, 0);
            else if (std::string(s.filename) == "31_forfeit.png") game.pause_page_for_capture(4, 0);
            else if (std::string(s.filename) == "20_outro.png") game.run_end_for_capture(0);
            else if (std::string(s.filename) == "09_victory.png") game.run_end_for_capture(1);
            else if (std::string(s.filename) == "21_stats.png") game.run_end_for_capture(2);
            else if (std::string(s.filename) == "22_run_credits.png") game.run_end_for_capture(3);
            else if (std::string(s.filename) == "23_thanks.png") game.run_end_for_capture(4);
            else if (std::string(s.filename) == "03b_room_closing.png") { game.jump_to_screen_for_capture(s.screen); game.set_room_blend_for_capture(0.55f); }
            else game.jump_to_screen_for_capture(s.screen);
            xr_session.set_camera_pose(s.cam_pos, s.yaw_deg, s.pitch_deg);
            // Warm up 40 frames (0.67 s) so animations settle (cards drawn from the deck, the case, fades) and textures upload
            warlok::xr::XrFrameInput fi{};
            for (int f = 0; f < 40; ++f) {
                xr_session.begin_frame(fi);
                fi.dt = 1.0f / 60.0f;
                game.tick_and_render(fi);
                std::string out_path = (f == 39) ? (std::filesystem::path(capture_dir) / s.filename).string() : "";
                xr_session.submit_and_end_frame(renderer, out_path);
            }
        }
    }

    if (!perf_out.empty()) {
        // Each screen held for 2 s (120 frames at 60) after a 1 s settle, from the desk seat: the counts carry over to the headset
        // (draws, triangles, passes); the milliseconds are this Mac's (docs/XR_PERF_BUDGET.md: the headset says how long).
        struct PerfCase { const char* name; std::function<void()> set; };
        using S = warlok::game::XrScreen;
        const PerfCase cases[] = {
            { "Title, case open (main menu)", [&] { game.open_title_menu_for_capture(); } },
            { "Floor map (lid)", [&] { game.jump_to_screen_for_capture(S::Map); } },
            { "Cashier (lid)", [&] { game.jump_to_screen_for_capture(S::Shop); } },
            { "Your cards, hover preview up", [&] { game.lid_preview_for_capture(); } },
            { "VS splash (tablet)", [&] { game.jump_to_screen_for_capture(S::VsSplash); } },
            { "Duel", [&] { game.jump_to_screen_for_capture(S::Duel); } },
            { "Duel, card details up", [&] { game.hover_card_for_capture(2); } },
            { "Duel, battle", [&] { game.fight_for_capture(); } },
            { "Duel, fusion drawer shut", [&] { game.drawer_for_capture(true); } },
            { "Duel, badges", [&] { game.badges_for_capture(); } },
            { "Pause, settings", [&] { game.pause_page_for_capture(1, 0); } },
            { "Run summary", [&] { game.run_end_for_capture(2); } },
        };
        std::string table = "| Screen | Draws (shadow / lit / PBR / quads / hands) | Triangles | Game CPU ms (mean / max) | GPU ms (mean / max) |\n|---|---:|---:|---:|---:|\n";
        for (const auto& pc : cases) {
            pc.set();
            xr_session.set_camera_pose({0.0f, 1.25f, 0.75f}, 0.0f, -33.2f);
            warlok::xr::XrFrameInput fi{};
            double cpu_sum = 0, cpu_max = 0, gpu_sum = 0, gpu_max = 0;
            uint32_t draws = 0, tris = 0;
            warlok::render::RenderStats split{};
            int n = 0;
            for (int f = 0; f < 180; ++f) {
                xr_session.begin_frame(fi);
                fi.dt = 1.0f / 60.0f;
                // The game's own CPU work (its tick, input, rules, paints and the draw list); the present's vsync wait is left out.
                const auto t0 = std::chrono::steady_clock::now();
                game.tick_and_render(fi);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                xr_session.submit_and_end_frame(renderer, "");
                if (f < 60) continue;
                const auto& st = renderer.last_frame_stats();
                cpu_sum += ms; cpu_max = std::max(cpu_max, ms);
                gpu_sum += st.gpu_frame_ms; gpu_max = std::max(gpu_max, static_cast<double>(st.gpu_frame_ms));
                if (st.draw_calls >= draws) split = st;
                draws = std::max(draws, st.draw_calls);
                tris = std::max(tris, st.triangles);
                ++n;
            }
            char row[256];
            std::snprintf(row, sizeof(row), "| %s | %u (%u / %u / %u / %u / %u) | %u | %.2f / %.2f | %.2f / %.2f |\n", pc.name, draws, split.shadow_draws,
                          split.lib_draws, split.pbr_draws, split.fx_draws, split.other_draws, tris, cpu_sum / n, cpu_max, gpu_sum / n, gpu_max);
            table += row;
        }
        std::ofstream(perf_out) << table;
        std::cout << table;
    }

    if (!bench_out.empty()) {
        // The headset-resolution benchmark (docs/XR_RELEASE_GOAL.md W4): the frame the headset is asked for, drawn here.
        // PICO Space Pro's recommended eye buffer (2592 x 2400 an eye), both eyes in one multiview pass, 2x MSAA resolved in
        // the pass, the shadow pass, the same shaders. What it can't have is the headset's GPU: the times are this
        // machine's, so they rank the parts of the frame and show a change's size, and say nothing in milliseconds about
        // an Adreno. Each figure is the median of bench_frames frames of GPU time (the frame's own timestamps), with the
        // 10th and 90th percentiles; the baseline is measured again after the parts, which is the noise.
        constexpr uint32_t kW = 2592, kH = 2400;
        renderer.wait_family_pipelines();   // measured with the pipelines the game draws with once they are made
        const bool counting = !overdraw_out.empty();
        const VkFormat kFmt = counting ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_SRGB;
        warlok::render::GpuImage target;
        if (!vk_ctx.create_image(kW, kH, 1, 2, VK_SAMPLE_COUNT_1_BIT, kFmt,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D_ARRAY, target)) {
            WARLOK_LOG_ERROR("bench: the eye target could not be made");
            return 1;
        }
        using S = warlok::game::XrScreen;
        using R = warlok::render::Renderer;
        struct BenchScreen { const char* name; const char* file; std::function<void()> set; };
        const BenchScreen screens[] = {
            { "Title (hall, case shut)", "title", [&] { game.jump_to_screen_for_capture(S::Title); } },
            { "Menu (hall, case open)", "menu", [&] { game.open_title_menu_for_capture(); } },
            { "Map (lid)", "map", [&] { game.jump_to_screen_for_capture(S::Map); } },
            { "Shop (cashier)", "shop", [&] { game.jump_to_screen_for_capture(S::Shop); } },
            { "Duel, start", "duel_start", [&] { game.jump_to_screen_for_capture(S::Duel); } },
            { "Duel, late (the AI 60 actions in)", "duel_late", [&] { game.late_duel_for_capture(60); } },
            { "Duel, a battle", "duel_battle", [&] { game.fight_for_capture(); } },
            { "Duel, pause page (settings)", "duel_pause", [&] { game.pause_page_for_capture(1, 0); } },
        };
        struct Part { const char* name; uint32_t hide; bool skip_shadow; uint32_t shader; };
        auto bit = [](uint32_t c) { return 1u << c; };
        const Part parts[] = {
            { "hall", bit(R::kCatHall), false, 0 }, { "table set", bit(R::kCatSet), false, 0 }, { "duel room", bit(R::kCatRoom), false, 0 },
            { "board", bit(R::kCatBoard), false, 0 }, { "figures", bit(R::kCatFigures), false, 0 }, { "props", bit(R::kCatProps), false, 0 },
            { "cards and signs", bit(R::kCatCards), false, 0 }, { "pages", bit(R::kCatPanels), false, 0 }, { "hands", bit(R::kCatHands), false, 0 },
            { "case", bit(R::kCatCase), false, 0 }, { "shadow pass", 0, true, 0 }, { "marble noise (shader)", 0, false, 1 },
            { "shadow filter (one tap for nine)", 0, false, 2 }, { "everything (the frame's floor)", 0xFFFFFFFFu, true, 0 },
        };

        warlok::xr::XrFrameInput fi{};
        auto stereo = [&](warlok::xr::XrFrameInput& in) {
            // Two eyes 63 mm apart from the desk camera's one, each about 100 x 96 degrees (a headset's order of field).
            auto& c = in.camera;
            const glm::mat4 v = c.view[0];
            const glm::vec3 right(v[0][0], v[1][0], v[2][0]);
            const glm::vec3 head = c.eye_pos[0];
            const float half = 0.0315f, zn = 0.03f, zf = 40.0f;
            const float tan_h = std::tan(glm::radians(50.0f)), tan_v = tan_h * static_cast<float>(kH) / static_cast<float>(kW);
            glm::mat4 p(0.0f);
            p[0][0] = 1.0f / tan_h;
            p[1][1] = -1.0f / tan_v;   // Vulkan's Y-down clip space, as xr_create_projection_vulkan
            p[2][2] = -zf / (zf - zn);
            p[2][3] = -1.0f;
            p[3][2] = -(zf * zn) / (zf - zn);
            for (int e = 0; e < 2; ++e) {
                const float s = e == 0 ? -1.0f : 1.0f;
                c.view[e] = glm::translate(glm::mat4(1.0f), glm::vec3(-s * half, 0.0f, 0.0f)) * v;
                c.proj[e] = p;
                c.eye_pos[e] = head + right * (s * half);
            }
            c.eye_count = 2;
        };
        struct Sample { float med = 0, p10 = 0, p90 = 0, wall = 0; };
        auto run = [&](int frames, float dt, bool measure) {
            std::vector<float> gpu, wall;
            for (int f = 0; f < frames; ++f) {
                xr_session.begin_frame(fi);
                fi.dt = dt;
                stereo(fi);
                game.tick_and_render(fi);
                const auto t0 = std::chrono::steady_clock::now();
                renderer.render_to_external_target(target.image, target.view, kW, kH);
                vkQueueWaitIdle(vk_ctx.graphics_queue());
                if (measure && f >= 4) {   // the timestamps read are two frames old: the first few belong to what came before
                    wall.push_back(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
                    gpu.push_back(renderer.stats().gpu_frame_ms);
                }
            }
            Sample s;
            if (!gpu.empty()) {
                std::sort(gpu.begin(), gpu.end());
                std::sort(wall.begin(), wall.end());
                s.med = gpu[gpu.size() / 2];
                s.p10 = gpu[gpu.size() / 10];
                s.p90 = gpu[gpu.size() * 9 / 10];
                s.wall = wall[wall.size() / 2];
            }
            return s;
        };

        std::error_code ec;
        if (!bench_stills.empty()) std::filesystem::create_directories(bench_stills, ec);
        std::string totals = "| Screen | Draws (shadow / lit / PBR / quads / hands) | Blended | Culled | Passes | Triangles | GPU ms median (p10 to p90) | again after the parts | Submit to done ms |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
        std::string per_part = "| Leaving out | ";
        for (const auto& sc : screens) per_part += std::string(sc.name) + " | ";
        per_part += "\n|---|";
        for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); ++i) per_part += "---:|";
        per_part += "\n";
        std::vector<std::vector<std::string>> cells(sizeof(parts) / sizeof(parts[0])), work(sizeof(parts) / sizeof(parts[0]));
        // the fill counter's shaders: the library's 26 families (material_library.h's order), then the three others
        static const char* const kShaderNames[] = { "Default", "Tile3D", "XRSet", "HallBaked", "HallBakedRefl", "HallVC", "HallGlass", "HallGlow", "Figure",
            "Glow", "AddGlow", "RealmLit", "Translucent", "Fx", "DuelSmoke", "DuelFloor", "TileMarble", "TileTopWorld", "FxWater", "FxLava", "FxDisk",
            "FxVoid", "FxGlowPulse", "FxHighlight", "FxStarGround", "Tile3DEmissive", "PBR (pbr_scene)", "quads (fx_quad)", "hands (ghost_hand)" };
        constexpr size_t kShaderCount = sizeof(kShaderNames) / sizeof(kShaderNames[0]);
        std::vector<std::vector<std::string>> shader_cells(kShaderCount);
        std::vector<bool> shader_used(kShaderCount, false);
        std::string draws_out;
        for (const auto& sc : screens) {
            if (!bench_only.empty() && std::string(sc.file).find(bench_only) == std::string::npos) continue;
            sc.set();
            // The headset's seat (xr/seat.h: the eye 46 cm from the board's centre at 125 cm), looking down at the table.
            xr_session.set_camera_pose({ 0.0f, 1.25f, 0.46f }, 0.0f, -45.0f);
            renderer.set_probe(0, false, 0);
            run(60, 1.0f / 60.0f, false);   // settle: the screen's own motion plays out and its assets come in
            const float still_dt = 1.0e-4f; // then the scene holds still while it is measured
            if (counting) {
                // The fill counter: the left eye's pixels after a frame that counts every draw, then one a part.
                auto half = [](uint16_t h) {
                    const int e = (h >> 10) & 31, m = h & 1023;
                    const float v = e == 0 ? std::ldexp(static_cast<float>(m), -24) : e == 31 ? 65504.0f : std::ldexp(static_cast<float>(m + 1024), e - 25);
                    return (h & 0x8000) ? -v : v;
                };
                struct Sum { double frag = 0, instr = 0, tex = 0, transc = 0; };
                std::vector<uint8_t> px;
                auto count = [&](int part, int shader, bool floor, std::vector<float>* per_pixel, int blend = -1, int serial = -1) {
                    renderer.set_overdraw_part(part);
                    renderer.set_overdraw_shader(shader);
                    renderer.set_overdraw_floor(floor);
                    renderer.set_overdraw_blend(blend);
                    renderer.set_overdraw_serial(serial);
                    run(serial >= 0 ? 1 : 3, still_dt, false);
                    Sum t;
                    if (!renderer.read_layer(target.image, 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kW, kH, 8, px)) return t;
                    const uint16_t* p = reinterpret_cast<const uint16_t*>(px.data());
                    const size_t n = static_cast<size_t>(kW) * kH;
                    if (per_pixel) per_pixel->resize(n);
                    for (size_t i = 0; i < n; ++i) {
                        const float f = half(p[i * 4]);
                        t.frag += f; t.instr += half(p[i * 4 + 1]); t.tex += half(p[i * 4 + 2]); t.transc += half(p[i * 4 + 3]);
                        if (per_pixel) (*per_pixel)[i] = f;
                    }
                    t.frag /= n; t.instr /= n; t.tex /= n; t.transc /= n;
                    return t;
                };
                std::vector<float> pp;
                const Sum all = count(-1, -1, false, &pp);
                const Sum all_floor = count(-1, -1, true, nullptr);
                const Sum all_blend = count(-1, -1, false, nullptr, 1);
                if (!bench_stills.empty()) {
                    // The heat map: fragments shaded a pixel. 0 black, 1 blue, 2 green, 3 yellow, 4 orange, 5 red, 6 and over white.
                    static const uint8_t ramp[7][3] = { {0, 0, 0}, {30, 60, 200}, {40, 170, 70}, {235, 220, 50}, {240, 140, 30}, {220, 40, 40}, {255, 255, 255} };
                    std::vector<uint8_t> img(pp.size() * 3);
                    for (size_t i = 0; i < pp.size(); ++i) {
                        const int k = std::min(6, static_cast<int>(pp[i] + 0.5f));
                        img[i * 3] = ramp[k][0]; img[i * 3 + 1] = ramp[k][1]; img[i * 3 + 2] = ramp[k][2];
                    }
                    stbi_write_png((std::filesystem::path(bench_stills) / (std::string(sc.file) + "_fill.png")).string().c_str(),
                                   static_cast<int>(kW), static_cast<int>(kH), 3, img.data(), static_cast<int>(kW) * 3);
                }
                std::sort(pp.begin(), pp.end());
                char row[400];
                std::snprintf(row, sizeof(row), "| %s | %.2f | %.0f | %.0f | %.2f | %.2f | %.0f | %.0f | %.0f | %.2f | %.1f |\n", sc.name, all.frag,
                              pp[pp.size() * 9 / 10], pp.back(), all_floor.frag, all_blend.frag, all.instr * 1000.0, all_floor.instr * 1000.0,
                              all_blend.instr * 1000.0, all.tex, all.transc);
                totals += row;
                std::cout << row << std::flush;
                size_t pi = 0;
                for (const auto& p : parts) {
                    if (p.hide == 0 || p.hide == 0xFFFFFFFFu) { ++pi; continue; }
                    int cat = 0;
                    while (!((p.hide >> cat) & 1u)) ++cat;
                    const Sum s = count(cat, -1, false, nullptr);
                    const Sum f = s.frag > 0.0 ? count(cat, -1, true, nullptr) : s;
                    const Sum bl = s.frag > 0.0 ? count(cat, -1, false, nullptr, 1) : s;
                    char b[160];
                    std::snprintf(b, sizeof(b), "%.2f (%.2f, %.2f) / %.0f, %.0f %% (%.0f, %.0f)", s.frag, f.frag, bl.frag, s.instr * 1000.0,
                                  all.instr > 0.0 ? 100.0 * s.instr / all.instr : 0.0, f.instr * 1000.0, bl.instr * 1000.0);
                    cells[pi++].push_back(b);
                }
                // and a shader: the library's families, then the PBR, quad and hand shaders
                for (size_t k = 0; k < kShaderCount; ++k) {
                    const Sum s = count(-1, k < 26 ? static_cast<int>(k) : static_cast<int>(R::kOdPbr + (k - 26)), false, nullptr);
                    char b[96];
                    std::snprintf(b, sizeof(b), "%.3f / %.0f, %.0f %%", s.frag, s.instr * 1000.0, all.instr > 0.0 ? 100.0 * s.instr / all.instr : 0.0);
                    shader_cells[k].push_back(s.frag > 0.0 ? b : "");
                    if (s.frag > 0.0) shader_used[k] = true;
                }
                if (bench_draws) {
                    // every draw of the frame, in order: its own fragments now and with the opaque depth laid first
                    count(-1, -1, false, nullptr);
                    const std::vector<R::OdDraw> list = renderer.overdraw_draws();
                    static const char* const kCat[] = { "other", "hall", "table set", "duel room", "board", "figures", "props", "cards", "pages", "hands", "case" };
                    draws_out += std::string("\n") + sc.name + ": every draw in the frame's order (fragments are thousandths of the eye's pixels)\n\n"
                                 "| # | Part | Shader | Blended | Triangles | Fragments | Floor | Modelled instructions (thousandths a pixel) | What |\n|---:|---|---|---|---:|---:|---:|---:|---|\n";
                    for (size_t di = 0; di < list.size(); ++di) {
                        const Sum s = count(-1, -1, false, nullptr, -1, static_cast<int>(di));
                        const Sum f = list[di].blended || s.frag <= 0.0 ? s : count(-1, -1, true, nullptr, -1, static_cast<int>(di));
                        const int sh = list[di].shader;
                        char b[512];
                        std::snprintf(b, sizeof(b), "| %zu | %s | %s | %s | %u | %.1f | %.1f | %.0f | %s |\n", di, list[di].cat < 11 ? kCat[list[di].cat] : "?",
                                      sh >= R::kOdPbr ? kShaderNames[26 + (sh - R::kOdPbr)] : sh >= 0 && sh < 26 ? kShaderNames[sh] : "?",
                                      list[di].blended ? "yes" : "", list[di].tris, s.frag * 1000.0, f.frag * 1000.0, s.instr * 1.0e6,
                                      list[di].what.substr(list[di].what.find_last_of('/') == std::string::npos ? 0 : list[di].what.find_last_of('/') + 1).c_str());
                        draws_out += b;
                    }
                }
                renderer.set_overdraw_shader(-1);
                renderer.set_overdraw_floor(false);
                renderer.set_overdraw_blend(-1);
                renderer.set_overdraw_serial(-1);
                renderer.set_overdraw_part(-1);
                continue;
            }
            const Sample base = run(bench_frames + 4, still_dt, true);
            const warlok::render::RenderStats st = renderer.last_frame_stats();
            if (!bench_stills.empty()) {
                renderer.save_layer_png(target.image, 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kFmt, kW, kH,
                                        (std::filesystem::path(bench_stills) / (std::string(sc.file) + ".png")).string());
            }
            size_t pi = 0;
            for (const auto& p : parts) {
                std::string cell = "-", wcell = "-";
                if (bench_parts) {
                    renderer.set_probe(p.hide, p.skip_shadow, p.shader);
                    const Sample s = run(bench_frames / 2 + 4, still_dt, true);
                    const warlok::render::RenderStats ps = renderer.last_frame_stats();
                    char b[64];
                    std::snprintf(b, sizeof(b), "%+.2f (%.0f %%)", base.med - s.med, base.med > 0.0f ? 100.0f * (base.med - s.med) / base.med : 0.0f);
                    cell = b;
                    std::snprintf(b, sizeof(b), "%d / %d", static_cast<int>(st.draw_calls) - static_cast<int>(ps.draw_calls),
                                  static_cast<int>(st.triangles) - static_cast<int>(ps.triangles));
                    wcell = b;
                }
                cells[pi].push_back(cell);
                work[pi++].push_back(wcell);
            }
            renderer.set_probe(0, false, 0);
            const Sample again = run(bench_frames + 4, still_dt, true);
            char row[512];
            std::snprintf(row, sizeof(row), "| %s | %u (%u / %u / %u / %u / %u) | %u | %u | %u | %u | %.2f (%.2f to %.2f) | %.2f | %.2f |\n", sc.name, st.draw_calls,
                          st.shadow_draws, st.lib_draws, st.pbr_draws, st.fx_draws, st.other_draws, st.blend_draws + st.fx_draws + st.other_draws,
                          st.culled_draws, st.render_passes, st.triangles, base.med, base.p10, base.p90, again.med, base.wall);
            totals += row;
            std::cout << row << std::flush;
        }
        std::string per_work = per_part;   // the same header: each part's draws / triangles
        for (size_t i = 0; i < cells.size(); ++i) {
            per_part += std::string("| ") + parts[i].name + " | ";
            for (const auto& c : cells[i]) per_part += c + " | ";
            per_part += "\n";
            if (parts[i].hide == 0 || parts[i].hide == 0xFFFFFFFFu) continue;
            per_work += std::string("| ") + parts[i].name + " | ";
            for (const auto& c : work[i]) per_work += c + " | ";
            per_work += "\n";
        }
        if (counting) {
            std::string tab = "| Part | ";
            for (const auto& sc : screens) if (bench_only.empty() || std::string(sc.file).find(bench_only) != std::string::npos) tab += std::string(sc.name) + " | ";
            tab += "\n|---|";
            for (const auto& c : cells[0]) { (void)c; tab += "---:|"; }
            tab += "\n";
            for (size_t i = 0; i < cells.size(); ++i) {
                if (parts[i].hide == 0 || parts[i].hide == 0xFFFFFFFFu) continue;
                tab += std::string("| ") + parts[i].name + " | ";
                for (const auto& c : cells[i]) tab += c + " | ";
                tab += "\n";
            }
            std::string head = "| ";
            for (const auto& sc : screens) if (bench_only.empty() || std::string(sc.file).find(bench_only) != std::string::npos) head += std::string(sc.name) + " | ";
            head += "\n|---|";
            for (const auto& c : cells[0]) { (void)c; head += "---:|"; }
            head += "\n";
            std::string stab = "| Shader " + head;
            for (size_t k = 0; k < kShaderCount; ++k) {
                if (!shader_used[k]) continue;
                stab += std::string("| ") + kShaderNames[k] + " | ";
                for (const auto& c : shader_cells[k]) stab += c + " | ";
                stab += "\n";
            }
            std::ofstream o(overdraw_out);
            o << "Fill counter: " << kW << " x " << kH << ", the left eye. Fragments a GPU that tests depth before it shades would shade, in the engine's "
                 "draw order with each pipeline's own depth test, depth write and culling; a blended fragment counts wherever it passes the depth "
                 "test. Each is weighed by its shader's static cost (" << bench_costs << "). The floor is the same frame with the opaque draws laid "
                 "down for depth first: what a depth pre-pass or a perfect order would leave.\n\n"
                 "| Screen | Fragments a pixel (mean) | p90 | max | Floor (mean) | of them blended | Modelled instructions a pixel | Floor | of them blended | Texture samples a pixel | Transcendental a pixel |\n"
                 "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n" << totals.substr(totals.find("|---:|\n") + 7)
              << "\nA part: fragments a pixel (floor, blended) / modelled instructions a pixel, share of the screen's (floor, blended):\n\n" << tab
              << "\nA shader: fragments a pixel / modelled instructions a pixel, share of the screen's:" "\n\n" << stab << draws_out;
            tab += "\n" + stab;
            std::cout << tab;
            vkDeviceWaitIdle(vk_ctx.device());
            vk_ctx.destroy_image(target);
            game.shutdown(); audio.shutdown(); renderer.shutdown(); mesh_mgr.shutdown(); tex_mgr.shutdown(); vk_ctx.shutdown(); xr_session.shutdown();
            return 0;
        }
        std::ofstream out(bench_out);
        out << "Headset-resolution benchmark: " << kW << " x " << kH << " an eye, 2 eyes (multiview), 2x MSAA, " << bench_frames
            << " frames a figure. GPU time is this machine's.\n\n" << totals;
        if (bench_parts) out << "\nGPU ms saved by leaving a part out (and its share of the screen's frame):\n\n" << per_part
                             << "\nDraws / triangles in each part:\n\n" << per_work;
        std::cout << per_part;
        vkDeviceWaitIdle(vk_ctx.device());
        vk_ctx.destroy_image(target);
    }

    if (!run_handsim && capture_dir.empty() && perf_out.empty() && bench_out.empty()) {
        uint32_t frame = 0;
        int shot_idx = 0;
        warlok::xr::XrFrameInput fi{};
        if (!playbot_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(playbot_dir, ec);
            std::filesystem::create_directories(playbot_dir, ec);
            // The headset's seat (xr/seat.h: the eye 46 cm from the board's centre at 125 cm), not the desk preview's, so the
            // reach checks match a player's.
            xr_session.set_camera_pose({ 0.0f, 1.25f, 0.46f }, 0.0f, -45.0f);
            if (!playbot_cmd.empty()) game.exec_command(playbot_cmd);
            else game.start_play_bot(42, playbot_eye_ray, playbot_controller);
        }
        // The frame against the wall clock, as android_main.cpp's XR STALL and XR wall lines: here a frame over 25 ms (the
        // window runs at 60 Hz, 16.7 ms) is a stall, logged with the screen it happened on and where the time went
        // (wait = begin_frame and its events, game = the tick and its draws, submit = recording, the queue and the present).
        // A frame that wrote a still is left out, and so is the frame after it: the PNG's readback and write are the bot's,
        // not the game's, and the next frame's present waits them out.
        using wall_clock = std::chrono::steady_clock;
        auto ms_between = [](wall_clock::time_point a, wall_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        struct WallStats {
            wall_clock::time_point window_start = wall_clock::now();
            int rendered = 0, stalls = 0;
            double wait_sum = 0, game_sum = 0, submit_sum = 0;
            float wait_max = 0, game_max = 0, submit_max = 0, frame_max = 0;
        };
        WallStats ws;
        auto last_end = wall_clock::now();
        const auto run_start = last_end;
        int total_frames = 0, total_stalls = 0, total_stills = 0, total_after_still = 0;
        bool after_still = false;
        float longest_ms = 0.0f, stall_ms_sum = 0.0f;
        std::string longest_on = "-";
        for (;;) {
            const auto t0 = wall_clock::now();
            if (!xr_session.begin_frame(fi) || fi.quit_requested) break;
            const auto t1 = wall_clock::now();
            if (fi.should_render) {
                const std::string screen_before = game.screen_name();
                game.tick_and_render(fi);
                const auto t2 = wall_clock::now();
                std::string shot;
                if (fi.key_screenshot) {
                    shot = save_dir + "/shot_" + std::to_string(++shot_idx) + ".png";
                }
                if (!playbot_dir.empty()) {
                    const std::string bot_shot = game.play_bot_take_shot_name();
                    if (!bot_shot.empty()) shot = playbot_dir + "/" + bot_shot;
                }
                xr_session.submit_and_end_frame(renderer, shot);
                const auto t3 = wall_clock::now();
                const float wait_ms = ms_between(t0, t1), game_ms = ms_between(t1, t2), submit_ms = ms_between(t2, t3);
                const float frame_ms = ms_between(last_end, t3);
                ++total_frames;
                if (!shot.empty()) {
                    ++total_stills;
                    after_still = true;
                } else if (after_still) {
                    after_still = false;
                    if (frame_ms > 25.0f) ++total_after_still;
                } else {
                    ++ws.rendered;
                    ws.wait_sum += wait_ms; ws.game_sum += game_ms; ws.submit_sum += submit_ms;
                    ws.wait_max = std::max(ws.wait_max, wait_ms); ws.game_max = std::max(ws.game_max, game_ms);
                    ws.submit_max = std::max(ws.submit_max, submit_ms); ws.frame_max = std::max(ws.frame_max, frame_ms);
                    if (frame_ms > 25.0f && total_frames > 1) {
                        ++ws.stalls;
                        ++total_stalls;
                        stall_ms_sum += frame_ms;
                        const std::string screen_now = game.screen_name();
                        const std::string on = screen_before == screen_now ? screen_now : screen_before + " -> " + screen_now;
                        if (frame_ms > longest_ms) { longest_ms = frame_ms; longest_on = on; }
                        WARLOK_LOG_WARN("DESKTOP STALL %.0f ms on %s: wait %.0f, game %.0f, submit %.0f ms", frame_ms, on.c_str(), wait_ms, game_ms, submit_ms);
                    }
                }
                last_end = t3;
                // A hidden window's present doesn't always wait for the display (it stops waiting when several instances
                // share the GPU), and the loop then spins at thousands of frames a second. Never under 4 ms a frame; a
                // shown window at 120 Hz is already over that.
                if (ms_between(t0, t3) < 4.0f) {
                    std::this_thread::sleep_for(std::chrono::duration<float, std::milli>(4.0f - ms_between(t0, t3)));
                }
                const float window_ms = ms_between(ws.window_start, t3);
                if (window_ms >= 5000.0f) {
                    const int n = std::max(1, ws.rendered);
                    WARLOK_LOG_INFO("DESKTOP wall %.1f s on %s: %d frames (%.1f fps real); mean/max ms: wait %.1f/%.0f, game %.1f/%.0f, submit %.1f/%.0f; longest frame %.0f ms, %d stalls over 25 ms",
                                    window_ms / 1000.0f, game.screen_name(), ws.rendered, ws.rendered * 1000.0f / window_ms,
                                    ws.wait_sum / n, ws.wait_max, ws.game_sum / n, ws.game_max, ws.submit_sum / n, ws.submit_max, ws.frame_max, ws.stalls);
                    ws = WallStats{};
                }
            } else {
                last_end = wall_clock::now();
            }
            ++frame;
            if (max_frames > 0 && frame >= max_frames) break;
            if (!playbot_dir.empty() && game.play_bot_finished()) {
                std::cout << game.play_bot_report() << "\n";
                exit_code = game.play_bot_passed() ? 0 : 1;
                break;
            }
        }
        WARLOK_LOG_INFO("DESKTOP STALLS total: %d frames over 25 ms (%.0f ms in them) in %.0f s and %d frames, longest %.0f ms on %s; left out: %d frames that wrote a still, and %d over 25 ms right after one",
                        total_stalls, stall_ms_sum, ms_between(run_start, wall_clock::now()) / 1000.0f, total_frames, longest_ms, longest_on.c_str(), total_stills, total_after_still);
    }

    game.shutdown();
    audio.shutdown();
    renderer.shutdown();
    mesh_mgr.shutdown();
    tex_mgr.shutdown();
    vk_ctx.shutdown();
    xr_session.shutdown();
    return exit_code;
}
