// The duel's table props as Unreal places them (2026-12-04; docs/UNREAL_TABLE_SPEC.md section B): the hourglass on its
// stand turning over with the turn, the chip racks with their chips and signs, the turn dial and turn sign, the brass
// MENU plaque on the turntable and the fusion drawer in the plinth. Labels look like UWarlokXRLabelWidget.

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/motion.h"
#include "core/log.h"
#include "WarlokPlays.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kSetFloorZ = -1051.5f;   // table metres' origin
constexpr float kTmUu = 1400.0f;         // uu a table metre
constexpr float kS14 = 14.0f;            // AWarlokXRTable::SetScale
constexpr float kS20 = 20.3f;            // uu a real cm (WorldToMeters 2030)
constexpr float kHub = 0.739f;           // the turntable hub's top (table metres)

const ui::Color kGoldHi = ui::Color::hex(0xF0D890);
const ui::Color kGold = ui::Color::hex(0xB89848);
const ui::Color kAsh2 = ui::Color::hex(0xB8B8B4);
const ui::Color kIvory = ui::Color::hex(0xE7E7E4);
const ui::Color kRedHi = ui::Color::hex(0xE0454B);

glm::vec2 rot2(const glm::vec2& v, float deg) {
    const float c = std::cos(glm::radians(deg)), s = std::sin(glm::radians(deg));
    return { v.x * c - v.y * s, v.x * s + v.y * c };
}

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// The chip racks (DC:78-87, 1418-1438). A rack stands on the hub facing its owner; ChipSlot is a chip's place in the rack's
// own cm: on edge in its value's groove, the first just behind the front lip, each turned a little as real chips settle;
// past the 14 a groove shows, flat in towers of ten beside the rack's end (XR readiness G17).
constexpr int kRackMaxPerGroove = 14;
constexpr float kChipHcm = 0.34f;

glm::mat4 rack_matrix(const glm::vec2& sm, int side) {
    const glm::vec2 to_owner = glm::vec2(0.0f, side == 0 ? -0.84f : 0.84f) - sm;
    const float rack_yaw = glm::degrees(std::atan2(to_owner.y, to_owner.x)) - 90.0f;
    return ue::trs({ sm.x * kTmUu, sm.y * kTmUu, kSetFloorZ + kHub * kTmUu }, ue::rotator(0.0f, rack_yaw, 0.0f), glm::vec3(kS14));
}

glm::mat4 chip_slot(int d, int index, float drop_cm) {
    static const float kGrooveX[4] = { -6.9f, -2.3f, 2.3f, 6.9f };
    if (index >= kRackMaxPerGroove) {
        const int k = index - kRackMaxPerGroove;
        const float end = d < 2 ? -1.0f : 1.0f;   // 25s and 10s by the left end as the owner sits, 5s and 1s the right
        const float turn = static_cast<float>((k * 37 + d * 11) % 41) - 20.0f;
        return ue::trs({ end * (11.8f + static_cast<float>(k / 10) * 4.4f), 2.48f - 2.2f, static_cast<float>(k % 10) * kChipHcm + drop_cm }) * ue::rot({ 0, 0, 1 }, turn);
    }
    const float spin = static_cast<float>((index * 47 + d * 19) % 61 - 30);
    const float lean = static_cast<float>((index * 13 + d * 5) % 5 - 2);
    return ue::trs({ kGrooveX[d], 2.48f - 0.33f - static_cast<float>(index) * 0.342f, 2.52f + drop_cm }) * ue::rot({ 1, 0, 0 }, lean) *
           ue::rot({ 1, 0, 0 }, -90.0f) * ue::rot({ 0, 0, 1 }, spin) * ue::trs({ 0.0f, 0.0f, -0.165f });
}

} // namespace

// UpdateSeat (DC:1440-1556). When a seat's chips change: each chip that leaves is knocked out of the back of its roll and
// skids toward the middle of the table, tumbling, and fades (0.7 s, then 0.35 s out); change drops into its groove from 9 cm
// (+ 1.5 a chip) at 70 cm/s; a chip sound says which. The engraved number counts to the real one at max(9, 1.6 x the gap)
// chips a second. With reduced motion the chips and the number just change.
void WarlokXrGame::tick_seat_chips(float dt) {
    static uint32_t seed = 0x9E3779B9u;
    auto rnd = [](float a, float b) {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return a + (b - a) * static_cast<float>(seed % 10000u) / 10000.0f;
    };
    for (int side = 0; side < 2; ++side) {
        SeatChips& seat = seat_chips_[side];
        const int lp = std::max(0, duel_.Players[side].LP);
        if (lp != seat.shown_lp) {
            const bool first = seat.shown_lp < 0;
            int want[4]{};
            WarlokCore::ChipStacks(lp, want);
            const glm::vec2 home = side == 0 ? glm::vec2(0.035f * side_sign(), -0.405f) : glm::vec2(0.0f, 0.405f);
            const glm::mat4 rack = rack_matrix(on_wheel(home), side);
            int lost = 0;
            for (int d = 0; d < 4; ++d) {
                auto& roll = seat.drop[d];
                while (static_cast<int>(roll.size()) > want[d]) {
                    const int k = static_cast<int>(roll.size()) - 1;   // from the back of its roll, or the top of its tower
                    roll.pop_back();
                    ++lost;
                    if (first || settings_.reduced_motion) continue;
                    KnockedChip c;
                    const glm::mat4 at = rack * chip_slot(d, k, 0.0f);
                    c.pos = glm::vec3(at[3]);
                    c.rot0 = glm::mat4(glm::mat3(at) / kS14);
                    c.denom = d;
                    glm::vec2 toward = -glm::vec2(c.pos.x, c.pos.y);
                    toward = glm::length(toward) > 1e-3f ? glm::normalize(toward) : glm::vec2(0.0f, 1.0f);
                    const float out = rnd(55.0f, 90.0f);
                    c.vel = glm::vec3(toward.x * out + rnd(-15.0f, 15.0f), toward.y * out + rnd(-15.0f, 15.0f), rnd(60.0f, 110.0f)) * kS14;
                    knocked_chips_.push_back(c);
                }
                while (static_cast<int>(roll.size()) < want[d]) {
                    roll.push_back((first || settings_.reduced_motion) ? 0.0f : 9.0f + 1.5f * static_cast<float>(roll.size()));
                }
            }
            if (!first) {
                if (audio_) audio_->play_sfx(lost > 0 ? "S_CardPlace" : "S_UITick", lost > 0 ? 0.8f : 0.5f, lost > 0 ? 1.45f : 1.2f);
                WARLOK_LOG_INFO("WARLOK_XRDUEL seat %d chips %d -> %d (%d/%d/%d/%d in the rack, %d knocked out)", side, seat.shown_lp, lp,
                                want[0], want[1], want[2], want[3], settings_.reduced_motion ? 0 : lost);
            } else {
                seat.count_lp = static_cast<float>(lp);
            }
            seat.shown_lp = lp;
        }
        for (auto& roll : seat.drop) {
            for (float& d : roll) if (d > 0.0f) d = std::max(0.0f, d - dt * 70.0f);
        }
        const float gap = static_cast<float>(lp) - seat.count_lp;
        const float step = std::max(9.0f, std::fabs(gap) * 1.6f) * dt;
        seat.count_lp = (settings_.reduced_motion || std::fabs(gap) <= step) ? static_cast<float>(lp) : seat.count_lp + (gap > 0.0f ? step : -step);
    }
    // The chips knocked out: gravity (980 cm/s2), a small bounce on the board's frame (table metres 0.762), then a skid.
    const float top_z = kSetFloorZ + (0.70f + 0.062f) * kTmUu + kChipHcm * 0.5f * kS14;
    for (auto it = knocked_chips_.begin(); it != knocked_chips_.end();) {
        it->life += dt;
        it->vel.z -= 980.0f * kS14 * dt;
        it->pos += it->vel * dt;
        if (it->pos.z < top_z) {
            it->pos.z = top_z;
            it->vel.z = std::fabs(it->vel.z) * 0.25f;
            it->vel.x *= 0.7f;
            it->vel.y *= 0.7f;
        }
        if (it->life > 1.05f) it = knocked_chips_.erase(it);
        else ++it;
    }
}

glm::vec3 WarlokXrGame::tm_ue(const glm::vec2& xy, float z) const {
    return { xy.x * kTmUu, xy.y * kTmUu, kSetFloorZ + z * kTmUu };
}

// OnWheel (WarlokXRDuelControls.cpp:188-192): a home spot turned with the wheel about the table centre.
glm::vec2 WarlokXrGame::on_wheel(const glm::vec2& home_tm) const {
    return rot2(home_tm, glm::degrees(turntable_angle_));
}

// --- Labels ----------------------------------------------------------------------------------------------------

void WarlokXrGame::init_sign(XrSign& s, float wcm, int font_px, int w, int h, float plate_alpha) {
    s.wcm = wcm;
    s.font_px = font_px;
    s.draw_w = w;
    s.draw_h = h;
    s.plate_alpha = plate_alpha;
    s.ready = s.canvas.init(tex_mgr_, &fonts_, static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    s.text.clear();
    // Its plaque and words are drawn on the page painter's thread, as the pages are (ui/page_painter.h): refresh_canvases
    // takes in what that thread finished.
    s.canvas.set_painter(&page_painter_, "signs");
    if (std::find(signs_.begin(), signs_.end(), &s) == signs_.end()) signs_.push_back(&s);
}

// The label's look (WarlokXRCardHand.cpp:301-314, 444-481): a plaque of #0E0A08 at 0.954 (the turn sign 1.0), corner
// radius 20 px, a #C09852 rim of 3.5 px, padding (34, 12, 34, 14); Poppins SemiBold at 0.92 x FontPx with letter
// spacing 0.04 x FontPx, centred, wrapped at DrawW - 40.
void WarlokXrGame::paint_sign(XrSign& s, const std::string& text, ui::Color col) {
    const uint32_t key = (uint32_t(col.r) << 24) | (uint32_t(col.g) << 16) | (uint32_t(col.b) << 8) | col.a;
    if (!s.ready || (text == s.text && key == s.color)) return;
    s.text = text;
    s.color = key;
    auto& c = s.canvas;
    c.clear(ui::Color::rgba(0, 0, 0, 0));
    s.plate_w = s.plate_h = 0;
    if (text.empty()) { c.commit(); return; }
    int px = std::max(8, static_cast<int>(std::lround(0.92f * s.font_px)));
    float track = 0.04f * s.font_px;
    const float wrap = static_cast<float>(s.wrap_px > 0 ? s.wrap_px : s.draw_w - 40 - 68);   // UWarlokXRLabelWidget SetStyle's WrapPx
    // lines: the text's own breaks, then words wrapped greedily at the wrap width; the type steps down until they all fit
    // the sign's height (a long fusion line wraps to a fourth)
    std::vector<std::string> lines;
    for (;;) {
    lines.clear();
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find('\n', start);
        const std::string part = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        std::string cur;
        size_t i = 0;
        while (i <= part.size()) {
            size_t sp = part.find(' ', i);
            if (sp == std::string::npos) sp = part.size();
            const std::string word = part.substr(i, sp - i);
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && fonts_.measure_text_ex(ui::FontRole::Body, px, trial, track) > wrap) {
                lines.push_back(cur);
                cur = word;
            } else {
                cur = trial;
            }
            i = sp + 1;
        }
        lines.push_back(cur);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    const int line_h = fonts_.text_mask_size(ui::FontRole::Body, px, "Ag", track, 0).h;   // measured, not drawn
    if (px <= 14 || line_h * static_cast<int>(lines.size()) + 26 <= s.draw_h - 4) break;
    px = std::max(14, px - 3);
    track = 0.04f * px / 0.92f;
    }
    // Each line's box is measured here; its letters are rasterised where the sign is drawn (the page painter's thread:
    // the YOU WIN sign's 193 px letters took the frame thread 10 to 18 ms the first time).
    std::vector<ui::TextMask> masks;
    int mw = 0, lh = 0;
    for (const auto& l : lines) {
        masks.push_back(fonts_.text_mask_size(ui::FontRole::Body, px, l, track, 0));
        mw = std::max(mw, masks.back().w);
        lh = std::max(lh, masks.back().h);
    }
    const int pw = std::min(s.draw_w - 4, mw + 68), ph = std::min(s.draw_h - 4, lh * static_cast<int>(lines.size()) + 26);
    const int x0 = (s.draw_w - pw) / 2, y0 = (s.draw_h - ph) / 2;
    s.plate_w = pw;
    s.plate_h = ph;
    c.fill_rounded_rect({ x0, y0, pw, ph }, 20, ui::Color::hex(0x0E0A08, static_cast<uint8_t>(std::lround(255.0f * std::min(1.0f, s.plate_alpha)))));
    c.stroke_rounded_rect({ x0, y0, pw, ph }, 20, 4, ui::Color::hex(0xC09852));
    for (size_t i = 0; i < masks.size(); ++i) {
        c.draw_text_tracked(ui::FontRole::Body, px, lines[i], track, 0, (s.draw_w - masks[i].w) / 2, y0 + 12 + static_cast<int>(i) * lh, col);
    }
    c.commit();
    // A sign coming on show (not drawn last frame) shows nothing until its new words are in, never the words it held
    // before; one on show already keeps its words the frame or two the new ones take.
    if (s.unseen > 1) c.hide_until_painted();
    if (handsim_mode_ || page_paints_wait_) c.finish_paint();   // the hand sim and the stills do not run in real time
}

// A label at `at`, turned to the eye (MakeFromXZ(Eye - At, Up)), Wcm real centimetres wide.
void WarlokXrGame::draw_sign(XrSign& s, const glm::vec3& at, float alpha) {
    if (!s.ready || s.text.empty() || alpha <= 0.002f) return;
    s.unseen = 0;
    s.at = at;
    WorldQuad q;
    q.center = at;
    q.normal = glm::normalize(fan_eye_ - at);
    glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f) - q.normal * q.normal.y;
    up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0.0f, 0.0f, -1.0f);
    q.up = up;
    q.right = glm::normalize(glm::cross(up, q.normal));
    q.width = s.wcm / 100.0f;
    q.height = q.width * static_cast<float>(s.draw_h) / static_cast<float>(s.draw_w);
    render::FxQuadDraw fd;
    fd.model = q.model_matrix();
    fd.main_tex = s.canvas.texture_id();
    fd.mode = render::kFxUiQuad;
    fd.color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
    renderer_->submit_fx_quad(fd);
}

// --- Where the props are -----------------------------------------------------------------------------------------

// The hourglass's home (WarlokXRDuelControls.cpp:66, 516-524): (FreeSideX(-0.398), -0.145) on the wheel, your right
// with warlok.XR.HandSide 0; its pivot (the waist) at table metres z 0.842.
glm::vec3 WarlokXrGame::hourglass_world() const {
    const glm::vec2 hg = on_wheel({ -0.398f * side_sign(), -0.145f });
    return glm::vec3(set_place() * ue::to_engine() * glm::vec4(tm_ue(hg, 0.842f), 1.0f));
}

// The MENU plaque (WarlokXRTable.cpp:38-41, 861-896): (-0.155, -0.39) on the turntable at its hub top.
glm::vec3 WarlokXrGame::menu_plaque_world() const {
    const glm::vec2 sp = on_wheel({ -0.155f * side_sign(), -0.39f });
    return glm::vec3(set_place() * ue::to_engine() * glm::vec4(tm_ue(sp, kHub) + glm::vec3(0.0f, 0.0f, 1.3f * kS20), 1.0f));
}

// The rival's short name as the signs say it (WarlokDS::ShortName: the first word), in capitals.
static std::string rival_short(const WarlokRun::FRunState& run) {
    std::string who = upper(ui::fstr_to_utf8(FString(WarlokRun::CurrentNode(run).RivalName)));
    if (const size_t sp = who.find(' '); sp != std::string::npos) who = who.substr(0, sp);
    return who;
}

// The turn sign's words (WarlokXRDuelControls.cpp:1818-1905): the rival's turn by name; on yours the rails lesson's
// title, the coach's step (tips on), else "YOUR TURN · TURN k OF N" over what is left (WarlokCore::TurnLeft).
std::string WarlokXrGame::turn_sign_text(bool* rival) const {
    const int k = WarlokCore::TurnShown(duel_);
    const int n = WarlokCore::GTurnLimit;
    if (duel_.Current != 0) {
        if (rival) *rival = true;
        const std::string who = rival_short(run_);
        return (who.empty() ? std::string("RIVAL") : who) + "'S TURN  \xC2\xB7  TURN " + std::to_string(k) + " OF " + std::to_string(n);
    }
    if (rival) *rival = false;
    const WarlokCore::FTurnLeft left = WarlokCore::TurnLeft(duel_, 0);
    // During the guided tutorial, sign_words_ already shows the tutorial step cleanly — hide the duplicate turn sign.
    if (const auto rail = rail_step(); rail.IsLesson()) return {};
    const WarlokCore::ECoachStep step = coach_on() ? WarlokCore::CoachStep(left) : WarlokCore::ECoachStep::None;
    if (step != WarlokCore::ECoachStep::None) {
        const char* how = step == WarlokCore::ECoachStep::PlayCard ? "SET A CARD ON A LIT SQUARE"
                        : step == WarlokCore::ECoachStep::MoveUnits ? "MOVE A GOLD-MARKED MONSTER\nOR TURN THE HOURGLASS OVER"
                                                                     : "TURN THE HOURGLASS OVER";
        return "STEP " + std::to_string(static_cast<int>(step)) + " OF 3  \xC2\xB7  " +
               ui::fstr_to_utf8(FString(WarlokCore::CoachTitle(step))) + "\n" + how;
    }
    return "YOUR TURN  \xC2\xB7  TURN " + std::to_string(k) + " OF " + std::to_string(n) + "\n" + ui::fstr_to_utf8(left.CardWord()) +
           "  \xC2\xB7  " + ui::fstr_to_utf8(left.MovesWord()) +
           (left.NothingLeft() && helper_text_on() ? "\nTURN THE HOURGLASS OVER" : "");
}

// --- Per frame -------------------------------------------------------------------------------------------------------

void WarlokXrGame::tick_props(float dt) {
    // HgAngle eases with FInterpTo(..., 6) (:497-500, 1361-1388): upright on your turn, over on the rival's.
    // In the hand its roll follows the hand's (DC:502-507); a refused tap wobbles it 14 degrees and it springs back.
    const float hg_target = duel_.Current == 0 ? 0.0f : 180.0f;
    hg_wobble_ += (0.0f - hg_wobble_) * std::clamp(dt * 6.0f, 0.0f, 1.0f);
    if (hg_hand_ >= 0) hg_angle_ = hg_target + hg_delta_;
    else hg_angle_ += (hg_target + hg_wobble_ - hg_angle_) * std::clamp(dt * 6.0f, 0.0f, 1.0f);
    if (settings_.reduced_motion && hg_hand_ < 0) hg_angle_ = hg_target;

    // On rails the drawer slides open by itself once, as a burn or fusion lesson's turn begins (CH:3292-3307), so a new player
    // sees the beds instead of looking for the drawer; shut again by hand it stays shut.
    if (duel_.Current == 0 && !battle_.active && drawer_card_ids_.empty() && dragging_card_idx_ < 0 && !dragging_bundle_ && drawer_hand_ < 0) {
        const auto rail = rail_step();
        if ((rail.Lesson == WarlokCore::ERailLesson::Burn || rail.Lesson == WarlokCore::ERailLesson::Fusion) && rail.Turn != rail_drawer_turn_) {
            rail_drawer_turn_ = rail.Turn;
            if (!drawer_open_) {
                drawer_open_ = true;
                if (audio_) audio_->play_sfx("S_CardPlace", 0.45f, 0.9f);
                WARLOK_LOG_INFO("DRAWER opened by itself for the lesson of turn %d", rail.Turn + 1);
            }
        }
    }
    // The drawer slides to open or shut (FInterpTo 10, CH:3714-3718) unless a hand has it. Shut on staged cards, the fusion
    // is made: the flash at its front (0.8 s) and the stack floats over it; pulled open again, the cards go back to the beds.
    if (drawer_hand_ < 0) {
        const float goal = drawer_open_ ? 1.0f : 0.0f;
        drawer_slide_ = settings_.reduced_motion ? goal : drawer_slide_ + (goal - drawer_slide_) * std::clamp(dt * 10.0f, 0.0f, 1.0f);
        if (std::fabs(drawer_slide_ - goal) * 0.36f < 0.001f) drawer_slide_ = goal;   // at its end within a millimetre: there (CH:3719)
        drawer_shut_ = drawer_shut_ ? drawer_slide_ * 0.36f < 0.015f : drawer_slide_ * 0.36f <= 0.003f;   // CH:3728 (a hand's: update_prop_holds)
    }
    // The cards rise from their beds to the stack, and go back down to them, in a glide (card_glide), not a jump.
    auto glide_staged = [this](bool from_beds) {
        const auto& hand = duel_.Players[0].Hand;
        const int n = static_cast<int>(drawer_card_ids_.size());
        for (int s = 0; s < n; ++s) {
            for (int32 i = 0; i < hand.Num(); ++i) {
                if (ui::fstr_to_utf8(hand[i].Id) == drawer_card_ids_[static_cast<size_t>(s)]) {
                    card_return_from(i, from_beds ? bed_card_quad(std::min(s, 4)) : fusion_stack_quad(s, n), false);
                }
            }
        }
    };
    if (!fusion_stack_ready_ && !drawer_card_ids_.empty() && drawer_slide_ <= 0.0083f && !drawer_open_ && drawer_hand_ < 0) {
        fusion_stack_ready_ = true;
        glide_staged(true);
        drawer_flash_ = 1.0f;
        if (audio_) audio_->play_sfx(drawer_card_ids_.size() > 1 ? "S_Fusion" : "S_Summon", 0.7f);
        if (xr_session_) xr_session_->trigger_haptic(xr::kHandRight, 0.8f, 120.0f);
    }
    if (fusion_stack_ready_ && drawer_slide_ > 0.042f && !dragging_bundle_) {
        fusion_stack_ready_ = false;
        glide_staged(false);
    }
    drawer_flash_ = std::max(0.0f, drawer_flash_ - dt / 0.8f);
    // The result card (CH:3399-3461): shut on two or more cards that fuse, the card they make rises over the stack (in 220 ms,
    // a fast start and a soft landing) until you take it; out in 120 ms.
    {
        TArray<WarlokCore::FCard> tray;
        if (fusion_stack_ready_ && !dragging_bundle_ && drawer_card_ids_.size() >= 2) {
            for (const auto& id : drawer_card_ids_) {
                for (const auto& c : duel_.Players[0].Hand) if (ui::fstr_to_utf8(c.Id) == id) tray.Add(c);
            }
        }
        render::TextureId want = render::kInvalidTexture;
        if (tray.Num() >= 2) {
            if (loader_.running() && !page_paints_wait_ && !handsim_mode_) {
                ui::CardFaceCache::FaceSpec spec;
                if (card_faces_.fusion_face_spec(tray, spec)) {
                    want = card_faces_.face_if_ready(spec.key);
                    if (want == render::kInvalidTexture) loader_.request_fusion_face(tray, AssetLoader::Pri::Now, false);
                }
            } else {
                want = card_faces_.get_fusion_face(tray);
            }
        }
        if (want != render::kInvalidTexture && want != result_tex_) { result_tex_ = want; result_a_ = 0.0f; }   // a new result rises again
        const bool on = want != render::kInvalidTexture;
        result_a_ = settings_.reduced_motion ? (on ? 1.0f : 0.0f) : std::clamp(result_a_ + (on ? dt / 0.22f : -dt / 0.12f), 0.0f, 1.0f);
    }

    // The game's messages become toasts (DC:947-963), upper-case, the newest replacing the last.
    if (duel_banner_timer_ > 0.0f && duel_banner_text_ != last_banner_) {
        last_banner_ = duel_banner_text_;
        if (duel_banner_text_.rfind("VS ", 0) != 0) toast(upper(duel_banner_text_ + (duel_sub_text_.empty() ? "" : "\n" + duel_sub_text_)));
    }
    if (duel_banner_timer_ <= 0.0f) last_banner_.clear();
    // The ring (:337-354, 1399-1406): 0 not ready, 1.1 a fingertip at it, 0.75 + 0.35 sin 4t nothing left, else 0.3 + 0.15 sin 3t.
    const float t = world_sec_;   // the duel world's clock: still while paused
    const bool nothing_left = WarlokCore::TurnLeft(duel_, 0).NothingLeft();
    hg_ring_ = duel_.Current != 0 ? 0.0f : hg_hover_ ? 1.1f : nothing_left ? 0.75f + 0.35f * std::sin(4.0f * t) : 0.3f + 0.15f * std::sin(3.0f * t);
    // Labels fade in over 150 ms; the turn sign in 0.22 s and out 0.12 s.
    sign_turn_.alpha = std::min(1.0f, sign_turn_.alpha + dt / 0.22f);
    for (XrSign* s : { &sign_dial_, &sign_chip_num_[0], &sign_chip_num_[1], &sign_chip_sub_[0], &sign_chip_sub_[1], &sign_menu_ }) {
        s->alpha = settings_.reduced_motion ? 1.0f : std::min(1.0f, s->alpha + dt / 0.15f);
    }
    if (toast_t_ > 0.0f) toast_t_ = std::max(0.0f, toast_t_ - dt);
    tick_seat_chips(dt);
    // The drawer's slot glows (CH:2436-2455): the drawn-out drawer's beds are lit while a single card is held (0.28,
    // breathing; 0.8 with the card or the hand within the catch distance of a bed) and dim (0.15) under staged cards.
    // Eased over 120 ms: nothing pops.
    {
        const bool drawn = drawer_slide_ >= 0.9f;   // DrawerTakesCards (CH:3625-3628)
        const bool offer = dragging_card_idx_ >= 0 && !dragging_bundle_ && drawn && screen_ == XrScreen::Duel;
        bool near_tray = false;
        if (offer) {
            const glm::vec3 held = held_card_quad().center;
            for (int k = 0; k < 5 && !near_tray; ++k) {
                const glm::vec3 bed = bed_card_quad(k).center;
                near_tray = glm::length(bed - held) < 0.14f || glm::length(bed - dragging_card_pos_) < 0.14f;   // NearTray (CH:1899-1915)
            }
        }
        card_near_tray_ = near_tray;
        const int staged = fusion_stack_ready_ || dragging_bundle_ ? 0 : static_cast<int>(std::min<size_t>(drawer_card_ids_.size(), 5));
        for (int k = 0; k < 5; ++k) {
            const float want = k < staged ? (drawn ? 0.15f : 0.0f) : (offer ? (near_tray ? 0.8f : 0.28f + 0.08f * std::sin(t * 4.0f)) : 0.0f);
            bed_glow_[k] = settings_.reduced_motion ? want : bed_glow_[k] + (want - bed_glow_[k]) * (1.0f - std::exp(-4.6f * dt / 0.12f));
        }
    }
}

void WarlokXrGame::render_props() {
    const glm::mat4 place = set_place();
    const float yaw = glm::degrees(turntable_angle_);
    auto submit = [&](render::MeshId mesh, const glm::mat4& ue_world, const std::vector<int>* ov = nullptr, float alpha = 1.0f) {
        if (mesh == render::kInvalidMesh) return;
        render::DrawItem d;
        d.mesh = mesh;
        d.model = ue::model(place, ue_world);
        d.use_mesh_materials = true;
        d.material_overrides = ov;
        d.base_color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
        renderer_->submit_mesh(d);
    };

    // The hourglass and its stand (:255-366): HgRoot on the wheel, the glass turning about its waist.
    {
        const glm::vec2 hg = on_wheel({ -0.398f * side_sign(), -0.145f });
        const glm::mat4 root = ue::trs(tm_ue(hg, kHub), ue::rotator(0.0f, yaw, 0.0f));
        const float k = 16.0f / 33.4f;
        submit(props_.hourglass, ue::trs(tm_ue(hg, 0.842f), ue::rotator(0.0f, yaw, 0.0f)) * ue::rotator(0.0f, 0.0f, hg_angle_) *
                                     ue::trs({ 0.0f, 0.0f, -8.0f * kS14 }, glm::mat4(1.0f), glm::vec3(k * kS14)));
        submit(props_.hg_plate, ue::trs(tm_ue(hg, 0.743f), ue::rotator(0.0f, yaw, 0.0f), glm::vec3(kS14)));
        const float px = (15.0f * 0.5f * k + 1.2f) / 100.0f * kTmUu;   // 0.0479 table metres
        for (float sx : { -1.0f, 1.0f }) {
            submit(props_.hg_post, root * ue::trs({ sx * px, 0.0f, 19.3f * 0.005f * kTmUu }, glm::mat4(1.0f), glm::vec3(kS14)));
            if (props_.gold_mat >= 0) {
                submit(mesh_mgr_->unit_cylinder(), root * ue::trs({ sx * (px - 0.008f * kTmUu), 0.0f, (0.842f - kHub) * kTmUu },
                                                                  ue::rotator(90.0f, 0.0f, 0.0f), glm::vec3(0.5f, 0.5f, 2.2f) * (kS14 / 100.0f)),
                       single_mat(props_.gold_mat));
            }
        }
        if (hg_ring_ > 0.001f) {
            const float r = 8.5f / 7.8f * kS14;
            submit(props_.ring, ue::trs(tm_ue(hg, 0.740f), ue::rotator(0.0f, yaw, 0.0f), glm::vec3(r, r * 0.6f, kS14)), nullptr, hg_ring_);
        }
        // The turntable's halo (DCU:444-465, 844-853): the same glow ring on the felt, peaking 2 cm outside the wheel's
        // rim (0.59 table m) so its inner half hides under the wheel; soft while a free hand is on the turning band,
        // bright while the wheel is held or coasting (wheel_glow_, duel_wheel.cpp).
        if (wheel_glow_ > 0.01f) {
            const float r = (0.59f * 100.0f + 2.0f) / 7.8f * kS14;
            submit(props_.ring, ue::trs(tm_ue({ 0.0f, 0.0f }, 0.63f + 0.002f), glm::mat4(1.0f), glm::vec3(r, r, kS14)), nullptr, wheel_glow_);
        }
    }

    // The chip racks (:1420-1604): yours at (0.035, -0.405), the rival's at (0, 0.405), each facing its owner, with the
    // chips on edge in the grooves (signs drawn in render_prop_signs after render_table_cards).
    for (int side = 0; side < 2; ++side) {
        const glm::vec2 seat = side == 0 ? glm::vec2(0.035f * side_sign(), -0.405f) : glm::vec2(0.0f, 0.405f);
        const glm::vec2 sm = on_wheel(seat);
        const glm::mat4 rack = rack_matrix(sm, side);
        submit(props_.rack, rack);
        // The chips as the seat keeps them (tick_seat_chips): each in its slot, new change still dropping in. Before the
        // seat's first tick (a still of the first frame), straight from the count.
        const SeatChips& seat_now = seat_chips_[side];
        int stacks[4]{};
        WarlokCore::ChipStacks(std::max(0, duel_.Players[side].LP), stacks);
        for (int d = 0; d < 4; ++d) {
            const int n = seat_now.shown_lp >= 0 ? static_cast<int>(seat_now.drop[d].size()) : stacks[d];
            for (int k = 0; k < n; ++k) {
                submit(props_.chip[d], rack * chip_slot(d, k, seat_now.shown_lp >= 0 ? seat_now.drop[d][static_cast<size_t>(k)] : 0.0f));
            }
        }
    }
    // The chips a hit knocked out (DC:1530-1551): tumbling on from how each stood in its roll, shrinking away over the last
    // 0.35 s.
    for (const KnockedChip& c : knocked_chips_) {
        const float fade = std::clamp(1.0f - (c.life - 0.7f) / 0.35f, 0.0f, 1.0f);
        submit(props_.chip[std::clamp(c.denom, 0, 3)], ue::trs(c.pos, ue::rotator(c.life * 420.0f, c.life * 260.0f, 0.0f) * c.rot0, glm::vec3(kS14 * fade)));
    }

    // The MENU plaque base on the turntable (WarlokXRTable.cpp:854-981): its label draws in render_prop_signs.
    {
        const glm::vec2 sp = on_wheel({ -0.155f * side_sign(), -0.39f });
        const glm::vec3 spot = tm_ue(sp, kHub);
        submit(props_.menu_base, ue::trs(spot + glm::vec3(0.0f, 0.0f, 0.6f * kS20), ue::rotator(0.0f, yaw, 0.0f), glm::vec3(kS20)));
    }

    // The fusion drawer (WarlokXRCardHand.cpp:185-211, 3546-3776): out of the plinth along U = (cos -125, sin -125),
    // open 0..0.36 table metres; the rival's mirror stays shut. Cards lie in its five beds at table size.
    {
        const float a = glm::radians(-125.0f);
        const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
        const float drawer_yaw = side_sign() > 0.0f ? -125.0f : -55.0f;
        const float open = 0.36f * std::clamp(drawer_slide_, 0.0f, 1.0f);
        // Yours is drawn shut too: its front and its brass pull are the plinth's face there (25 of 52 capture stills show them).
        // The rival's never opens, and from your seat none of it reaches the screen (0 of 52 stills: WARLOK_DRAW_SHUT_DRAWER=
        // magenta_rival draws it flat magenta to check), though it was shaded in every duel (the GPU cost model): it isn't drawn.
        // WARLOK_DRAW_SHUT_DRAWER=1 draws it as before; =magenta_mine paints yours shut, to see what of it shows.
        const glm::mat4 mine = ue::trs(tm_ue(u * (0.55f + open), 0.638f), ue::rotator(0.0f, drawer_yaw, 0.0f), glm::vec3(kS14));
        const glm::mat4 rival = ue::trs(tm_ue(-u * 0.55f, 0.638f), ue::rotator(0.0f, drawer_yaw + 180.0f, 0.0f), glm::vec3(kS14));
        auto magenta = [&](const glm::mat4& ue_xf) {   // flat, depth-tested as the drawer is: any pixel of it that shows is magenta
            if (props_.drawer == render::kInvalidMesh) return;
            render::DrawItem d;
            d.mesh = props_.drawer;
            d.model = ue::model(set_place(), ue_xf);
            d.mode = render::kMatUnlit;
            d.base_color = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
            renderer_->submit_mesh(d);
        };
        const bool shut_still = drawer_slide_ <= 0.0f && !drawer_open_ && drawer_hand_ < 0;
        if (shut_still && (skip_shut_drawer_off_ == 2 || skip_shut_drawer_off_ == 3)) magenta(mine);
        else submit(props_.drawer, mine);
        if (skip_shut_drawer_off_ == 1) submit(props_.drawer, rival);
        else if (skip_shut_drawer_off_ == 2 || skip_shut_drawer_off_ == 4) magenta(rival);
        if (open > 0.005f && !fusion_stack_ready_ && !dragging_bundle_) {
            for (size_t s = 0; s < drawer_card_ids_.size() && s < 5; ++s) {
                for (int32 hi = 0; hi < duel_.Players[0].Hand.Num(); ++hi) {
                    if (ui::fstr_to_utf8(duel_.Players[0].Hand[hi].Id) != drawer_card_ids_[s]) continue;
                    if (hi == dragging_card_idx_) break;   // taken back out: it is in your hand
                    // in its bed (bed_card_quad), sliding there from the hand or the fan that laid it in (card_glide)
                    draw_card_3d(card_glide(hi, bed_card_quad(static_cast<int>(s))), card_faces_.get_card_face(duel_.Players[0].Hand[hi]), false);
                    break;
                }
            }
        }
        // Slot glows (CH:2436-2455; their strength is eased in tick_props): the realm ring in the card's plane, a hair behind
        // the card, its peak at the card's edge.
        for (int k = 0; k < 5; ++k) {
            if (bed_glow_[k] <= 0.004f || props_.ring == render::kInvalidMesh || carry_ring_mat_[0] < 0) continue;
            const WorldQuad q = bed_card_quad(k);
            const float kx = q.width * 0.5f / 0.078f, kz = q.height * 0.5f / 0.078f;   // the ring's glow peaks 7.8 cm out
            render::DrawItem glow;
            glow.mesh = props_.ring;
            glow.model = glm::mat4(glm::vec4(q.right * kx, 0.0f), glm::vec4(q.normal, 0.0f), glm::vec4(-q.up * kz, 0.0f),
                                   glm::vec4(q.center - q.normal * 0.0015f, 1.0f));
            glow.use_mesh_materials = true;
            glow.material_overrides = single_mat(carry_ring_mat_[0]);
            glow.base_color = glm::vec4(1.0f, 1.0f, 1.0f, bed_glow_[k]);
            renderer_->submit_mesh(glow);
        }
    }

    // The fused stack over the shut drawer, the flash ring at its front, or the stack in your hand on its way to a square.
    {
        const int n = static_cast<int>(drawer_card_ids_.size());
        auto face_of = [&](const std::string& id) -> render::TextureId {
            for (const auto& c : duel_.Players[0].Hand) if (ui::fstr_to_utf8(c.Id) == id) return card_faces_.get_card_face(c);
            return render::kInvalidTexture;
        };
        if (dragging_bundle_) {
            for (int k = 0; k < n; ++k) draw_card_3d(held_pose(bundle_card_quad(k, n), k), face_of(drawer_card_ids_[static_cast<size_t>(k)]), place_face_down_);
            draw_carry_target(dragging_card_pos_);
        } else if (fusion_stack_ready_) {
            // the stack; let go where no square took it, its cards glide back here from the hand (card_glide)
            const auto& hand = duel_.Players[0].Hand;
            for (int k = 0; k < n; ++k) {
                int hi = -1;
                for (int32 i = 0; i < hand.Num(); ++i) if (ui::fstr_to_utf8(hand[i].Id) == drawer_card_ids_[static_cast<size_t>(k)]) hi = i;
                draw_card_3d(card_glide(hi, fusion_stack_quad(k, n)), face_of(drawer_card_ids_[static_cast<size_t>(k)]), false);
            }
        }
        if (result_a_ > 0.0f && result_tex_ != render::kInvalidTexture) {
            // 1.3 cards wide, its foot 1.5 table cm over the stack's top (3 more as it rises), facing you, 0.6 -> 1 in size.
            const float e = 1.0f - std::pow(1.0f - result_a_, 3.0f);
            const WorldQuad stack = fusion_stack_quad(0, 1);
            const float tcm = 14.0f / 2030.0f, w = 0.09f * 1.3f, h = w * 1024.0f / 734.0f;
            WorldQuad q;
            q.center = stack.center + glm::vec3(0.0f, stack.height * 0.5f + h * 0.5f + (1.5f + 3.0f * (1.0f - e)) * tcm, 0.0f);
            q.normal = glm::normalize(fan_eye_ - q.center);
            glm::vec3 qu = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
            q.up = glm::length(qu) > 1e-4f ? glm::normalize(qu) : glm::vec3(0, 0, -1);
            q.right = glm::normalize(glm::cross(q.up, q.normal));
            q.width = w * glm::mix(0.6f, 1.0f, e);
            q.height = h * glm::mix(0.6f, 1.0f, e);
            draw_card_3d(q, result_tex_, false, std::min(1.0f, result_a_ * 1.5f));
        }
        if (drawer_flash_ > 0.001f && carry_ring_mat_[0] >= 0) {
            const float a = glm::radians(-125.0f);
            const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
            const float r = 8.5f / 7.8f * kS14;
            submit(props_.ring, ue::trs(tm_ue(u * 0.62f, 0.645f), glm::mat4(1.0f), glm::vec3(r, r, kS14)), single_mat(carry_ring_mat_[0]), 1.6f * drawer_flash_);
        }
    }
}

// Floating labels for the duel's table props (called AFTER render_table_cards in duel_scene.cpp so the deck's top card
// quad and cards on the table never overdraw sign_tray_ or other signs; pipe_fx_alpha_ has depthWriteEnable=false).
void WarlokXrGame::render_prop_signs() {
    const glm::mat4 place = set_place();
    auto world = [&](const glm::vec3& ue) { return glm::vec3(place * ue::to_engine() * glm::vec4(ue, 1.0f)); };

    // The turn dial over the hourglass (:521, 1407-1417). During the guided tutorial on your turn, only show it when
    // ending the turn or hovering the hourglass so the player can focus on the main tutorial text.
    {
        const glm::vec2 hg = on_wheel({ -0.398f * side_sign(), -0.145f });
        const bool yours = duel_.Current == 0;
        const bool show_dial = !yours || !rails_on() || rail_step().Lesson == WarlokCore::ERailLesson::EndTurn || hg_hover_;
        if (show_dial) {
            const std::string who = rival_short(run_);
            const std::string end_lbl = helper_text_on() ? "PINCH: END TURN" : "END TURN";
            const std::string dial = "TURN " + std::to_string(WarlokCore::TurnShown(duel_)) + " OF " + std::to_string(WarlokCore::GTurnLimit) + "\n" +
                                     (!yours ? (who.empty() ? std::string("RIVAL") : who) + "'S TURN" : hg_hover_ ? end_lbl : "YOUR TURN");
            paint_sign(sign_dial_, dial, yours ? kGoldHi : kAsh2);
            draw_sign(sign_dial_, world(tm_ue(hg, kHub + 0.28f)), sign_dial_.alpha);
        }
    }

    // Chip rack counts & seat labels (:390-396, 1554-1604).
    for (int side = 0; side < 2; ++side) {
        const glm::vec2 seat = side == 0 ? glm::vec2(0.035f * side_sign(), -0.405f) : glm::vec2(0.0f, 0.405f);
        const glm::vec2 sm = on_wheel(seat);
        const SeatChips& seat_now = seat_chips_[side];
        const float far = ue::smoothstep(0.05f, 0.35f, sm.y);
        const glm::vec2 to_eye = glm::normalize(glm::vec2(0.0f, -0.84f) - sm);
        const glm::vec2 num_at = sm - to_eye * glm::mix(0.02f, 0.06f, far);
        const glm::vec2 sub_at = sm - to_eye * glm::mix(-0.055f, 0.06f, far);
        const ui::Color col = side == 0 ? kGoldHi : kIvory;
        paint_sign(sign_chip_num_[side], std::to_string(seat_now.shown_lp >= 0 ? static_cast<int>(std::lround(seat_now.count_lp)) : duel_.Players[side].LP), col);
        std::string who = "YOU";
        if (side == 1) {
            who = rival_short(run_);
            if (who.empty()) who = "RIVAL";
        }
        paint_sign(sign_chip_sub_[side], who, col);
        draw_sign(sign_chip_num_[side], world(tm_ue(num_at, kHub + glm::mix(0.07f, 0.085f, far))), sign_chip_num_[side].alpha);
        draw_sign(sign_chip_sub_[side], world(tm_ue(sub_at, kHub + glm::mix(0.02f, 0.16f, far))), sign_chip_sub_[side].alpha);
        if (side == 1) {
            const float h = sign_chip_sub_[1].wcm / 100.0f * sign_chip_sub_[1].draw_h / sign_chip_sub_[1].draw_w;
            rival_sign_top_ = world(tm_ue(sub_at, kHub + glm::mix(0.02f, 0.16f, far))) + glm::vec3(0.0f, h * 0.5f, 0.0f);
        }
    }

    // The turn sign (:100-101, 357-359, 1948-1958) in front of the board, facing you (hidden during tutorial turns).
    {
        bool rival = false;
        const std::string txt = turn_sign_text(&rival);
        if (!txt.empty()) {
            paint_sign(sign_turn_, txt, rival ? kRedHi : kGoldHi);
            draw_sign(sign_turn_, tm_world({ 0.0f, -0.565f, 0.772f }), sign_turn_.alpha);
        }
    }

    // The MENU plaque label over its brass base.
    {
        const glm::vec2 sp = on_wheel({ -0.155f * side_sign(), -0.39f });
        const glm::vec3 spot = tm_ue(sp, kHub);
        paint_sign(sign_menu_, "MENU", menu_hover_ ? kGoldHi : kGold);
        draw_sign(sign_menu_, world(spot + glm::vec3(0.0f, 0.0f, (1.2f + 3.4f) * kS20)), sign_menu_.alpha);
    }

    // The drawer bed numbers (1..5) while the drawer is open.
    {
        const int staged = fusion_stack_ready_ || dragging_bundle_ ? 0 : static_cast<int>(std::min<size_t>(drawer_card_ids_.size(), 5));
        const float tags_a = std::clamp((drawer_slide_ - 0.9f) / 0.1f, 0.0f, 1.0f);
        if (tags_a > 0.002f && !fusion_stack_ready_ && !dragging_bundle_) {
            bool fails = false;
            if (staged >= 2) {
                TArray<WarlokCore::FCard> tc;
                for (const auto& id : drawer_card_ids_) for (const auto& c : duel_.Players[0].Hand) if (ui::fstr_to_utf8(c.Id) == id) tc.Add(c);
                fails = WarlokCore::PreviewStack(tc).Kind != WarlokCore::EStackKind::Fusion;
            }
            const float tcm = 14.0f / 2030.0f;
            for (int k = 0; k < 5; ++k) {
                const bool filled = k < staged;
                const ui::Color lit = !filled ? ui::Color::hex(0x786428) : !fails ? kGoldHi : (k == 0 ? ui::Color::hex(0xFFB000) : ui::Color::hex(0x8E8E8A));
                const WorldQuad q = bed_card_quad(k);
                const glm::vec3 at = q.center - q.up * (q.height * 0.5f + 0.4f * 3.0f * tcm) + glm::vec3(0.0f, 0.6f * 3.0f * tcm, 0.0f);
                paint_sign(sign_bed_[k], std::to_string(k + 1), lit);
                draw_sign(sign_bed_[k], at, tags_a);
            }
        }
    }

    // The drawer's label (CH:2353-2436): raised cleanly above the drawer, table rim, deck, and rising result card
    // and drawn after render_table_cards so the deck/cards on the table never hide it (Playtest 29).
    {
        std::string text;
        ui::Color col = kGoldHi;
        const bool holding = dragging_card_idx_ >= 0 || dragging_bundle_;
        const bool drawn = drawer_slide_ >= 0.9f;
        const bool tips = helper_text_on();
        const auto& hand = duel_.Players[0].Hand;
        if (!drawer_card_ids_.empty()) {
            TArray<WarlokCore::FCard> tc;
            for (const auto& id : drawer_card_ids_) for (const auto& c : hand) if (ui::fstr_to_utf8(c.Id) == id) tc.Add(c);
            const auto pv = WarlokCore::PreviewStack(tc);
            const bool open = drawn || !fusion_stack_ready_;
            const std::string how = open ? "SLIDE THE DRAWER SHUT" : "PINCH THE FUSION TO PLAY IT";
            if (tc.Num() == 1) {
                if (tips) text = open ? "DRAWER  \xC2\xB7  ADD CARDS FOR A FUSION" : "PINCH THE CARD TO PLAY IT";
                else if (open) text = "1 CARD IN DRAWER";
            } else if (pv.Kind == WarlokCore::EStackKind::Fusion) {
                text = ui::fstr_to_utf8(pv.Head) + "  " + ui::fstr_to_utf8(pv.Result);
                if (tips) text += "\n" + how;
                col = ui::Color::hex(0x39FF88);
            } else {
                std::string res = ui::fstr_to_utf8(pv.Result);
                for (size_t at = res.find(", "); at != std::string::npos; at = res.find(", ", at)) res.replace(at, 2, "\n");
                text = ui::fstr_to_utf8(pv.Head) + ": " + res;
                if (tips) text += "\n" + (pv.Fix.IsEmpty() ? how : ui::fstr_to_utf8(pv.Fix));
                col = ui::Color::hex(0xFFB000);
            }
        } else if (drawn && !holding && !duel_.Players[0].bCardPlayed && duel_.Current == 0) {
            const WarlokCore::FRailStep rail = rail_step();
            if (rail.IsLesson() && rail.Lesson == WarlokCore::ERailLesson::Burn) {
                text = "DROP STRONG CARD IN BED 1, THEN WEAK CARDS";
            } else if (!rail.IsLesson() || rail.Lesson == WarlokCore::ERailLesson::Fusion) {
                TArray<WarlokCore::FCard> offer;
                for (const int32 i : WarlokCore::BestFusionPicks(hand, {})) if (i >= 0 && i < hand.Num()) offer.Add(hand[i]);
                WarlokCore::FFusionResult fr;
                if (offer.Num() >= 2 && WarlokCore::FusionResult(offer, fr)) {
                    const std::string hand_lbl = ui::fstr_to_utf8(WarlokCore::HintLabel(static_cast<int32>(fr.Hand)));
                    text = tips ? ("HOVER HAND: AUTO-FILL " + hand_lbl + "\nOR DROP CARDS IN BEDS")
                                : ("AUTO-FILL " + hand_lbl);
                } else if (!rail.IsLesson() && tips) {
                    text = "DROP STRONG CARD IN BED 1 + WEAK CARDS TO BURN\nREFILLS BACK TO " + std::to_string(WarlokCore::GHandSize) + " NEXT TURN";
                    col = ui::Color::hex(0xFFB000);
                }
            }
        }
        // A card held over a full drawer: THE DRAWER HOLDS 5 says it alone.
        const bool full_over = dragging_card_idx_ >= 0 && drawn && drawer_card_ids_.size() >= 5;
        if (!text.empty() && !full_over) {
            const float tcm = 14.0f / 2030.0f;
            glm::vec3 at;
            if (fusion_stack_ready_) {
                const WorldQuad st = fusion_stack_quad(0, 1);
                const float over_result = result_a_ > 0.0f ? 0.09f * 1.3f * 1024.0f / 734.0f + 1.5f * tcm : 0.0f;
                at = st.center + glm::vec3(0.0f, st.height * 0.5f + 9.0f * tcm + over_result, 0.0f);
                at += glm::normalize(fan_eye_ - at) * 0.03f;
            } else {
                const float a = glm::radians(-125.0f);
                const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
                const float rr = 0.55f + 0.36f * std::clamp(drawer_slide_, 0.0f, 1.0f) - 0.056f - (4.0f - (drawn ? 2.0f : 0.0f)) * 0.055f;
                const float grow = 16.0f * (settings_.large_text ? 0.2f : 0.0f);
                at = tm_world({ u.x * rr, u.y * rr, 0.654f }) + glm::vec3(0.0f, (30.0f + grow) * tcm, 0.0f);
                at += glm::normalize(fan_eye_ - at) * 0.045f;
            }
            paint_sign(sign_tray_, text, col);
            draw_sign(sign_tray_, at, 1.0f);
        }
    }

    // A toast (:1336-1352) at table metres (0, -0.38, 0.87).
    if (toast_t_ > 0.0f && !toast_text_.empty()) {
        paint_sign(sign_toast_, toast_text_, toast_col_);
        draw_sign(sign_toast_, tm_world({ 0.0f, -0.38f, 0.87f }), std::min(1.0f, toast_t_ / 0.15f));
    }
}

// The display style (WarlokXRCardHand.cpp:431-443): Bodoni Moda Medium, an outline of 3 px in (0.16, 0.07, 0.01), a
// shadow at (5, 6) of 0.8, no plate.
void WarlokXrGame::paint_display_sign(XrSign& s, const std::string& text, ui::Color col) {
    const uint32_t key = (uint32_t(col.r) << 24) | (uint32_t(col.g) << 16) | (uint32_t(col.b) << 8) | col.a;
    if (!s.ready || (text == s.text && key == s.color)) return;
    s.text = text;
    s.color = key;
    auto& c = s.canvas;
    c.clear(ui::Color::rgba(0, 0, 0, 0));
    // Measured here, drawn by the canvas on the page painter's thread (UiCanvas::draw_text_tracked: the same pixels): the
    // 3 px outline of 210 px letters is a pass over the whole mask, 10 to 18 ms in the frame YOU WIN came up.
    const ui::TextMask outer = fonts_.text_mask_size(ui::FontRole::SerifMed, s.font_px, text, 0.0f, 3);
    const int x = (s.draw_w - outer.w) / 2, y = (s.draw_h - outer.h) / 2;
    c.draw_text_tracked(ui::FontRole::SerifMed, s.font_px, text, 0.0f, 3, x + 5, y + 6, ui::Color::rgba(0, 0, 0, 204));
    c.draw_text_tracked(ui::FontRole::SerifMed, s.font_px, text, 0.0f, 3, x, y, ui::Color::rgba(111, 75, 25, 255));
    c.draw_text_tracked(ui::FontRole::SerifMed, s.font_px, text, 0.0f, 0, x + 3, y + 3, col);
    c.commit();
    if (s.unseen > 1) c.hide_until_painted();   // as paint_sign: never the words it held before
    if (handsim_mode_ || page_paints_wait_) c.finish_paint();
}

// After the match (DC:1198-1277; GM:2051-2104): the board and pieces stay; YOU WIN grows in over the board centre (16 x 14
// uu over board + 120) from 6 x 14 uu lower in 0.35 s and fades in its last 0.4 s; the face-off plate under it gives the
// reason and, in a run, the chips. A loss shows only the plate, YOU LOSE and the reason, for 3 s.
void WarlokXrGame::render_duel_end() {
    if (screen_ != XrScreen::DuelResult) return;
    const bool won = duel_result_won_;
    const bool run = WarlokRun::IsRunActive(run_);
    const float hold = won ? (run ? 6.0f : 3.0f) : 3.0f;
    const float t = duel_result_age_;
    if (t >= hold) return;
    const float fade = std::clamp((hold - t) / 0.4f, 0.0f, 1.0f);
    const glm::mat4 b = board_to_world();
    auto at = [&](const glm::vec3& ue) { return glm::vec3(b * glm::vec4(ue, 1.0f)); };
    using R = WarlokCore::EWinReason;
    std::string reason;
    switch (duel_result_reason_) {
        case R::LP: reason = won ? "THE RIVAL IS OUT OF CHIPS" : "YOU ARE OUT OF CHIPS"; break;
        case R::Checkmate: reason = won ? "THE RIVAL'S LEADER IS SURROUNDED" : "YOUR LEADER IS SURROUNDED"; break;
        case R::DeckOut: reason = won ? "THE RIVAL'S DECK RAN OUT" : "YOUR DECK RAN OUT"; break;
        case R::TurnLimit: reason = "THE TURN LIMIT"; break;
        case R::Forfeit: reason = won ? "THE RIVAL FORFEITED" : "YOU FORFEITED"; break;
        default: break;
    }
    if (won) {
        const float e = 1.0f - std::pow(1.0f - std::clamp(t / 0.35f, 0.0f, 1.0f), 3.0f);
        paint_display_sign(sign_display_, "YOU WIN", kGoldHi);
        draw_sign(sign_display_, at({ 0.0f, 0.0f, 120.0f + 16.0f * kS14 - 6.0f * kS14 * (1.0f - e) }), fade * std::min(1.0f, t / 0.12f));
        if (run) {
            const bool boss = WarlokRun::CurrentNode(run_).bBoss;
            reason += boss ? std::string("\nTHE RUN IS YOURS")
                           : "\n" + std::to_string(duel_result_win_.LPLeft) + " CHIPS LEFT + " + std::to_string(duel_result_win_.Bounty) +
                                 " BOUNTY = " + std::to_string(duel_result_win_.Tokens()) + " CHIPS";
        }
    } else {
        reason = "YOU LOSE" + (reason.empty() ? std::string() : "\n" + reason);
    }
    paint_sign(sign_face_, reason, won ? kGoldHi : kRedHi);
    draw_sign(sign_face_, at({ 0.0f, -0.5f * 116.0f, 120.0f + 4.0f * kS14 }), fade * std::min(1.0f, t / 0.18f));
}

void WarlokXrGame::start_battle_intro(const WarlokCore::FEvent& ev) {
    if (!settings_.battle_scenes || handsim_mode_) return;   // BATTLE SCENES off (and the hand sim, which doesn't tick): no intro
    const auto* a = WarlokCore::FindPiece(prev_duel_, ev.PieceId);
    const auto* d = WarlokCore::FindPiece(prev_duel_, ev.OtherId);
    if (!a || !d) return;
    battle_ = {};
    battle_.active = true;
    battle_.att = a->bHasCard ? a->Card : WarlokCore::FCard{};
    battle_.def = d->bHasCard ? d->Card : WarlokCore::FCard{};
    battle_.att_leader = a->Kind == WarlokCore::EPieceKind::Leader;
    battle_.def_leader = d->Kind == WarlokCore::EPieceKind::Leader;
    // A fusion shows its own face, not a card of its stack (FaceFromPiece, WarlokDS.cpp:1593-1626); the attacked card is
    // face-up by the time the fight starts (GM:2543), so nothing here is shown by its back but a piece with no face at all.
    auto fusion_face = [&](const WarlokCore::FPiece& p) {
        return (p.bFusion && p.FusionCards.Num() >= 2) ? card_faces_.get_fusion_face(p.FusionCards) : render::kInvalidTexture;
    };
    battle_.att_tex = fusion_face(*a);
    battle_.def_tex = fusion_face(*d);
    battle_.def_hidden = !d->bHasCard && battle_.def_tex == render::kInvalidTexture;
    if (battle_.def_leader) battle_.def_face_key = leader_face_spec(d->Owner, 0, 0).key;
    if (battle_.att_leader) {
        ui::CardFaceCache::FaceSpec af = leader_face_spec(a->Owner, ev.AtkValue, WarlokCore::EffectiveDef(prev_duel_, *a));
        battle_.att_face_key = af.key;
        loader_.request_face(std::move(af), AssetLoader::Pri::Now);
    }
    // Leaders by name, as GM->GetLeaderName gives them: The Ronin, the table's rival.
    auto name = [&](const WarlokCore::FPiece& p) {
        if (p.Kind != WarlokCore::EPieceKind::Leader) return upper(ui::fstr_to_utf8(p.Name));
        std::string n = p.Owner == 0 ? std::string("THE RONIN") : upper(ui::fstr_to_utf8(FString(WarlokRun::CurrentNode(run_).RivalName)));
        return (n.empty() ? std::string("THE RIVAL") : n) + " (LEADER)";
    };
    // "ATK a    VS    THE LEADER" for a hit on a leader (ShowBattleCards, DC:1118-1119).
    const bool direct = ev.Kind == WarlokCore::EEventKind::Direct;
    battle_.line = "ATK " + std::to_string(ev.AtkValue) + "    VS    " +
                   ((direct || battle_.def_leader) ? std::string("THE LEADER") : (ev.bDefending ? "DEF " : "ATK ") + std::to_string(ev.DefValue));
    // The face-off plate (GM:2382-2394): the two and the result; a hit on a leader is DIRECT HIT and what it cost.
    std::string result;
    if (direct) result = "DIRECT HIT";
    else if (ev.bAttackerDied && ev.bDefenderDied) result = upper(ui::fstr_to_utf8(a->Name)) + " AND " + upper(ui::fstr_to_utf8(d->Name)) + " FALL";
    else if (ev.bDefenderDied) result = upper(ui::fstr_to_utf8(d->Name)) + " FALLS";
    else if (ev.bAttackerDied) result = upper(ui::fstr_to_utf8(a->Name)) + " FALLS";
    else result = "NO MONSTER FALLS";
    for (int side = 0; side < 2; ++side) {
        if (ev.Damage[side] > 0) {
            std::string who = side == 0 ? "YOU" : rival_short(run_);
            if (who.empty()) who = "RIVAL";
            result += "  \xC2\xB7  " + who + " -" + std::to_string(ev.Damage[side]);
        }
    }
    battle_.face = name(*a) + "  ATK " + std::to_string(ev.AtkValue) + "\nVS  " + name(*d) +
                   (battle_.def_leader ? std::string() : std::string(ev.bDefending ? "  DEF " : "  ATK ") + std::to_string(ev.DefValue)) + "\n" + result;
    // Fixed where you look: 55 table cm (38 real cm) out, pitch held 8..38 degrees down (DC:1085-1110).
    const glm::vec3 f = last_head_forward_;
    const float yaw = std::atan2(f.x, -f.z);
    const float pitch = std::clamp(std::asin(std::clamp(f.y, -1.0f, 1.0f)), glm::radians(-38.0f), glm::radians(-8.0f));
    const glm::vec3 dir(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
    battle_.at = fan_eye_ + dir * (0.55f * kS14 / kS20);
    battle_.right = glm::normalize(glm::vec3(std::cos(yaw), 0.0f, std::sin(yaw)));
    begin_battle_fight(ev, *a, *d);
}

// The intro (warlok.BattleIntro 1.5 s): cards in from 30 table cm further out over 0.3 s (cubic out), held max(0.6, 1.25)
// s, then out 20 more while shrinking to 0.7 over 0.25 s; the line after the slide-in; the face-off plate from 0.05 s
// after the intro for the fight (about 2 s) + 0.4 s.
void WarlokXrGame::render_battle_intro(float dt) {
    if (!battle_.active && !(battle_.t < battle_.face_until)) return;   // the plate outlasts the fight
    (void)dt;   // battle_.t runs in tick_battle (duel_battle.cpp)
    const float t = battle_.t;
    const float intro = 1.5f, hold = std::max(0.6f, intro - 0.25f);
    // The cards and their line for the intro; the face-off plate from face_from to face_until on the battle's clock, which
    // runs on after the fight for it (duel_battle.cpp). A trap's scene has no cards.
    if (t > battle_.face_until) return;
    const glm::vec3 eye = fan_eye_;
    const glm::vec3 out = glm::normalize(battle_.at - eye);
    const float cm = kS14 / kS20 / 100.0f;   // a table cm in metres
    if (!battle_.trap && t < 0.3f + hold + 0.25f) {
        float push = 0.0f, scale = 1.0f, alpha = 1.0f;
        if (t < 0.3f) {
            const float e = 1.0f - std::pow(1.0f - t / 0.3f, 3.0f);
            push = 30.0f * (1.0f - e);
            alpha = e;
        } else if (t > 0.3f + hold) {
            const float u = std::clamp((t - 0.3f - hold) / 0.25f, 0.0f, 1.0f);
            push = 20.0f * u;
            scale = glm::mix(1.0f, 0.7f, u);
            alpha = 1.0f - u;
        }
        for (int k = 0; k < 2; ++k) {
            WorldQuad q;
            q.center = battle_.at + out * (push * cm) + battle_.right * ((k == 0 ? -9.0f : 9.0f) * cm);
            q.normal = glm::normalize(eye - q.center);
            glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
            q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
            q.right = glm::normalize(glm::cross(q.up, q.normal));
            q.width = 11.0f * cm * scale;
            q.height = q.width * 1024.0f / 734.0f;
            const bool leader = k == 0 ? battle_.att_leader : battle_.def_leader;
            const bool hidden = k == 1 && battle_.def_hidden;
            if (leader) {
                // A leader's card: K, LEADER, their name and art (MakeFaceOff, GM:2403-2408); asked for when the duel began.
                const render::TextureId lf = card_faces_.face_if_ready(k == 0 ? battle_.att_face_key : battle_.def_face_key);
                if (lf != render::kInvalidTexture) draw_card_3d(q, lf, false, alpha);
                continue;
            }
            const render::TextureId own = k == 0 ? battle_.att_tex : battle_.def_tex;
            draw_card_3d(q, own != render::kInvalidTexture ? own : card_faces_.get_card_face(k == 0 ? battle_.att : battle_.def), hidden, alpha);
        }
        if (t >= 0.3f) {
            // Under the cards: half a card and 4 table cm below their middle (UpdateBattleCards, DC:1158-1162).
            paint_sign(sign_battle_, battle_.line, kGoldHi);
            draw_sign(sign_battle_, battle_.at + out * (push * cm) - glm::vec3(0.0f, (11.0f * 1024.0f / 734.0f * 0.5f + 4.0f) * cm, 0.0f), alpha);
        }
    }
    if (t >= battle_.face_from && !(duel_.IsOver() && screen_ != XrScreen::Duel)) {   // the duel's end plate takes the sign once it is up
        paint_sign(sign_face_, battle_.face, kGoldHi);
        const float a = std::min(1.0f, (t - battle_.face_from) / 0.18f) * std::clamp((battle_.face_until - t) / 0.3f, 0.0f, 1.0f);
        draw_sign(sign_face_, battle_face_at(), a);   // over the fight (DC:1291-1305)
    }
}

} // namespace warlok::game
