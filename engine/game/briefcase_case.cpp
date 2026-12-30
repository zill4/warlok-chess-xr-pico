// The run's briefcase as Unreal builds it (Source/WarlokChess/BriefcaseMenu.cpp, 2026-12-04).
//
// Unreal composes the case in its own space: the actor stands on the plinth (PlaceOnPlinth), the base mesh at 14 uu a cm
// turned to face the seat, and every other part on a socket of the base, the lid, the map or the cage. We do the same with
// the exported sockets (materials.json mesh_sockets, cm) and convert the result once, Unreal uu to engine metres, exactly as
// engine/tools/cook_materials.py places the level. Each part keeps its Unreal slot materials (MaterialLibrary).

#include "game/warlok_xr_game.h"
#include "core/cvar.h"
#include "core/log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace warlok::game {

namespace {

constexpr float kWorldToMeters = 2030.0f;   // uu a metre at warlok.XR.BoardWidthCm 40 (cook_materials.py)
constexpr float kFloorZUu = -1530.3f;       // the tracking floor under the seat, uu
constexpr float kUnrealBoardTopY = 0.76f;   // TableHeightMeters

// BriefcaseMenu.cpp constants
constexpr float kCaseWorldScale = 14.0f;    // ABriefcaseMenu::WorldScale
constexpr float kPlinthTopZ = -71.5f;       // GPlinthTop
constexpr float kOpenSeconds = 1.4f;        // ABriefcaseMenu::OpenSeconds
constexpr float kLidOpenDeg = 102.0f;
constexpr float kHaspOpenDeg = 150.0f;
constexpr float kButtonTravel = 0.25f;      // cm
constexpr float kChipStep = 0.34f;          // cm between chips in a stack
constexpr int kMaxStack = 16;
constexpr int kChipValue[4] = { 25, 10, 5, 1 };
// XR placement (RunWidgetCase.cpp CaseNearCm): 26 cm in front of the eye at the seat warlok.XR.SeatDistCm (46).
constexpr float kCaseTowardSeatCm = 46.0f - 26.0f;
constexpr float kCaseRaiseCm = 0.0f;
// The lid screen's glass layer (BuildScreen / ApplyLidDepth): just proud of the glass, which faces -Z in the lid.
constexpr float kGlassProudCm = 0.1f;
// Layered glass (playtest 14; BriefcaseMenu.cpp:48 warlok.Briefcase.LidDepth "0.8 1.6 2.6"): the lid screen's layers in
// front of the glass, cm: the words, what you press, the rival's portrait. "0 0 0" lays them flat on the glass. Live.
std::string g_lid_depth = "0.8 1.6 2.6";
float lid_depth_cm(int depth) {
    static std::string seen;
    static float cm[4] = { 0.0f, 0.8f, 1.6f, 2.6f };
    if (seen != g_lid_depth) {
        seen = g_lid_depth;
        const float fallback[4] = { 0.0f, 0.8f, 1.6f, 2.6f };   // ApplyLidDepth's Fallback
        std::string s = seen;
        for (char& ch : s) if (ch == '"' || ch == ',') ch = ' ';
        char* at = s.data();
        for (int d = 1; d < 4; ++d) {
            char* end = nullptr;
            const float v = std::strtof(at, &end);
            cm[d] = end != at ? std::clamp(v, 0.0f, 10.0f) : fallback[d];
            at = end != at ? end : at;
        }
    }
    return cm[std::clamp(depth, 0, 3)];
}

const char* const kMeshBase = "meshes/WarlokChess/Menu/Briefcase/SM_Brief_Base.glb";
const char* const kMeshLid = "meshes/WarlokChess/Menu/Briefcase/SM_Brief_Lid.glb";
const char* const kMeshGlass = "meshes/WarlokChess/Menu/Briefcase/SM_Brief_LidScreen.glb";
const char* const kMeshMap = "meshes/WarlokChess/Menu/Briefcase/SM_Brief_Map.glb";
const char* const kMeshCage = "meshes/WarlokChess/Menu/Briefcase/SM_Brief_CashierCage.glb";

float smoothstep(float a, float b, float t) {
    if (b <= a) return t >= b ? 1.0f : 0.0f;
    const float x = std::clamp((t - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

glm::mat4 from_rows(const float r[4][4]) {
    glm::mat4 m(1.0f);
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) m[col][row] = r[row][col];
    return m;
}

// Unreal uu -> engine metres: R (x, y, z) = (-x, z, -y), less the floor, over WorldToMeters.
const glm::mat4& ue_to_engine() {
    static const glm::mat4 m = [] {
        const float k = 1.0f / kWorldToMeters;
        const float r[4][4] = { { -k, 0, 0, 0 }, { 0, 0, k, -kFloorZUu * k }, { 0, -k, 0, 0 }, { 0, 0, 0, 1 } };
        return from_rows(r);
    }();
    return m;
}

// glTF mesh metres -> Unreal mesh cm: (x, z, y) * 100.
const glm::mat4& gltf_to_ue() {
    static const glm::mat4 m = [] {
        const float r[4][4] = { { 100, 0, 0, 0 }, { 0, 0, 100, 0 }, { 0, 100, 0, 0 }, { 0, 0, 0, 1 } };
        return from_rows(r);
    }();
    return m;
}

glm::mat4 ue_rot(const glm::vec3& axis, float deg) {
    return glm::mat4_cast(glm::angleAxis(glm::radians(deg), axis));
}

glm::mat4 socket_matrix(const render::UeSocket* s) {
    if (!s) return glm::mat4(1.0f);
    const glm::quat q(s->quat.w, s->quat.x, s->quat.y, s->quat.z);
    return glm::translate(glm::mat4(1.0f), s->loc) * glm::mat4_cast(q) * glm::scale(glm::mat4(1.0f), s->scale);
}

} // namespace

void WarlokXrGame::load_case() {
    if (const char* env = std::getenv("WARLOK_LID_DEPTH")) g_lid_depth = env;   // a development switch: the depths a run starts with
    core::CVarRegistry::instance().register_string("warlok.Briefcase.LidDepth", g_lid_depth,
        "The lid screen's layers in front of the glass, cm: the words, what you press, the rival's portrait. \"0 0 0\" lays them flat. Live.",
        &g_lid_depth);
    const std::string dir = "meshes/WarlokChess/Menu/Briefcase/";
    auto L = [&](const char* name) { return mesh_mgr_->load_glb(dir + name + ".glb"); };
    case_.base = L("SM_Brief_Base");
    case_.lid = L("SM_Brief_Lid");
    case_.glass = L("SM_Brief_LidScreen");
    case_.start = L("SM_Brief_StartButton");
    case_.hasp_l = L("SM_Brief_HaspL");
    case_.hasp_r = L("SM_Brief_HaspR");
    case_.chip[0] = L("SM_Brief_Chip25");
    case_.chip[1] = L("SM_Brief_Chip10");
    case_.chip[2] = L("SM_Brief_Chip5");
    case_.chip[3] = L("SM_Brief_Chip1");
    case_.deck = L("SM_Brief_Deck");
    case_.hero = L("SM_Brief_Hero");
    case_.map = L("SM_Brief_Map");
    case_.felt = L("SM_Brief_MapFelt");
    case_.stamp = L("SM_Brief_MapStamp");
    case_.glow = L("SM_Brief_MapGlow");
    case_.cage = L("SM_Brief_CashierCage");
    case_.goods = L("SM_Brief_CashierGoods");
    case_.shutter = L("SM_Brief_CashierShutter");
    // The map's felts: won, next, the rest (SetTablesWon).
    const char* felt[3] = { "MI_Brief_FeltWon", "MI_Brief_FeltNext", "MI_Brief_FeltFuture" };
    for (int i = 0; i < 3; ++i) {
        case_felt_mat_[i] = { mat_lib_.find(std::string("/Game/WarlokChess/Menu/Briefcase/") + felt[i] + "." + felt[i]) };
    }
    // The goods' price tags read blank: the lettering takes the tags' gold (Build, Oct 30 2026). Slots: Lacquer, Gold,
    // Foil, FoilCrimp, Slot.
    if (const auto* slots = mat_lib_.mesh_slots(dir + "SM_Brief_CashierGoods.glb"); slots && slots->size() >= 5) {
        case_goods_override_ = *slots;
        case_goods_override_[4] = (*slots)[1];
    }
    case_ready_ = case_.base != render::kInvalidMesh && case_.lid != render::kInvalidMesh && mat_lib_.loaded();
    WARLOK_LOG_INFO("Briefcase: %s (sockets %s)", case_ready_ ? "built from Unreal's parts" : "missing parts",
                    mat_lib_.socket(kMeshBase, "LidPivot") ? "found" : "missing");
}

glm::mat4 WarlokXrGame::case_place() const {
    // The level's placement: the board top at Unreal's 0.76 m sits where the engine draws its board, turned with the table.
    return glm::translate(glm::mat4(1.0f), table_origin() - glm::vec3(0.0f, kUnrealBoardTopY, 0.0f)) *
           glm::rotate(glm::mat4(1.0f), glm::radians(settings_.table_yaw_deg), glm::vec3(0, 1, 0));
}

glm::mat4 WarlokXrGame::case_base_ue() const {
    // PlaceOnPlinth(TowardSeatCm, RaiseCm, WorldToMeters / 100): the actor on the plinth, scaled to real size; the base at
    // WorldScale, turned to face the seat (its front is +Y in the mesh, the seat on the world's -Y side).
    const float k = kWorldToMeters / 100.0f;
    const glm::mat4 actor = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -kCaseTowardSeatCm * k, kPlinthTopZ + kCaseRaiseCm * k)) *
                            glm::scale(glm::mat4(1.0f), glm::vec3(k / kCaseWorldScale));
    return actor * glm::scale(glm::mat4(1.0f), glm::vec3(kCaseWorldScale)) * ue_rot({ 0, 0, 1 }, 180.0f);
}

glm::mat4 WarlokXrGame::case_lid_ue() const {
    const float t = case_open_t_;
    return case_base_ue() * socket_matrix(mat_lib_.socket(kMeshBase, "LidPivot")) *
           ue_rot({ 1, 0, 0 }, kLidOpenDeg * smoothstep(0.2f, 0.9f, t));
}

glm::mat4 WarlokXrGame::case_to_engine(const glm::mat4& ue) const {
    return case_place() * ue_to_engine() * ue * gltf_to_ue();
}

float WarlokXrGame::lid_screen_power() const {
    // Board A4: the screen boots 0.9-1.4 s into the opening (Boot, linear: BriefcaseMenu.cpp:842); a close collapses it in
    // the first 0.3 s (Collapse = 1 - this, :843).
    if (case_want_open_) return std::clamp((case_open_t_ - 0.9f) / 0.5f, 0.0f, 1.0f);
    return std::clamp((case_open_t_ - (kOpenSeconds - 0.3f)) / 0.3f, 0.0f, 1.0f);
}

WorldQuad WarlokXrGame::lid_glass_quad() const {
    // The glass in the lid's space (cm): X across, Y from the hinge to the free edge (the canvas's top), facing -Z.
    glm::vec3 mn(-22.4f, 4.0f, 3.35f), mx(22.4f, 28.0f, 3.7f);
    mat_lib_.ue_bounds(kMeshGlass, mn, mx);
    const glm::mat4 to_eng = case_place() * ue_to_engine() * case_lid_ue();
    auto P = [&](float x, float y, float z) { return glm::vec3(to_eng * glm::vec4(x, y, z, 1.0f)); };
    const float z = mn.z - kGlassProudCm;
    const glm::vec3 c = P((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, z);
    const glm::vec3 r = P(mx.x, (mn.y + mx.y) * 0.5f, z) - P(mn.x, (mn.y + mx.y) * 0.5f, z);
    const glm::vec3 u = P((mn.x + mx.x) * 0.5f, mx.y, z) - P((mn.x + mx.x) * 0.5f, mn.y, z);
    WorldQuad q;
    q.center = c;
    q.width = glm::length(r);
    q.height = glm::length(u);
    q.right = glm::normalize(r);
    q.up = glm::normalize(u);
    q.normal = glm::normalize(glm::cross(q.right, q.up));
    return q;
}

// A depth of the layered glass (ApplyLidDepth, BriefcaseMenu.cpp:430-443): the glass's own layer where the lid's quad
// has always been, each other layer 0.03 cm proud of the glass plus its depth, and never behind the glass's layer.
WorldQuad WarlokXrGame::lid_layer_quad(int depth) const {
    WorldQuad q = lid_glass_quad();
    if (depth > 0) q.center += q.normal * (std::max(0.0f, 0.03f + lid_depth_cm(depth) - kGlassProudCm) / 100.0f);
    return q;
}

glm::vec3 WarlokXrGame::case_start_world() const {
    // The button's face: its mesh is a disc 0.68 cm proud along the socket's +Y (Unreal's, toward the seat), which is
    // the mesh's +Z here (gltf_to_ue maps (x, y, z) to (x, z, y)).
    const glm::mat4 m = case_to_engine(case_base_ue() * socket_matrix(mat_lib_.socket(kMeshBase, "StartButton")));
    return glm::vec3(m * glm::vec4(0.0f, 0.0f, 0.0034f, 1.0f));
}

// The START pad as a face a fingertip presses (UBriefcaseStartPad, BriefcaseMenu.cpp:751-769): 140 x 100 px at 0.05, so
// 7 x 5 cm, on the StartButton socket 1.2 cm out along its +Y and facing +Y, the case's front toward the seat; 7 cm across
// (the socket's X) and 5 cm tall (its Z). In the mesh terms used here: centre (0, 0, 1.2 cm), normal +Z, across +X, up +Y.
// It used to lie flat at the button's height, facing up, half inside the case: a finger pushed at the button's face from
// the seat was never in front of it.
WorldQuad WarlokXrGame::case_start_quad() const {
    const glm::mat4 m = case_to_engine(case_base_ue() * socket_matrix(mat_lib_.socket(kMeshBase, "StartButton")));
    WorldQuad q;
    q.center = glm::vec3(m * glm::vec4(0.0f, 0.0f, 0.012f, 1.0f));
    q.normal = glm::normalize(glm::vec3(m * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)));
    q.right = glm::normalize(glm::vec3(m * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f)));
    q.up = glm::normalize(glm::cross(q.normal, q.right));
    q.width = 0.07f;
    q.height = 0.05f;
    return q;
}

bool WarlokXrGame::case_wants_open() const {
    if (case_deal_t_ >= 0.0f) return false;   // DEAL ME IN: the screen collapses, then the lid comes down (RunWidgetCase.cpp:470)
    switch (screen_) {
        case XrScreen::Title: return title_case_open_;
        case XrScreen::VsSplash:
        case XrScreen::Duel:
        case XrScreen::DuelResult:
        case XrScreen::Dialogue:
        case XrScreen::TablePlacement:
            return false;
        default: return true;
    }
}

void WarlokXrGame::tick_case(float dt) {
    {
        // The proofs' log lines: a page typing in by its groups, and the screen collapsing to a line.
        const float before = lid_screen_power();
        static bool typing_logged = false;
        if (lid_typed() < 1.0f && case_want_open_ && !typing_logged && !lid_canvas_.groups().empty()) {
            typing_logged = true;
            WARLOK_LOG_INFO("WARLOK_XRCASE the page types in by its groups: %zu of them, in the order built", lid_canvas_.groups().size());
        }
        if (lid_typed() >= 1.0f) typing_logged = false;
        if (!case_want_open_ && before > 0.0f && before <= 0.4f && !collapse_logged_) {
            collapse_logged_ = true;
            WARLOK_LOG_INFO("WARLOK_XRCASE the screen squeezes to a bright line, then a dot");
        }
        if (case_want_open_) collapse_logged_ = false;
    }
    case_want_open_ = case_wants_open();
    const float target = case_want_open_ ? kOpenSeconds : 0.0f;
    if (settings_.reduced_motion) {
        case_open_t_ = target;
    } else if (case_open_t_ < target) {
        case_open_t_ = std::min(target, case_open_t_ + dt);
    } else if (case_open_t_ > target) {
        case_open_t_ = std::max(target, case_open_t_ - dt);
    }
    // The cashier's shutter rolls up after a win (SetCashierOpen), 0.5 s.
    const float shutter_target = (screen_ == XrScreen::Shop || screen_ == XrScreen::PackReveal) ? 1.0f : 0.0f;
    case_shutter_t_ = settings_.reduced_motion ? shutter_target
                    : std::clamp(case_shutter_t_ + (shutter_target > case_shutter_t_ ? dt : -dt) / 0.5f, 0.0f, 1.0f);
    briefcase_lid_open_ = smoothstep(0.2f, 0.9f, case_open_t_);
}

void WarlokXrGame::render_case(const xr::XrFrameInput& /*input*/) {
    if (!case_ready_) return;
    const float t = case_open_t_;
    auto submit = [&](render::MeshId mesh, const glm::mat4& ue, const std::vector<int>* overrides = nullptr, bool shadow = false) {
        if (mesh == render::kInvalidMesh) return;
        render::DrawItem d;
        d.mesh = mesh;
        d.model = case_to_engine(ue);
        d.use_mesh_materials = true;
        d.material_overrides = overrides;
        d.cast_shadow = shadow;
        renderer_->submit_mesh(d);
    };
    auto S = [&](const char* mesh, const char* name) { return socket_matrix(mat_lib_.socket(mesh, name)); };
    // A part's own pieces in its frame (the chips of a stack, the map's felts): mesh space, through Unreal's.
    const glm::mat4 G = gltf_to_ue(), Ginv = glm::inverse(gltf_to_ue());
    auto submit_w = [&](render::MeshId mesh, const glm::mat4& world, const std::vector<int>* overrides = nullptr) {
        if (mesh == render::kInvalidMesh) return;
        render::DrawItem d;
        d.mesh = mesh;
        d.model = world;
        d.use_mesh_materials = true;
        d.material_overrides = overrides;
        renderer_->submit_mesh(d);
    };

    const glm::mat4 base = case_base_ue();
    submit(case_.base, base, nullptr, true);

    // START sinks with a click (0-0.08 s) and springs back (ApplyPose). On the shut title case its face glows green and
    // breathes (Justin, Nov 11 2026: "make the button glow green brightly instead of telling the user literally to push
    // it"): Glow 0.33 x (3 + 1.8 (1 + sin 3t)) in XR, the button 1 + 0.035 (1 + sin 3t) its size.
    const float press = t < 0.08f ? t / 0.08f : 1.0f - std::clamp((t - 0.08f) / 0.22f, 0.0f, 1.0f);
    const bool title_shut = screen_ == XrScreen::Title && !case_want_open_ && t <= 0.0f;
    const float breathe = 1.0f + std::sin(elapsed_sec_ * 3.0f);
    {
        render::DrawItem d;
        d.mesh = case_.start;
        d.model = case_to_engine(base * S(kMeshBase, "StartButton") *
                                 glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -kButtonTravel * press, 0.0f)) *
                                 glm::scale(glm::mat4(1.0f), glm::vec3(title_shut ? 1.0f + 0.035f * breathe : 1.0f)));
        d.use_mesh_materials = true;
        if (title_shut && case_start_glow_.size() == 2 && case_start_glow_[1] >= 0) {
            d.material_overrides = &case_start_glow_;
            d.glow_scale = 0.33f * (3.0f + 1.8f * breathe);
        }
        if (d.mesh != render::kInvalidMesh) renderer_->submit_mesh(d);
    }

    // The hasps flip down off the seam (0.05-0.2 s).
    const glm::mat4 hasp = ue_rot({ 1, 0, 0 }, -kHaspOpenDeg * smoothstep(0.05f, 0.2f, t));
    submit(case_.hasp_l, base * S(kMeshBase, "HaspL") * hasp);
    submit(case_.hasp_r, base * S(kMeshBase, "HaspR") * hasp);

    // The lid swings up (0.2-0.9 s); the glass rides on it.
    const glm::mat4 lid = case_lid_ue();
    submit(case_.lid, lid, nullptr, true);
    submit(case_.glass, lid);

    if (t <= 0.0f) return; // shut: the inside is hidden

    // The tray's chips: the run's tokens (before a run, the chips a run starts with) in the case's 25 / 10 / 5 / 1 chips.
    int stacks[4]{};
    WarlokCore::ChipStacks(WarlokRun::IsRunActive(run_) ? run_.Tokens : WarlokRun::StartTokens(), stacks);
    const char* chip_socket[4] = { "Chips25", "Chips10", "Chips5", "Chips1" };
    for (int i = 0; i < 4; ++i) {
        const int n = std::min(stacks[i], kMaxStack);
        // The stack where it is: on its socket, or lifted in a hand (case_hands.cpp), every chip with it.
        const glm::mat4 stack_w = case_part_world(kPartChips25 + i, case_to_engine(base * S(kMeshBase, chip_socket[i])));
        const int seed = kChipValue[i];
        for (int k = 0; k < n; ++k) {
            // chips_model.stack: a little slip and turn on each chip, the top one within 15 degrees of upright.
            const int kk = k + seed * 7;
            const float yaw = (k == n - 1) ? static_cast<float>((seed * 11) % 31 - 15) : static_cast<float>((kk * 47 + seed * 19) % 360);
            const glm::vec3 off(0.05f * std::sin(kk * 2.3f), 0.05f * std::cos(kk * 1.7f), k * kChipStep);
            submit_w(case_.chip[i], stack_w * Ginv * glm::translate(glm::mat4(1.0f), off) * ue_rot({ 0, 0, 1 }, yaw) * G);
        }
    }

    submit_w(case_.deck, case_part_world(kPartDeck, case_to_engine(case_part_home_ue(kPartDeck))));
    submit_w(case_.hero, case_part_world(kPartLeader, case_to_engine(case_part_home_ue(kPartLeader))));

    // The floor map: the won tables stamped, the next one glowing, the rest dark (SetTablesWon). Its felts, stamps and glow
    // ride on it when a hand lifts it.
    const glm::mat4 map_w = case_part_world(kPartMap, case_to_engine(case_part_home_ue(kPartMap)));
    submit_w(case_.map, map_w);
    const bool run = WarlokRun::IsRunActive(run_);
    const bool just_won = run && run_.Phase == WarlokRun::EPhase::Shop;
    const int won = std::clamp(run ? run_.Node + (just_won ? 1 : 0) : 0, 0, 6);
    for (int i = 0; i < 6; ++i) {
        const std::string table = "Table" + std::to_string(i + 1);
        const glm::mat4 at = map_w * Ginv * S(kMeshMap, table.c_str()) * G;
        const int state = i < won ? 0 : (i == won ? 1 : 2);
        if (!case_felt_mat_[state].empty() && case_felt_mat_[state][0] >= 0) submit_w(case_.felt, at, &case_felt_mat_[state]);
        else submit_w(case_.felt, at);
        if (state == 0) submit_w(case_.stamp, at);
    }
    if (won < 6) submit_w(case_.glow, map_w * Ginv * S(kMeshMap, ("Table" + std::to_string(won + 1)).c_str()) * G);

    // The cashier: the cage, its goods, and the roll-up shutter (squeezed along Y into its drum, SetCashierOpen).
    const glm::mat4 cage = base * S(kMeshBase, "Cashier");
    submit(case_.cage, cage);
    submit(case_.goods, cage, case_goods_override_.empty() ? nullptr : &case_goods_override_);
    const float roll = smoothstep(0.0f, 1.0f, case_shutter_t_);
    if (roll < 0.99f) {
        submit(case_.shutter, cage * S(kMeshCage, "Shutter") * glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 1.0f + (0.03f - 1.0f) * roll, 1.0f)));
    }
}

void WarlokXrGame::tick_lid_motion(float dt) {
    if (lid_ticker_canvas_.texture_id() != render::kInvalidTexture) lid_ticker_canvas_.pump();   // the scrolling ticker's line, from the painter
    tick_menu_motion(dt);
    // A new page types in once it is painted: until then the glass is blank (the painter's thread has it for a few frames).
    if (lid_canvas_.hidden()) lid_retype_t_ = std::min(lid_retype_t_, 0.2f);
    else if (lid_retype_t_ < 1.0f) lid_retype_t_ = std::min(1.0f, lid_retype_t_ + dt * 1.8f);   // 0.2 -> 1 in about 0.45 s
    // The hover preview.
    {
        auto& pv = lid_pv_;
        const float step = std::clamp(dt, 0.0f, 1.0f / 30.0f);
        auto ease = [&](float& v, float goal, float tau) {
            if (v == goal) return;
            v += (goal - v) * (1.0f - std::exp(-4.6f * step / tau));
            if (std::fabs(v - goal) < 0.005f) v = goal;
        };
        const bool reduced = settings_.reduced_motion;
        if (hovered_btn_id_ != pv.hover_for) { pv.hover_for = hovered_btn_id_; pv.dwell = 0.0f; }
        pv.dwell = std::min(pv.dwell + dt, 10.0f);
        // Held back too while a card is pulled off the glass (LiftedCard >= 0, LidScreenWidget.cpp:1545).
        const bool pick_page = (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward);
        const bool held = !case_ready_ || lid_typed() < 1.0f || inspect_active_ || pause_open_ || lid_pull_.out;
        const LidCardSpot* spot = nullptr;
        const float dwell_need = pick_page ? 0.02f : 0.16f;
        if (!held && (pv.dwell >= dwell_need || pv.a > 0.0f)) {
            for (const auto& sp : lid_card_spots_) if (sp.id == hovered_btn_id_) spot = &sp;
        }
        const float cw = static_cast<float>(lid_canvas_.width()), ch = static_cast<float>(lid_canvas_.height());
        const float pw = pick_page ? 580.0f : 516.0f, ph = pw * 1024.0f / 734.0f;
        if (spot) {
            const std::string face_key = ui::CardFaceCache::face_key(spot->card);
            if (loader_.running() && !page_paints_wait_ && !handsim_mode_ && !card_faces_.has_face(face_key)) {
                loader_.request_card_face(spot->card, AssetLoader::Pri::Now, false);
                spot = nullptr;
            }
        }
        if (spot) {
            const std::string key = ui::fstr_to_utf8(spot->card.Id) + "#" + std::to_string(spot->card.Rank);
            const glm::vec2 mid(spot->rect.x + spot->rect.w * 0.5f, spot->rect.y + spot->rect.h * 0.5f);
            const glm::vec2 to(std::clamp(mid.x - pw * 0.5f, 24.0f, std::max(24.0f, cw - 24.0f - pw)),
                               std::clamp(mid.y - ph * 0.5f, 24.0f, std::max(24.0f, ch - 24.0f - ph)));
            if (pv.a <= 0.0f) { pv.in = reduced ? 1.0f : 0.0f; pv.at = to; pv.slide = glm::vec2(0.0f); pv.swap = 1.0f; }
            else if (!reduced && glm::length(to - pv.at) > 0.25f) pv.slide += pv.at - to;
            pv.at = to;
            if (key != pv.key) {
                if (pv.a > 0.0f && !reduced) { pv.old_tex = pv.tex; pv.swap = 0.0f; }
                pv.key = key;
                pv.tex = card_faces_.get_card_face(spot->card);
            }
            if (spot->id.rfind("pick_card_", 0) == 0) draft_read_id_ = spot->id;
            pv.linger = 0.0f;
        } else if (!pv.key.empty()) {
            // Over the gap between two cards it waits a moment for the next; on Draft/Reward keep a forgiving grace
            // window so pulling slightly back to tap fingers together still selects the card just read (Playtest 29).
            pv.linger += dt;
            const float max_linger = pick_page ? 0.35f : 0.15f;
            if (held || !hovered_btn_id_.empty() || pv.linger > max_linger) {
                pv.key.clear();
                draft_read_id_.clear();
            }
        }
        const float goal = pv.key.empty() ? 0.0f : 1.0f;
        ease(pv.a, goal, goal > pv.a ? 0.14f : 0.12f);
        if (goal > 0.0f) { if (reduced) pv.in = 1.0f; else ease(pv.in, 1.0f, 0.14f); }
        ease(pv.swap, 1.0f, 0.11f);
        if (reduced) pv.slide = glm::vec2(0.0f);
        pv.slide *= std::exp(-4.6f * step / 0.22f);
        if (glm::dot(pv.slide, pv.slide) < 0.04f) pv.slide = glm::vec2(0.0f);
        if (pv.a <= 0.0f) pv.in = 0.0f;
    }
    // The floor map's beat runs once the page has typed in; the card's tap as the road sets off (0.75 s).
    if (map_beat_.t >= 0.0f && screen_ == XrScreen::Map && lid_typed() >= 1.0f) {
        const float prev = map_beat_.t;
        map_beat_.t += dt;
        if (prev < 0.75f && map_beat_.t >= 0.75f && audio_) audio_->play_sfx("S_CardPlace", 0.6f);
        if (map_beat_.t >= 1.6f) { map_beat_.t = -1.0f; lid_dirty_ = true; }   // the stamp and road go back on the page
    }
}

// FWarlokMenuMotion::Tick (LidScreenWidget.cpp:673-685): at most a 30 fps frame a step, and only while the screen is lit (TickMotion,
// :1486). While anything moves (and on the frame a slide lands) the menu is built again.
void WarlokXrGame::tick_menu_motion(float dt) {
    if (!case_ready_ || screen_ != XrScreen::Title || !menu_built_) return;
    if (!case_want_open_ || lid_screen_power() < 1.0f) return;
    auto& m = menu_mo_;
    const float step = std::clamp(dt, 0.0f, 1.0f / 30.0f);
    const float entry_end = static_cast<float>(std::max(0, m.items - 1)) * 0.04f + 0.26f;
    const bool busy = m.t <= entry_end || m.hi_t < 1.0f || m.chi_t < 1.0f || m.c_t < 1.0f;
    const bool was_in = m.t > entry_end, was_slid = m.hi_t >= 1.0f, was_conf = m.c_t >= 1.0f;
    m.t += step;
    m.hi_t = std::min(1.0f, m.hi_t + step / 0.14f);
    m.chi_t = std::min(1.0f, m.chi_t + step / 0.14f);
    m.c_t = std::min(1.0f, m.c_t + step / 0.24f);
    if (busy) lid_dirty_ = true;
    if (!was_in && m.t > entry_end) WARLOK_LOG_INFO("WARLOK_XRCASE menu: its %d items rose in over %.2f s", m.items, entry_end);
    if (!was_slid && m.hi_t >= 1.0f) WARLOK_LOG_INFO("WARLOK_XRCASE menu: the highlight slid to item %d (0.14 s)", m.sel);
    if (!was_conf && m.c_t >= 1.0f) WARLOK_LOG_INFO("WARLOK_XRCASE menu: the confirm faded %s over 0.24 s, its panel %s 32 px", m.confirm ? "up" : "away",
                                                    m.confirm ? "rising" : "sinking");
}

void WarlokXrGame::render_lid_motion(const WorldQuad& glass, float alpha, int depth) {
    // `glass` is that depth's quad (lid_layer_quad): the floor map's beat is on the words' layer (LidScreenWidget.cpp
    // :2040-2090), the carets, the coach's pulse and the card preview on the press layer (:1891, :3313, :1501).
    const float cw = static_cast<float>(lid_canvas_.width()), ch = static_cast<float>(lid_canvas_.height());
    auto sub = [&](const ui::Rect& r, float sx, float sy, float anchor_x) {
        // A rect of the page on the glass, 0.5 mm proud, scaled about its middle (or its left edge, anchor_x 0).
        WorldQuad q = glass;
        const float w = r.w / cw * glass.width, h = r.h / ch * glass.height;
        const float cx = (r.x + r.w * anchor_x) / cw - 0.5f, cy = (r.y + r.h * 0.5f) / ch - 0.5f;
        q.center = glass.center + glass.right * (cx * glass.width + (0.5f - anchor_x) * w * sx) - glass.up * (cy * glass.height) + glass.normal * 0.0005f;
        q.width = w * sx;
        q.height = h * sy;
        return q;
    };
    auto quad = [&](const WorldQuad& q, render::TextureId tex, const glm::vec4& col) {
        if (tex == render::kInvalidTexture || q.width <= 0.0f) return;
        render::FxQuadDraw d;
        d.model = q.model_matrix();
        d.main_tex = tex;
        d.mode = render::kFxUiQuad;
        d.color = col;
        renderer_->submit_fx_quad(d);
    };
    const glm::vec4 green(0.040f, 1.0f, 0.246f, alpha), glass_col(0.0f, 0.0f, 0.0f, 0.8f * alpha);
    const bool lit = lid_typed() >= 1.0f;
    const bool blink = std::fmod(elapsed_sec_, 1.06f) < 0.53f;
    if (depth == 2 && lit && blink) for (const auto& r : lid_carets_) quad(sub(r, 1, 1, 0.5f), lid_solid_canvas_.texture_id(), glass_col);
    if (depth == 1 && screen_ == XrScreen::Map) {
        const float t = map_beat_.t >= 0.0f ? map_beat_.t : 99.0f;
        if (map_beat_.t >= 0.0f) {
            const float a = std::clamp((t - 0.4f) / 0.35f, 0.0f, 1.0f);
            if (a > 0.0f && map_beat_.stamp.w > 0) {
                const float s = 1.0f + 1.4f * (1.0f - a) * (1.0f - a);
                quad(sub(map_beat_.stamp, s, s, 0.5f), lid_stamp_canvas_.texture_id(), glm::vec4(1.0f, 1.0f, 1.0f, alpha));
            }
            const float road = std::clamp((t - 0.75f) / 0.4f, 0.0f, 1.0f);
            if (road > 0.0f && map_beat_.road.w > 0) quad(sub(map_beat_.road, road, 1, 0.0f), lid_solid_canvas_.texture_id(), green);
        }
        if (lit && t >= 1.15f && blink && map_beat_.caret.w > 0) quad(sub(map_beat_.caret, 1, 1, 0.5f), lid_solid_canvas_.texture_id(), glass_col);
    }
    // The coach's one call to action (TickGuide, LidScreenWidget.cpp:3313-3348), while the coach is on (CoachOn: tips on, under
    // 8 turns learnt): every deck on the deck page, then PICK THIS DECK, then DEAL. A slow pulse (1.2 s) of the target's own
    // hover glow, never quite out: a deck tile's is a fill and a frame (:1855); PICK THIS DECK's and DEAL's a frame alone, 7 px
    // outside the filled button (:2615, :1963). Unreal's main menu has no glow to pulse (NEW GAME's is null, :1754, :3344).
    if (depth == 2 && lit && coach_on()) {
        std::vector<std::pair<ui::Rect, bool>> targets;   // the rect, and whether its glow is a fill and a frame
        for (const auto& b : lid_canvas_.buttons()) {
            if (b.id == hovered_btn_id_) continue;   // the hovered one already glows (the page's own hover look)
            if (b.id.rfind("deck_open_", 0) == 0) targets.push_back({ b.rect, true });
            else if (b.id == "deck_begin" || b.id == "map_play") targets.push_back({ { b.rect.x - 7, b.rect.y - 7, b.rect.w + 14, b.rect.h + 14 }, false });
        }
        const float pulse = settings_.reduced_motion ? 0.8f : 0.35f + 0.65f * (0.5f + 0.5f * std::sin(elapsed_sec_ * 2.0f * glm::pi<float>() / 1.2f));
        // lid::lit_box: a faint green fill (41 / 255) and the lit frame (#CFFFE2, 3 px).
        const glm::vec4 frame_col(0.62f, 1.0f, 0.76f, pulse * alpha), fill(0.040f, 1.0f, 0.246f, 41.0f / 255.0f * pulse * alpha);
        const render::TextureId solid = lid_solid_canvas_.texture_id();
        for (const auto& [r, filled] : targets) {
            if (filled) quad(sub(r, 1, 1, 0.5f), solid, fill);
            quad(sub({ r.x, r.y, r.w, 3 }, 1, 1, 0.5f), solid, frame_col);
            quad(sub({ r.x, r.y + r.h - 3, r.w, 3 }, 1, 1, 0.5f), solid, frame_col);
            quad(sub({ r.x, r.y + 3, 3, r.h - 6 }, 1, 1, 0.5f), solid, frame_col);
            quad(sub({ r.x + r.w - 3, r.y + 3, 3, r.h - 6 }, 1, 1, 0.5f), solid, frame_col);
        }
    }
    // The ticker scrolling inside its bar (NativeTick, LidScreenWidget.cpp:3307): the bar's window onto the line twice over, at
    // 90 px a second; with the page's last groups (it is built last).
    if (depth == 1 && lid_ticker_.scroll && lid_typed() >= 0.95f && lid_ticker_canvas_.texture_id() != render::kInvalidTexture && lid_ticker_.span > 0.0f) {
        const float tw = static_cast<float>(lid_ticker_canvas_.width()), th = static_cast<float>(lid_ticker_canvas_.height());
        const float off = std::fmod(elapsed_sec_ * 90.0f, lid_ticker_.span);   // as Unreal's, whatever REDUCED MOTION: a line that stood still couldn't be read
        render::FxQuadDraw td;
        td.model = sub(lid_ticker_.bar, 1, 1, 0.5f).model_matrix();
        td.main_tex = lid_ticker_canvas_.texture_id();
        td.mode = render::kFxUiQuad;
        td.color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
        td.params.x = -1.0f;   // painted onto nothing: premultiplied
        td.uv_rect = { off / tw, 0.0f, lid_ticker_.bar.w / tw, std::min(1.0f, lid_ticker_.bar.h / th) };
        renderer_->submit_fx_quad(td);
    }
    // A pack's card turning up (TickPack, LidScreenWidget.cpp:3115-3120): its width |cos pi U| and its height 1 + 0.05 sin pi U
    // over 0.32 s, its back until half way and its face after; the page leaves its place empty meanwhile.
    if (depth == 2 && screen_ == XrScreen::PackReveal && pack_turning_ >= 0 && pack_turning_ < static_cast<int>(pack_rects_.size()) &&
        pack_turning_ < last_pack_cards_.Num()) {
        const float u = std::clamp((pack_clock_ - (0.35f + 0.6f * pack_turning_)) / 0.32f, 0.0f, 1.0f);
        const float sx = std::fabs(std::cos(glm::pi<float>() * u)), sy = 1.0f + 0.05f * std::sin(glm::pi<float>() * u);
        const render::TextureId tex = u < 0.5f ? pack_back_canvas_.texture_id() : card_faces_.get_card_face(last_pack_cards_[pack_turning_]);
        if (sx > 0.01f) quad(sub(pack_rects_[static_cast<size_t>(pack_turning_)], sx, sy, 0.5f), tex, glm::vec4(1.0f, 1.0f, 1.0f, alpha));
    }
    // Draft / Reward offer cards rendered natively at full 734x1024 mipmapped GPU resolution on the lid (Playtest 29).
    if (depth == 2 && lit && (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward)) {
        for (const auto& od : lid_offer_draws_) {
            const std::string face_key = ui::CardFaceCache::face_key(od.card);
            render::TextureId tex = card_faces_.card_back();
            if (!loader_.running() || page_paints_wait_ || handsim_mode_ || card_faces_.has_face(face_key)) {
                tex = card_faces_.get_card_face(od.card);
            } else {
                loader_.request_card_face(od.card, AssetLoader::Pri::Now, false);
            }
            const float ca = (static_cast<float>(od.alpha) / 255.0f) * alpha;
            if (ca > 0.004f) quad(sub(od.rect, 1.0f, 1.0f, 0.5f), tex, glm::vec4(1.0f, 1.0f, 1.0f, ca));
        }
    }
    // The hover preview, over the page (and its glow), proud of the glass so it pops cleanly in front of the offer cards.
    if (depth == 2 && lid_pv_.a > 0.0f && lid_pv_.tex != render::kInvalidTexture) {
        const auto& pv = lid_pv_;
        const bool pick_page = (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward);
        const float k = settings_.reduced_motion ? 1.0f : 0.92f + 0.08f * pv.in;
        const float pw = pick_page ? 580.0f : 516.0f, ph = pw * 1024.0f / 734.0f;
        const glm::vec2 tl = pv.at + pv.slide + glm::vec2(0.0f, settings_.reduced_motion ? 0.0f : 14.0f * (1.0f - pv.in));
        const ui::Rect r{ static_cast<int>(tl.x), static_cast<int>(tl.y), static_cast<int>(pw), static_cast<int>(ph) };
        WorldQuad q = sub(r, k, k, 0.5f);
        q.center += glass.normal * (pick_page ? 0.012f : 0.0005f);
        if (pv.swap < 1.0f && pv.old_tex != render::kInvalidTexture) quad(q, pv.old_tex, glm::vec4(1.0f, 1.0f, 1.0f, alpha * pv.a));
        q.center += glass.normal * 0.0004f;
        quad(q, pv.tex, glm::vec4(1.0f, 1.0f, 1.0f, alpha * pv.a * (pv.old_tex != render::kInvalidTexture ? pv.swap : 1.0f)));
    }
}

// The lid's glass in its layers (ULidScreenWidget::ApplyPower, LidScreenWidget.cpp:3264-3294; BriefcaseMenu.cpp:842-846).
//  - SCREEN ON: the glass warms up over the first 0.2 of the boot; then the page's groups type in one after another, in
//    the order the page built them, group i showing once min(Boot, RetypeT) reaches 0.2 + 0.8 i / N. The glass itself (depth
//    0) is no group: it is there from the warm-up. A group is drawn as its part of its layer (UiCanvas::groups); two
//    groups of a layer that overlap show together, at the first one's time, so no pixel is drawn twice.
//  - SCREEN OFF: every depth squeezes to a bright line (Collapse 0-0.6: height x lerp(1, 0.01)), and the line, on the glass,
//    shrinks to a dot (0.6-1: width x lerp(1, 0.012)), #CFFFE2 at the squeeze's opacity.
void WarlokXrGame::render_lid_screen() {
    const float power = case_ready_ ? lid_screen_power() : 1.0f;
    if (power <= 0.0f) return;
    render::FxQuadDraw d;
    d.mode = render::kFxUiQuad;
    if (!case_ready_) {   // the engine's own lid page, flat (no case)
        d.model = lid_screen_quad().model_matrix();
        d.main_tex = lid_canvas_.texture_id();
        if (d.main_tex != render::kInvalidTexture) renderer_->submit_fx_quad(d);
        return;
    }
    const bool on = case_want_open_;
    const float collapse = on ? 0.0f : 1.0f - power;
    const float squeeze = std::clamp(collapse / 0.6f, 0.0f, 1.0f), shrink = std::clamp((collapse - 0.6f) / 0.4f, 0.0f, 1.0f);
    const float alpha = on ? std::clamp(power / 0.2f, 0.0f, 1.0f) : 1.0f;
    const float typed = on ? lid_typed() : 1.0f;
    const float cw = static_cast<float>(lid_canvas_.width()), ch = static_cast<float>(lid_canvas_.height());
    // The page's groups, merged where two of one layer overlap; each with the time it types in.
    struct G { int depth; ui::Rect r; float at; };
    std::vector<G> groups;
    const auto& built = lid_canvas_.groups();
    if (typed < 1.0f && !built.empty()) {
        const float n = static_cast<float>(std::max<size_t>(1, built.size()));
        for (size_t i = 0; i < built.size(); ++i) groups.push_back({ built[i].depth, built[i].rect, 0.2f + 0.8f * static_cast<float>(i) / n });
        auto overlap = [](const ui::Rect& a, const ui::Rect& b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; };
        for (bool merged = true; merged;) {
            merged = false;
            for (size_t a = 0; a < groups.size() && !merged; ++a) {
                for (size_t b = a + 1; b < groups.size() && !merged; ++b) {
                    if (groups[a].depth != groups[b].depth || !overlap(groups[a].r, groups[b].r)) continue;
                    ui::Rect& r = groups[a].r;
                    const ui::Rect& o = groups[b].r;
                    const int x0 = std::min(r.x, o.x), y0 = std::min(r.y, o.y), x1 = std::max(r.x + r.w, o.x + o.w), y1 = std::max(r.y + r.h, o.y + o.h);
                    r = { x0, y0, x1 - x0, y1 - y0 };
                    groups[a].at = std::min(groups[a].at, groups[b].at);
                    groups.erase(groups.begin() + static_cast<long>(b));
                    merged = true;
                }
            }
        }
    }
    const ui::UiCanvas* layer[4] = { &lid_glass_canvas_, &lid_words_canvas_, &lid_canvas_, &lid_float_canvas_ };
    for (int k = 0; k < 4 && collapse < 0.6f; ++k) {
        WorldQuad q = lid_layer_quad(k);
        q.height *= 1.0f + (0.01f - 1.0f) * squeeze;   // the squeeze, about the glass's middle
        render::FxQuadDraw ld = d;
        ld.main_tex = layer[k]->texture_id();
        ld.color = { 1.0f, 1.0f, 1.0f, alpha };
        if (k > 0) ld.params.x = -1.0f;   // the clear layers' pixels are premultiplied (fx_quad.frag)
        const bool drawable = ld.main_tex != render::kInvalidTexture && !layer[k]->blank();
        if (drawable && (k == 0 || typed >= 1.0f || !lid_canvas_.layered())) {
            ld.model = q.model_matrix();
            if (typed < 1.0f && !lid_canvas_.layered()) {   // WARLOK_LID_FLAT (one canvas, no groups): six bands from the top
                ld.clip_v = static_cast<float>(std::clamp(1 + static_cast<int>((typed - 0.2f) / 0.8f * 6), 1, 6)) / 6.0f;
            }
            renderer_->submit_fx_quad(ld);
        } else if (drawable) {
            if (groups.empty()) {   // no groups known (painted without the painter): six bands from the top
                ld.model = q.model_matrix();
                ld.clip_v = static_cast<float>(std::clamp(1 + static_cast<int>((typed - 0.2f) / 0.8f * 6), 1, 6)) / 6.0f;
                renderer_->submit_fx_quad(ld);
            }
            for (const G& g : groups) {
                if (g.depth != k || typed < g.at) continue;
                WorldQuad gq = q;
                const float gw = g.r.w / cw * q.width, gh = g.r.h / ch * q.height;
                gq.center = q.center + q.right * ((g.r.x + g.r.w * 0.5f) / cw - 0.5f) * q.width - q.up * ((g.r.y + g.r.h * 0.5f) / ch - 0.5f) * q.height;
                gq.width = gw;
                gq.height = gh;
                ld.model = gq.model_matrix();
                ld.uv_rect = { g.r.x / cw, g.r.y / ch, g.r.w / cw, g.r.h / ch };
                renderer_->submit_fx_quad(ld);
            }
        }
        // What moves over a depth (the carets, the map's beat, the hover preview, the coach's pulse, a pack's card turning):
        // not while the screen goes off.
        if (collapse <= 0.0f) {
            if (lid_canvas_.layered()) render_lid_motion(q, alpha, k);
            else if (k == 2) { render_lid_motion(q, alpha, 1); render_lid_motion(q, alpha, 2); }   // WARLOK_LID_FLAT: all over the one page
        }
    }
    // The collapse's bright line on the glass (Beam, LidScreenWidget.cpp:1356, 3281-3286): 8 px tall across the middle.
    if (collapse > 0.0f && collapse < 1.0f) {
        WorldQuad b = lid_layer_quad(0);
        b.center += b.normal * 0.0003f;
        b.width *= 1.0f + (0.012f - 1.0f) * shrink;
        b.height *= 8.0f / ch;
        render::FxQuadDraw bd = d;
        bd.model = b.model_matrix();
        bd.main_tex = lid_solid_canvas_.texture_id();
        bd.color = glm::vec4(0.812f, 1.0f, 0.886f, squeeze);   // #CFFFE2
        if (bd.main_tex != render::kInvalidTexture) renderer_->submit_fx_quad(bd);
    }
}

// --- The case's liftable parts (BriefcaseMenu.cpp:255-342) -------------------------------------------------------------
// Each part's home is its socket on the base; a hand moves it as a whole (case_hands.cpp), and render_case draws it, and
// all that rides on it (a stack's chips, the map's felts), where case_part_world says it is.

glm::mat4 WarlokXrGame::case_part_home_ue(int part) const {
    static const char* const kSocket[kPartCount] = { "", "Deck", "Hero", "Chips25", "Chips10", "Chips5", "Chips1", "Map" };
    if (part <= kPartNone || part >= kPartCount) return case_base_ue();
    return case_base_ue() * socket_matrix(mat_lib_.socket(kMeshBase, kSocket[part]));
}

glm::mat4 WarlokXrGame::case_part_world(int part, const glm::mat4& home_engine) const {
    if (part <= kPartNone || part >= kPartCount) return home_engine;
    const auto& st = case_parts_[part];
    if (!st.lifted && st.back_t <= 0.0f) return home_engine;
    const float sc = glm::length(glm::vec3(home_engine[0]));   // the part's own scale: the hand only moves and turns it
    return glm::translate(glm::mat4(1.0f), st.cur.pos) * glm::mat4_cast(st.cur.rot) * glm::scale(glm::mat4(1.0f), glm::vec3(sc));
}

// Its bounds in the world, as Unreal's component Bounds: the mesh's box where the part is now; a chip stack's as tall as
// its chips. False for a stack with no chips (it can't be taken).
bool WarlokXrGame::case_part_box(int part, glm::vec3& mn, glm::vec3& mx) const {
    static const char* const kMesh[kPartCount] = { "", "SM_Brief_Deck", "SM_Brief_Hero", "SM_Brief_Chip25", "SM_Brief_Chip10",
                                                   "SM_Brief_Chip5", "SM_Brief_Chip1", "SM_Brief_Map" };
    if (!case_ready_ || part <= kPartNone || part >= kPartCount) return false;
    glm::vec3 umn(-1.0f), umx(1.0f);
    if (!mat_lib_.ue_bounds(std::string("meshes/WarlokChess/Menu/Briefcase/") + kMesh[part] + ".glb", umn, umx)) return false;
    // Unreal cm in the mesh's space -> the mesh's own metres: (x, y, z) -> (x, z, y) / 100 (gltf_to_ue backwards).
    glm::vec3 gmn = glm::vec3(umn.x, umn.z, umn.y) * 0.01f, gmx = glm::vec3(umx.x, umx.z, umx.y) * 0.01f;
    if (part >= kPartChips25 && part <= kPartChips1) {
        int stacks[4]{};
        WarlokCore::ChipStacks(WarlokRun::IsRunActive(run_) ? run_.Tokens : WarlokRun::StartTokens(), stacks);
        const int n = std::min(stacks[part - kPartChips25], kMaxStack);
        if (n <= 0) return false;
        gmx.y += (n - 1) * kChipStep * 0.01f;   // the chips stand along the socket's Z, the mesh's Y
    }
    const glm::mat4 w = case_part_world(part, case_to_engine(case_part_home_ue(part)));
    mn = glm::vec3(1e9f);
    mx = glm::vec3(-1e9f);
    for (int k = 0; k < 8; ++k) {
        const glm::vec3 c((k & 1) ? gmx.x : gmn.x, (k & 2) ? gmx.y : gmn.y, (k & 4) ? gmx.z : gmn.z);
        const glm::vec3 p = glm::vec3(w * glm::vec4(c, 1.0f));
        mn = glm::min(mn, p);
        mx = glm::max(mx, p);
    }
    return true;
}

// PartNear (BriefcaseMenu.cpp:270-285): the part whose bounds are nearest a point, within `radius_m`, while the case is open
// and still. kPartNone when none.
int WarlokXrGame::case_part_near(const glm::vec3& p, float radius_m) const {
    if (!case_want_open_ || case_open_t_ < kOpenSeconds) return kPartNone;
    int best = kPartNone;
    float best_d2 = radius_m * radius_m;
    for (int i = kPartNone + 1; i < kPartCount; ++i) {
        glm::vec3 mn, mx;
        if (!case_part_box(i, mn, mx)) continue;
        const glm::vec3 d = glm::max(glm::max(mn - p, glm::vec3(0.0f)), p - mx);
        const float d2 = glm::dot(d, d);
        if (d2 <= best_d2) { best_d2 = d2; best = i; }
    }
    return best;
}

} // namespace warlok::game
