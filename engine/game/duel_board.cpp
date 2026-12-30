// The duel board as Unreal builds it (2026-12-04): ChessBoard.cpp's tiles, surround and turntable in Unreal space
// (game/ue_space.h), drawn with Unreal's materials and the instances its code makes at runtime.

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/log.h"
#include "render/asset_io.h"
#include "Misc/PackageName.h"
#include "WarlokArtMap.h"
#include "WarlokMonsterDecks.h"
#include "WarlokPlays.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

// The headset's look (Config/DefaultDeviceProfiles.ini Android: warlok.Look 1, warlok.LookIvory 0.5) and the board's
// own console defaults (ChessBoard.cpp:82-116): warlok.TileRough 0.42, warlok.LookGoldRough 0.7, LookNormalTex 1.
constexpr float kLookIvory = 0.5f;
constexpr float kTileRough = 0.42f;
constexpr float kLookGoldRough = 0.7f;

bool ends_with(const std::string& s, const char* tail) {
    const size_t n = std::char_traits<char>::length(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

constexpr float kTileSpacing = 116.0f;   // ChessBoard.cpp:39 TileSpacing (uu)
constexpr float kTileTopZ = 12.5f;       // ChessBoard.cpp:40 TileTopZ
constexpr float kSetFloorZ = -1051.5f;   // the set's floor: table metres (0, 0, 0)
constexpr float kSetScale = 14.0f;       // AWarlokXRTable::SetScale: uu a "table cm"

// Board terrain mesh per core kind (WarlokDuelGameMode.cpp:424-440, ChessBoard.cpp:1412-1468): the core's order
// Normal, Mountain, Sea, Wasteland, Volcano, Wall (Labyrinth), Forest, Meadow, Dark, Toon, Crush.
const char* kTileBase[WarlokCore::NumTerrainKinds] = {
    "SM_Tile_Normal", "SM_Tile_Mountain", "SM_Tile_Sea", "SM_Tile_Wasteland", "SM_Tile_Volcano", "SM_Tile_Labyrinth",
    "SM_Tile_Forest", "SM_Tile_Meadow", "SM_Tile_Dark", "SM_Tile_Toon", "SM_Tile_Crush" };

// HomeBoostColor (ChessBoard.cpp:797-808): Wind, Water, Earth, Fire.
const glm::vec3 kHomeBoost[4] = { { 0.24f, 0.96f, 1.0f }, { 0.18f, 0.68f, 1.0f }, { 1.0f, 0.80f, 0.16f }, { 1.0f, 0.42f, 0.08f } };

int home_kind(WarlokCore::EElement e) {
    switch (e) {
        case WarlokCore::EElement::Wind: return 3;
        case WarlokCore::EElement::Water: return 4;
        case WarlokCore::EElement::Earth: return 5;
        case WarlokCore::EElement::Fire: return 6;
        default: return 0;
    }
}

} // namespace

// ChessBoard.cpp ApplyTileLook (2080-2158) under look 1: every tile's Top slot gets one shared instance per
// (material, checker colour); MI_Tile_Normal_Top becomes the world-mapped ivory / nebula squares (LookNormalTex 1),
// other tops keep their material with Tint dark (0.05, 0.045, 0.05) or light (1, 0.97, 0.92), which the marble kit
// reads as black or ivory; the gold trim gets RoughScale = warlok.LookGoldRough.
void WarlokXrGame::build_board_materials() {
    tile_overrides_.clear();
    const int ivory = mat_lib_.find("/Game/WarlokChess/Terrain/Tiles3D/MI_Tile_NormalTop_Ivory.MI_Tile_NormalTop_Ivory");
    const int nebula = mat_lib_.find("/Game/WarlokChess/Terrain/Tiles3D/MI_Tile_NormalTop_Nebula.MI_Tile_NormalTop_Nebula");
    const float k_top = std::clamp(kLookIvory + 0.15f, 0.2f, 1.5f);
    const float k_marble = std::clamp(kLookIvory, 0.2f, 1.5f);
    const int top_light = mat_lib_.add_variant(ivory, "board_top0", {},
                                               { { "Tint", glm::vec4(k_top * 0.90f, k_top * 0.95f, k_top * 0.76f, 1.0f) } });
    const int top_dark = nebula; // Tint (1, 1, 1): the asset's own values

    int gold = -1;
    int made = 0;
    for (const std::string& mesh : mat_lib_.mesh_paths()) {
        if (mesh.rfind("meshes/WarlokChess/Terrain/Tiles3D/SM_Tile_", 0) != 0) continue;
        const std::vector<int>* slots = mat_lib_.mesh_slots(mesh);
        const std::vector<std::string>* names = mat_lib_.mesh_slot_names(mesh);
        if (!slots || !names || names->size() != slots->size()) continue;
        std::array<std::vector<int>, 2> ov;
        ov[0].assign(slots->size(), -1);
        ov[1].assign(slots->size(), -1);
        for (size_t i = 0; i < slots->size(); ++i) {
            const int src = (*slots)[i];
            const render::MaterialDef* def = mat_lib_.get(src);
            if (!def) continue;
            const std::string& slot = (*names)[i];
            if (slot.rfind("Top", 0) == 0) {
                const bool normal_top = ends_with(def->path, "/MI_Tile_Normal_Top.MI_Tile_Normal_Top");
                if (normal_top && top_light >= 0 && top_dark >= 0) {
                    ov[0][i] = top_light;
                    ov[1][i] = top_dark;
                    continue;
                }
                for (int dark = 0; dark < 2; ++dark) {
                    std::unordered_map<std::string, float> sc;
                    std::unordered_map<std::string, glm::vec4> vc;
                    vc["Tint"] = dark ? glm::vec4(0.05f, 0.045f, 0.05f, 1.0f) : glm::vec4(1.0f, 0.97f, 0.92f, 1.0f);
                    if (normal_top) {
                        sc["Roughness"] = kTileRough;
                        vc["IvoryBase"] = glm::vec4(0.78f * k_marble, 0.71f * k_marble, 0.58f * k_marble, 1.0f);
                        vc["IvoryVein"] = glm::vec4(0.30f * k_marble, 0.25f * k_marble, 0.19f * k_marble, 1.0f);
                        vc["IvoryFine"] = glm::vec4(0.55f * k_marble, 0.49f * k_marble, 0.40f * k_marble, 1.0f);
                    }
                    ov[dark][i] = mat_lib_.add_variant(src, def->path + (dark ? "|dark" : "|light"), sc, vc);
                    ++made;
                }
            } else if (slot.rfind("Trim", 0) == 0 && ends_with(def->path, "/MI_Tile_Gold.MI_Tile_Gold")) {
                if (gold < 0) gold = mat_lib_.add_variant(src, "board_gold", { { "RoughScale", kLookGoldRough } }, {});
                ov[0][i] = ov[1][i] = gold;
            }
        }
        tile_overrides_[mesh] = std::move(ov);
    }
    WARLOK_LOG_INFO("Board looks: %zu tile meshes, %d top instances, ivory %d nebula %d gold %d", tile_overrides_.size(), made,
                    top_light, top_dark, gold);

    // Highlight markers (ChessBoard.cpp:1043-1063): a MID of MI_FX_Highlight_Target for attack, rival terrain and the
    // rival's turn, else MI_FX_Highlight_Move, with Color and InnerAmount (0.72 fuse, 0.65 home, 0.5). Glow and
    // Opacity are driven per frame (ApplyLitFade, the 4 Hz shimmer), so the variants hold 1 and each draw passes
    // Glow x Opacity in its alpha.
    const std::string fx = "/Game/WarlokChess/FX/";
    const int move = mat_lib_.find(fx + "MI_FX_Highlight_Move.MI_FX_Highlight_Move");
    const int target = mat_lib_.find(fx + "MI_FX_Highlight_Target.MI_FX_Highlight_Target");
    const glm::vec3 marker_col[10] = { { 0.05f, 1.0f, 0.22f }, { 1.0f, 0.05f, 0.05f }, { 1.0f, 0.48f, 0.02f },
                                       kHomeBoost[0], kHomeBoost[1], kHomeBoost[2], kHomeBoost[3],
                                       { 0.95f, 0.22f, 0.34f }, { 0.14f, 0.98f, 0.86f }, { 1.0f, 0.16f, 0.34f } };
    for (int k = 0; k < 10; ++k) {
        const bool tgt = (k == 1 || k == 7 || k == 9);
        const float inner = (k == 8) ? 0.72f : (k >= 3 && k <= 6) ? 0.65f : 0.5f;
        board_fx_.marker[k] = mat_lib_.add_variant(tgt ? target : move, "board_marker" + std::to_string(k),
                                                   { { "Glow", 1.0f }, { "Opacity", 1.0f }, { "InnerAmount", inner } },
                                                   { { "Color", glm::vec4(marker_col[k], 1.0f) } });
    }
    board_fx_.cursor = mat_lib_.add_variant(mat_lib_.find(fx + "MI_FX_Highlight_Select.MI_FX_Highlight_Select"), "board_cursor",
                                            { { "Opacity", 1.0f } }, {});
    // Team rings under rigged monsters (ChessPiece.cpp:588-620): Empower with the team colour, StarColor C x 0.7 + 0.3,
    // no pulse; the MI's Glow 1.5 stays.
    const int empower = mat_lib_.find(fx + "MI_FX_Highlight_Empower.MI_FX_Highlight_Empower");
    const glm::vec3 team_col[2] = { { 0.15f, 0.95f, 0.80f }, { 1.0f, 0.16f, 0.12f } };
    for (int t = 0; t < 2; ++t) {
        board_fx_.team[t] = mat_lib_.add_variant(empower, "board_team" + std::to_string(t), { { "PulseAmount", 0.0f } },
                                                 { { "Color", glm::vec4(team_col[t], 1.0f) },
                                                   { "StarColor", glm::vec4(team_col[t] * 0.7f + 0.3f, 1.0f) } });
    }
    // Empower rings (ChessPiece.cpp:1646-1686): Empower in WarlokTheme::ElementColor (sRGB, WarlokTheme.h:107-119),
    // Glow 3: Wind #9AD98D, Water #5FB4E6, Earth #C9A86A, Fire #FF6B35.
    auto srgb = [](unsigned hex) {
        auto lin = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        return glm::vec4(lin(((hex >> 16) & 255) / 255.0f), lin(((hex >> 8) & 255) / 255.0f), lin((hex & 255) / 255.0f), 1.0f);
    };
    const unsigned elem_hex[5] = { 0, 0x9AD98D, 0x5FB4E6, 0xC9A86A, 0xFF6B35 };
    for (int e = 1; e < 5; ++e) {
        empower_mat_[e] = mat_lib_.add_variant(empower, "board_empower" + std::to_string(e), { { "Glow", 3.0f } },
                                               { { "Color", srgb(elem_hex[e]) } });
    }
    // Frames: opaque unlit two-sided M_WarlokGlow MIDs (ChessBoard.cpp:925-936, 2161-2256); Glow per draw.
    const glm::vec3 frame_col[13] = { { 0.08f, 1.0f, 0.28f }, { 1.0f, 0.07f, 0.06f }, { 1.0f, 0.48f, 0.02f },
                                      kHomeBoost[0], kHomeBoost[1], kHomeBoost[2], kHomeBoost[3],
                                      { 0.95f, 0.22f, 0.34f }, { 0.14f, 0.98f, 0.86f }, { 1.0f, 0.16f, 0.34f },
                                      { 0.04f, 0.36f, 1.0f }, { 1.0f, 0.04f, 0.04f }, { 1.0f, 0.62f, 0.12f } };
    {
        // A carried card's target ring (MI_XRRealm_Glow) and ghost card (M_WarlokGlow) colours (WarlokXRCardHand.cpp:784-845).
        const int realm = mat_lib_.find("/Game/WarlokChessXR/Environment/Realm/MI_XRRealm_Glow.MI_XRRealm_Glow");
        const glm::vec3 ring_col[3] = { { 1.0f, 0.78f, 0.36f }, { 0.3f, 1.0f, 0.85f }, { 1.0f, 0.45f, 0.1f } };
        for (int k = 0; k < 3; ++k) {
            carry_ring_mat_[k] = mat_lib_.add_variant(realm, "carry_ring" + std::to_string(k), { { "Intensity", 1.0f } },
                                                      { { "Color", glm::vec4(ring_col[k], 1.0f) } });
        }
        const glm::vec3 ghost_col[4] = { { 1.0f, 0.80f, 0.32f }, { 0.55f, 0.68f, 1.0f }, { 0.25f, 1.0f, 0.82f }, { 1.0f, 0.48f, 0.08f } };
        for (int k = 0; k < 4; ++k) {
            render::MaterialDef g;
            g.path = "runtime:carry_ghost" + std::to_string(k);
            g.family_name = "M_WarlokGlow";
            g.unlit = true;
            g.two_sided = true;
            g.vectors["Color"] = glm::vec4(ghost_col[k], 1.0f);
            g.scalars["Glow"] = 1.0f;
            ghost_mat_[k] = mat_lib_.add_runtime_material(std::move(g));
        }
        // The teacher's gold (WarlokXRTeacher.cpp:33, 114-119): its carried card and disc, its path dots and its halo.
        render::MaterialDef tg;
        tg.path = "runtime:teacher_gold";
        tg.family_name = "M_WarlokGlow";
        tg.unlit = true;
        tg.two_sided = true;
        tg.vectors["Color"] = glm::vec4(1.0f, 0.66f, 0.16f, 1.0f);
        tg.scalars["Glow"] = 1.0f;
        teacher_gold_mat_ = mat_lib_.add_runtime_material(std::move(tg));
    }
    {
        // A 3D card's core (WarlokXRCardHand.cpp:93-101): unlit two-sided M_WarlokGlow, Color (0.42, 0.36, 0.27).
        render::MaterialDef g;
        g.path = "runtime:card_core";
        g.family_name = "M_WarlokGlow";
        g.unlit = true;
        g.two_sided = true;
        g.vectors["Color"] = glm::vec4(0.42f, 0.36f, 0.27f, 1.0f);
        g.scalars["Glow"] = 1.0f;
        card_core_mat_ = mat_lib_.add_runtime_material(std::move(g));
    }
    for (int k = 0; k < 13; ++k) {
        render::MaterialDef g;
        g.path = "runtime:board_frame" + std::to_string(k);
        g.family_name = "M_WarlokGlow";
        g.unlit = true;
        g.two_sided = true;
        g.vectors["Color"] = glm::vec4(frame_col[k], 1.0f);
        g.scalars["Glow"] = 1.0f;
        board_fx_.frame[k] = mat_lib_.add_runtime_material(std::move(g));
    }
}

const std::vector<int>* WarlokXrGame::single_mat(int mat) {
    auto it = single_mat_.find(mat);
    if (it == single_mat_.end()) it = single_mat_.emplace(mat, std::vector<int>{ mat }).first;
    return &it->second;
}

glm::mat4 WarlokXrGame::set_place() const {
    return glm::translate(glm::mat4(1.0f), table_origin() - glm::vec3(0.0f, ue::kBoardTopY, 0.0f)) *
           glm::rotate(glm::mat4(1.0f), glm::radians(settings_.table_yaw_deg), glm::vec3(0, 1, 0));
}

// The board actor spawns at the identity; only the turntable turns it, about its centre (WarlokXRDuelControls.cpp
// 931-933). The engine's turntable_angle_ keeps its old sense: Unreal yaw = its degrees.
glm::mat4 WarlokXrGame::board_ue() const {
    return ue::rotator(0.0f, glm::degrees(turntable_angle_), 0.0f);
}

glm::mat4 WarlokXrGame::board_to_world() const {
    return set_place() * ue::to_engine() * board_ue();
}

// ChessBoard.cpp:1446-1466: Pick = (X + 2Y) mod 3 chooses _A / _B / _C, falling to the next that exists, then the base.
render::MeshId WarlokXrGame::board_tile_mesh(int x, int y, std::string* path) const {
    return board_tile_mesh_in(duel_, x, y, path);
}

// The same pick for any duel state (the asset loader asks for a table's slabs from a preview of its deal).
render::MeshId WarlokXrGame::board_tile_mesh_in(const WarlokCore::FState& s, int x, int y, std::string* path) const {
    const int kind = std::clamp(static_cast<int>(WarlokCore::TerrainAt(s, x, y)), 0, WarlokCore::NumTerrainKinds - 1);
    const int pick = ((x + 2 * y) % 3 + 3) % 3;
    for (int i = 0; i < 3; ++i) {
        const int v = (pick + i) % 3;
        if (board_.tile[kind][v] != render::kInvalidMesh) {
            if (path) *path = board_.tile_path[kind][v];
            return board_.tile[kind][v];
        }
    }
    if (path) *path = board_.tile_path[kind][3];
    return board_.tile[kind][3];
}

void WarlokXrGame::load_board() {
    // Unreal's content checks (WarlokArt's MonsterContentPresent) ask for /Game packages: answer from the cooked assets,
    // so they hold on a device with no Content folder.
    GWarlokPackageExistsHook = [](const FString& pkg) {
        std::string s = pkg.ToUtf8();
        if (s.rfind("/Game/", 0) != 0) return false;
        s = s.substr(6);
        if (const size_t dot = s.find('.'); dot != std::string::npos) s = s.substr(0, dot);
        return io::asset_exists("meshes/" + s + ".glb") || io::asset_exists("textures/" + s + ".png");
    };
    card_back_w1_ = tex_mgr_->load("ui_art/DS/card_w1_back.png", true); // WarlokDS::CardBack()
    const std::string dir = "meshes/WarlokChess/Terrain/Tiles3D/";
    static const char* kSuffix[4] = { "_A", "_B", "_C", "" };
    int n = 0;
    for (int k = 0; k < WarlokCore::NumTerrainKinds; ++k) {
        for (int v = 0; v < 4; ++v) {
            const std::string path = dir + kTileBase[k] + kSuffix[v] + ".glb";
            board_.tile[k][v] = render::kInvalidMesh;
            if (k == 0 && v < 3) continue;                 // SM_Tile_Normal has no variants
            if (!io::asset_exists(path)) continue;
            board_.tile[k][v] = mesh_mgr_->load_glb(path);
            board_.tile_path[k][v] = path;
            if (board_.tile[k][v] != render::kInvalidMesh) ++n;
        }
    }
    board_.surround = mesh_mgr_->load_glb("meshes/WarlokChess/Terrain/Props/SM_Board_Surround_7x7.glb");
    board_.select_ring = mesh_mgr_->load_glb("meshes/WarlokChess/Terrain/Props/SM_Board_HL_Select.glb");
    board_.wheel_base = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRWheelBase.glb");
    board_.wheel_head = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRWheelHead.glb");
    props_.card_rest = mesh_mgr_->load_glb("meshes/WarlokChessXR/Environment/SM_XRCardRest.glb");
    const std::string env = "meshes/WarlokChessXR/Environment/";
    props_.hourglass = mesh_mgr_->load_glb(env + "SM_XRHourglass.glb");
    props_.hg_plate = mesh_mgr_->load_glb("meshes/WarlokChess/Props/SM_PR_HgPlate.glb");
    props_.hg_post = mesh_mgr_->load_glb("meshes/WarlokChess/Props/SM_PR_HgPost.glb");
    props_.rack = mesh_mgr_->load_glb(env + "Chips/SM_LPRack.glb");
    static const char* kChip[4] = { "SM_LPChip25", "SM_LPChip10", "SM_LPChip5", "SM_LPChip1" };
    for (int d = 0; d < 4; ++d) props_.chip[d] = mesh_mgr_->load_glb(env + "Chips/" + kChip[d] + ".glb");
    props_.menu_base = mesh_mgr_->load_glb("meshes/WarlokChess/Props/SM_PR_MenuBase.glb");
    props_.drawer = mesh_mgr_->load_glb(env + "SM_XRFusionDrawer.glb");
    props_.ring = mesh_mgr_->load_glb(env + "Realm/SM_XRRealmRing.glb");
    props_.gold_mat = mat_lib_.find("/Game/WarlokChess/Terrain/Tiles3D/MI_Tile_Gold.MI_Tile_Gold");
    // The labels (WarlokXRDuelControls.cpp:355-414, 390-396; WarlokXRTable.cpp:856-858): width (real cm), font px, draw size.
    init_sign(sign_dial_, 15.0f, 58, 600, 250);
    init_sign(sign_turn_, 32.0f, 44, 1100, 220, 1.0f);
    init_sign(sign_chip_num_[0], 10.0f, 100, 420, 170);
    init_sign(sign_chip_num_[1], 26.0f, 100, 420, 170);
    init_sign(sign_chip_sub_[0], 20.0f, 64, 960, 130);
    init_sign(sign_chip_sub_[1], 48.0f, 64, 960, 130);
    init_sign(sign_menu_, 11.0f, 58, 360, 130);
    init_sign(sign_toast_, 56.0f, 40, 1000, 150);
    init_sign(sign_tip_, 28.0f, 34, 1100, 300);
    init_sign(sign_tag_, 40.0f, 40, 1000, 340);
    init_sign(sign_words_, 46.0f, 44, 1200, 420, 0.92f);   // the teacher's words plate (TE:26)
    init_sign(sign_display_, 84.0f, 210, 1800, 440);        // YOU WIN (DC:1198-1277)
    init_sign(sign_face_, 60.0f, 40, 1300, 270);            // the face-off / reveal plate (DC:409)
    init_sign(sign_battle_, 40.0f, 44, 1300, 160);          // the battle line under the cards (DC:1085-1168)
    init_sign(sign_arrive_, 30.0f, 52, 1000, 230);          // the arrival plate (DC:411)
    init_sign(sign_reveal_, 60.0f, 40, 1300, 270);          // the reveal plate (spells, fusions)
    init_sign(sign_spell_, 34.0f, 36, 1100, 170);           // the cast spell card's line (DC:1010-1083)
    init_sign(sign_target_, 36.0f, 40, 1000, 270);          // the target label over a snapped square (CH:756-760)
    init_sign(sign_hint_, 32.0f, 44, 1160, 180);            // the hint line over a held card (CH:765-769)
    init_sign(sign_marker_, 34.0f, 44, 1000, 200);          // the move marker's label (PC:2815-2980)
    init_sign(sign_tray_, 32.0f, 40, 1000, 210);            // the drawer's label (CH:761-764: 32 cm, 1000 x 210)
    for (auto& s : sign_bed_) init_sign(s, 3.0f * 14.0f / 20.3f, 64, 120, 120);   // a bed's number tag (CH:207, 858-864: 3 table cm, 120 x 120, 64 px)
    WARLOK_LOG_INFO("Board: %d tile meshes, surround %s, turntable %s", n,
                    board_.surround != render::kInvalidMesh ? "loaded" : "missing",
                    board_.wheel_head != render::kInvalidMesh ? "loaded" : "missing");
}

// The board as ChessBoard.cpp builds it in XR: the turntable (A.7), the 7x7 surround (A.4), one slab per square with
// ApplyTileLook's instances (A.2, A.3), and the highlights (A.5). Board parts cast no shadows; they receive the sun's.
void WarlokXrGame::render_board() {
    const glm::mat4 place = set_place();
    const glm::mat4 bue = board_ue();
    const float t = world_sec_;   // the duel world's clock: still while paused
    const float dt = board_last_t_ < 0.0f ? 0.0f : std::clamp(t - board_last_t_, 0.0f, 0.1f);
    board_last_t_ = t;
    auto submit = [&](render::MeshId mesh, const glm::mat4& ue_world, const std::vector<int>* ov = nullptr) {
        if (mesh == render::kInvalidMesh) return;
        render::DrawItem d;
        d.mesh = mesh;
        d.model = ue::model(place, ue_world);
        d.use_mesh_materials = true;
        d.material_overrides = ov;
        renderer_->submit_mesh(d);
    };
    // The turntable: the base stays, the head turns with the board (both at the plinth top, scale 14).
    const glm::vec3 wheel_at(0.0f, 0.0f, kSetFloorZ + 0.70f * 100.0f * kSetScale);
    submit(board_.wheel_base, ue::trs(wheel_at, glm::mat4(1.0f), glm::vec3(kSetScale)));
    submit(board_.wheel_head, bue * ue::trs(wheel_at, glm::mat4(1.0f), glm::vec3(kSetScale)));
    submit(board_.surround, bue * ue::trs({ 0.0f, 0.0f, kTileTopZ }));

    // The slabs.
    for (int y = 0; y < 7; ++y) {
        for (int x = 0; x < 7; ++x) {
            std::string path;
            const render::MeshId m = board_tile_mesh(x, y, &path);
            const bool dark = ((x + y) % 2) == 0;
            auto ov = tile_overrides_.find(path);
            submit(m, bue * ue::trs({ (x - 3) * kTileSpacing, (y - 3) * kTileSpacing, kTileTopZ }),
                   ov != tile_overrides_.end() ? &ov->second[dark ? 1 : 0] : nullptr);
        }
    }

    // --- Highlights (ChessBoard.cpp ShowMoveHighlights and friends) -----------------------------------------------
    int want[49];
    std::fill(std::begin(want), std::end(want), -1);
    auto set_kind = [&](int x, int y, int k) { if (x >= 0 && x < 7 && y >= 0 && y < 7) want[y * 7 + x] = k; };
    // The kind of a square for a mover of element `e` (ChessBoard.cpp:1012-1024): an enemy there is an attack, its home
    // terrain a boost, the opposed element's home a loss; on the rival's turn every square reads the rival's.
    auto kind_for = [&](int x, int y, WarlokCore::EElement e, bool attack) {
        if (duel_.Current != 0) return 9;
        if (attack) return 1;
        WarlokCore::FPiece probe;
        probe.Element = e;
        const int mod = WarlokCore::TerrainMod(probe, WarlokCore::TerrainAt(duel_, x, y));
        if (mod > 0) return home_kind(e);
        if (mod < 0) return 7;
        return 0;
    };
    int cursor_sq = -1;
    int select_sq = -1;
    const int active_card_idx = (dragging_card_idx_ >= 0) ? dragging_card_idx_ : selected_hand_idx_;
    const WarlokCore::FRailStep rstep = duel_.Current == 0 ? rail_step() : WarlokCore::FRailStep{};
    if (rstep.IsLesson()) {
        // On rails the lesson's own square is the only one lit (TE:362-407). With a card or the stack in your hand it lights
        // once it takes what you hold: the card turned the way the lesson wants, the whole stack and not one card of it
        // (the held cards' plays after RailFilterPlays, CH:1991, 2084-2128).
        if (rstep.From.X >= 0 && rstep.From.Y >= 0) select_sq = rstep.From.Y * 7 + rstep.From.X;
        const bool holding_card = dragging_card_idx_ >= 0 || dragging_bundle_;
        bool takes = !holding_card;
        if (holding_card && rstep.To.X >= 0) {
            const int k = carry_target_kind(rstep.To.X, rstep.To.Y);
            takes = k >= 0 && k != 3;
        }
        if (takes && rstep.To.X >= 0 && rstep.To.Y >= 0) {
            // ... in the element's look, as every lit square is (ChessBoard.cpp:1005-1024): the element is the held cards'
            // (CH:2101-2112 StagedMonsterElement), or before a pick the lesson's cards' or the step's monster's (TE:366-389).
            // Its home terrain glows in the element's colour with a +5, the opposed element's in crimson with a -5, an
            // enemy there is an attack, a monster of yours the card fuses into is the fusion's cyan.
            const auto& hand0 = duel_.Players[0].Hand;
            TArray<WarlokCore::FCard> cards;
            WarlokCore::EElement elem = WarlokCore::EElement::None;
            if (holding_card) {
                if (dragging_bundle_) {
                    for (const auto& id : drawer_card_ids_) {
                        for (const auto& c : hand0) if (ui::fstr_to_utf8(c.Id) == id) cards.Add(c);
                    }
                } else if (dragging_card_idx_ < hand0.Num()) {
                    cards.Add(hand0[dragging_card_idx_]);
                }
                elem = WarlokCore::StagedMonsterElement(cards);
            } else if (rstep.IsCardLesson()) {
                for (const int32 ci : rstep.Cards) if (hand0.IsValidIndex(ci)) cards.Add(hand0[ci]);
                elem = WarlokCore::StagedMonsterElement(cards);
            } else if (rstep.IsMoveLesson() && rstep.From.X >= 0) {
                const auto* mp = WarlokCore::PieceAt(duel_, rstep.From.X, rstep.From.Y);
                if (mp && mp->Kind == WarlokCore::EPieceKind::Monster) elem = mp->Element;
            }
            const auto* occ = WarlokCore::PieceAt(duel_, rstep.To.X, rstep.To.Y);
            const bool field_fuse = holding_card && occ && occ->Owner == 0 && carry_target_kind(rstep.To.X, rstep.To.Y) == 2;
            set_kind(rstep.To.X, rstep.To.Y, field_fuse ? 8 : kind_for(rstep.To.X, rstep.To.Y, elem, occ && occ->Owner != 0));
        }
    } else if (duel_.Current == 0 && (dragging_bundle_ || (active_card_idx >= 0 && active_card_idx < duel_.Players[0].Hand.Num()))) {
        // What you hold lights where it can be played, from the rules' own planner (ShowHighlights, CH:2084-2128; held_plan): a
        // card or the fused stack alike (B13), in the held cards' element (StagedMonsterElement); a monster of yours it fuses
        // into in the fusion's cyan; a square where a stack makes no hand in amber (the Lift). A play that goes off wherever it
        // is let go (a lone Q or A, a stack that fails) lights nothing.
        const auto& hand0 = duel_.Players[0].Hand;
        TArray<WarlokCore::FCard> cards;
        if (dragging_bundle_) {
            for (const auto& id : drawer_card_ids_) for (const auto& c : hand0) if (ui::fstr_to_utf8(c.Id) == id) cards.Add(c);
        } else {
            cards.Add(hand0[active_card_idx]);
        }
        const WarlokCore::EElement elem = WarlokCore::StagedMonsterElement(cards);
        const auto& plan = held_plan();
        for (int sq = 0; sq < 49; ++sq) {
            const int v = plan[static_cast<size_t>(sq)];
            if (v < 0) continue;
            const int x = sq % 7, y = sq / 7;
            const auto* occ = WarlokCore::PieceAt(duel_, x, y);
            set_kind(x, y, v == 2 ? 2 : v == 1 ? 8 : kind_for(x, y, elem, occ && occ->Owner != 0));
        }
    } else if (duel_.Current == 0 && coach_on() && !dragging_bundle_ && dragging_piece_id_.empty() && selected_piece_id_.empty() &&
               !battle_.active && !pause_open_ && !duel_.IsOver()) {
        // The coach's step, before anything is picked up (TE:362-407): the squares its card or monster can go to are lit, in
        // that card's or monster's element. A held card or piece lights its own; put down, these come back.
        const auto demo = WarlokCore::CoachDemo(duel_, 0, WarlokCore::CoachStep(WarlokCore::TurnLeft(duel_, 0)));
        if (demo.IsValid() && demo.Lit.Num() > 0) {
            const auto& hand0 = duel_.Players[0].Hand;
            WarlokCore::EElement elem = WarlokCore::EElement::None;
            if (demo.Step == WarlokCore::ECoachStep::PlayCard && hand0.IsValidIndex(demo.HandIndex) && WarlokCore::IsNumber(hand0[demo.HandIndex])) {
                elem = WarlokCore::CardElement(hand0[demo.HandIndex]);
            } else if (demo.Step == WarlokCore::ECoachStep::MoveUnits && demo.From.X >= 0) {
                const auto* mp = WarlokCore::PieceAt(duel_, demo.From.X, demo.From.Y);
                if (mp && mp->Kind == WarlokCore::EPieceKind::Monster) elem = mp->Element;
            }
            for (const FIntPoint& q : demo.Lit) {
                const auto* occ = WarlokCore::PieceAt(duel_, q.X, q.Y);
                set_kind(q.X, q.Y, kind_for(q.X, q.Y, elem, occ && occ->Owner != 0));
            }
        }
    }
    const std::string active_pid = !dragging_piece_id_.empty() ? dragging_piece_id_ : selected_piece_id_;
    if (duel_.Current == 0 && !active_pid.empty()) {
        if (const auto* sp = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(active_pid))) {
            select_sq = sp->Y * 7 + sp->X;
            auto moves = legal_moves_for(*sp);   // on rails the step's square alone (GM:2141-2157)
            for (int32 i = 0; i < moves.Num(); ++i) set_kind(moves[i].X, moves[i].Y, kind_for(moves[i].X, moves[i].Y, sp->Element, moves[i].bAttack));
        }
    }
    // The rival's move about to be made (step_ai_turn's preview, GM:1898-1914): that piece's square and its legal squares, in
    // the rival's look.
    if (duel_.Current == 1 && !ai_preview_piece_.empty()) {
        if (const auto* rp = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(ai_preview_piece_))) {
            select_sq = rp->Y * 7 + rp->X;
            auto moves = WarlokCore::LegalMoves(duel_, *rp);
            for (int32 i = 0; i < moves.Num(); ++i) set_kind(moves[i].X, moves[i].Y, kind_for(moves[i].X, moves[i].Y, rp->Element, moves[i].bAttack));
        }
    }
    if (hovered_bx_ >= 0 && hovered_by_ >= 0 && hovered_bx_ < 7 && hovered_by_ < 7) cursor_sq = hovered_by_ * 7 + hovered_bx_;

    const bool rm = settings_.reduced_motion;
    auto fade = [&](float v, float target, float in_s, float out_s) {
        if (rm) return target;
        const float rate = target > v ? dt / in_s : dt / out_s;
        return target > v ? std::min(target, v + rate) : std::max(target, v - rate);
    };
    auto quad = [&](int mat, const glm::mat4& ue_world, float alpha, float glow) {
        render::DrawItem d;
        d.mesh = mesh_mgr_->unit_xz_quad();
        d.model = ue::model(place, ue_world);
        d.use_mesh_materials = true;
        d.material_overrides = single_mat(mat);
        d.base_color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
        d.glow_scale = glow;
        renderer_->submit_mesh(d);
    };
    auto centre = [&](int sq, float lift) {
        return glm::vec3(((sq % 7) - 3) * kTileSpacing, ((sq / 7) - 3) * kTileSpacing, kTileTopZ + lift);
    };
    // A frame of four bars between an outer square OuterFrac x 116 and the inner one a bar width in (BuildFrameSection).
    auto frame = [&](int sq, float outer_frac, float bar_frac, float lift, int mat, float glow) {
        const glm::vec3 c = centre(sq, lift);
        const float o = outer_frac * kTileSpacing, w = bar_frac * kTileSpacing;
        const glm::vec3 bars[4][2] = { { { 0.0f, o - w * 0.5f, 0.0f }, { 2.0f * o, w, 1.0f } },
                                       { { 0.0f, -(o - w * 0.5f), 0.0f }, { 2.0f * o, w, 1.0f } },
                                       { { o - w * 0.5f, 0.0f, 0.0f }, { w, 2.0f * o - 2.0f * w, 1.0f } },
                                       { { -(o - w * 0.5f), 0.0f, 0.0f }, { w, 2.0f * o - 2.0f * w, 1.0f } } };
        for (const auto& b : bars) {
            quad(mat, bue * ue::trs(c + b[0], glm::mat4(1.0f), glm::vec3(b[1].x / 100.0f, b[1].y / 100.0f, 1.0f)), 1.0f, glow);
        }
    };

    // Owner outlines under every piece (ChessBoard.cpp:2161-2206): 0.49 / 0.05, lift 4, Glow 1.4.
    for (int32 i = 0; i < duel_.Pieces.Num(); ++i) {
        const auto& p = duel_.Pieces[i];
        if (p.X < 0 || p.X >= 7 || p.Y < 0 || p.Y >= 7) continue;
        frame(p.Y * 7 + p.X, 0.49f, 0.05f, 4.0f, board_fx_.frame[p.Owner == 0 ? 10 : 11], 1.4f);
    }

    // Ready marks under your monsters that can still act on your turn (ChessBoard.cpp:2208-2256): 0.42 / 0.035, lift 5,
    // Glow = ReadyIn x (1.1 + 0.9 Breath), the breath only while the coach asks for a move; in 160 ms, out 120 ms.
    {
        const auto left = WarlokCore::TurnLeft(duel_, 0);
        TArray<FIntPoint> ready = left.Ready;
        bool pulse = coach_on() && WarlokCore::CoachStep(left) == WarlokCore::ECoachStep::MoveUnits;
        // On rails only the step's own monster is marked, pulsing; none on the other steps (GM:2607-2614).
        if (rstep.IsLesson()) {
            const bool move_step = rstep.Lesson == WarlokCore::ERailLesson::Move || rstep.Lesson == WarlokCore::ERailLesson::Battle;
            ready.Reset();
            if (move_step) ready.Add(rstep.From);
            pulse = move_step;
        }
        const bool want = duel_.Current == 0 && ready.Num() > 0 && dragging_card_idx_ < 0;
        ready_a_ = fade(ready_a_, want ? 1.0f : 0.0f, 0.16f, 0.12f);
        if (ready_a_ > 0.001f) {
            const float breath = pulse ? 0.55f + 0.45f * std::sin(3.6f * t) : 0.0f;
            for (const auto& sq : ready) frame(sq.Y * 7 + sq.X, 0.42f, 0.035f, 5.0f, board_fx_.frame[12], ready_a_ * (1.1f + 0.9f * breath));
        }
    }

    // Markers and frames, each square fading in 0.16 s and out 0.12 s (ApplyLitFade); E = 1 - (1 - LitT)^3.
    for (int sq = 0; sq < 49; ++sq) {
        if (want[sq] >= 0) board_lit_kind_[sq] = want[sq];
        board_lit_[sq] = fade(board_lit_[sq], want[sq] >= 0 ? 1.0f : 0.0f, 0.16f, 0.12f);
        if (board_lit_[sq] <= 0.001f) continue;
        const int k = board_lit_kind_[sq];
        const float e = 1.0f - std::pow(1.0f - board_lit_[sq], 3.0f);
        const float opacity = 0.78f + 0.22f * std::sin(4.0f * t);
        quad(board_fx_.marker[k], bue * ue::trs(centre(sq, 4.0f), glm::mat4(1.0f), glm::vec3(0.96f, 0.96f, 1.0f)), 2.4f * e * opacity, 0.0f);
        if (k != 8) {
            const float bar_k = std::max(0.08f, e);
            const bool home = (k >= 3 && k <= 6);
            const int fk = (k == 9) ? 7 : k;
            frame(sq, 0.48f, (home ? 0.115f : 0.09f) * bar_k, 5.0f, board_fx_.frame[fk], home ? 2.2f : 1.6f);
        }
    }

    // The terrain-shift preview (CH:2273-2288, ChessBoard.cpp:850-885): with a face-up spell or fusion held over a square
    // that takes it, the squares it would turn stand framed in the new terrain's colour before you let go: an inner frame
    // (0.42 / 0.085, lift 7.5, Glow 2.1) that reads over the lit squares' own. Eased in 160 ms and out 120 ms.
    {
        std::vector<int> now;
        int kind = -1;
        if ((dragging_card_idx_ >= 0 || dragging_bundle_) && hovered_bx_ >= 0 && duel_.Current == 0 && !place_face_down_) {
            const auto& hand = duel_.Players[0].Hand;
            TArray<FString> ids;
            if (dragging_bundle_) { for (const auto& id : drawer_card_ids_) ids.Add(ui::utf8_to_fstr(id)); }
            else if (dragging_card_idx_ < hand.Num()) ids.Add(hand[dragging_card_idx_].Id);
            const WarlokCore::FTerrainShiftPreview shift = WarlokCore::PreviewTerrainShift(duel_, ids, hovered_bx_, hovered_by_, place_face_down_);
            switch (shift.Terrain) {   // CoreTerrainToElement, then HomeBoostColor: the frames of the home kinds
                case WarlokCore::ETerrainKind::Mountain:  kind = 3; break;
                case WarlokCore::ETerrainKind::Sea:       kind = 4; break;
                case WarlokCore::ETerrainKind::Wasteland: kind = 5; break;
                case WarlokCore::ETerrainKind::Volcano:   kind = 6; break;
                default: break;
            }
            if (kind >= 0) for (const auto& q : shift.Squares) if (q.X >= 0 && q.X < 7 && q.Y >= 0 && q.Y < 7) now.push_back(q.Y * 7 + q.X);
        }
        const bool on = kind >= 0 && !now.empty();
        if (on) {
            terrain_prev_sq_ = now;
            terrain_prev_kind_ = kind;
        }
        terrain_prev_a_ = fade(terrain_prev_a_, on ? 1.0f : 0.0f, 0.16f, 0.12f);
        if (terrain_prev_a_ > 0.001f && terrain_prev_kind_ >= 0) {
            for (const int sq : terrain_prev_sq_) frame(sq, 0.42f, 0.085f, 7.5f, board_fx_.frame[terrain_prev_kind_], 2.1f * terrain_prev_a_);
        }
    }

    render_badges(t, dt);

    // The cursor (ChessBoard.cpp:2622-2697): MI_FX_Highlight_Select at 1.16 x, 6 uu up, Opacity = CursorA (0.1 s).
    if (cursor_sq >= 0) board_cursor_sq_ = cursor_sq;
    board_cursor_a_ = fade(board_cursor_a_, cursor_sq >= 0 ? 1.0f : 0.0f, 0.1f, 0.1f);
    if (board_cursor_a_ > 0.001f && board_cursor_sq_ >= 0) {
        const float glow = 1.8f;
        quad(board_fx_.cursor, bue * ue::trs(centre(board_cursor_sq_, 6.0f), glm::mat4(1.0f), glm::vec3(1.16f, 1.16f, 1.0f)),
             glow * board_cursor_a_, 0.0f);
    }
    // The selection ring (ChessBoard.cpp:1878-1932): SM_Board_HL_Select at 0.6 uu, 1.3 x SelectA, turning 24 deg/s.
    if (select_sq >= 0) board_sel_sq_ = select_sq;
    board_sel_a_ = fade(board_sel_a_, select_sq >= 0 ? 1.0f : 0.0f, 0.14f, 0.1f);
    if (board_sel_a_ > 0.001f && board_sel_sq_ >= 0 && board_.select_ring != render::kInvalidMesh) {
        const float s = 1.3f * board_sel_a_;
        submit(board_.select_ring, bue * ue::trs(centre(board_sel_sq_, 0.6f), ue::rotator(0.0f, rm ? 0.0f : 24.0f * t, 0.0f), glm::vec3(s)));
    }
}

// The badges over lit squares (ChessBoard.cpp:1076-1128): a plate 72 x 42 uu (FUSE!'s 108 wide) in the square's tint
// (dark lerped 0.85 toward the home colour x 0.28, the rival's crimson, or teal), its text 40 uu tall (FUSE! 34), 88 uu
// over the tile (142 over a piece, 148 for FUSE!), bobbing 3 uu at 3.8 rad/s, facing you, growing in with the square.
void WarlokXrGame::render_badges(float t, float dt) {
    static const glm::vec3 kHome[4] = { { 0.24f, 0.96f, 1.0f }, { 0.18f, 0.68f, 1.0f }, { 1.0f, 0.80f, 0.16f }, { 1.0f, 0.42f, 0.08f } };
    static const uint32_t kHomeText[4] = { 0x9AFFFF, 0x88DBFF, 0xFFE67A, 0xFFB86C };
    const int bonus = std::max(1, static_cast<int>(WarlokCore::GTerrainBonus));
    const bool rm = settings_.reduced_motion;
    const float bob = rm ? 0.0f : 3.0f * std::sin(t * 3.8f);
    const int held_sq = (dragging_card_idx_ >= 0 || dragging_bundle_) && hovered_bx_ >= 0 && hovered_by_ >= 0 ? hovered_by_ * 7 + hovered_bx_ : -1;
    const glm::mat4 bw = board_to_world();
    auto to_srgb8 = [](float lin) {
        const float c = std::clamp(lin, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(255.0f * (c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f)));
    };
    for (int sq = 0; sq < 49; ++sq) {
        const int k = board_lit_kind_[sq];
        const bool fuse = k == 8, home = k >= 3 && k <= 6, rival = k == 7;
        const float hide_goal = sq == held_sq ? 1.0f : 0.0f;
        badge_hide_[sq] = rm ? hide_goal : badge_hide_[sq] + (hide_goal - badge_hide_[sq]) * (1.0f - std::exp(-4.6f * dt / 0.16f));
        if (board_lit_[sq] <= 0.001f || !(fuse || home || rival)) continue;
        const float e = 1.0f - std::pow(1.0f - board_lit_[sq], 3.0f);
        const float s = std::max(0.0f, e * (1.0f - badge_hide_[sq]));
        if (s <= 0.01f) continue;
        const std::string txt = fuse ? "FUSE!" : (home ? "+" : "-") + std::to_string(bonus);
        const glm::vec3 lin_tint = fuse ? glm::vec3(0.04f, 0.34f, 0.30f) : home ? kHome[k - 3] * 0.28f : glm::vec3(0.36f, 0.04f, 0.06f);
        const glm::vec3 plate = glm::mix(glm::vec3(0.015f, 0.015f, 0.02f), lin_tint, 0.85f);
        const uint32_t tc = fuse ? 0x52FFEA : home ? kHomeText[k - 3] : 0xFF6B6B;
        const std::string key = txt + "#" + std::to_string(k);
        auto& cv = badge_canvas_[key];
        const int pw = fuse ? 216 : 144, ph = 84;   // 2 px a uu
        if (!cv) {
            cv = std::make_unique<ui::UiCanvas>();
            cv->init(tex_mgr_, &fonts_, pw, ph);
            cv->clear(ui::Color::rgba(to_srgb8(plate.r), to_srgb8(plate.g), to_srgb8(plate.b), 255));
            const int px = fuse ? 68 : 80;
            const ui::TextMask m = fonts_.render_text_mask(ui::FontRole::Body, px, txt, 0.0f, 0);
            cv->draw_text_mask(m, (pw - m.w) / 2, (ph - m.h) / 2, ui::Color::hex(tc));
            cv->commit();
        }
        const auto* occ = WarlokCore::PieceAt(duel_, sq % 7, sq / 7);
        const float lift = fuse ? 148.0f : (occ ? 142.0f : 88.0f);
        WorldQuad q;
        q.center = glm::vec3(bw * glm::vec4(((sq % 7) - 3) * kTileSpacing, ((sq / 7) - 3) * kTileSpacing, kTileTopZ + lift + bob, 1.0f));
        q.normal = glm::normalize(fan_eye_ - q.center);
        glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
        q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
        q.right = glm::normalize(glm::cross(q.up, q.normal));
        q.width = (fuse ? 108.0f : 72.0f) / 2030.0f * s;
        q.height = 42.0f / 2030.0f * s;
        render::FxQuadDraw d;
        d.model = q.model_matrix();
        d.main_tex = cv->texture_id();
        d.mode = render::kFxUiQuad;
        d.color = glm::vec4(1.0f);
        renderer_->submit_fx_quad(d);
    }
}

// --- The pieces (AChessPiece, spec C) ---------------------------------------------------------------------------

namespace {

// WarlokHArt::CanonicalFigureName: the improved statues first.
const char* canonical_figure(const std::string& id) {
    static const char* map[][2] = { { "leader_mira", "leader_mira_v2" }, { "leader_bram", "leader_bram_v2" },
                                    { "num_7s", "num_7s_v3" }, { "fusion_flush", "fusion_flush_v3" }, { "num_10c", "num_10c_v3" },
                                    { "fusion_pair_tide", "fusion_pair_tide_v2" }, { "leader_ronin", "leader_ronin_v2" },
                                    { "num_9d", "num_9d_v2" }, { "num_2c", "num_2c_v2" }, { "num_8h", "num_8h_v2" },
                                    { "num_8s", "num_8s_v2" } };
    for (const auto& m : map) if (id == m[0]) return m[1];
    return nullptr;
}

// WarlokHArt::FigureRole of the piece's type (WarlokDuelGameMode.cpp ToPieceType): leaders and set cards are kings.
const char* figure_role(const WarlokCore::FPiece& p) {
    if (p.Kind == WarlokCore::EPieceKind::Leader || WarlokCore::IsSetCard(p)) return "king";
    switch (WarlokCore::PrimaryMove(p.Moves)) {
        case WarlokCore::EMove::Pawn: return "pawn";
        case WarlokCore::EMove::Knight: return "knight";
        case WarlokCore::EMove::Bishop: return "bishop";
        case WarlokCore::EMove::Rook: return "rook";
        case WarlokCore::EMove::Queen: return "queen";
        default: return "king";
    }
}

// ChessPiece.cpp:539-547: Body yours (0.03, 0.30, 0.26) / rival (0.45, 0.02, 0.03); a leader passes Trim x 0.9.
glm::vec3 figure_body(const WarlokCore::FPiece& p) {
    if (p.Kind == WarlokCore::EPieceKind::Leader) return glm::vec3(0.72f, 0.522f, 0.18f);
    return p.Owner == 0 ? glm::vec3(0.03f, 0.30f, 0.26f) : glm::vec3(0.45f, 0.02f, 0.03f);
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

// The figure a piece wears and its size, as WarlokDuelGameMode.cpp:822-871 and WarlokHArt::BuildCardFigure choose them:
// PieceModelId (a run's rival leader: the look of its table's rival), a rig when the monster table has one, else the
// statue (canonical, SM_Fig_<id>, the role's). A rig stands at its role statue's height when that statue exists (else
// its table height) times clamp(FigureScale, 0.5, 2); the figure holder scales it by 1.8 (warlok.XR.FigureScale).
WarlokXrGame::PieceFigure WarlokXrGame::piece_figure(const WarlokCore::FPiece& p, const WarlokRun::FRunState& run) const {
    PieceFigure f;
    FString id = WarlokArt::PieceModelId(p);
    f.fscale = WarlokArt::PieceModelScale(p);
    if (p.Kind == WarlokCore::EPieceKind::Leader && p.Owner == 1 && WarlokRun::IsRunActive(run)) {
        const FString statue = WarlokArt::RivalFigureId(FString(WarlokRun::CurrentNode(run).Id));
        const FString look = WarlokArt::LeaderModelId(statue);
        id = look.IsEmpty() ? statue : look;
        f.fscale = look.IsEmpty() ? 1.0f : WarlokArt::LeaderModelScale(look);
    }
    const std::string sid = lower(id.ToUtf8());
    const std::string role = figure_role(p);
    auto fig_path = [](const std::string& n) { return "meshes/WarlokChess/Figures/SM_Fig_" + n + ".glb"; };
    for (const char* cand : { canonical_figure(sid), sid.c_str(), role.c_str() }) {
        if (cand && *cand && io::asset_exists(fig_path(cand))) { f.statue = fig_path(cand); break; }
    }
    const TCHAR* rig = sid.empty() ? nullptr : WarlokMonsters::RigId(id, &f.rig_h);
    if (rig) {
        f.rig_id = FString(rig).ToUtf8();
        f.rig_path = "meshes/WarlokChess/Monsters/" + f.rig_id + "/SK_Mon_" + f.rig_id + ".glb";
        f.rigged = io::asset_exists(f.rig_path);
    }
    return f;
}

void WarlokXrGame::piece_look(const WarlokCore::FPiece& p, AnimatedPieceVisual& v) {
    // The figure's files are in already when the asset loader was asked in time (request_piece_assets, from the same
    // choice); if not, the loads below are the old blocking ones, and each logs a "WARLOK_LOAD late" line.
    const PieceFigure f = piece_figure(p, run_);
    const std::string& statue = f.statue;
    const float fscale = f.fscale, rig_h = f.rig_h;
    glm::vec3 bmin(0.0f), bmax(0.0f);
    const bool statue_b = !statue.empty() && mat_lib_.ue_bounds(statue, bmin, bmax);

    v.tint = glm::vec4(1.0f);
    if (f.rigged) {
        v.rigged = true;
        v.rig_id = f.rig_id;
        v.mesh = mesh_mgr_->load_glb(f.rig_path);
        float h = rig_h > 1.0f ? rig_h : 60.0f;
        if (statue_b && bmax.z - bmin.z >= 20.0f && bmax.z - bmin.z <= 130.0f) h = bmax.z - bmin.z;
        h *= std::clamp(fscale, 0.5f, 2.0f);
        const render::Mesh* m = mesh_mgr_->get(v.mesh);
        const float mh = m ? (m->bounds_max.y - m->bounds_min.y) * 100.0f : h;
        v.fit_scale = mh > 1e-3f ? h / mh : 1.0f;
        // glTF (x, y up, z) metres -> Unreal (x, z, y) cm: centre the figure over its square, feet on the tile.
        v.fit_off = m ? glm::vec3(-(m->bounds_min.x + m->bounds_max.x) * 50.0f, -(m->bounds_min.z + m->bounds_max.z) * 50.0f,
                                  -m->bounds_min.y * 100.0f)
                      : glm::vec3(0.0f);
        v.fig_scale = 1.8f;
        v.scale_cm = h;
        if (m && m->is_skinned) v.animator.bind(&m->skeleton, anim::load_monster_clips(*mesh_mgr_, v.rig_id));
    } else if (!statue.empty()) {
        v.rigged = false;
        v.rig_id.clear();
        v.mesh = mesh_mgr_->load_glb(statue);
        const float w = std::max(bmax.x - bmin.x, bmax.y - bmin.y);
        v.fit_scale = 1.0f;
        v.fit_off = glm::vec3(-(bmin.x + bmax.x) * 0.5f, -(bmin.y + bmax.y) * 0.5f, -bmin.z);
        v.fig_scale = w > 1.0f ? std::min(1.8f, 110.0f / w) : 1.8f;
        v.scale_cm = bmax.z - bmin.z;
        v.tint = glm::vec4(glm::mix(glm::vec3(1.0f), figure_body(p) * 4.0f, p.Owner == 0 ? 0.15f : 0.35f), 1.0f);
    }
}

// Each piece in Unreal's board space: the figure holder 2 uu over its tile at 1.8, the rig turned to its side (yours
// face the rival, +Y; the rival's face you), team and empower rings under rigged monsters, and a face-down card
// floating 22 uu over the square showing the W1 back (ChessPiece.cpp:493-671, 1027-1048).
// OcclusionDuck (PC:2981-3014, warlok.XR.DuckPieces 1; ChessPiece.cpp:1110-1113, 1379-1389): the pieces between your eye
// and the square you aim at shrink out of the way. The square is the one under the piece you carry, the one a picked
// piece's pinch would move it to, or the one under a held card. A piece ducks when the sight line from the eye to a
// quarter tile over that square passes within 0.6 of a tile of its column (1.1 tiles plus the figures' growth tall), short
// of the square's own column; never the mover, the piece on the square, or one that is moving.
void WarlokXrGame::update_occlusion_duck() {
    for (auto& kv : piece_vis_) kv.second.duck_want = false;
    if (screen_ != XrScreen::Duel || duel_.Current != 0 || battle_.active || duel_.IsOver()) return;   // CanInteract
    int tx = -1, ty = -1;
    std::string mover;
    if (!dragging_piece_id_.empty()) {
        if (!piece_look_) { mover = dragging_piece_id_; tx = piece_snap_x_; ty = piece_snap_y_; }   // a rival's piece has no squares to go to
    } else if (!selected_piece_id_.empty()) {
        mover = selected_piece_id_;
        for (int h : { pick_hand(), fan_hand() }) {
            if (tx < 0 && !selected_piece_square(h, tx, ty)) tx = ty = -1;
        }
    } else if (dragging_card_idx_ >= 0 || dragging_bundle_) {
        tx = hovered_bx_;
        ty = hovered_by_;
    }
    if (tx < 0 || ty < 0 || tx >= 7 || ty >= 7) return;
    const float tile = kTileSpacing;
    const glm::vec3 eye = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(fan_eye_, 1.0f));
    const glm::vec3 to((tx - 3) * tile, (ty - 3) * tile, kTileTopZ + 0.25f * tile);
    const float duck_top = 1.1f * tile + 90.0f * (1.8f - 1.2f);                          // + PieceGrowthUu (PC:384-391)
    const float radius = std::min(0.42f * std::max(1.0f, 1.8f / 1.2f), 0.6f) * tile;
    const glm::vec3 d1 = to - eye;
    for (const auto& p : duel_.Pieces) {
        if (p.X < 0 || p.X >= 7 || p.Y < 0 || p.Y >= 7 || (p.X == tx && p.Y == ty)) continue;
        const std::string pid = ui::fstr_to_utf8(p.Id);
        if (pid == mover) continue;
        auto it = piece_vis_.find(pid);
        if (it == piece_vis_.end() || it->second.move_t < 1.0f || it->second.is_dying) continue;
        // the nearest points of the sight line (eye -> to) and the piece's column (base -> its top)
        const glm::vec3 base((p.X - 3) * tile, (p.Y - 3) * tile, kTileTopZ);
        const glm::vec3 d2(0.0f, 0.0f, duck_top), r = eye - base;
        const float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r), c = glm::dot(d1, r), b = glm::dot(d1, d2);
        const float den = a * e - b * b;
        float s = den > 1e-6f ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
        float u = (b * s + f) / e;
        if (u < 0.0f) { u = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f); }
        else if (u > 1.0f) { u = 1.0f; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
        const glm::vec3 p1 = eye + d1 * s, p2 = base + d2 * u;
        const bool between = glm::dot(p1 - to, p1 - to) > (0.3f * tile) * (0.3f * tile);   // not the target's own column
        if (between && glm::length(p1 - p2) < radius) it->second.duck_want = true;
    }
}

void WarlokXrGame::render_pieces(const std::string& active_pid) {
    const glm::mat4 place = set_place();
    const glm::mat4 bue = board_ue();
    const glm::mat4 to_board = glm::inverse(board_to_world());
    const float t = world_sec_;   // the duel world's clock: still while paused
    auto plane = [&](int mat, const glm::vec3& at, float s, float alpha) {
        if (mat < 0) return;
        render::DrawItem d;
        d.mesh = mesh_mgr_->unit_xz_quad();
        d.model = ue::model(place, bue * ue::trs(at, glm::mat4(1.0f), glm::vec3(s, s, 1.0f)));
        d.use_mesh_materials = true;
        d.material_overrides = single_mat(mat);
        d.base_color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
        renderer_->submit_mesh(d);
    };
    for (int32 i = 0; i < duel_.Pieces.Num(); ++i) {
        const auto& p = duel_.Pieces[i];
        const std::string pid = ui::fstr_to_utf8(p.Id);
        auto it = piece_vis_.find(pid);
        if (it == piece_vis_.end()) continue;
        const auto& vis = it->second;
        if (pid == slam_piece_) continue;   // a fusion's monster stays hidden until its slam lands
        const bool dragged = (dragging_piece_id_ == pid);
        const glm::vec3 wp = dragged ? dragging_piece_pos_ : vis.pos + glm::vec3(0.0f, vis.lift, 0.0f);
        const glm::vec3 local = glm::vec3(to_board * glm::vec4(wp, 1.0f));

        if ((p.bFaceDown || WarlokCore::IsSetCard(p)) && p.Kind != WarlokCore::EPieceKind::Leader) {
            const float bob = 22.0f + 1.5f * std::sin(2.2f * t + 1.7f * p.X + 2.9f * p.Y);
            render::FxQuadDraw fd;
            fd.model = ue::model(place, bue * ue::trs(local + glm::vec3(0.0f, 0.0f, 1.6f + bob), glm::mat4(1.0f), glm::vec3(0.74f, 1.03f, 1.0f)));
            fd.main_tex = card_back_w1_ != render::kInvalidTexture ? card_back_w1_ : card_faces_.card_back();
            fd.mode = render::kFxUiQuad;
            fd.xz_plane = true;
            renderer_->submit_fx_quad(fd);
            continue;
        }

        const float u = std::clamp(vis.arrive_t, 0.0f, 1.0f);
        // PlayCombatFlash (ChessPiece.cpp:1400-1430): a 0.34 s punch, sin(pi a), adding 22% of the figure at 1.2.
        const float punch = vis.flash_timer > 0.0f ? std::sin(glm::pi<float>() * (1.0f - vis.flash_timer / 0.34f)) : 0.0f;
        // DuckScale (ChessPiece.cpp:1379-1389): a ducked figure shrinks to the size it had at 1.2 x 0.22, smoothstepped.
        const float duck = glm::mix(1.0f, 0.22f * std::min(1.0f, 1.2f / std::max(0.1f, vis.fig_scale)), ue::smoothstep(0.0f, 1.0f, vis.duck));
        const float arrive = (0.33f + 0.67f * (1.0f - std::pow(1.0f - u, 3.0f))) * vis.battle_scale * duck *
                             (1.0f + 0.22f * std::min(1.0f, 1.2f / std::max(0.1f, vis.fig_scale)) * punch);
        const float ue_yaw = 180.0f - glm::degrees(vis.yaw - turntable_angle_);
        render::DrawItem fig;
        fig.mesh = vis.mesh;
        if (fig.mesh == render::kInvalidMesh) continue;
        fig.model = ue::model(place, bue * ue::trs(local + glm::vec3(0.0f, 0.0f, 2.0f), glm::mat4(1.0f), glm::vec3(vis.fig_scale * arrive)) *
                                         ue::rotator(0.0f, ue_yaw, 0.0f) * ue::trs(vis.fit_off * vis.fit_scale, glm::mat4(1.0f), glm::vec3(vis.fit_scale)));
        fig.use_mesh_materials = true;
        fig.base_color = vis.tint;
        fig.cast_shadow = true;
        if (!vis.rigged) {
            // A statue's rim: RimStrength warlok.FigureRim 0.2 in RimColor = min(Body x 3, 1.5).
            fig.rim_color = glm::min(figure_body(p) * 3.0f, glm::vec3(1.5f));
            fig.rim_strength = 0.2f;
        }
        (void)active_pid;
        if (vis.rigged && !vis.animator.skin_matrices().empty()) {
            fig.skin_offset = renderer_->push_skin_matrices(vis.animator.skin_matrices().data(),
                                                            static_cast<uint32_t>(vis.animator.skin_matrices().size()));
        }
        renderer_->submit_mesh(fig);

        // Rings on the square (they stay on the tile while a dragged piece is in the hand).
        const glm::vec3 sq(((p.X - 3) * kTileSpacing), ((p.Y - 3) * kTileSpacing), kTileTopZ);
        const float ring = std::min(1.10f, 0.94f * std::max(1.0f, vis.fig_scale / 1.2f));
        if (vis.rigged && p.Kind == WarlokCore::EPieceKind::Monster) plane(board_fx_.team[p.Owner == 0 ? 0 : 1], sq + glm::vec3(0, 0, 0.3f), ring, 1.0f);
        if (WarlokCore::TerrainMod(p, WarlokCore::TerrainAt(duel_, p.X, p.Y)) > 0) {
            plane(empower_mat_[std::clamp(static_cast<int>(p.Element), 0, 4)], sq + glm::vec3(0, 0, 0.35f), ring, 1.0f);
        }
    }
}

} // namespace warlok::game
