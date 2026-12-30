#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/log.h"
#include "xr/hand_filter.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kTableTopY = 0.77f;

glm::mat4 normalized_mesh_matrix(const render::Mesh* m, const glm::vec3& pos, float yaw_rad,
                                 float target_height_m, float target_footprint_m = 0.0f) {
    glm::vec3 ext = m ? (m->bounds_max - m->bounds_min) : glm::vec3(1.0f);
    float s = 1.0f;
    if (target_footprint_m > 0.0f) {
        const float horiz = std::max({ ext.x, ext.z, 0.001f });
        s = target_footprint_m / horiz;
    } else {
        const float h = std::max(ext.y, 0.001f);
        s = target_height_m / h;
    }
    glm::vec3 bcenter = m ? glm::vec3(0.5f * (m->bounds_min.x + m->bounds_max.x),
                                      m->bounds_min.y,
                                      0.5f * (m->bounds_min.z + m->bounds_max.z))
                          : glm::vec3(0.0f);
    glm::mat4 mat(1.0f);
    mat = glm::translate(mat, pos);
    mat = glm::rotate(mat, yaw_rad, glm::vec3(0, 1, 0));
    mat = glm::scale(mat, glm::vec3(s));
    mat = glm::translate(mat, -bcenter);
    return mat;
}

} // namespace

glm::vec3 WarlokXrGame::table_origin() const {
    return glm::vec3(0.0f, kTableTopY, 0.0f) + settings_.table_offset;
}

// A square's centre on the tile tops (ChessBoard.cpp:579-583): board-local ((X - 3) x 116, (Y - 3) x 116, 12.5) uu,
// turned with the turntable. Y = 0 is the player's near row; X = 0 is on the player's right (+X is their left).
glm::vec3 WarlokXrGame::board_square_world(int bx, int by, float y_offset) const {
    const glm::vec4 w = board_to_world() * glm::vec4((bx - 3) * 116.0f, (by - 3) * 116.0f, 12.5f, 1.0f);
    return glm::vec3(w) + glm::vec3(0.0f, y_offset, 0.0f);
}

bool WarlokXrGame::world_to_board_square(const glm::vec3& wp, int& out_bx, int& out_by) const {
    const glm::vec4 b = glm::inverse(board_to_world()) * glm::vec4(wp, 1.0f);
    const int bx = static_cast<int>(std::floor(b.x / 116.0f + 3.5f));
    const int by = static_cast<int>(std::floor(b.y / 116.0f + 3.5f));
    if (bx < 0 || bx >= 7 || by < 0 || by >= 7) return false;
    out_bx = bx;
    out_by = by;
    return true;
}

WorldQuad WarlokXrGame::lid_screen_quad() const {
    // On the case: the press layer of the layered glass, 1.6 cm in front of it (BriefcaseMenu.cpp:426 "Screen =
    // ScreenLayers[DPress]": the pointer, the hit tests and a pulled card's slot are all on it).
    if (case_ready_) return lid_layer_quad(2);
    WorldQuad q;
    q.center = table_origin() + glm::vec3(0.0f, 0.305f, -0.145f);
    q.width = 0.60f;
    q.height = 0.356f;
    const float tilt = glm::radians(-11.0f);
    q.right = { 1, 0, 0 };
    q.up = { 0, std::cos(tilt), -std::sin(tilt) };
    q.normal = { 0, std::sin(tilt), std::cos(tilt) };
    return q;
}

WorldQuad WarlokXrGame::near_tablet_quad() const {
    return tablet_quad(static_cast<float>(tablet_canvas_.height()) / static_cast<float>(std::max(1u, tablet_canvas_.width())));
}

WorldQuad WarlokXrGame::duel_hud_quad() const {
    WorldQuad q;
    q.center = table_origin() + glm::vec3(0.0f, 0.31f, -0.29f);
    q.width = 0.58f;
    q.height = 0.165f;
    const float tilt = glm::radians(-12.0f);
    q.right = { 1, 0, 0 };
    q.up = { 0, std::cos(tilt), -std::sin(tilt) };
    q.normal = { 0, std::sin(tilt), std::cos(tilt) };
    return q;
}

WorldQuad WarlokXrGame::placer_bar_quad() const {
    WorldQuad q;
    q.width = 0.50f;
    q.height = q.width * 300.0f / 960.0f;
    if (placer_.anchor_valid && last_seat_valid_) {
        // The row rides in front of the head (TickPlaques): where its anchor is in the room, facing the eye, upright.
        q.center = last_seat_.point(placer_.anchor);
        const glm::vec3 eye = last_seat_.point(last_raw_head_pos_);
        glm::vec3 n = eye - q.center;
        n = glm::length(n) > 1e-3f ? glm::normalize(n) : glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec3 r = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), n);
        r = glm::length(r) > 1e-3f ? glm::normalize(r) : glm::vec3(1.0f, 0.0f, 0.0f);
        q.normal = n;
        q.right = r;
        q.up = glm::normalize(glm::cross(n, r));
        return q;
    }
    // Before the head has a pose (and in a still): over the table's near edge, tilted to the seat.
    q.center = table_origin() + glm::vec3(0.0f, 0.24f, 0.08f);
    const float tilt = glm::radians(-20.0f);
    q.right = { 1, 0, 0 };
    q.up = { 0, std::cos(tilt), -std::sin(tilt) };
    q.normal = { 0, std::sin(tilt), std::cos(tilt) };
    return q;
}

WorldQuad WarlokXrGame::menu_plaque_quad() const {
    // Physical brass MENU plaque resting on the player's free-hand side of the felt (G6 + D8 mirrored!)
    WorldQuad q;
    q.center = table_origin() + glm::vec3(0.34f * side_sign(), 0.046f, 0.235f);
    q.width = 0.115f;
    q.height = 0.052f;
    const float tilt = glm::radians(42.0f); // Positive tilt => normal faces UP & toward seated eyes!
    q.right = { 1, 0, 0 };
    q.up = { 0, std::cos(tilt), -std::sin(tilt) };
    q.normal = { 0, std::sin(tilt), std::cos(tilt) };
    return q;
}

// The inspect view's details plaque (duel_details.cpp render_inspect): 15 cm wide right of the point, facing the eye.
WorldQuad WarlokXrGame::inspect_card_quad() const {
    WorldQuad q;
    q.width = 0.15f;
    q.height = q.width * 900.0f / 800.0f;
    q.center = inspect_at_ + inspect_right_ * (q.width * 0.5f + 0.006f);
    q.normal = glm::normalize(fan_eye_ - q.center);
    glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
    q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    return q;
}

// hand_card_quad: the fan's layout lives with the cards (duel_cards.cpp).

void WarlokXrGame::sync_duel_visuals(float dt) {
    // The pieces are attached to the board (ChessBoard.cpp:722-724): when the wheel turns they turn with it, rigidly.
    if (turntable_angle_ != last_tt_angle_) {
        const float d = turntable_angle_ - last_tt_angle_;
        const glm::vec3 c = board_square_world(3, 3, 0.0f);
        const glm::mat3 r = glm::mat3(glm::rotate(glm::mat4(1.0f), -d, glm::vec3(0, 1, 0)));   // Unreal yaw +d = engine -d about +Y
        for (auto& kv : piece_vis_) {
            auto& v = kv.second;
            v.pos = c + r * (v.pos - c);
            v.start_pos = c + r * (v.start_pos - c);
            v.target_pos = c + r * (v.target_pos - c);
            v.yaw += d;
            v.target_yaw += d;
        }
        last_tt_angle_ = turntable_angle_;
    }
    std::unordered_map<std::string, bool> alive;
    for (int32 i = 0; i < duel_.Pieces.Num(); ++i) {
        const auto& p = duel_.Pieces[i];
        const std::string pid = ui::fstr_to_utf8(p.Id);
        alive[pid] = true;
        const glm::vec3 goal = board_square_world(p.X, p.Y, 0.0f); // the tile top (warlok.UnitFloat 0)
        const float goal_yaw = (p.Owner == 0 ? 3.14159f : 0.0f) + turntable_angle_;

        auto it = piece_vis_.find(pid);
        if (it == piece_vis_.end()) {
            AnimatedPieceVisual v;
            v.piece_id = pid;
            piece_look(p, v); // Unreal's figure, size and materials (duel_board.cpp)
            v.arrive_t = settings_.reduced_motion ? 1.0f : 0.0f;
            v.start_pos = goal;
            v.pos = v.start_pos;
            v.target_pos = goal;
            v.move_t = 0.0f;
            v.move_dur = 0.24f;
            v.yaw = goal_yaw;
            v.target_yaw = goal_yaw;
            v.flip_angle = p.bFaceDown ? 3.14159f : 0.0f;
            piece_vis_.emplace(pid, std::move(v));
        } else {
            auto& v = it->second;
            v.target_yaw = goal_yaw;
            if (glm::length(v.target_pos - goal) > 0.005f) {
                v.start_pos = v.pos;
                v.target_pos = goal;
                v.move_t = 0.0f;
                v.move_dur = settings_.reduced_motion ? 0.01f : (0.24f / std::clamp(settings_.game_speed, 0.5f, 2.5f));
                v.animator.play(anim::FigureAnimState::Walk, 0.10f);
            }
            const float target_flip = p.bFaceDown ? 3.14159f : 0.0f;
            v.flip_angle = warlok::motion::exp_approach(v.flip_angle, target_flip, dt, 0.22f, settings_.reduced_motion);
        }
    }

    update_occlusion_duck();   // which pieces stand in the way of the square you aim at (PC:2981-3014)
    for (auto it = piece_vis_.begin(); it != piece_vis_.end(); ) {
        auto& v = it->second;
        if (!alive.count(it->first) && battle_.active && battle_.fight && !battle_.landed && (it->first == battle_.def_id || it->first == battle_.att_id)) {
            // A battle's fallen piece stays for the fight; the battle plays its defeat and its sink (duel_battle.cpp).
            v.is_dying = true;
            v.death_timer = 0.0f;
            v.animator.update(dt, 0.0f);
            ++it;
            continue;
        }
        if (!alive.count(it->first)) {
            if (!v.is_dying) {
                v.is_dying = true;
                v.death_timer = 0.0f;
                v.animator.play(anim::FigureAnimState::Defeat, 0.10f);
            }
            v.death_timer += dt;
            v.animator.update(dt, 0.0f);
            if (v.death_timer > 0.65f) {
                it = piece_vis_.erase(it);
                continue;
            }
            ++it;
            continue;
        }

        float walk_spd = 0.0f;
        if (v.move_t < 1.0f) {
            v.move_t = std::min(1.0f, v.move_t + dt / std::max(v.move_dur, 0.01f));
            const float e = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, v.move_t);
            v.pos = glm::mix(v.start_pos, v.target_pos, e);
            walk_spd = glm::length(v.target_pos - v.start_pos) / std::max(v.move_dur, 0.01f);
            if (v.move_t >= 1.0f && v.animator.state() == anim::FigureAnimState::Walk) {
                v.animator.play(anim::FigureAnimState::Idle, 0.16f);
            }
        } else {
            v.pos = v.target_pos;
        }

        if ((v.animator.state() == anim::FigureAnimState::Attack || v.animator.state() == anim::FigureAnimState::Hit) &&
            v.animator.finished_once()) {
            v.animator.play(anim::FigureAnimState::Idle, 0.16f);
        }

        if (v.arrive_t < 1.0f) v.arrive_t = std::min(1.0f, v.arrive_t + dt / 0.32f);
        // OcclusionDuck: FInterpConstantTo at 7 a second (ChessPiece.cpp:1110-1113); reduced motion: at once.
        {
            const float goal = v.duck_want ? 1.0f : 0.0f;
            v.duck = settings_.reduced_motion ? goal : (goal > v.duck ? std::min(goal, v.duck + 7.0f * dt) : std::max(goal, v.duck - 7.0f * dt));
        }
        if (v.flash_timer > 0.0f) v.flash_timer = std::max(0.0f, v.flash_timer - dt);
        const bool sel = (selected_piece_id_ == v.piece_id);
        v.lift = warlok::motion::exp_approach(v.lift, sel ? 0.014f : 0.0f, dt, 0.14f, settings_.reduced_motion);
        v.yaw = warlok::motion::exp_approach(v.yaw, v.target_yaw, dt, 0.20f, settings_.reduced_motion);
        v.animator.update(dt, walk_spd);
        ++it;
    }

    tick_battle(dt);   // a battle's fight overrides its two pieces (duel_battle.cpp)

    // Smooth card hover & draw-from-deck flight (AGENTS.md: cards travel smoothly from deck to hand!)
    const int nh = duel_.Players[0].Hand.Num();
    if (static_cast<int>(hand_vis_.size()) != nh) {
        std::vector<HandCardVisual> next_vis(nh);
        for (int i = 0; i < nh; ++i) {
            const std::string cid = ui::fstr_to_utf8(duel_.Players[0].Hand[i].Id);
            next_vis[i].card_id = cid;
            bool existed = false;
            for (const auto& old : hand_vis_) {
                if (old.card_id == cid) { next_vis[i] = old; existed = true; break; }
            }
            if (!existed) next_vis[i].draw_t = settings_.reduced_motion ? 1.0f : 0.0f;
        }
        hand_vis_ = std::move(next_vis);
    }
    // Each card's place in the fan (Layout, CH:1324-1350): only the cards in it count (held and staged cards have left it),
    // eased at Unreal's K 16 (a fast start and a soft landing in about 0.2 s), so the fan closes over a gap and opens for a
    // card coming back (B8). A new card takes its place at once (it flies in from the deck).
    {
        int nf = 0;
        std::vector<int> slot(static_cast<size_t>(nh), -1);
        for (int i = 0; i < nh; ++i) {
            const bool out = i == dragging_card_idx_ || staged_slot(duel_.Players[0].Hand[i].Id) >= 0;
            if (!out) slot[static_cast<size_t>(i)] = nf++;
        }
        const float scale = nf > 5 ? glm::mix(1.0f, 5.4f / static_cast<float>(nf), 0.85f) : 1.0f;
        const float a = settings_.reduced_motion ? 1.0f : 1.0f - std::exp(-16.0f * dt);
        for (int i = 0; i < nh; ++i) {
            auto& v = hand_vis_[static_cast<size_t>(i)];
            const int fi = slot[static_cast<size_t>(i)];
            if (fi < 0) continue;   // out of the fan: it keeps the place it had, and eases from there when it comes back
            const float u = (static_cast<float>(fi) - (nf - 1) * 0.5f) * scale;
            if (!v.fan_set) { v.fan_u = u; v.fan_k = static_cast<float>(fi); v.fan_set = true; continue; }
            v.fan_u += (u - v.fan_u) * a;
            v.fan_k += (static_cast<float>(fi) - v.fan_k) * a;
        }
    }
    // Cards played on their way to their squares (spend_cards): 0.35 s.
    for (auto it = spent_cards_.begin(); it != spent_cards_.end(); ) {
        it->t += dt / 0.35f;
        if (it->t >= 1.0f) it = spent_cards_.erase(it);
        else ++it;
    }
    const WarlokCore::FRailStep rail = rail_step();
    for (int i = 0; i < nh; ++i) {
        // The card under the fingertip leans out fully; the one nearest a fingertip that isn't touching yet leans out 0.45 of
        // that (Layout's HoverTarget, CH:1324: ApproachLean), so it never covers the card beside it as a hand comes in.
        const float target_h = (i == hovered_hand_idx_) ? ((fan_pick_touch_ || capture_hover_card_ == i) ? 1.0f : 0.45f) : 0.0f;
        hand_vis_[i].hover = warlok::motion::exp_approach(hand_vis_[i].hover, target_h, dt, 0.14f, settings_.reduced_motion);
        if (hand_vis_[i].draw_t < 1.0f) {
            hand_vis_[i].draw_t = std::min(1.0f, hand_vis_[i].draw_t + dt / 0.26f);
        }
        // A card let go glides back to its place over 0.26 s (card_glide, duel_cards.cpp).
        if (hand_vis_[i].ret_t < 1.0f) hand_vis_[i].ret_t = std::min(1.0f, hand_vis_[i].ret_t + dt / 0.26f);
        // On rails the lesson's own cards wear the gold rim while they wait in the fan, and nothing else does
        // (WarlokXRCardHand.cpp:3521-3530): in 160 ms, out 120 ms.
        const bool lesson_card = rail.IsLesson() && rail.IsCardLesson() && rail.Cards.Contains(i) && i != dragging_card_idx_ &&
                                 staged_slot(duel_.Players[0].Hand[i].Id) < 0;
        const float rim_goal = lesson_card ? 1.0f : 0.0f;
        float& rim = hand_vis_[i].rim;
        rim = settings_.reduced_motion ? rim_goal : rim + (rim_goal - rim) * (1.0f - std::exp(-4.6f * dt / (rim_goal > 0.0f ? 0.16f : 0.12f)));
        if (std::fabs(rim - rim_goal) < 0.01f) rim = rim_goal;
    }

    for (auto it = flying_chips_.begin(); it != flying_chips_.end(); ) {
        it->t += dt / it->dur;
        if (it->t >= 1.0f) it = flying_chips_.erase(it);
        else ++it;
    }
    for (auto it = shards_.begin(); it != shards_.end(); ) {
        it->life += dt;
        it->vel.y -= 1.4f * dt;
        it->pos += it->vel * dt;
        if (it->life >= it->max_life) it = shards_.erase(it);
        else ++it;
    }
}

// --- The XR set from Unreal's level (2026-12-04) --------------------------------------------------------------
// engine/tools/cook_materials.py places XR_Tabletop's actors in engine space with the board top at Unreal's 0.76 m
// over the floor and the board centre at x = z = 0. The engine's own table placement (offset, yaw) moves the whole set.

namespace {
constexpr float kUnrealBoardTopY = 0.76f; // TableHeightMeters (WarlokXRGameMode)
}

void WarlokXrGame::load_level_set() {
    level_draws_.clear();
    if (!mat_lib_.loaded()) return;
    for (const auto& lm : mat_lib_.level_meshes()) {
        if (!lm.visible) continue;
        const render::MeshId id = mesh_mgr_->load_glb(lm.mesh);
        if (id == render::kInvalidMesh) continue;
        const bool hall = lm.actor.rfind("XRHall3D", 0) == 0 || lm.actor.rfind("XRSprite", 0) == 0;
        level_draws_.push_back({ id, &lm, hall });
    }
    if (const auto* sky = mat_lib_.level_light("SkyLightComponent")) {
        if (!sky->cubemap.empty()) env_tex_ = tex_mgr_->load_hdr_equirect(sky->cubemap, env_sh9_, &env_mips_);
    }
    // The duel room's dome: Unreal uses its engine sphere (UVs: u around, v from the top), seen from inside.
    {
        std::vector<render::Vertex> v;
        std::vector<uint32_t> idx;
        const int seg = 64, rings = 32;
        for (int r = 0; r <= rings; ++r) {
            const float vv = static_cast<float>(r) / rings;
            const float th = vv * 3.14159265f;
            for (int sgi = 0; sgi <= seg; ++sgi) {
                const float uu = static_cast<float>(sgi) / seg;
                const float ph = uu * 6.2831853f;
                render::Vertex vx;
                vx.pos = glm::vec3(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)) * 0.5f;
                vx.normal = -glm::normalize(vx.pos);
                vx.uv0 = vx.uv1 = glm::vec2(uu, vv);
                v.push_back(vx);
            }
        }
        for (int r = 0; r < rings; ++r) {
            for (int sgi = 0; sgi < seg; ++sgi) {
                const uint32_t a = r * (seg + 1) + sgi, b = a + seg + 1;
                idx.insert(idx.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
        }
        m_duel_dome_ = mesh_mgr_->create_mesh(v, idx);
    }
    // The dome starts closing just outside the whole hall (EnsureDuelRoom: RoomFarR = max(1.5 near, the hall box's
    // farthest corner x 1.02)), so its first frames hide nothing.
    {
        const glm::vec3 centre(0.0f, 0.477f, 0.0f);
        float far_r = 0.0f;
        for (const auto& ld : level_draws_) {
            if (!ld.hall) continue;
            const render::Mesh* m = mesh_mgr_->get(ld.mesh);
            if (!m) continue;
            for (int k = 0; k < 8; ++k) {
                const glm::vec3 corner((k & 1) ? m->bounds_max.x : m->bounds_min.x, (k & 2) ? m->bounds_max.y : m->bounds_min.y,
                                       (k & 4) ? m->bounds_max.z : m->bounds_min.z);
                far_r = std::max(far_r, glm::length(glm::vec3(ld.src->model * glm::vec4(corner, 1.0f)) - centre));
            }
        }
        room_far_r_ = std::max(1.5f * (6720.0f / 2030.0f), far_r * 1.02f);
    }
    duel_dome_mat_ = { mat_lib_.find("/Game/WarlokChessXR/Environment/DuelRoom/MI_XRDuelSmoke.MI_XRDuelSmoke") };
    duel_floor_mat_ = { mat_lib_.find("/Game/WarlokChessXR/Environment/DuelRoom/MI_XRDuelFloor.MI_XRDuelFloor") };
    WARLOK_LOG_INFO("Level set: %zu meshes from %s, sky %s", level_draws_.size(), "XR_Tabletop",
                    env_tex_ != render::kInvalidTexture ? "loaded" : "missing");
}

void WarlokXrGame::apply_level_lighting(render::SceneLighting& light) const {
    if (!mat_lib_.loaded()) return;
    const glm::mat4 place = glm::translate(glm::mat4(1.0f), table_origin() - glm::vec3(0.0f, kUnrealBoardTopY, 0.0f)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(settings_.table_yaw_deg), glm::vec3(0, 1, 0));
    if (const auto* spot = mat_lib_.level_light("SpotLightComponent")) {
        light.lamp_pos = glm::vec3(place * glm::vec4(spot->pos, 1.0f));
        light.lamp_dir = glm::normalize(glm::vec3(place * glm::vec4(spot->dir, 0.0f)));
        light.lamp_color = spot->color * spot->intensity_1m;
        light.lamp_cos_inner = std::cos(glm::radians(spot->inner_cone_deg));
        light.lamp_cos_outer = std::cos(glm::radians(spot->outer_cone_deg));
        light.lamp_radius = spot->radius_m;
    }
    if (const auto* sky = mat_lib_.level_light("SkyLightComponent")) {
        light.sky_intensity = sky->intensity;
    }
    // The fake light's other inputs (UpdateFakeLight, WarlokXRPlayerController.cpp:1392-1492). The level has no
    // directional light; in a duel the board's SunLight is one (look 1: board-space forward (0.533, -0.308, -0.788),
    // 2.2 lux, colour (1, 0.86, 0.62); ChessBoard.cpp:1737-1740). Without it M_XRSetFakeLit keeps its defaults:
    // SunDir (0.3, -0.4, 0.87), SunColor (1, 0.9, 0.8); Unreal directions map to the engine as (-x, z, -y).
    const bool board_sun = screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult;
    const glm::mat3 yaw = glm::mat3(place);
    if (board_sun) {
        const glm::vec3 sun_col = glm::vec3(1.0f, 0.86f, 0.62f) * 2.2f;
        light.fake[0] = glm::vec4(glm::normalize(yaw * glm::vec3(0.533f, 0.788f, -0.308f)), 1.0f);
        light.sun_dir = glm::vec3(light.fake[0]); // the pieces' shadows (Unreal's one CSM cascade) fall from the board sun
        light.fake[1] = glm::vec4(sun_col, 0.0f);
        light.fake[2] = glm::vec4(sun_col * std::min(2.2f, 4.0f) / 2.2f, 0.15f);
    } else {
        light.fake[0] = glm::vec4(glm::normalize(yaw * glm::vec3(-0.3f, 0.87f, 0.4f)), 0.0f);
        light.fake[1] = glm::vec4(0.0f);
        light.fake[2] = glm::vec4(1.0f, 0.9f, 0.8f, 0.15f);
    }
    // The pool: centred under the spot, radius (spot height over the room floor) x tan(outer cone), colour x 0.6.
    if (const auto* spot = mat_lib_.level_light("SpotLightComponent")) {
        const float floor_y = 0.236f; // the set's floor (the hall actor) above the real floor, at WorldToMeters 2030
        const float pool_r = std::max(0.01f, (spot->pos.y - floor_y) * std::tan(glm::radians(std::clamp(spot->outer_cone_deg, 1.0f, 80.0f))));
        light.fake[3] = glm::vec4(spot->color * 0.6f, pool_r);
    }
    for (int i = 0; i < 9; ++i) light.sky_sh9[i] = env_sh9_[i];
    light.ue_from_world = glm::inverse(place * ue::to_engine());
    light.env_tex = env_tex_;
    light.env_mips = static_cast<float>(env_mips_);
}

bool WarlokXrGame::hall_visible() const {
    // warlok.XR.DuelRoom 2 (Unreal's default): the hall shows on the title screens only; once a run begins the dark
    // duel room stands in (WarlokXRPlayerController.cpp WantsDuelRoom).
    // Unreal asks whether the run has begun (its phase isn't Title); here the title's own pages show the hall, and a deck's
    // cards, settings or credits do too unless a run is under way (opened from the next table or the cashier).
    if (screen_ == XrScreen::Title || screen_ == XrScreen::DeckPick || screen_ == XrScreen::TablePlacement) return true;
    if (screen_ == XrScreen::DeckView || screen_ == XrScreen::Settings || screen_ == XrScreen::Credits) {
        return !WarlokRun::IsRunActive(run_) || (screen_ == XrScreen::DeckView && deck_view_from_pick_);
    }
    return false;
}

void WarlokXrGame::render_level_set(const xr::XrFrameInput& input) {
    const glm::mat4 place = glm::translate(glm::mat4(1.0f), table_origin() - glm::vec3(0.0f, kUnrealBoardTopY, 0.0f)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(settings_.table_yaw_deg), glm::vec3(0, 1, 0));
    // The hall shows until the duel room's dome has closed in around the table (beyond the dome it is hidden behind it).
    const bool show_hall = room_blend_ < 1.0f && !input.passthrough_active;
    // The set's own hourglass hides while the duel's stands on the wheel (WarlokXRDuelControls.cpp:1727).
    const bool duel_hourglass = screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult;
    for (const auto& ld : level_draws_) {
        if (ld.hall && !show_hall) continue;
        renderer_->set_draw_category(ld.hall ? render::Renderer::kCatHall : render::Renderer::kCatSet);
        if (duel_hourglass && ld.src->mesh.find("SM_XRHourglass") != std::string::npos) continue;
        render::DrawItem d;
        d.mesh = ld.mesh;
        d.model = place * ld.src->model;
        d.use_mesh_materials = true;
        d.material_overrides = &ld.src->materials;
        d.cast_shadow = !ld.hall && ld.src->cast_shadow;
        renderer_->submit_mesh(d);
    }
    renderer_->set_draw_category(render::Renderer::kCatOther);
}

void WarlokXrGame::render_environment(const xr::XrFrameInput& input) {
    const glm::vec3 to = table_origin();

    if (!level_draws_.empty()) {
        render_level_set(input);
        // Once a run begins Unreal swaps the hall for the dark duel room (EnsureDuelRoom,
        // WarlokXRPlayerController.cpp:909-1000). Sized from SM_XRTable's bounds: R = 80 cm x 14 = 1120 uu; the dome
        // (radius 6 R) is centred on the table's box, the floor (6 R square) sits 2.5 uu over the hall floor.
        // In engine metres at WorldToMeters 2030: R6 = 3.310 m, box centre 0.477 m, floor 0.2371 m.
        const bool room = room_blend_ > 0.0f && !input.passthrough_active;
        renderer_->set_draw_category(render::Renderer::kCatRoom);
        if (room && m_duel_dome_ != render::kInvalidMesh && duel_dome_mat_[0] >= 0 && duel_floor_mat_[0] >= 0) {
            const glm::mat4 place = glm::translate(glm::mat4(1.0f), to - glm::vec3(0.0f, kUnrealBoardTopY, 0.0f));
            // TickDuelRoom: the dome draws in from just outside the hall to 6 R, eased in and out over 1.4 s; the floor grows
            // with it. Opening plays it back.
            const float u = std::clamp(room_blend_, 0.0f, 1.0f);
            const float e = u < 0.5f ? 2.0f * u * u : 1.0f - 2.0f * (1.0f - u) * (1.0f - u); // InterpEaseInOut, exponent 2
            constexpr float kNear = 6720.0f / 2030.0f;
            const float rd = room_far_r_ + (kNear - room_far_r_) * e;
            const float kR6 = kNear * std::max(0.03f, e);
            render::DrawItem dome;
            dome.mesh = m_duel_dome_;
            dome.model = place * glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.477f, 0.0f)) *
                         glm::scale(glm::mat4(1.0f), glm::vec3(2.0f * rd));
            dome.use_mesh_materials = true;
            dome.material_overrides = &duel_dome_mat_;
            renderer_->submit_mesh(dome);
            render::DrawItem floor;
            floor.mesh = mesh_mgr_->unit_xz_quad();
            floor.model = place * glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.2371f, 0.0f)) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(kR6, 1.0f, kR6));
            floor.use_mesh_materials = true;
            floor.material_overrides = &duel_floor_mat_;
            renderer_->submit_mesh(floor);
        } else if (room) {
            if (t_duel_backdrop_ != render::kInvalidTexture) {
                render::FxQuadDraw sm;
                sm.model = glm::translate(glm::mat4(1.0f), to + glm::vec3(0.0f, 0.65f, -1.55f)) *
                           glm::scale(glm::mat4(1.0f), glm::vec3(3.4f, 1.9f, 1.0f));
                sm.main_tex = t_duel_backdrop_;
                sm.aux_tex = t_duel_backdrop_;
                sm.mode = render::kFxDuelSmoke;
                sm.color = {0.26f, 0.18f, 0.28f, 0.72f};
                renderer_->submit_fx_quad(sm);
            }
            if (t_duel_floor_ != render::kInvalidTexture) {
                render::FxQuadDraw fl;
                fl.model = glm::translate(glm::mat4(1.0f), glm::vec3(to.x, 0.005f, to.z)) *
                           glm::scale(glm::mat4(1.0f), glm::vec3(3.6f, 1.0f, 3.6f));
                fl.main_tex = t_duel_floor_;
                fl.mode = render::kFxDuelFloor;
                fl.color = {0.52f, 0.48f, 0.45f, 0.85f};
                fl.xz_plane = true;
                renderer_->submit_fx_quad(fl);
            }
        }
        return;
    }

    if (!input.passthrough_active) {
        if (m_hall3d_ != render::kInvalidMesh) {
            render::DrawItem d;
            d.mesh = m_hall3d_;
            d.model = glm::translate(glm::mat4(1.0f), glm::vec3(to.x, 0.0f, to.z));
            d.mode = (t_hall_lightmap_ != render::kInvalidTexture) ? render::kMatHallBaked : render::kMatPropPbr;
            d.albedo_override = tex_mgr_->load("textures/WarlokChessXR/Environment/Hall3D/T_H3D_Damask.png", true);
            d.orm_override = t_hall_lightmap_;
            d.base_color = {0.26f, 0.21f, 0.22f, 1.0f};
            d.rim_strength = 0.18f;
            renderer_->submit_mesh(d);
        }
        if (m_hall3d_props_ != render::kInvalidMesh) {
            render::DrawItem d;
            d.mesh = m_hall3d_props_;
            d.model = glm::translate(glm::mat4(1.0f), glm::vec3(to.x, 0.0f, to.z));
            d.mode = render::kMatPropPbr;
            d.base_color = {0.38f, 0.30f, 0.22f, 1.0f};
            d.rough_scale = 0.62f;
            d.metallic = 0.45f;
            renderer_->submit_mesh(d);
        }
        if (m_hall3d_glow_ != render::kInvalidMesh) {
            render::DrawItem d;
            d.mesh = m_hall3d_glow_;
            d.model = glm::translate(glm::mat4(1.0f), glm::vec3(to.x, 0.0f, to.z));
            d.mode = render::kMatUnlit;
            d.base_color = {1.0f, 0.84f, 0.48f, 1.0f};
            d.rim_color = {1.0f, 0.76f, 0.35f};
            d.rim_strength = 1.4f;
            renderer_->submit_mesh(d);
        }

        // Atmospheric Duel Smoke backdrop during Duels (M_PR_DuelSmoke!)
        if ((screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult) && t_duel_backdrop_ != render::kInvalidTexture) {
            render::FxQuadDraw sm;
            sm.model = glm::translate(glm::mat4(1.0f), to + glm::vec3(0.0f, 0.65f, -1.55f)) *
                       glm::scale(glm::mat4(1.0f), glm::vec3(3.4f, 1.9f, 1.0f));
            sm.main_tex = t_duel_backdrop_;
            sm.aux_tex = t_duel_backdrop_;
            sm.mode = render::kFxDuelSmoke;
            sm.color = {0.26f, 0.18f, 0.28f, 0.72f};
            renderer_->submit_fx_quad(sm);
        }

        if (t_duel_floor_ != render::kInvalidTexture) {
            render::FxQuadDraw fl;
            fl.model = glm::translate(glm::mat4(1.0f), glm::vec3(to.x, 0.005f, to.z)) *
                       glm::scale(glm::mat4(1.0f), glm::vec3(3.6f, 1.0f, 3.6f));
            fl.main_tex = t_duel_floor_;
            fl.mode = render::kFxDuelFloor;
            fl.color = {0.52f, 0.48f, 0.45f, 0.85f};
            fl.xz_plane = true;
            renderer_->submit_fx_quad(fl);
        }
    }

    // Mahogany & Baize Warlok Tabletop
    if (m_table_ != render::kInvalidMesh) {
        const auto* tm = mesh_mgr_->get(m_table_);
        render::DrawItem t;
        t.mesh = m_table_;
        t.model = normalized_mesh_matrix(tm, glm::vec3(to.x, 0.0f, to.z), glm::radians(settings_.table_yaw_deg), kTableTopY);
        t.mode = render::kMatPropPbr;
        t.albedo_override = t_table_wood_;
        t.rough_scale = 0.48f;
        renderer_->submit_mesh(t);
    }

    render::DrawItem felt;
    felt.mesh = mesh_mgr_->unit_box();
    felt.model = glm::translate(glm::mat4(1.0f), to + glm::vec3(0, 0.002f, 0)) *
                 glm::rotate(glm::mat4(1.0f), glm::radians(settings_.table_yaw_deg), glm::vec3(0, 1, 0)) *
                 glm::scale(glm::mat4(1.0f), glm::vec3(0.76f, 0.004f, 0.62f));
    felt.mode = render::kMatPropPbr;
    felt.albedo_override = t_baize_;
    felt.base_color = {0.14f, 0.34f, 0.24f, 1.0f};
    felt.rough_scale = 0.92f;
    renderer_->submit_mesh(felt);
}

void WarlokXrGame::render_briefcase_and_hub(const xr::XrFrameInput& input) {
    renderer_->set_draw_category(render::Renderer::kCatCase);
    if (case_ready_) {
        render_case(input);
        return;
    }
    const glm::vec3 to = table_origin();

    if (m_brief_base_ != render::kInvalidMesh) {
        const auto* bm = mesh_mgr_->get(m_brief_base_);
        render::DrawItem b;
        b.mesh = m_brief_base_;
        b.model = normalized_mesh_matrix(bm, to + glm::vec3(0.0f, 0.005f, 0.02f), 0.0f, 0.0f, 0.56f);
        b.mode = render::kMatPropPbr;
        b.albedo_override = t_leather_;
        b.base_color = {0.22f, 0.17f, 0.15f, 1.0f};
        b.rough_scale = 0.55f;
        b.cast_shadow = true;
        renderer_->submit_mesh(b);
    }

    if (m_brief_lid_ != render::kInvalidMesh) {
        const auto* lm = mesh_mgr_->get(m_brief_lid_);
        const float open_rad = -glm::radians(104.0f * briefcase_lid_open_);
        glm::mat4 hinge = glm::translate(glm::mat4(1.0f), to + glm::vec3(0.0f, 0.055f, -0.17f)) *
                          glm::rotate(glm::mat4(1.0f), open_rad, glm::vec3(1, 0, 0));
        render::DrawItem l;
        l.mesh = m_brief_lid_;
        l.model = hinge * normalized_mesh_matrix(lm, glm::vec3(0, 0, 0.17f), 0.0f, 0.0f, 0.56f);
        l.mode = render::kMatPropPbr;
        l.albedo_override = t_leather_;
        l.base_color = {0.20f, 0.14f, 0.12f, 1.0f};
        l.rough_scale = 0.52f;
        renderer_->submit_mesh(l);
    }

    // Breathing glowing START button on shut briefcase (G13!)
    if (screen_ == XrScreen::Title && m_brief_start_ != render::kInvalidMesh) {
        const float breathe = 0.003f * std::sin(elapsed_sec_ * 3.0f);
        render::DrawItem sb;
        sb.mesh = m_brief_start_;
        sb.model = normalized_mesh_matrix(mesh_mgr_->get(m_brief_start_),
                                          to + glm::vec3(0.0f, 0.068f + breathe, 0.12f), 0.0f, 0.0f, 0.095f);
        sb.mode = render::kMatPropPbr;
        sb.base_color = {0.12f, 0.62f, 0.30f, 1.0f};
        sb.metallic = 0.25f;
        sb.rough_scale = 0.40f;
        sb.rim_color = {0.28f, 0.96f, 0.50f};
        sb.rim_strength = 0.55f + 0.25f * std::sin(elapsed_sec_ * 3.0f);
        renderer_->submit_mesh(sb);
    }

    // Open briefcase interior props: 3D Floor Map & Brass Cashier Shutter (rolls up in Cashier!)
    if (briefcase_lid_open_ > 0.65f) {
        if (m_brief_map_ != render::kInvalidMesh) {
            render::DrawItem mp;
            mp.mesh = m_brief_map_;
            mp.model = normalized_mesh_matrix(mesh_mgr_->get(m_brief_map_), to + glm::vec3(0.0f, 0.024f, 0.02f), 0.0f, 0.0f, 0.24f);
            mp.mode = render::kMatPropPbr;
            mp.base_color = {0.24f, 0.18f, 0.14f, 1.0f};
            mp.rough_scale = 0.65f;
            renderer_->submit_mesh(mp);
        }
        if (m_brief_shutter_ != render::kInvalidMesh) {
            const float shutter_y = (screen_ == XrScreen::Shop) ? 0.055f : 0.025f;
            render::DrawItem sh;
            sh.mesh = m_brief_shutter_;
            sh.model = normalized_mesh_matrix(mesh_mgr_->get(m_brief_shutter_), to + glm::vec3(0.17f, shutter_y, 0.02f), 0.0f, 0.0f, 0.14f);
            sh.mode = render::kMatPropPbr;
            sh.albedo_override = t_brass_;
            sh.base_color = {0.78f, 0.64f, 0.32f, 1.0f};
            sh.metallic = 0.72f;
            sh.rough_scale = 0.36f;
            renderer_->submit_mesh(sh);
        }
    }

    // Physical chip stacks resting in/beside briefcase
    int stacks[4]{};
    WarlokCore::ChipStacks(WarlokRun::IsRunActive(run_) ? run_.Tokens : 100, stacks);
    static const glm::vec4 kChipColors[4] = {
        {0.18f, 0.42f, 0.24f, 1.0f}, {0.20f, 0.34f, 0.68f, 1.0f},
        {0.78f, 0.18f, 0.20f, 1.0f}, {0.88f, 0.84f, 0.76f, 1.0f},
    };
    for (int d = 0; d < 4; ++d) {
        const int count = std::min(stacks[d], 10);
        for (int k = 0; k < count; ++k) {
            render::DrawItem ch;
            ch.mesh = (m_chips_[d] != render::kInvalidMesh) ? m_chips_[d] : mesh_mgr_->unit_cylinder();
            glm::vec3 cp = to + glm::vec3(-0.32f + d * 0.042f, 0.008f + k * 0.0045f, 0.14f);
            ch.model = (m_chips_[d] != render::kInvalidMesh)
                           ? normalized_mesh_matrix(mesh_mgr_->get(m_chips_[d]), cp, k * 0.3f, 0.0045f)
                           : (glm::translate(glm::mat4(1.0f), cp) * glm::scale(glm::mat4(1.0f), glm::vec3(0.036f, 0.004f, 0.036f)));
            ch.mode = render::kMatPropPbr;
            ch.base_color = kChipColors[d];
            ch.rough_scale = 0.60f;
            ch.cast_shadow = (k == count - 1);
            renderer_->submit_mesh(ch);
        }
    }
}

void WarlokXrGame::render_duel_tabletop(const xr::XrFrameInput& input) {

    // 1-3. The board as Unreal builds it: turntable, surround, slabs and highlights (duel_board.cpp).
    renderer_->set_draw_category(render::Renderer::kCatBoard);
    render_board();
    const std::string active_pid = !dragging_piece_id_.empty() ? dragging_piece_id_ : selected_piece_id_;

    // 4. The pieces as Unreal draws them (duel_board.cpp render_pieces).
    renderer_->set_draw_category(render::Renderer::kCatFigures);
    render_pieces(active_pid);
    renderer_->set_draw_category(render::Renderer::kCatProps);

    // 5. The card rest, the decks and (below) the fan as Unreal's card hand places them (duel_cards.cpp).

    // 6, 8, 9. The table props as Unreal places them: hourglass, chip racks, MENU plaque, the fusion drawer (duel_props.cpp).
    // Table cards (decks, fan, held card) draw BEFORE the floating prop signs (render_prop_signs) so the deck's top card
    // quad and cards on the table can never overdraw sign_tray_ or other table labels (Playtest 29).
    if (screen_ == XrScreen::Duel) {
        render_props();   // 3D props, drawer cards, fused stack, result card
        renderer_->set_draw_category(render::Renderer::kCatCards);
        render_table_cards();
        renderer_->set_draw_category(render::Renderer::kCatProps);
        render_prop_signs();
        renderer_->set_draw_category(render::Renderer::kCatCards);
        render_card_detail(input.dt);
        if (!battle_.active && !pause_open_) render_words_plate(input.dt);
        render_battle_intro(input.dt);
        render_battle_fx();
        render_plates(input.dt);
        render_move_marker();
    } else {
        render_duel_end();
    }

    // 10. Flying Win-Pot / Damage Chips, Spell Cast Floating Card + Pillar, and Death Shards
    // The chips in flight are the racks' own chips (SM_LPChip*, table scale 14), tumbling on their arc.
    {
        const glm::mat4 place = set_place();
        const glm::mat4 to_ue = glm::inverse(place * ue::to_engine());
        for (const auto& fc : flying_chips_) {
            if (fc.t < 0.0f) continue;   // still waiting its delay
            const float e = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, fc.t);
            glm::vec3 p = glm::mix(fc.start, fc.end, e);
            p.y += 0.062f * 4.0f * e * (1.0f - e);   // 9 table cm x 4E(1 - E)
            render::DrawItem ch;
            ch.mesh = props_.chip[std::clamp(fc.denom_idx, 0, 3)];
            if (ch.mesh == render::kInvalidMesh) continue;
            ch.model = ue::model(place, ue::trs(glm::vec3(to_ue * glm::vec4(p, 1.0f)), ue::rot(glm::normalize(glm::vec3(1.0f, 0.3f, 0.0f)), glm::degrees(fc.t * 9.0f)), glm::vec3(14.0f)));
            ch.use_mesh_materials = true;
            renderer_->submit_mesh(ch);
        }
    }

    // A spell's light is its pillar and the cast card (duel_plates.cpp).

    for (const auto& sh : shards_) {
        const float fade = 1.0f - (sh.life / sh.max_life);
        render::DrawItem sd;
        sd.mesh = mesh_mgr_->unit_box();
        sd.model = glm::translate(glm::mat4(1.0f), sh.pos) *
                   glm::rotate(glm::mat4(1.0f), sh.life * 10.0f, glm::vec3(0.4f, 1.0f, 0.2f)) *
                   glm::scale(glm::mat4(1.0f), glm::vec3(sh.size * fade));
        sd.mode = render::kMatUnlit;
        sd.base_color = glm::vec4(sh.color, fade);
        sd.rim_color = sh.color;
        sd.rim_strength = 1.2f;
        sd.transparent = true;
        renderer_->submit_mesh(sd);
    }
}

void WarlokXrGame::render_world_panels(const xr::XrFrameInput& /*input*/) {
    auto emit = [&](const WorldQuad& q, render::TextureId tex) {
        if (tex == render::kInvalidTexture) return;
        render::FxQuadDraw d;
        d.model = q.model_matrix();
        d.main_tex = tex;
        d.mode = render::kFxUiQuad;
        d.color = {1.0f, 1.0f, 1.0f, 1.0f};
        renderer_->submit_fx_quad(d);
    };

    if (screen_ == XrScreen::TablePlacement) {
        // The placement step as a screen of its own (the hand sim and the stills): its words and plaques (case_hands.cpp).
    } else if (pause_page_shown()) {
        emit(tablet_quad(1080.0f / 1920.0f), pause_canvas_.texture_id());
        render_tablet_body(tablet_quad(1080.0f / 1920.0f));
    } else if (result_page_shown()) {
        emit(tablet_quad(1080.0f / 1920.0f), result_canvas_.texture_id());
        render_tablet_body(tablet_quad(1080.0f / 1920.0f));
    } else if (run_page_shown()) {
        emit(tablet_quad(1080.0f / 1920.0f), vs_canvas_.texture_id());
        render_tablet_body(tablet_quad(1080.0f / 1920.0f));
        if (screen_ == XrScreen::Dialogue && blink_canvas_.texture_id() != render::kInvalidTexture) {
            // The blinking diamond at the plate's corner (BlinkWidget: opacity 0.25 + 0.75 |sin(2.6 t)|, RunWidget.cpp:1804).
            render::FxQuadDraw d;
            d.model = tablet_sub_quad(1740 - 18, 990 - 18, 37, 37).model_matrix();
            d.main_tex = blink_canvas_.texture_id();
            d.mode = render::kFxUiQuad;
            d.color = { 1.0f, 1.0f, 1.0f, 0.25f + 0.75f * std::fabs(std::sin(elapsed_sec_ * 2.6f)) };
            renderer_->submit_fx_quad(d);
        }
    } else if (pause_open_ || (screen_ == XrScreen::PackReveal && !case_ready_)) {
        emit(near_tablet_quad(), tablet_canvas_.texture_id());
    } else if (screen_ == XrScreen::Duel) {
        // No floating panel in an XR duel: the props, signs and the teacher's words plate say it all.
    } else {
        // The lid screen on the case's glass, in its layers: its boot, its page typing in group by group, its collapse to a
        // line (briefcase_case.cpp render_lid_screen).
        render_lid_screen();
        if (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward || screen_ == XrScreen::Map || screen_ == XrScreen::Shop) {
            emit(menu_plaque_quad(), menu_plaque_canvas_.texture_id());
        }
        render_case_hands();   // a lid card pulled, a lifted part's label, a first-time tip (case_hands.cpp)
    }
    // The placement step's words and plaques, over whatever is up, and fading out after it closes (AWarlokXRPlacer::Step).
    if (placing() || placer_.words_a > 0.01f || placer_.plaque_a > 0.01f) render_placer();

    render_inspect();
}

void WarlokXrGame::render_teacher_hand(const xr::XrFrameInput& input) {
    if (m_teacher_hand_mesh_ == render::kInvalidMesh || !settings_.tips_enabled) return;
    bool show = false, duel = false;
    glm::vec3 target{0.0f}, toward{0.0f, 0.0f, -1.0f};
    if (screen_ == XrScreen::Title && !title_case_open_ && title_idle_timer_ > 10.0f) {
        show = true;
        target = (case_ready_ ? case_start_world() + glm::vec3(0.0f, 0.03f, 0.02f) : table_origin() + glm::vec3(0.0f, 0.09f, 0.14f)) +
                 glm::vec3(0.0f, 0.025f * std::sin(elapsed_sec_ * 3.5f), 0.0f);
    }
    float pinch = 0.15f, alpha = 0.30f, roll = 0.0f;
    if (!show && screen_ == XrScreen::Duel) {
        show = duel = teacher_duel(std::clamp(input.dt, 0.0f, 0.05f), target, toward, pinch, alpha, roll);
    }
    if (!show && case_ready_ && coach_on() && case_hands_active() && lid_typed() >= 1.0f && !lid_pull_.out && !lid_canvas_.hidden()) {
        // On the open case the gold hand pokes a new player's next target (WarlokXRDuelControls.cpp:1743-1762, the lid's guide:
        // PICK THIS DECK, then DEAL; a new player's NEW GAME on the main menu; never the decks): in from 11 cm, a press, and back,
        // a 1.8 s loop (WarlokXRTeacher.cpp:227-270 UpdateCase). Reduced motion: it rests on the target.
        std::string want;
        for (const char* id : { "deck_begin", "map_play" }) if (want.empty() && bot_shows(id)) want = id;
        if (want.empty() && screen_ == XrScreen::Title && !save_store_.has_saved_run() && confirm_action_.empty() && bot_shows("menu_new")) want = "menu_new";
        glm::vec3 at(0.0f), n(0.0f, 0.0f, 1.0f);
        // Where on it (GetActionCenter, LidScreenWidget.cpp:3212-3224): a wide button (wider than 3 times its height) at 92 %
        // across, so the hand and its ring leave its words readable; any other at its middle.
        bool have = false;
        for (const auto& p : want.empty() ? std::vector<ActivePanel>{} : active_panels()) {
            for (const auto& b : p.canvas->buttons()) {
                if (have || b.id != want || !b.enabled) continue;
                const float bx = b.rect.w > 3 * b.rect.h ? b.rect.x + b.rect.w * 0.92f : b.rect.x + b.rect.w * 0.5f;
                const float u = bx / static_cast<float>(p.canvas->width());
                const float v = (b.rect.y + b.rect.h * 0.5f) / static_cast<float>(p.canvas->height());
                at = p.quad.center + p.quad.right * ((u - 0.5f) * p.quad.width) + p.quad.up * ((0.5f - v) * p.quad.height);
                n = p.quad.normal;
                have = true;
            }
        }
        // Fade (TE:46-51): in over 220 ms, out over 120 ms, with the target.
        {
            const float goal = have ? 1.0f : 0.0f, dt = std::clamp(input.dt, 0.0f, 0.05f);
            coach_case_a_ = settings_.reduced_motion ? goal : coach_case_a_ + (goal - coach_case_a_) * (1.0f - std::exp(-4.6f * dt / (goal > coach_case_a_ ? 0.22f : 0.12f)));
        }
        if (have) {
            // A ring of light round the target (UpdateCase, TE:255-264): SM_XRRealmRing in (1, 0.78, 0.36), its peak 3.4 cm out
            // (the mesh's glow peaks at 7.8 of its 10 cm), 0.3 cm in front of the face, Intensity (1.2 + 0.8 pulse) x HandA.
            // The mesh is one 20 cm quad showing the first quarter of T_XRRealm_Glow, added (M_XRRealmGlow: BaseTex.r x Color x
            // Intensity). Drawn as that quad among the UI quads, after the lid's layers: as a blended mesh it went down before
            // them and the page's opaque button covered it (Unreal sorts it in front, 0.3 cm nearer than the page).
            static render::TextureId glow_tex = render::kInvalidTexture;
            if (glow_tex == render::kInvalidTexture) glow_tex = tex_mgr_->load("textures/WarlokChessXR/Environment/Realm/T_XRRealm_Glow.png", false);
            const bool still_ring = settings_.reduced_motion;
            const float pulse = still_ring ? 1.0f : 0.65f + 0.35f * std::sin(elapsed_sec_ * 2.0f * glm::pi<float>() / 1.2f);
            glm::vec3 r = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), n);
            r = glm::length(r) > 1e-4f ? glm::normalize(r) : glm::vec3(1.0f, 0.0f, 0.0f);
            const float side = 0.20f * 3.4f / 7.8f;   // the 20 cm quad at Rs
            glm::mat4 m(1.0f);
            m[0] = glm::vec4(r * side, 0.0f);
            m[1] = glm::vec4(glm::cross(n, r) * side, 0.0f);
            m[2] = glm::vec4(n, 0.0f);
            m[3] = glm::vec4(at + n * 0.003f, 1.0f);
            const float k = (1.2f + 0.8f * pulse) * coach_case_a_;
            if (glow_tex != render::kInvalidTexture && k > 0.004f) {
                render::FxQuadDraw ring;
                ring.model = m;
                ring.main_tex = glow_tex;
                ring.mode = render::kFxUiQuad;
                ring.color = glm::vec4(1.0f * k, 0.78f * k, 0.36f * k, 1.0f);
                ring.uv_rect = { 0.0f, 0.0f, 0.25f, 1.0f };
                ring.additive = true;
                renderer_->submit_fx_quad(ring);
            }
        }
        if (have) {
            const bool still = settings_.reduced_motion;
            const float t = still ? 0.7f : std::fmod(elapsed_sec_, 1.8f);
            const float in = 1.0f - std::pow(1.0f - std::clamp(t / 0.55f, 0.0f, 1.0f), 3.0f);
            const float back = std::clamp((t - 0.85f) / 0.45f, 0.0f, 1.0f);
            const float out_cm = glm::mix(11.0f, 0.6f, in) + 10.4f * back * back;
            const float a = still ? 1.0f : std::clamp(t / 0.2f, 0.0f, 1.0f) * (1.0f - std::clamp((t - 1.3f) / 0.3f, 0.0f, 1.0f));
            show = duel = a > 0.01f;   // posed as the duel's teacher is: the fingertip on the point, the fingers along the push
            target = at + n * (out_cm / 100.0f);
            toward = -n;
            pinch = 0.0f;
            alpha = 0.75f * a * coach_case_a_;
        }
    }
    if (!show) return;

    std::array<glm::vec3, xr::kHandJointCount> j{};
    std::array<float, xr::kHandJointCount> r{};
    if (duel) {
        // PoseHand (TE:160-181): the fingers toward the move and tipped 35 degrees down to the thing, the palm down; the
        // roll turns the hand about its fingers (the face-up lesson's turn-over, the hourglass's twist). The pinch, where
        // the index tip and the thumb meet, is on the point.
        glm::vec3 fwd(toward.x, 0.0f, toward.z);
        fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0.0f, 0.0f, -1.0f);
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::vec3 fingers = glm::normalize(fwd * std::cos(glm::radians(35.0f)) - up * std::sin(glm::radians(35.0f)));
        glm::vec3 back = glm::normalize(up - fingers * glm::dot(up, fingers));   // the back of the hand
        if (roll != 0.0f) back = glm::angleAxis(glm::radians(roll), fingers) * back;
        const glm::quat rot = glm::quat_cast(glm::mat3(glm::cross(fingers, back), back, -fingers));   // the hand's frame: -Z its fingers, +Y its back
        xr::synthesize_hand_joints(xr::kHandRight, glm::vec3(0.0f), rot, pinch, 0.0f, j, r);
        const glm::vec3 wrist = target - 0.5f * (j[xr::kJointIndexTip] + j[xr::kJointThumbTip]);
        for (auto& p : j) p += wrist;
    } else {
        const glm::quat rot = glm::angleAxis(glm::radians(-28.0f), glm::vec3(1, 0, 0));
        xr::synthesize_hand_joints(xr::kHandRight, target + glm::vec3(0.03f, 0.04f, 0.10f), rot, pinch, 0.0f, j, r);
    }
    render::build_procedural_hand_mesh(j, r, hand_verts_scratch_, hand_idx_scratch_);
    mesh_mgr_->update_dynamic_mesh(m_teacher_hand_mesh_, hand_verts_scratch_, hand_idx_scratch_);

    render::GhostHandDraw td;
    td.mesh = m_teacher_hand_mesh_;
    td.model = glm::mat4(1.0f);
    td.color = {1.0f, 0.66f, 0.16f, alpha}; // the teacher's gold (TE: (1, 0.66, 0.16), opacity 0.75)
    td.wrist_pos = j[xr::kJointWrist];
    td.hand_dir = glm::normalize(j[xr::kJointMiddleProx] - j[xr::kJointWrist]);
    td.fade_len = 0.045f;
    td.pinch_glow = 0.20f;
    renderer_->submit_ghost_hand(td);
}

void WarlokXrGame::render_hands(const xr::XrFrameInput& input) {
    // The fingertip bead (WarlokXRPawn.cpp:179, 522-533, 572-587; PC:2217-2245): a 1 cm bead on each live index fingertip
    // (where the fingers meet while they pinch). Ivory; gold at something it can press or pinch (a page, a card, a piece,
    // the hourglass, the MENU plaque, the drawer's pull); bright and a third larger while it presses, pinches or carries.
    // The change between them eases over 100 ms. None with a pointer ray: the ray shows where the hand points.
    for (int h = 0; h < 2 && !input.pointer_rays; ++h) {
        const auto& hand = input.hands[h];
        if (!hand.tracked) { bead_state_[h] = 0.0f; continue; }
        const glm::vec3 tip = !hand.joints_valid ? hand.pinch_pos : (hand.pinch_strength > 0.55f ? hand.pinch_pos : hand.index_tip);
        const bool duel = screen_ == XrScreen::Duel && !pause_open_ && !(inspect_active_ && inspect_piece_id_.empty());
        const bool holding_card = dragging_card_idx_ >= 0 || dragging_bundle_;
        const bool carrying = !dragging_piece_id_.empty() && piece_hand_ == h;
        // What the case's hands noted for this hand (hand_note: 2 a lid card pulled or a part lifted, 1 at one;
        // CaseHands->IsHolding / IsNear, PC:2220, 2233). A fist carrying the tablet by its bar is a fist: holding.
        const int noted = std::max(hand_note_[h], hand_note_prev_[h]);
        const bool holding = hand.pinch_down || hand.grasp_down || poke_[h].down || noted >= 2 ||
                             (duel && ((holding_card && card_hand_ == h) || carrying || drawer_hand_ == h || hg_hand_ == h || wheel_hand_ == h));
        bool near = poke_[h].over || noted >= 1;   // UpdatePoke: the fingertip is at a page (inside its frame, 4 cm behind to 5 cm in front)
        if (duel && !holding && !near) {
            const glm::vec3 to_menu = tip - (menu_plaque_world() - glm::vec3(0.0f, 0.0035f, 0.0f));
            const glm::vec3 to_hg = tip - hourglass_world();
            near = (glm::length(glm::vec2(to_menu.x, to_menu.z)) < 0.07f && std::fabs(to_menu.y) < 0.045f) ||
                   (glm::length(glm::vec2(to_hg.x, to_hg.z)) < 0.055f && std::fabs(to_hg.y) < 0.083f) ||
                   glm::length(tip - drawer_pull_world()) < 0.07f ||
                   (h == pick_hand() && fan_pick_idx_ >= 0);                                   // CardHand->IsHoveringWith
            if (!near && !holding_card && dh_[h].live) {                                       // a piece within reach, yours or theirs
                near = piece_at_hand(h, false, false, nullptr) != nullptr || piece_at_hand(h, false, true, nullptr) != nullptr;
            }
        }
        // At a page the page decides: gold over it, bright only while it is pressed, whatever else the hand does
        // (PC:2222-2227, UpdatePoke first). Elsewhere: bright while it holds, gold at something it can take.
        const float goal = poke_[h].over ? (poke_[h].down ? 2.0f : 1.0f) : (holding ? 2.0f : (near ? 1.0f : 0.0f));
        bead_state_[h] = settings_.reduced_motion ? goal : bead_state_[h] + (goal - bead_state_[h]) * (1.0f - std::exp(-4.6f * input.dt / 0.10f));
        const float s = bead_state_[h];
        const glm::vec3 idle(0.86f, 0.80f, 0.68f), gold(1.0f, 0.74f, 0.22f), hot(1.0f, 0.86f, 0.42f);
        const glm::vec3 col = s <= 1.0f ? glm::mix(idle, gold, s) : glm::mix(gold, hot, s - 1.0f);
        const float emissive = s <= 1.0f ? glm::mix(1.2f, 3.0f, s) : glm::mix(3.0f, 6.0f, s - 1.0f);
        render::DrawItem bead;
        bead.mesh = mesh_mgr_->unit_sphere();
        bead.model = glm::translate(glm::mat4(1.0f), tip) * glm::scale(glm::mat4(1.0f), glm::vec3(0.01f * (1.0f + 0.3f * std::max(0.0f, s - 1.0f))));
        // TintMesh (WarlokXRPawn.cpp:265-283): the engine's BasicShapeMaterial with Color x max(1, Emissive) as its base
        // colour, which a surface takes no brighter than 1: ivory, then a pale gold, then white. Drawn unlit here, in those
        // colours (lit by this room's lamps it came out grey in every state).
        bead.mode = render::kMatUnlit;
        bead.base_color = glm::vec4(glm::min(col * emissive, glm::vec3(1.0f)), 1.0f);
        renderer_->submit_mesh(bead);
    }
    for (int h = 0; h < 2; ++h) {
        const auto& hand = input.hands[h];
        if (!hand.tracked || !(hand.joints_valid || hand.joints_posed) || m_hand_mesh_[h] == render::kInvalidMesh) continue;

        render::build_procedural_hand_mesh(hand.joints, hand.radii, hand_verts_scratch_, hand_idx_scratch_);
        mesh_mgr_->update_dynamic_mesh(m_hand_mesh_[h], hand_verts_scratch_, hand_idx_scratch_);

        render::GhostHandDraw gd;
        gd.mesh = m_hand_mesh_[h];
        gd.model = glm::mat4(1.0f);
        gd.color = hand.pinch_down ? glm::vec4(0.96f, 0.80f, 0.38f, 0.42f)
                                   : glm::vec4(0.55f, 0.78f, 0.98f, 0.24f);
        gd.wrist_pos = hand.wrist_pos;
        gd.hand_dir = hand.hand_dir;
        gd.fade_len = 0.045f;
        gd.pinch_glow = hand.pinch_strength;
        renderer_->submit_ghost_hand(gd);
    }
}

} // namespace warlok::game
