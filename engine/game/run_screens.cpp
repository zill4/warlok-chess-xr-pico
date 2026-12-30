// The run's tablet pages as Unreal's XR shows them (2026-12-04): the near tablet's placement (WarlokXRTable.cpp:96-101,
// 699-721) and the VS splash (RunWidgetI.cpp:1191-1250, URunWidget::BuildVsI) on its 1920 x 1080 canvas.

#include "game/warlok_xr_game.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace warlok::game {

namespace {

using ui::Color;
using ui::FontRole;

// The cast the VS page and the speech plate show (WarlokHArt.cpp:903-925 CastForNode: name, portrait, venue, her two lines;
// the lid's table has the same names).
struct VsCast { const char* name; const char* portrait; const char* venue; const char* lines[2]; };
VsCast vs_cast(const std::string& id) {
    if (id == "c1") return { "Hana", "portrait_hana", "THE KEEP GATE",
                             { "No one sees Mira without passing the Rook. Draw.", "Hold the line, newcomer. I always do." } };
    if (id == "c2") return { "Silas Marrow", "portrait_silas_marrow", "THE CARD ROOM",
                             { "The Duchess isn't receiving. Unless you can beat the house.", "Black cards only at my table. Cut." } };
    if (id == "c3") return { "Vesper", "portrait_vesper", "THE IVORY STAIR",
                             { "The Tower's stair is long, darling. Let me make it longer.", "High stakes only. Celestine insists." } };
    if (id == "n2") return { "Ottilie Vane", "portrait_ottilie_vane", "THE VELVET SALON",
                             { "You tracked mud across my salon. How very... common.", "Sit, then. I shall teach you how a lady wins." } };
    if (id == "boss") return { "Celestine Ivory", "portrait_celestine_ivory", "THE TOWER",
                               { "Every road on this board ends at my table. You were only ever the ante.", "Kneel or deal. Either way, this is my coronation." } };
    return { "Mira of the Crossroads", "portrait_mira_crossroads", "THE CROSSROADS",
             { "A fresh deck and no scars? The odds say you fold by turn three.", "Cut the deck, newcomer. Let's see what the Crossroads makes of you." } };
}

std::string short_name(const std::string& n) {
    if (n.rfind("The ", 0) == 0) return n.substr(4);
    const size_t sp = n.find(' ');
    return sp == std::string::npos ? n : n.substr(0, sp);
}

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// A horizontal ramp of `c` (its alpha at the strong end) to nothing, strong at the left (or the right).
void ramp_h(ui::UiCanvas& cv, int x, int y, int w, int h, Color c, bool strong_left) {
    for (int i = 0; i < w; i += 2) {
        const float t = static_cast<float>(i) / static_cast<float>(w);
        Color k = c;
        k.a = static_cast<uint8_t>(c.a * (strong_left ? 1.0f - t : t));
        cv.fill_rect({ x + i, y, 2, h }, k);
    }
}

// FCanvas::Slash: a band (x, y, w, h) turned `deg` about its centre.
// The canvas draws it itself (UiCanvas::fill_slash, the same pixels): here it was a fill of one pixel for each of its
// 350,000, which a page kept as a list of what was drawn on it cannot hold.
void slash(ui::UiCanvas& cv, float x, float y, float w, float h, Color c, float deg) {
    cv.fill_slash(x, y, w, h, c, deg);
}

// Text in a box, left / centred, from its line box's top.
// The words are measured here and drawn by the canvas (UiCanvas::draw_text_tracked: the same pixels as a mask made here
// and drawn; on a page with a painter the letters are rasterised on the painter's thread, not in the frame that builds
// the page).
void text(ui::UiCanvas& cv, ui::FontBank& f, FontRole role, int px, const std::string& s, int x, int y, int w, Color c, bool centre, float track = 0.0f) {
    const ui::TextMask m = f.text_mask_size(role, px, s, track, 0);
    cv.draw_text_tracked(role, px, s, track, 0, centre ? x + (w - m.w) / 2 : x, y, c);
}

// Right-aligned in its box.
void text_right(ui::UiCanvas& cv, ui::FontBank& f, FontRole role, int px, const std::string& s, int x, int y, int w, Color c, float track = 0.0f) {
    const ui::TextMask m = f.text_mask_size(role, px, s, track, 0);
    cv.draw_text_tracked(role, px, s, track, 0, x + w - m.w, y, c);
}

// Words wrapped at `w` (a '\n' breaks the line).
std::vector<std::string> wrap(ui::FontBank& f, FontRole role, int px, const std::string& s, int w, float track = 0.0f) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t nl = s.find('\n', start);
        if (nl == std::string::npos) nl = s.size();
        const std::string para = s.substr(start, nl - start);
        std::string cur;
        size_t i = 0;
        while (i <= para.size()) {
            size_t sp = para.find(' ', i);
            if (sp == std::string::npos) sp = para.size();
            const std::string word = para.substr(i, sp - i);
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && f.measure_text_ex(role, px, trial, track) > w) { out.push_back(cur); cur = word; }
            else cur = trial;
            i = sp + 1;
        }
        out.push_back(cur);
        start = nl + 1;
    }
    return out;
}

// FitFontPx: the largest size from `max_px` down to `min_px` at which `s` fits `w` (0 if none does).
int fit_px(ui::FontBank& f, FontRole role, const std::string& s, int w, int max_px, int min_px, float track_at_max) {
    for (int px = max_px; px >= min_px; --px) {
        if (f.measure_text_ex(role, px, s, track_at_max * px / max_px) <= w) return px;
    }
    return 0;
}

// FCanvas::Plate in the plaque look (WarlokDS.cpp:1294-1311): lacquer #0E0A08 with a brass rim, gold #D6B66A with a dark brass
// rim, crimson #1C0709 with a rose one; radius 22 (12 when small). A big plate is opaque here: Unreal's 0.975 ("all but
// opaque", so the HUD stops ghosting through) still let the lit signs behind show through the dark lacquer once blended in
// linear light.
void plate(ui::UiCanvas& c, ui::Rect r, const char* kind) {
    const bool small = r.h < 56 || r.w < 120;
    const std::string k = kind;
    const uint8_t a = small ? 240 : 255;
    const Color fill = k == "crim" ? Color::hex(0x1C0709, a) : k == "gold" ? Color::hex(0xD6B66A, a) : Color::hex(0x0E0A08, a);
    const Color rim = k == "crim" ? Color::hex(0xE0454B, 217) : k == "gold" ? Color::hex(0x7A5A22, 242) : Color::hex(0xC09852, 230);
    c.fill_rounded_rect(r, small ? 12 : 22, fill);
    c.stroke_rounded_rect(r, small ? 12 : 22, small ? 2 : 3, rim);
}

// StatRows (RunWidgetI.cpp:209-224): each key (Poppins capitals, fitted to 56% of the row) left, its value (fitted to 44%)
// right, a gold hairline between rows.
void stat_rows(ui::UiCanvas& c, ui::FontBank& f, int x, int y, const std::vector<std::pair<std::string, std::string>>& rows, int w, int gap,
               Color vc, int key_px, Color kc) {
    for (size_t i = 0; i < rows.size(); ++i) {
        const int kmax = std::max(key_px, 20), vmax = key_px > 20 ? 40 : 34;
        const int kf = fit_px(f, FontRole::Body, rows[i].first, static_cast<int>(w * 0.56f), kmax, 14, 2.0f);
        const int vf = fit_px(f, FontRole::Body, rows[i].second, static_cast<int>(w * 0.44f), vmax, 18, 1.0f);
        const int kp = kf > 0 ? kf : kmax, vp = vf > 0 ? vf : vmax;
        const int ry = y + static_cast<int>(i) * gap;
        text(c, f, FontRole::Body, kp, rows[i].first, x, ry + static_cast<int>((gap - 6 - kp * 1.45f) * 0.5f), static_cast<int>(w * 0.56f), kc, false,
             2.0f * kp / kmax);
        text_right(c, f, FontRole::Body, vp, rows[i].second, x + static_cast<int>(w * 0.56f), ry + static_cast<int>((gap - 6 - vp * 1.45f) * 0.5f),
                   static_cast<int>(w * 0.44f), vc, 1.0f);
        if (i + 1 < rows.size()) c.fill_rect({ x, ry + gap - 6, w, 1 }, Color::hex(0xB89848, 77));
    }
}

// MenuTitle (PauseMenuWidgetI.cpp:47-56): Poppins capitals in gold, tracking 4 at 50 px, a brass rule under it when rule_w is set.
void menu_title(ui::UiCanvas& c, ui::FontBank& f, const std::string& s, int x, int y, int w, int px, bool centre, int rule_w) {
    text(c, f, FontRole::Body, px, s, x, y, w, Color::hex(0xF0D890), centre, 4.0f * px / 50.0f);
    if (rule_w > 0) c.fill_rect({ centre ? x + (w - rule_w) / 2 : x, y + static_cast<int>(px * 1.55f), rule_w, 2 }, Color::hex(0xC09852, 140));
}

// A column of gold heads over their lines, each line wrapped at w, stacked; returns its height (draw false: only measure).
int head_column(ui::UiCanvas& c, ui::FontBank& f, int x, int y, int w, const std::vector<std::pair<std::string, std::vector<std::string>>>& secs,
                int head_px, int line_px, int head_top, int gap, bool draw) {
    int cy = y;
    for (size_t s = 0; s < secs.size(); ++s) {
        if (s > 0) cy += head_top;
        if (draw) text(c, f, FontRole::Body, head_px, upper(secs[s].first), x, cy, w, Color::hex(0xF0D890), false, 2.5f * head_px / 31.0f);
        cy += static_cast<int>(head_px * 1.45f) + gap + 2;
        for (const auto& ln : secs[s].second) {
            for (const auto& wl : wrap(f, FontRole::PoppinsMed, line_px, ln, w)) {
                if (draw) text(c, f, FontRole::PoppinsMed, line_px, wl, x, cy, w, Color::hex(0xE7E7E4), false);
                cy += static_cast<int>(line_px * 1.4f);
            }
            cy += gap;
        }
    }
    return cy - y;
}

// FRandomStream (UE 5): the same chips in the same places as Unreal's YOU BROKE THE HOUSE page (seed 7).
struct UeRandom {
    uint32_t seed;
    explicit UeRandom(int32_t s) : seed(static_cast<uint32_t>(s)) {}
    float fraction() {
        seed = seed * 196314165u + 907633515u;
        const uint32_t bits = 0x3F800000u | (seed >> 9);
        float f;
        std::memcpy(&f, &bits, sizeof f);
        return f - 1.0f;
    }
    int range(int lo, int hi) {
        const int a = hi - lo + 1;
        return lo + (a > 0 ? static_cast<int>(fraction() * static_cast<float>(a)) : 0);
    }
};

} // namespace

void WarlokXrGame::place_tablet() {
    if (tablet_user_) {
        // The player carried it somewhere: it is there for the session (PlaceTablet's GTabletUser, WarlokXRTable.cpp:705-709).
        tablet_at_ = tablet_user_at_;
        tablet_normal_ = tablet_user_normal_;
        tablet_up_ = tablet_user_up_;
        return;
    }
    const glm::vec3 f = last_head_forward_;
    glm::vec3 level(f.x, 0.0f, f.z);
    level = glm::length(level) > 1e-4f ? glm::normalize(level) : glm::vec3(0.0f, 0.0f, -1.0f);
    tablet_at_ = fan_eye_ + level * 0.38f - glm::vec3(0.0f, 0.20f, 0.0f);
    tablet_normal_ = glm::normalize(fan_eye_ - tablet_at_);
    const glm::vec3 up = glm::vec3(0, 1, 0) - tablet_normal_ * tablet_normal_.y;   // U = Up - N (Up . N) (XT:717)
    tablet_up_ = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
}

WorldQuad WarlokXrGame::tablet_quad(float aspect_h_over_w) const {
    WorldQuad q;
    q.center = tablet_at_;
    q.normal = tablet_normal_;
    // Its own up, as placed or as a fist left it (a carried tablet keeps its tilt and roll), squared to its normal.
    glm::vec3 up = tablet_up_ - q.normal * glm::dot(tablet_up_, q.normal);
    if (glm::length(up) <= 1e-4f) up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
    q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    q.width = 0.42f;
    q.height = 0.42f * aspect_h_over_w;
    return q;
}

// BuildVsI: the boss stage behind, your portrait left over a teal ramp, the rival's right over a crimson one, the red slash
// with her name in Drama ivory, VS in Drama GoldHi with an (8, 8) shadow, the crimson plaque (RIVAL | BOSS · DUEL n OF N,
// the venue, her line in curled quotes) and each side's chips on a plaque in its colour.
void WarlokXrGame::rebuild_vs_page() {
    auto& c = vs_canvas_;
    c.clear(Color::rgba(0, 0, 0, 255));
    const auto& node = WarlokRun::CurrentNode(run_);
    const VsCast rival = vs_cast(ui::fstr_to_utf8(FString(node.Id)));
    const std::string ds = "ui_art/DS/";
    c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image(ds + "gen_mood_boss_stage.jpg"), true, 77);
    c.draw_image({ 0, 120, 700, 960 }, fonts_.load_cpu_image(ds + "portrait_the_ronin.jpg"), true, 242);
    ramp_h(c, 0, 0, 760, 1080, Color::hex(0x00463C, 140), true);
    c.draw_image({ 1160, 60, 760, 1020 }, fonts_.load_cpu_image(ds + rival.portrait + ".jpg"), true, 255);
    ramp_h(c, 1160, 60, 200, 1020, Color::rgba(0, 0, 0, 200), true);    // SoftEdges "lt"
    ramp_h(c, 500, 120, 200, 960, Color::rgba(0, 0, 0, 200), false);    // SoftEdges "rt"
    ramp_h(c, 1100, 0, 820, 1080, Color::hex(0x3C0000, 153), false);
    slash(c, 300.0f, 420.0f, 1320.0f, 200.0f, Color::hex(0xC42A2F, 242), -10.0f);
    text(c, fonts_, FontRole::Drama, 96, rival.name, 360, 450, 1200, Color::hex(0xE7E7E4), true);
    {
        const ui::TextMask vs = fonts_.text_mask_size(FontRole::Drama, 150, "VS", 0.0f, 0);
        const int x = 760 + (400 - vs.w) / 2, y = 236;
        c.draw_text_tracked(FontRole::Drama, 150, "VS", 0.0f, 0, x + 8, y + 8, Color::rgba(0, 0, 0, 255));
        c.draw_text_tracked(FontRole::Drama, 150, "VS", 0.0f, 0, x, y, Color::hex(0xF0D890));
    }
    // The plaque (XR layout: x 420, y 650, 1080 wide, as tall as her line).
    {
        const int px = 420, py = 650, pw = 1080, ix = px + 36, iw = pw - 72;
        std::string said = ui::fstr_to_utf8(FString(node.Intro));
        while (!said.empty() && (said.front() == ' ' || said.front() == '"')) said.erase(said.begin());
        while (!said.empty() && (said.back() == ' ' || said.back() == '"')) said.pop_back();
        said = "\xE2\x80\x9C" + said + "\xE2\x80\x9D";
        // her line wrapped at the plaque's inner width
        std::vector<std::string> lines;
        std::string cur;
        size_t i = 0;
        while (i <= said.size()) {
            size_t sp = said.find(' ', i);
            if (sp == std::string::npos) sp = said.size();
            const std::string word = said.substr(i, sp - i);
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && fonts_.measure_text_ex(FontRole::Drama, 38, trial, 0.0f) > iw) { lines.push_back(cur); cur = word; }
            else cur = trial;
            i = sp + 1;
        }
        lines.push_back(cur);
        const int lh = static_cast<int>(38 * 1.15f * 1.3f);
        const int ph = std::clamp(118 + static_cast<int>(lines.size()) * lh + 30, 140, 300);
        c.fill_rounded_rect({ px, py, pw, ph }, 16, Color::hex(0x2A0006, 235));
        c.stroke_rounded_rect({ px, py, pw, ph }, 16, 2, Color::hex(0xC09852, 220));
        text(c, fonts_, FontRole::Body, 30, std::string(node.bBoss ? "BOSS" : "RIVAL") + " \xC2\xB7 DUEL " + std::to_string(run_.Node + 1) + " OF " +
                                               std::to_string(WarlokRun::NumNodes()), ix, py + 22, iw, Color::hex(0xF0D890), false, 2.0f);
        text(c, fonts_, FontRole::Body, 25, rival.venue, ix, py + 66, iw, Color::hex(0xE7E7E4, 204), false, 1.5f);
        for (size_t k = 0; k < lines.size(); ++k) text(c, fonts_, FontRole::Drama, 38, lines[k], ix, py + 118 + static_cast<int>(k) * lh, iw, Color::hex(0xE7E7E4), false);
    }
    // Each side's chips on a plaque under its portrait.
    auto chips = [&](const std::string& s, bool mine) {
        const int fp = 34, bh = fp * 2, bw = 560, bx = mine ? 60 : 1920 - 60 - bw, by = 1080 - 44 - bh;
        c.fill_rounded_rect({ bx, by, bw, bh }, 14, Color::hex(0x0E0A08, 235));
        c.stroke_rounded_rect({ bx, by, bw, bh }, 14, 2, mine ? Color::hex(0xC09852, 230) : Color::hex(0xE0454B, 217));
        const ui::TextMask m = fonts_.text_mask_size(FontRole::Body, fp, s, 2.0f, 0);
        c.draw_text_tracked(FontRole::Body, fp, s, 2.0f, 0, bx + (bw - m.w) / 2, by + (bh - m.h) / 2, mine ? Color::hex(0xF0D890) : Color::hex(0xE0454B));
    };
    chips("YOU \xC2\xB7 " + std::to_string(std::max(1, static_cast<int>(run_.Tokens))) + " CHIPS", true);
    chips(upper(short_name(rival.name)) + " \xC2\xB7 " + std::to_string(WarlokCore::GStartLP) + " CHIPS", false);
    // C.Crt(): the faint scanlines over the page.
    c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image(ds + "fx_crt.png"), false, 40);
    c.commit();
}

// PauseMenuWidgetI.cpp:129-177 (XR): the lacquer plate at (560, 40) 800 x 1000, PAUSED in Poppins capitals, the items
// (RESUME, RECENTER VIEW, VIEW MY DECK in a duel, SETTINGS, RULES & HANDS, FORFEIT DUEL, QUIT TO TITLE) as 340 x 130
// plates in two columns 60 px apart, rows 160 px from y 250; the run's line and "THE MENU PLAQUE AGAIN  RESUME" under them.
void WarlokXrGame::rebuild_pause_page() {
    auto& c = pause_canvas_;
    c.clear(Color::rgba(0, 0, 0, 0));
    c.set_button_style(ui::UiCanvas::ButtonStyle::Plaque);
    if (pause_sub_ == 1) { paint_pause_settings(c); c.commit(); return; }
    if (pause_sub_ == 2) { paint_pause_rules(c); c.commit(); return; }
    if (pause_sub_ == 3 && screen_ == XrScreen::Duel) { paint_pause_deck(c); c.commit(); return; }
    if (pause_sub_ == 4 && screen_ == XrScreen::Duel) {
        // BuildForfeitPage (PauseMenuWidgetI.cpp:793-820): it asks first; in a run one loss ends it. KEEP PLAYING lit.
        plate(c, { 560, 150, 800, 730 }, "lac");
        menu_title(c, fonts_, "FORFEIT?", 560, 212, 800, 60, true, 300);
        const bool in_run = WarlokRun::IsRunActive(run_);
        const auto lines = wrap(fonts_, FontRole::PoppinsMed, 26,
                                in_run ? "YOU LOSE THIS DUEL, AND THE RUN WITH IT: LOSE ONCE AND THE HOUSE WINS." : "YOU LOSE THIS DUEL.", 680, 0.3f);
        for (size_t k = 0; k < lines.size(); ++k) text(c, fonts_, FontRole::PoppinsMed, 26, lines[k], 620, 370 + static_cast<int>(k * 26 * 1.45f), 680,
                                                      Color::hex(0xE7E7E4), true, 0.3f);
        c.set_button_px(38);
        c.button("forfeit_confirm", { 640, 520, 640, 130 }, "FORFEIT", hovered_btn_id_ == "forfeit_confirm", false);
        c.button("pause_back", { 640, 700, 640, 130 }, "KEEP PLAYING", hovered_btn_id_ == "pause_back", true);
        c.commit();
        return;
    }
    plate(c, { 560, 40, 800, 1000 }, "lac");
    menu_title(c, fonts_, "PAUSED", 560, 100, 800, 64, true, 360);
    struct Item { std::string label; std::string id; bool primary; };
    std::vector<Item> items = { { "RESUME", "pause_resume", true }, { "RECENTER VIEW", "pause_recenter", false } };
    const bool duel = screen_ == XrScreen::Duel;
    if (duel) items.push_back({ "VIEW MY DECK", "deck_view", false });
    items.push_back({ "SETTINGS", "pause_settings", false });
    // The top-level English / Chinese switch, right in the pause menu.
    items.push_back({ settings_.language == "en" ? "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87 / EN" : "ENGLISH / \xE4\xB8\xAD\xE6\x96\x87", "set_lang", false });
    items.push_back({ "RULES & HANDS", "pause_rules", false });
    if (duel && !duel_.IsOver()) items.push_back({ "FORFEIT DUEL", "pause_forfeit", false });   // only while CanForfeit (PMI:145)
    items.push_back({ confirm_action_ == "back_to_title" ? "POKE AGAIN: QUIT THE RUN" : "QUIT TO TITLE", "back_to_title", false });
    const bool two = items.size() > 4;
    const int step = items.size() > 3 ? 160 : 190, pw = two ? 340 : 640;
    c.set_button_px(two ? 32 : 38);
    for (size_t i = 0; i < items.size(); ++i) {
        const int px = two ? 590 + static_cast<int>(i % 2) * (pw + 60) : 640;
        const int py = 250 + static_cast<int>(two ? i / 2 : i) * step;
        c.button(items[i].id, { px, py, pw, 130 }, items[i].label, hovered_btn_id_ == items[i].id, items[i].primary);
    }
    // The line under them (BuildI): in a duel the rival, the turn and the table; on the run's hub the next table and your chips.
    std::string info;
    if (WarlokRun::IsRunActive(run_)) {
        const std::string rival = upper(short_name(vs_cast(ui::fstr_to_utf8(FString(WarlokRun::CurrentNode(run_).Id))).name));
        info = duel ? rival + " \xC2\xB7 TURN " + std::to_string(WarlokCore::TurnShown(duel_)) + " \xC2\xB7 TABLE " + std::to_string(run_.Node + 1)
                    : "TABLE " + std::to_string(run_.Node + 1) + " OF " + std::to_string(WarlokRun::NumNodes()) + " \xC2\xB7 " + rival + " \xC2\xB7 " +
                          std::to_string(run_.Tokens) + " CHIPS";
    }
    if (!info.empty()) text(c, fonts_, FontRole::Body, 30, info, 600, 896, 720, Color::hex(0xE7E7E4, 217), true, 1.5f);
    text(c, fonts_, FontRole::Body, 26, using_hands_ ? "THE MENU PLAQUE AGAIN  RESUME" : "MENU BUTTON  RESUME", 600, 956, 720, Color::hex(0xB8B8B4), true, 1.5f);
    c.commit();
}

// GameOverWidgetI.cpp BuildI (XR, a run's loss): page 0 over the boss stage veiled crimson: the dark slash with "You Lose"
// in Drama ivory, the rows (RIVAL, TURNS, CHIPS LEFT, RIVAL CHIPS, HOW) on a crimson plate, SEE RUN SUMMARY. Page 1 (the
// Defeat screen): "The House Wins" on the red slash over the Red Count, the table and who beat you, the run's numbers, NEW
// RUN and MAIN MENU.
void WarlokXrGame::rebuild_result_page() {
    auto& c = result_canvas_;
    c.clear(Color::rgba(0, 0, 0, 255));
    const std::string ds = "ui_art/DS/";
    const auto& node = WarlokRun::CurrentNode(run_);
    const VsCast rival = vs_cast(ui::fstr_to_utf8(FString(node.Id)));
    c.set_button_style(ui::UiCanvas::ButtonStyle::Plaque);
    c.set_button_px(34);
    auto drama = [&](const std::string& t, int y, int px) {
        const ui::TextMask m = fonts_.text_mask_size(FontRole::Drama, px, t, 0.0f, 0);
        const int x = (1920 - m.w) / 2;
        c.draw_text_tracked(FontRole::Drama, px, t, 0.0f, 0, x + 8, y + 8, Color::rgba(0, 0, 0, 255));
        c.draw_text_tracked(FontRole::Drama, px, t, 0.0f, 0, x, y, Color::hex(0xE7E7E4));
    };
    if (screen_ != XrScreen::Defeat) {
        c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image(ds + "gen_mood_boss_stage.jpg"), true, 166);
        c.fill_rect({ 0, 0, 1920, 1080 }, Color::hex(0x3C0000, 102));
        slash(c, 200.0f, 120.0f, 1520.0f, 230.0f, Color::hex(0x2A0006, 242), -6.0f);
        drama("You Lose", 150, 150);
        using R = WarlokCore::EWinReason;
        const char* how = duel_result_reason_ == R::LP ? "OUT OF CHIPS" : duel_result_reason_ == R::Checkmate ? "LEADER SURROUNDED"
                        : duel_result_reason_ == R::DeckOut ? "DECK-OUT" : duel_result_reason_ == R::TurnLimit ? "TURN LIMIT"
                        : duel_result_reason_ == R::Forfeit ? "FORFEIT" : "";
        const std::pair<std::string, std::string> rows[5] = {
            { "RIVAL", upper(short_name(rival.name)) }, { "TURNS", std::to_string(WarlokCore::TurnShown(duel_)) },
            { "CHIPS LEFT", std::to_string(duel_.Players[0].LP) }, { "RIVAL CHIPS", std::to_string(duel_.Players[1].LP) }, { "HOW", how } };
        const int X = 600, Y = 450, W = 720, Gap = 70;
        c.fill_rounded_rect({ 560, 420, 800, 54 + 5 * Gap }, 16, Color::hex(0x2A0006, 235));
        c.stroke_rounded_rect({ 560, 420, 800, 54 + 5 * Gap }, 16, 2, Color::hex(0xC09852, 220));
        for (int i = 0; i < 5; ++i) {
            text(c, fonts_, FontRole::Body, 28, rows[i].first, X, Y + i * Gap + 12, W, Color::hex(0xB8B8B4), false, 2.0f);
            const ui::TextMask v = fonts_.text_mask_size(FontRole::Body, 40, rows[i].second, 1.0f, 0);
            c.draw_text_tracked(FontRole::Body, 40, rows[i].second, 1.0f, 0, X + W - v.w, Y + i * Gap + 2, Color::hex(0xE7E7E4));
            if (i + 1 < 5) c.fill_rect({ X, Y + i * Gap + Gap - 6, W, 1 }, Color::hex(0xB89848, 77));
        }
        c.button("result_continue", { 560, 900, 800, 116 }, "SEE RUN SUMMARY", hovered_btn_id_ == "result_continue", true);
    } else {
        c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image(ds + "gen_red_count_wide.jpg"), true, 89);
        c.fill_rect({ 0, 0, 1920, 1080 }, Color::rgba(0, 0, 0, 51));
        const int backs[5][2] = { { 200, 700 }, { 420, 820 }, { 1500, 760 }, { 1700, 640 }, { 860, 992 } };
        for (const auto& b : backs) c.draw_image({ b[0], b[1], 173, 242 }, fonts_.load_cpu_image(ds + "card_w1_back.png"), false, 217);
        slash(c, 160.0f, 380.0f, 1600.0f, 220.0f, Color::hex(0xC42A2F, 242), -6.0f);
        drama("The House Wins", 405, 140);
        text(c, fonts_, FontRole::Body, 32, "TABLE " + std::to_string(run_.Node + 1) + " OF " + std::to_string(WarlokRun::NumNodes()) +
                                                " \xC2\xB7 DEFEATED BY " + upper(rival.name), 160, 636, 1600, Color::hex(0xF0D890), true, 2.0f);
        text(c, fonts_, FontRole::Body, 26, "DUELS WON " + std::to_string(run_.DuelsWon) + " \xC2\xB7 FUSIONS " + std::to_string(run_.Fusions) +
                                                " \xC2\xB7 CARDS BOUGHT " + std::to_string(run_.CardsBought) + " \xC2\xB7 TALISMANS " +
                                                std::to_string(run_.Talismans.Num()) + " / " + std::to_string(WarlokRun::MaxTalismans) +
                                                " \xC2\xB7 TURNS " + std::to_string(run_.TotalTurns), 160, 690, 1600, Color::hex(0xB8B8B4), true, 1.5f);
        c.button("summary_new_run", { 520, 740, 400, 116 }, "NEW RUN", hovered_btn_id_ == "summary_new_run", true);
        c.button("defeat_main_menu", { 1000, 740, 400, 116 }, "MAIN MENU", hovered_btn_id_ == "defeat_main_menu", false);
    }
    c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image(ds + "fx_crt.png"), false, 40);
    c.commit();
}

const std::vector<CreditSection>& credit_sections() {
    static const std::vector<CreditSection> all = {
        { "TOOLS", { "BLENDER  \xC2\xB7  UNREAL ENGINE 5 (WHERE THE ASSETS WERE MADE)", "MIDJOURNEY: CARD ART AND CHARACTER CONCEPTS",
                     "TRIPO: 3D FIGURES AND MONSTERS", "SUNO: THE MUSIC", "CODEX IMAGE GENERATION: THE HALL'S TEXTURES AND PAINTINGS" } },
        { "SOUND EFFECTS", { "CC0: KENNEY  \xC2\xB7  RUBBERDUCK" } },
        { "FONTS", { "SILKSCREEN  \xC2\xB7  SPACE MONO  \xC2\xB7  POPPINS  \xC2\xB7  BEBAS NEUE  \xC2\xB7  PLAYFAIR DISPLAY  \xC2\xB7  BODONI MODA  \xC2\xB7  NOTO SANS",
                     "UNDER THE SIL OPEN FONT LICENSE 1.1" } },
        { "OPEN SOURCE", { "OPENXR SDK  \xC2\xB7  VOLK  \xC2\xB7  VULKAN MEMORY ALLOCATOR  \xC2\xB7  CGLTF  \xC2\xB7  STB  \xC2\xB7  MINIAUDIO  \xC2\xB7  NLOHMANN JSON  \xC2\xB7  GLM  \xC2\xB7  FREETYPE  \xC2\xB7  OPUS" } },
        { "WARLOK CHESS", { "\xC2\xA9 2026 WARLOK ENTERTAINMENT. ALL RIGHTS RESERVED." } },
    };
    return all;
}

// The tablet's body (WarlokXRTable.cpp:672-690): a black-lacquer back 0.6 cm thick, 1.2 cm larger than the page each way, 0.45
// cm behind it (flat unlit, Color (0.0045, 0.0035, 0.004)); and a brass grab bar under it, 1.2 cm thick and 0.4 of the page
// wide, 1.7 cm below its foot.
void WarlokXrGame::render_tablet_body(const WorldQuad& page) {
    // The tablet comes up with its page: while the page that opened it is still being painted (a few frames, on the
    // painter's thread) neither is drawn, so the page never pops onto an empty tablet.
    if ((pause_page_shown() && pause_canvas_.hidden()) || (!pause_page_shown() && result_page_shown() && result_canvas_.hidden()) ||
        (!pause_page_shown() && !result_page_shown() && run_page_shown() && vs_canvas_.hidden())) return;
    glm::mat4 basis(1.0f);
    basis[0] = glm::vec4(page.right, 0.0f);
    basis[1] = glm::vec4(page.up, 0.0f);
    basis[2] = glm::vec4(page.normal, 0.0f);
    render::DrawItem back;
    back.mesh = mesh_mgr_->unit_box();
    // XT:686-687: 0.6 cm thick, 1.2 cm larger than the page in all (0.6 cm a side), its middle 0.45 cm behind the page.
    back.model = glm::translate(glm::mat4(1.0f), page.center - page.normal * 0.0045f) * basis *
                 glm::scale(glm::mat4(1.0f), glm::vec3(page.width + 0.012f, page.height + 0.012f, 0.006f));
    back.mode = render::kMatUnlit;
    back.base_color = glm::vec4(0.0045f, 0.0035f, 0.004f, 1.0f);
    renderer_->submit_mesh(back);
    render::DrawItem bar;
    bar.mesh = mesh_mgr_->unit_cylinder();
    glm::mat4 along(1.0f);   // the cylinder's axis (its Y) along the page's right
    along[0] = glm::vec4(page.up, 0.0f);
    along[1] = glm::vec4(page.right, 0.0f);
    along[2] = glm::vec4(page.normal, 0.0f);
    bar.model = glm::translate(glm::mat4(1.0f), page.center - page.up * (page.height * 0.5f + 0.017f) + page.normal * 0.003f) * along *
                glm::scale(glm::mat4(1.0f), glm::vec3(0.012f, page.width * 0.4f, 0.012f));
    bar.mode = render::kMatPropPbr;
    bar.base_color = glm::vec4(0.55f, 0.40f, 0.14f, 1.0f);
    bar.rough_scale = 0.5f;
    bar.metallic = 0.8f;
    renderer_->submit_mesh(bar);
}

WorldQuad WarlokXrGame::tablet_sub_quad(int x, int y, int w, int h) const {
    WorldQuad q = tablet_quad(1080.0f / 1920.0f);
    const float sx = q.width / 1920.0f, sy = q.height / 1080.0f;
    q.center += q.right * ((x + w * 0.5f - 960.0f) * sx) - q.up * ((y + h * 0.5f - 540.0f) * sy) + q.normal * 0.0015f;
    q.width = w * sx;
    q.height = h * sy;
    return q;
}

namespace {

// SpeechPlate (RunWidgetI.cpp:1258-1295): the grand hall at 0.35, her portrait as a framed painting on a soft shadow with a
// brass rim, a dark ramp up from the foot, the lacquer plate (120, 750) 1680 x 270, her name on a crimson plaque, her words
// in Drama ivory 42 px wrapped at 1560 (line height 1.2), the prompt in Poppins capitals right-aligned; the plate is one hit
// region.
void speech_plate(ui::UiCanvas& c, ui::FontBank& f, const VsCast& who, const std::string& said, const std::string& prompt, const std::string& hit) {
    const std::string ds = "ui_art/DS/";
    c.draw_image({ 0, 0, 1920, 1080 }, f.load_cpu_image(ds + "gen_mood_grand_hall.jpg"), true, 89);
    c.fill_rounded_rect({ 1022, 54, 760, 780 }, 8, Color::rgba(0, 0, 0, 140));
    c.draw_image({ 1010, 40, 760, 780 }, f.load_cpu_image(ds + who.portrait + ".jpg"), true, 255);
    c.stroke_rounded_rect({ 1010, 40, 760, 780 }, 4, 3, Color::hex(0xC09852, 230));
    for (int i = 0; i < 420; i += 2) {   // RampV flipped: Void0 at 0.95 at the foot, nothing 420 px up
        c.fill_rect({ 0, 660 + i, 1920, 2 }, Color::hex(0x08080A, static_cast<uint8_t>(242.0f * i / 420.0f)));
    }
    plate(c, { 120, 750, 1680, 270 }, "lac");
    c.fill_rounded_rect({ 160, 708, 440, 64 }, 14, Color::hex(0x7A1820, 247));
    c.stroke_rounded_rect({ 160, 708, 440, 64 }, 14, 2, Color::hex(0xC09852, 242));
    {
        const std::string nm = upper(who.name);
        const int fit = fit_px(f, FontRole::Body, nm, 400, 32, 18, 3.0f);
        const int np = fit > 0 ? fit : 30;
        text(c, f, FontRole::Body, np, nm, 160, 708 + static_cast<int>((64 - np * 1.45f) * 0.5f), 440, Color::hex(0xE7E7E4), true, 3.0f * np / 32.0f);
    }
    const auto lines = wrap(f, FontRole::Drama, 42, said, 1560);
    for (size_t k = 0; k < lines.size() && k < 4; ++k) {
        text(c, f, FontRole::Drama, 42, lines[k], 170, 790 + static_cast<int>(k * 42 * 1.2f * 1.3f), 1560, Color::hex(0xE7E7E4), false);
    }
    if (!prompt.empty()) text_right(c, f, FontRole::Body, 28, upper(prompt), 900, 968, 800, Color::hex(0xB8B8B4), 1.5f);
    c.hit_region(hit, { 120, 750, 1680, 270 });
}

void backdrop(ui::UiCanvas& c, ui::FontBank& f, const char* img, float a) {
    c.draw_image({ 0, 0, 1920, 1080 }, f.load_cpu_image(std::string("ui_art/DS/") + img + ".jpg"), true, static_cast<uint8_t>(a * 255.0f));
}

// FCanvas::Drama, centred in (x, w), from the top of its line box.
void drama(ui::UiCanvas& c, ui::FontBank& f, const std::string& s, int x, int y, int w, int px, Color col) {
    const ui::TextMask m = f.text_mask_size(FontRole::Drama, px, s, 0.0f, 0);
    c.draw_text_tracked(FontRole::Drama, px, s, 0.0f, 0, x + (w - m.w) / 2, y, col);
}

} // namespace

void WarlokXrGame::rebuild_run_page() {
    if (screen_ == XrScreen::VsSplash) { rebuild_vs_page(); return; }
    auto& c = vs_canvas_;
    c.clear(Color::rgba(0, 0, 0, 255));
    c.set_button_style(ui::UiCanvas::ButtonStyle::Plaque);
    c.set_button_px(34);
    const auto hov = [&](const char* id) { return hovered_btn_id_ == id; };
    const VsCast boss = vs_cast("boss");
    if (screen_ == XrScreen::Dialogue) {
        const auto& node = WarlokRun::CurrentNode(run_);
        const VsCast rival = vs_cast(ui::fstr_to_utf8(FString(node.Id)));
        const int line = std::clamp(dialogue_line_, 0, 1);
        const std::string said = rival.lines[line];
        const std::string prompt = (using_hands_ ? "POKE THE PLATE  NEXT   " : "PINCH / TRIGGER  NEXT   ") + std::to_string(line + 1) + " / 2";
        speech_plate(c, fonts_, rival, "\xE2\x80\x9C" + said + "\xE2\x80\x9D", prompt, "dlg_next");
    } else if (screen_ == XrScreen::Summary) {
        const std::string boss_name = upper(boss.name);
        switch (summary_page_) {
        case 0: {
            // Her last words (WarlokHArt.cpp:913-914, PLACEHOLDER lines for Justin's own) on her speech plate, CONTINUE.
            speech_plate(c, fonts_, boss, "\xE2\x80\x9CThe house always takes the last hand. Tonight it was yours.\xE2\x80\x9D\n"
                                          "\xE2\x80\x9CTake your chips. Crimson Vera never forgets a face.\xE2\x80\x9D", "", "summary_next");
            c.button("summary_next", { 1400, 1080 - 76 - 116, 380, 116 }, "CONTINUE", hov("summary_next"), true);
            break;
        }
        case 1: {
            backdrop(c, fonts_, "gen_key_art_duel", 0.3f);
            c.draw_image_tinted({ 0, -200, 1920, 1480 }, fonts_.load_cpu_image("ui_art/DS/radial.png"), 0.94f, 0.85f, 0.56f, 89, false);
            const Color chip_c[4] = { Color::hex(0xC42A2F), Color::hex(0xB89848), Color::hex(0x0A5A50), Color::hex(0x1A1416) };
            UeRandom rng(7);
            for (int i = 0; i < 18; ++i) {
                const int cx = rng.range(80, 1840), cy = rng.range(60, 1000), d = rng.range(40, 90);
                const Color k = chip_c[i % 4];
                const auto* disc = fonts_.load_cpu_image("ui_art/DS/disc.png");
                c.draw_image_tinted({ cx - d / 2, cy - d / 2 + 4, d, d }, disc, 0.0f, 0.0f, 0.0f, 178, false);
                c.draw_image_tinted({ cx - d / 2, cy - d / 2, d, d }, disc, k.r / 255.0f, k.g / 255.0f, k.b / 255.0f, 255, false);
                const int d1 = static_cast<int>(d * 0.88f), d2 = static_cast<int>(d * 0.62f);
                c.draw_image_tinted({ cx - d1 / 2, cy - d1 / 2, d1, d1 }, fonts_.load_cpu_image("ui_art/DS/ring_dashed.png"), 0.91f, 0.91f, 0.89f, 230, false);
                c.draw_image_tinted({ cx - d2 / 2, cy - d2 / 2, d2, d2 }, fonts_.load_cpu_image("ui_art/DS/ring.png"), 0.91f, 0.91f, 0.89f, 178, false);
            }
            slash(c, 160.0f, 160.0f, 1600.0f, 220.0f, Color::hex(0xB89848, 242), -6.0f);
            drama(c, fonts_, "You Broke the House", 160, 195, 1600, 130, Color::hex(0x0B0809));
            plate(c, { 560, 460, 800, 420 }, "gold");
            stat_rows(c, fonts_, 600, 490, { { "DUELS WON", std::to_string(run_.DuelsWon) + " / " + std::to_string(WarlokRun::NumNodes()) },
                                            { "FUSIONS", std::to_string(run_.Fusions) },
                                            { "FINAL DECK", std::to_string(run_.Deck.Num()) + " CARDS" }, { "DEFEATED", boss_name } },
                      720, 80, Color::hex(0x0B0809), 28, Color::hex(0x3C0000));
            c.button("summary_next", { 560, 900, 800, 116 }, "CONTINUE", hov("summary_next"), true);
            break;
        }
        case 2: {
            backdrop(c, fonts_, "gen_mood_grand_hall", 0.6f);
            text(c, fonts_, FontRole::Body, 60, "RUN SUMMARY", 80, 58, 1000, Color::hex(0xF0D890), false, 4.8f);
            text(c, fonts_, FontRole::Body, 26, upper(ui::fstr_to_utf8(WarlokRun::StarterDeckName(run_.Starter))) + " DECK \xC2\xB7 SEED " + std::to_string(run_.Seed),
                 84, 146, 1000, Color::hex(0xB8B8B4), false, 1.5f);
            plate(c, { 80, 200, 700, 820 }, "lac");
            const std::string best = run_.BestHand < 0 ? "NONE" : upper(ui::fstr_to_utf8(WarlokCore::HandName(static_cast<WarlokCore::EHand>(run_.BestHand))));
            stat_rows(c, fonts_, 110, 230, { { "TABLES CLEARED", std::to_string(run_.DuelsWon) + " / " + std::to_string(WarlokRun::NumNodes()) },
                                            { "FINAL DECK", std::to_string(run_.Deck.Num()) + " CARDS" }, { "TOTAL TURNS", std::to_string(run_.TotalTurns) },
                                            { "BEST HAND", best }, { "FUSIONS", std::to_string(run_.Fusions) }, { "CARDS BOUGHT", std::to_string(run_.CardsBought) },
                                            { "CHIPS LEFT", std::to_string(run_.Tokens) },
                                            { "TALISMANS", std::to_string(run_.Talismans.Num()) + " / " + std::to_string(WarlokRun::MaxTalismans) },
                                            { "DEFEATED", boss_name } },
                      640, 82, Color::hex(0xF0D890), 28, Color::hex(0xB8B8B4));
            plate(c, { 820, 200, 1020, 350 }, "lac");
            text(c, fonts_, FontRole::Body, 28, "MVP CARDS", 850, 212, 400, Color::hex(0xF0D890), false, 2.0f);
            std::vector<WarlokCore::FCard> best_cards(run_.Deck.begin(), run_.Deck.end());
            const auto score = [](const WarlokCore::FCard& k) { return WarlokCore::IsRoyal(k) ? -1 : WarlokCore::MonsterAtk(k); };
            std::stable_sort(best_cards.begin(), best_cards.end(), [&](const auto& a, const auto& b) { return score(a) > score(b); });
            for (int i = 0; i < 5 && i < static_cast<int>(best_cards.size()); ++i) {
                c.draw_image({ 850 + i * 196, 260, 180, static_cast<int>(std::lround(180.0f * 1024.0f / 734.0f)) }, card_face_for_page(best_cards[i], vs_dirty_), false, 255);
            }
            c.button("summary_next", { 800, 600, 500, 116 }, "CONTINUE", hov("summary_next"), true);
            c.button("back_to_title", { 1360, 600, 500, 116 }, "TITLE", hov("back_to_title"), false);
            break;
        }
        case 3: {
            backdrop(c, fonts_, "gen_mood_grand_hall", 0.6f);
            c.fill_rect({ 0, 0, 1920, 1080 }, Color::hex(0x08080A, 140));
            text(c, fonts_, FontRole::Body, 60, "WARLOK CHESS", 80, 50, 1000, Color::hex(0xF0D890), false, 4.8f);
            text(c, fonts_, FontRole::Body, 28, "A WARLOK ENTERTAINMENT GAME", 84, 144, 1000, Color::hex(0xF0D890), false, 2.0f);
            text(c, fonts_, FontRole::Body, 22, "WORLDS WORTH PLAYING. STORIES WORTH WATCHING.   WARLOK.NET  \xC2\xB7  justin@warlok.net", 84, 192, 1760,
                 Color::hex(0xB8B8B4), false, 1.0f);
            // CreditColumn (RunWidgetI.cpp:1299-1327), XR sizes: heads Poppins 28 gold (2.5 tracking), lines Poppins 24 ivory, wrapped.
            const auto& all = credit_sections();
            auto column = [&](int x, int y, int w, size_t from, size_t to) {
                for (size_t sct = from; sct < to; ++sct) {
                    if (sct > from) y += 26;
                    text(c, fonts_, FontRole::Body, 28, all[sct].head, x, y, w, Color::hex(0xF0D890), false, 2.5f);
                    y += static_cast<int>(28 * 1.45f) + 10;
                    for (const auto& ln : all[sct].lines) {
                        for (const auto& wl : wrap(fonts_, FontRole::PoppinsMed, 24, ln, w)) {
                            text(c, fonts_, FontRole::PoppinsMed, 24, wl, x, y, w, Color::hex(0xE7E7E4), false);
                            y += static_cast<int>(24 * 1.45f);
                        }
                        y += 10;
                    }
                }
            };
            column(80, 260, 820, 0, std::min<size_t>(kCreditsLeft, all.size()));
            column(980, 260, 860, std::min<size_t>(kCreditsLeft, all.size()), all.size());
            text(c, fonts_, FontRole::Body, 22, kGameVersion, 84, 1000, 400, Color::hex(0x8E8E8A), false, 1.0f);
            c.button("summary_next", { 1300, 940, 540, 116 }, "CONTINUE", hov("summary_next"), true);
            break;
        }
        default: {
            backdrop(c, fonts_, "gen_key_art_duel", 0.3f);
            c.draw_image_tinted({ 0, -200, 1920, 1480 }, fonts_.load_cpu_image("ui_art/DS/radial.png"), 0.94f, 0.85f, 0.56f, 89, false);
            slash(c, 160.0f, 230.0f, 1600.0f, 200.0f, Color::hex(0xB89848, 242), -6.0f);
            drama(c, fonts_, "Thank You for Playing", 160, 262, 1600, 116, Color::hex(0x0B0809));
            plate(c, { 360, 500, 1200, 220 }, "lac");
            text(c, fonts_, FontRole::Body, 30, "MORE TABLES ARE COMING TO CRIMSON VERA ACADEMY", 380, 530, 1160, Color::hex(0xF0D890), true, 2.0f);
            text(c, fonts_, FontRole::Body, 26, "WORLDS WORTH PLAYING. STORIES WORTH WATCHING.", 380, 596, 1160, Color::hex(0xB8B8B4), true, 1.0f);
            text(c, fonts_, FontRole::Body, 26, "WARLOK.NET  \xC2\xB7  justin@warlok.net", 380, 646, 1160, Color::hex(0xE7E7E4), true, 1.0f);
            c.button("summary_new_run", { 400, 800, 540, 116 }, "NEW RUN", hov("summary_new_run"), true);
            c.button("back_to_title", { 980, 800, 540, 116 }, "TITLE", hov("back_to_title"), false);
            text(c, fonts_, FontRole::Body, 22, kGameVersion, 160, 1000, 1600, Color::hex(0x8E8E8A), true, 1.0f);
            break;
        }
        }
    }
    c.draw_image({ 0, 0, 1920, 1080 }, fonts_.load_cpu_image("ui_art/DS/fx_crt.png"), false, 40);
    c.commit();
}

const std::vector<std::pair<std::string, std::vector<std::string>>>& controls_help() {
    static const std::vector<std::pair<std::string, std::vector<std::string>>> help_v2 = {
        { "WITH YOUR HANDS", {
            "PINCH A CARD IN YOUR FAN, HOLD IT OVER A SQUARE AND LET GO: SUMMON, SET A TRAP OR CAST",
            "SPELLS AND TRAPS ARE FREE: PLAY AS MANY A TURN AS YOU LIKE BESIDE YOUR ONE MONSTER",
            "TO FUSE, PULL THE DRAWER UNDER THE TURNTABLE, LAY THE CARDS IN IT AND PUSH IT SHUT",
            "A FIST OR PINCH ON YOUR UNIT CARRIES IT: OPEN ON A SQUARE TO MOVE OR ATTACK",
            "PINCH YOUR UNIT TWICE (OR PINCH WITH YOUR OTHER HAND WHILE HOLDING IT): SWITCH ATK OR DEF",
            "LOWER YOUR CARD HAND ONTO THE FELT PAD TO SET YOUR CARDS DOWN; PINCH THERE TO TAKE THEM BACK" } },
        { "AROUND THE TABLE", {
            "POKE THE LID AND THE TABLETS WITH A FINGERTIP",
            "THE HOURGLASS ENDS YOUR TURN; THE BRASS MENU PLAQUE PAUSES" } },
        { "WITH CONTROLLERS", {
            "POINT AND PULL THE TRIGGER TO SELECT    SQUEEZE THE GRIP TO HOLD",
            "A / X ENDS THE TURN    B / Y SWITCHES YOUR SELECTED UNIT BETWEEN ATK AND DEF",
            "THE LEFT MENU BUTTON PAUSES" } },
    };
    return help_v2;
}

void WarlokXrGame::reset_settings_tab(int tab) {
    // WarlokSettings::ResetTab: the open tab back to its defaults.
    const save::UserSettings d{};
    if (tab == 0) {
        settings_.battle_scenes = d.battle_scenes;
        settings_.game_speed = d.game_speed;
        settings_.large_text = d.large_text;
        settings_.reduced_motion = d.reduced_motion;
        settings_.language = d.language;
        loc_.set_language(settings_.language);
    } else if (tab == 1) {
        settings_.music_vol = d.music_vol;
        settings_.sfx_vol = d.sfx_vol;
        settings_.voice_vol = d.voice_vol;
        audio_->set_music_volume(settings_.music_vol);
        audio_->set_sfx_volume(settings_.sfx_vol);
    } else if (tab == 2) {
        settings_.left_handed = d.left_handed;
        if (xr_session_) xr_session_->adjust_eye_height(d.seat_height_m - settings_.seat_height_m);
        settings_.seat_height_m = d.seat_height_m;
        if (xr_session_) xr_session_->recenter();
    } else {
        settings_.tips_enabled = d.tips_enabled;
    }
    save_store_.save_settings(settings_);
    lid_dirty_ = tablet_dirty_ = duel_hud_dirty_ = menu_plaque_dirty_ = true;
}

// BuildSettingsPage (PauseMenuWidgetI.cpp:268-551), XR: the lacquer plate 1800 x 1020, SETTINGS with its rule, the four tabs
// down the left (GAME, SOUND, SEAT, HELP), BACK and RESET along the foot; the rows from x 620 to 1760, 170 px apart, their
// 120 px choices at the right, the live one lit.
void WarlokXrGame::paint_pause_settings(ui::UiCanvas& c) {
    auto& f = fonts_;
    const auto hov = [&](const std::string& id) { return hovered_btn_id_ == id; };
    const int tab = std::clamp(settings_tab_, 0, 3);
    plate(c, { 60, 30, 1800, 1020 }, "lac");
    menu_title(c, f, "SETTINGS", 110, 76, 800, 50, false, 1700);
    text_right(c, f, FontRole::Body, 24, "KEPT FOR NEXT TIME", 1100, 90, 660, Color::hex(0xB8B8B4), 1.5f);
    const char* names[4] = { "GAME", "SOUND", "SEAT", "HELP" };
    c.set_button_px(30);
    for (int t = 0; t < 4; ++t) c.button("set_tab_" + std::to_string(t), { 110, 230 + t * 170, 420, 130 }, names[t], hov("set_tab_" + std::to_string(t)), t == tab);
    c.button("pause_back", { 620, 900, 420, 120 }, "BACK", hov("pause_back"), false);
    const bool asked = elapsed_sec_ - pause_reset_asked_ < 3.0f;
    c.button("pause_set_reset", { 1090, 900, 420, 120 }, asked ? "RESET: SURE?" : "RESET", hov("pause_set_reset"), asked);

    constexpr int X0 = 620, Xr = 1760, Bh = 120;
    const auto row_y = [](int r) { return 230 + r * 170; };
    const auto row = [&](int y, const std::string& name, const std::string& line, int left, bool live) {
        const int room = left - X0 - 30;
        const int nf = fit_px(f, FontRole::Body, upper(name), room, 34, 18, 2.0f);
        const int np = nf > 0 ? nf : 34;
        text(c, f, FontRole::Body, np, upper(name), X0, y + 8, room, live ? Color::hex(0xF0D890) : Color::hex(0x8E8E8A), false, 2.0f * np / 34.0f);
        const int lf = fit_px(f, FontRole::PoppinsMed, line, room, 27, 14, 0.0f);
        text(c, f, FontRole::PoppinsMed, lf > 0 ? lf : 27, line, X0, y + 64, room, live ? Color::hex(0xE7E7E4, 204) : Color::hex(0x8E8E8A), false);
    };
    const auto choices = [&](int y, const std::vector<std::string>& labels, int lit, int cw, const std::vector<std::string>& ids) {
        const int n = static_cast<int>(labels.size()), gap = 16, left = Xr - n * cw - (n - 1) * gap;
        for (int i = 0; i < n; ++i) {
            const int fp = fit_px(f, FontRole::Body, upper(labels[i]), static_cast<int>((cw - 60) / 1.08f), 26, 14, 2.0f);
            c.set_button_px(fp > 0 ? fp : 22);
            c.button(ids[i], { left + i * (cw + gap), y + 5, cw, Bh }, labels[i], hov(ids[i]), i == lit);
        }
        return left;
    };
    const auto stepper = [&](int y, const char* dl, const char* ul, const std::string& dn, const std::string& up) {
        const int bw = 130, gap = 30, left = Xr - 2 * bw - gap;
        c.set_button_px(30);
        c.button(dn, { left, y + 5, bw, Bh }, dl, hov(dn), false);
        c.button(up, { left + bw + gap, y + 5, bw, Bh }, ul, hov(up), false);
        return left;
    };
    if (tab == 0) {
        int l = choices(row_y(0), { "ON", "OFF" }, settings_.battle_scenes ? 0 : 1, 200, { "set_battle_on", "set_battle_off" });
        row(row_y(0), "BATTLE SCENES", "FIGHTS AND HITS PLAY OUT ON THE BOARD", l, true);
        const int sp = settings_.game_speed < 1.3f ? 0 : (settings_.game_speed < 1.8f ? 1 : 2);
        l = choices(row_y(1), { "NORMAL", "FAST", "FASTER" }, sp, 200, { "set_game_speed_0", "set_game_speed_1", "set_game_speed_2" });
        row(row_y(1), "GAME SPEED", "THE WHOLE DUEL PLAYS OUT QUICKER", l, true);
        l = choices(row_y(2), { "NORMAL", "LARGE" }, settings_.large_text ? 1 : 0, 220, { "set_text_0", "set_text_1" });
        row(row_y(2), "TEXT SIZE", "SMALL TYPE ON EVERY SCREEN, 20% LARGER", l, true);
        // XR: REDUCED MOTION and LANGUAGE share the fourth row as two tiles 50 px apart, each showing its setting.
        const int tw = (Xr - X0 - 50) / 2, ty = row_y(3) + 5;
        const std::string motion = std::string("REDUCED MOTION: ") + (settings_.reduced_motion ? "ON" : "OFF");
        const std::string lang = std::string("LANGUAGE \xC2\xB7 \xE8\xAF\xAD\xE8\xA8\x80: ") + (settings_.language == "en" ? "ENGLISH" : "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87");
        int fp = fit_px(f, FontRole::Body, motion, static_cast<int>((tw - 60) / 1.08f), 26, 14, 2.0f);
        c.set_button_px(fp > 0 ? fp : 20);
        c.button("set_reduced_motion", { X0, ty, tw, Bh }, motion, hov("set_reduced_motion"), settings_.reduced_motion);
        fp = fit_px(f, FontRole::Body, lang, static_cast<int>((tw - 60) / 1.08f), 26, 14, 2.0f);
        c.set_button_px(fp > 0 ? fp : 20);
        c.button("set_lang", { X0 + tw + 50, ty, tw, Bh }, lang, hov("set_lang"), false);
    } else if (tab == 1) {
        // MUSIC, SOUND and VOICE (the narrator's level; nothing plays through it yet): five blocks, then - and +.
        const char* rn[3] = { "MUSIC", "SOUND", "VOICE" };
        const char* rl[3] = { "THE TRACKS UNDER EVERY SCREEN", "CARDS, BATTLES AND THE MENUS", "THE NARRATOR, ONCE ONE IS RECORDED" };
        const float lv[3] = { settings_.music_vol, settings_.sfx_vol, settings_.voice_vol };
        const char* ids[3][2] = { { "set_mus_dn", "set_mus_up" }, { "set_sfx_dn", "set_sfx_up" }, { "set_voice_dn", "set_voice_up" } };
        for (int r = 0; r < 3; ++r) {
            const int y = row_y(r);
            const int l = stepper(y, "-", "+", ids[r][0], ids[r][1]);
            const int bx = l - 40 - 5 * 44, lit = static_cast<int>(std::lround(lv[r] * 5.0f));
            for (int b = 0; b < 5; ++b) c.fill_rounded_rect({ bx + b * 44, y + 51, 34, 28 }, 7, b < lit ? Color::hex(0xF0D890) : Color::hex(0x8E8E8A, 64));
            row(y, rn[r], rl[r], bx, true);
        }
    } else if (tab == 2) {
        // The hand that holds the fan (PMI:539): left_handed puts it in the right hand (fan_hand), so RIGHT is lit then.
        int l = choices(row_y(0), { "LEFT", "RIGHT" }, settings_.left_handed ? 1 : 0, 200, { "set_hand_left", "set_hand_right" });
        row(row_y(0), "CARD HAND", "THE HAND THAT HOLDS YOUR FAN OF CARDS", l, true);
        l = stepper(row_y(1), "- 5", "+ 5", "set_eye_dn", "set_eye_up");
        const std::string cm_text = std::to_string(static_cast<int>(std::lround(settings_.seat_height_m * 100.0f))) + " CM";
        const ui::TextMask cm = f.text_mask_size(FontRole::Body, 32, cm_text, 1.0f, 0);
        c.draw_text_tracked(FontRole::Body, 32, cm_text, 1.0f, 0, l - 230 + (190 - cm.w) / 2, row_y(1) + 40, Color::hex(0xE7E7E4));
        row(row_y(1), "EYE HEIGHT", "SEATED, ABOVE THE FLOOR", l - 230, true);
        c.set_button_px(26);
        c.button("pause_recenter", { Xr - 440, row_y(2) + 5, 440, Bh }, "RECENTER VIEW", hov("pause_recenter"), false);
        row(row_y(2), "RECENTER", "THE TABLE IN FRONT OF YOU AGAIN", Xr - 440, true);
    } else {
        const int l = choices(row_y(0), { "ON", "OFF" }, settings_.tips_enabled ? 0 : 1, 200, { "set_tips_on", "set_tips_off" });
        row(row_y(0), "TIPS", "A WORD THE FIRST TIME YOU MEET EACH THING", l, true);
        // What does what, two columns (the first section on the left), the type fitted to the room above BACK and RESET.
        const auto& help = controls_help();
        const int cw = (Xr - X0) / 2 - 20, top = row_y(1), ch = 880 - top;
        const auto column = [&](int col, float scale, bool draw) {
            int y = top;
            const int x = X0 + col * (cw + 40);
            const int hp = std::max(14, static_cast<int>(26 * scale)), lp = std::max(12, static_cast<int>(22 * scale));
            for (size_t sct = 0; sct < help.size(); ++sct) {
                if ((sct == 0) != (col == 0)) continue;
                if (y > top) y += 18;
                if (draw) text(c, f, FontRole::Body, hp, help[sct].first, x, y, cw, Color::hex(0xF0D890), false, 2.0f);
                y += static_cast<int>(hp * 1.45f) + 8;
                for (const auto& ln : help[sct].second) {
                    // The items, four spaces apart, wrap whole (30 px between them on a line).
                    std::vector<std::string> items;
                    size_t at = 0;
                    while (at <= ln.size()) {
                        const size_t nx = ln.find("    ", at);
                        items.push_back(ln.substr(at, nx == std::string::npos ? std::string::npos : nx - at));
                        if (nx == std::string::npos) break;
                        at = nx + 4;
                    }
                    int lx = 0;
                    for (const auto& it : items) {
                        const auto parts = wrap(f, FontRole::PoppinsMed, lp, it, cw);
                        const int iw = f.measure_text_width(FontRole::PoppinsMed, lp, parts.size() == 1 ? parts[0] : it);
                        if (lx > 0 && (parts.size() > 1 || lx + 30 + iw > cw)) { y += static_cast<int>(lp * 1.4f); lx = 0; }
                        for (size_t k = 0; k < parts.size(); ++k) {
                            if (draw) text(c, f, FontRole::PoppinsMed, lp, parts[k], x + (lx > 0 ? lx + 30 : 0), y, cw, Color::hex(0xE7E7E4), false);
                            if (k + 1 < parts.size()) y += static_cast<int>(lp * 1.4f);
                        }
                        lx = (lx > 0 ? lx + 30 : 0) + (parts.size() == 1 ? iw : f.measure_text_width(FontRole::PoppinsMed, lp, parts.back()));
                    }
                    y += static_cast<int>(lp * 1.4f) + 6;
                }
            }
            return y - top;
        };
        float scale = settings_.large_text ? 1.2f : 1.0f;
        while (scale > 0.6f && std::max(column(0, scale, false), column(1, scale, false)) > ch) scale -= 0.04f;
        column(0, scale, true);
        column(1, scale, true);
    }
}

// BuildRulesPage (PauseMenuWidgetI.cpp:630-789): THE RULES (two columns of gold heads and their lines, worded from the live
// rules) or FUSION HANDS (the fusion table itself), the two tabs at the top right and BACK at the foot.
void WarlokXrGame::paint_pause_rules(ui::UiCanvas& c) {
    namespace WC = WarlokCore;
    auto& f = fonts_;
    const auto hov = [&](const std::string& id) { return hovered_btn_id_ == id; };
    const auto fs = [](const FString& s) { return ui::fstr_to_utf8(s); };
    plate(c, { 60, 30, 1800, 1020 }, "lac");
    menu_title(c, f, rules_tab_ == 0 ? "THE RULES" : "FUSION HANDS", 110, 76, 900, 50, false, 880);
    c.set_button_px(30);
    c.button("rules_tab_0", { 1060, 50, 330, 130 }, "THE RULES", hov("rules_tab_0"), rules_tab_ == 0);
    c.button("rules_tab_1", { 1450, 50, 330, 130 }, "FUSION HANDS", hov("rules_tab_1"), rules_tab_ == 1);
    c.button("pause_back", { 1450, 880, 330, 130 }, "BACK", hov("pause_back"), false);
    // The weakest hand whose fusion fires its burst (FirstBurstingHand): a Pair by the ruleset, a Straight under v2.
    WC::EHand first_burst = WC::EHand::High;
    for (int h = static_cast<int>(WC::EHand::Pair); h <= static_cast<int>(WC::EHand::RoyalFlush); ++h) {
        if (WC::BurstFires(static_cast<WC::EHand>(h))) { first_burst = static_cast<WC::EHand>(h); break; }
    }
    char b[320];
    if (rules_tab_ == 0) {
        std::string hand_line;
        if (WC::GDrawPerTurn > 0) { std::snprintf(b, sizeof b, "YOU START WITH %d CARDS AND DRAW %d EVERY TURN, UP TO %d.", WC::GHandSize, WC::GDrawPerTurn, WC::GHandMax); }
        else { std::snprintf(b, sizeof b, "YOU HOLD %d CARDS AND REFILL EVERY TURN.", WC::GHandSize); }
        hand_line = b;
        const std::string fuse_line = first_burst == WC::EHand::Pair ? "STACK POKER HANDS TO FUSE HUGE MONSTERS WITH BONUS BURSTS."
            : first_burst == WC::EHand::High ? "STACK POKER HANDS TO FUSE HUGE MONSTERS."
            : "STACK POKER HANDS TO FUSE HUGE MONSTERS; A " + upper(fs(WC::HandName(first_burst))) + " OR BETTER ADDS A BONUS BURST.";
        std::snprintf(b, sizeof b, "J SURGES AN ALLY (+%d/+%d) & SHIFTS A TERRAIN CROSS. Q RESHAPES THE 3X3 CENTER. A STRIKES HARD OR SHATTERS FOES.%s",
                      WC::PowerUpBonus(false), WC::PowerUpBonus(true), WC::GAllowFaceDown ? " CAST NOW OR SET FACE-DOWN." : " CAST WHEN PLAYED.");
        const std::string royals = b;
        std::snprintf(b, sizeof b, "K ARE TRAPS, SET NEXT TO YOUR LEADER. SPADE/DIAMOND KINGS CATCH INTRUDERS; HEART/CLUB KINGS STOP ADJACENT ATTACKS & BURN %d CHIPS.",
                      WC::TrapChips());
        const std::string kings = b;
        std::snprintf(b, sizeof b, WC::GDiagonalSteps ? "EVERY UNIT STEPS ONE SQUARE ANY WAY, DIAGONALS TOO. FACE-UP ON ITS HOME TERRAIN, UP TO %d STEPS."
                                                      : "EVERY UNIT STEPS ONE SQUARE: UP, DOWN, LEFT OR RIGHT. FACE-UP ON ITS HOME TERRAIN, UP TO %d STEPS.", WC::GFavorableSteps);
        const std::string steps = b;
        std::snprintf(b, sizeof b, "HOME TERRAIN GIVES +%d ATK/DEF; RIVAL TERRAIN IS -%d. CRUSH SHATTERS MONSTERS WITH 25+ ATK.", WC::GTerrainBonus, WC::GTerrainBonus);
        const std::string terrain = b;
        std::snprintf(b, sizeof b, "OR YOU HAVE MORE CHIPS WHEN THE %d TURNS RUN OUT.", WC::GTurnLimit);
        const std::string turns = b;
        const std::vector<std::pair<std::string, std::vector<std::string>>> left = {
            { "THE CARDS", { hand_line + " 2-10 ARE MONSTERS; " + fuse_line, royals, kings,
                             WC::GSpellsFree ? "ONE MONSTER A TURN: A SUMMON OR A FUSION. SPELLS AND TRAPS ARE FREE: PLAY AS MANY AS YOU LIKE."
                                             : "ONE CARD PLAY A TURN: A SUMMON, A FUSION, A SPELL OR A TRAP." } },
            { "THE BOARD", { steps, terrain, "LEADERS NEVER ATTACK. YOURS MAY STEP ONTO ONE OF YOUR OWN UNITS, WHICH DESTROYS IT." } } };
        const std::vector<std::pair<std::string, std::vector<std::string>>> right = {
            { "BATTLE & CONQUEST", { WC::GAllowFaceDown ? "MOVE ONTO A RIVAL TO ATTACK IT. BOTH CARDS TURN FACE-UP." : "MOVE ONTO A RIVAL TO ATTACK IT.",
                                     "AGAINST ATK: THE LOWER ATK FALLS, AND ITS OWNER LOSES THE DIFFERENCE IN CHIPS. AGAINST DEF: BEAT ITS DEF TO DESTROY IT.",
                                     "BATTLE CONQUEST: WINNING A CLASH CONVERTS THAT SQUARE TO YOUR ELEMENT'S HOME TERRAIN AND GRANTS A PERMANENT +2 ATK/DEF TROPHY.",
                                     "A HIT ON A LEADER COSTS ITS OWNER THE ATTACKER'S ATK." } },
            { "TO WIN", { "THE RIVAL RUNS OUT OF CHIPS;", "OR YOUR UNITS HOLD EVERY SQUARE AROUND THE RIVAL'S LEADER;", turns } } };
        // Both columns at one type scale, fitted together: the left runs to the plate's foot, the right stops above BACK.
        const bool large = settings_.large_text;
        const int left_y = large ? 176 : 196, right_y = 196, left_h = 1030 - left_y, right_h = 860 - right_y;
        float scale = large ? 1.2f : 1.0f;
        const auto heights = [&](float sc, bool draw) {
            const int hp = static_cast<int>(31 * sc), lp = static_cast<int>(27 * sc), top = static_cast<int>((large ? 18 : 30) * sc), gap = static_cast<int>((large ? 8 : 12) * sc);
            const int hl = head_column(c, f, 110, left_y, 820, left, hp, lp, top, gap, draw);
            const int hr = head_column(c, f, 1000, right_y, 780, right, hp, lp, top, gap, draw);
            return std::max(static_cast<float>(hl) / left_h, static_cast<float>(hr) / right_h);
        };
        while (scale > 0.5f && heights(scale, false) > 1.0f) scale -= 0.02f;
        heights(scale, true);
    } else {
        const std::string kind = WC::GBurstChips ? "TERRAIN & CHIP BURSTS" : "TERRAIN BURSTS";
        const std::string when = WC::GAllowFaceDown ? " WHEN SUMMONED FACE-UP" : "";
        const std::string hands_line = first_burst == WC::EHand::Pair
            ? "STACK 2 TO 5 CARDS INTO A POKER HAND. HIGHER HANDS HIT HARDER AND UNLEASH SIGNATURE " + kind + when + "."
            : first_burst == WC::EHand::High ? "STACK 2 TO 5 CARDS INTO A POKER HAND. HIGHER HANDS HIT HARDER."
            : "STACK 2 TO 5 CARDS INTO A POKER HAND. HIGHER HANDS HIT HARDER; FROM A " + upper(fs(WC::HandName(first_burst))) + " UP THEY UNLEASH SIGNATURE " + kind + when + ".";
        const auto para = wrap(f, FontRole::PoppinsMed, 24, hands_line, 1680, 0.3f);
        for (size_t k = 0; k < para.size(); ++k) text(c, f, FontRole::PoppinsMed, 24, para[k], 110, 198 + static_cast<int>(k * 24 * 1.45f), 1680, Color::hex(0xE7E7E4), false, 0.3f);
        const int y0 = 296, step = 58;
        const Color gold = Color::hex(0xF0D890);
        text(c, f, FontRole::Body, 22, "HAND", 110, y0, 300, gold, false, 1.5f);
        text(c, f, FontRole::Body, 22, "FUSION", 420, y0, 230, gold, false, 1.5f);
        text(c, f, FontRole::Body, 22, "ELEMENT", 660, y0, 155, gold, false, 1.5f);
        text(c, f, FontRole::Body, 22, "ATK", 825, y0, 165, gold, false, 1.5f);
        text(c, f, FontRole::Body, 22, "FUSION BURST", 1000, y0, 800, gold, false, 1.5f);
        c.fill_rect({ 110, y0 + 34, 1690, 2 }, Color::hex(0xC09852, 115));
        for (int h = static_cast<int>(WC::EHand::Pair); h <= static_cast<int>(WC::EHand::RoyalFlush); ++h) {
            const auto hand = static_cast<WC::EHand>(h);
            const auto& r = WC::FusionRow(hand);
            const int y = y0 + 42 + (h - static_cast<int>(WC::EHand::Pair)) * step;
            text(c, f, FontRole::Body, 28, upper(fs(WC::HandName(hand))), 110, y, 300, Color::hex(0xE7E7E4), false, 0.8f);
            text(c, f, FontRole::Body, 28, upper(fs(FString(r.Title))), 420, y, 230, gold, false, 0.8f);
            const std::string el = upper(fs(WC::ElementName(r.Element)));
            const Color elc = r.Element == WC::EElement::Wind ? Color::hex(0xD8F4FF) : r.Element == WC::EElement::Water ? Color::hex(0x4FB3FF)
                            : r.Element == WC::EElement::Earth ? Color::hex(0xE0B050) : r.Element == WC::EElement::Fire ? Color::hex(0xFF5A3C) : Color::hex(0xB8B8B4);
            text(c, f, FontRole::Body, 23, el.empty() ? "NONE" : el, 660, y + 5, 155, elc, false, 1.5f);
            int lo = 0, hi = 0;
            WC::FusionAtkRange(hand, lo, hi);
            text(c, f, FontRole::Body, 26, lo == hi ? std::to_string(hi) : std::to_string(lo) + "-" + std::to_string(hi), 825, y + 3, 165, Color::hex(0xE7E7E4), false, 1.5f);
            const std::string bt = upper(fs(WC::FusionBurstText(hand)));
            const std::string burst = bt.empty() ? "\xE2\x80\x94" : bt;
            const int bf = fit_px(f, FontRole::PoppinsMed, burst, 790, 23, 14, 0.4f);
            text(c, f, FontRole::PoppinsMed, bf > 0 ? bf : 21, burst, 1000, y + 5, 800, bt.empty() ? Color::hex(0xB8B8B4) : Color::hex(0x4DFFC9), false, 0.4f);
        }
        std::snprintf(b, sizeof b, "NO HAND (HIGH CARD): THE FIRST CARD IS PLAYED, THE REST BURN TO THE GRAVE, AND YOUR HAND REFILLS BACK TO %d.", WC::GHandSize);
        const auto foot = wrap(f, FontRole::PoppinsMed, 23, WC::GDrawPerTurn > 0 ? std::string("NO HAND (HIGH CARD): THE FIRST CARD IS PLAYED AND THE REST BURN TO THE GRAVE.") : std::string(b), 1300, 0.3f);
        for (size_t k = 0; k < foot.size(); ++k) text(c, f, FontRole::PoppinsMed, 23, foot[k], 110, 892 + static_cast<int>(k * 23 * 1.45f), 1300, Color::hex(0xB8B8B4), false, 0.3f);
    }
}

// BuildDeckPage (PauseMenuWidgetI.cpp:576-624): the cards still in your deck, by suit then rank (the draw order stays hidden),
// eight a page; your hand and grave as counts; PREV / NEXT / BACK.
void WarlokXrGame::paint_pause_deck(ui::UiCanvas& c) {
    auto& f = fonts_;
    const auto hov = [&](const std::string& id) { return hovered_btn_id_ == id; };
    const auto& me = duel_.Players[0];
    std::vector<WarlokCore::FCard> cards(me.Deck.begin(), me.Deck.end());
    std::stable_sort(cards.begin(), cards.end(), [](const auto& a, const auto& b2) {
        return a.Suit != b2.Suit ? static_cast<uint8_t>(a.Suit) < static_cast<uint8_t>(b2.Suit) : a.Rank < b2.Rank;
    });
    constexpr int per = 8;
    const int pages = std::max(1, (static_cast<int>(cards.size()) + per - 1) / per);
    pause_deck_page_ = std::clamp(pause_deck_page_, 0, pages - 1);
    plate(c, { 60, 30, 1800, 1020 }, "lac");
    menu_title(c, f, "YOUR DECK \xC2\xB7 " + std::to_string(cards.size()) + " LEFT", 110, 62, 1100, 48, false, 0);
    text(c, f, FontRole::Body, 20, "IN YOUR HAND " + std::to_string(me.Hand.Num()) + " \xC2\xB7 IN THE GRAVE " + std::to_string(me.Grave.Num()) + " \xC2\xB7 PAGE " +
                                    std::to_string(pause_deck_page_ + 1) + " / " + std::to_string(pages) + " \xC2\xB7 SORTED, NOT THE DRAW ORDER",
         112, 136, 1300, Color::hex(0xB8B8B4), false, 1.5f);
    constexpr int cw = 210, gap = 30, x0 = 110, y0 = 190;
    const int chh = static_cast<int>(std::lround(cw * 1024.0f / 734.0f));
    for (int k = 0; k < per; ++k) {
        const int i = pause_deck_page_ * per + k;
        if (i >= static_cast<int>(cards.size())) break;
        c.draw_image({ x0 + (k % 4) * (cw + gap), y0 + (k / 4) * (chh + gap), cw, chh }, card_face_for_page(cards[i], tablet_dirty_), false, 255);
    }
    c.set_button_px(38);
    c.button("pause_deck_prev", { 1100, 230, 700, 140 }, "PREV", hov("pause_deck_prev"), false, pause_deck_page_ > 0);
    c.button("pause_deck_next", { 1100, 420, 700, 140 }, "NEXT", hov("pause_deck_next"), false, pause_deck_page_ + 1 < pages);
    c.button("pause_back", { 1100, 820, 700, 140 }, "BACK", hov("pause_back"), true);
}

// The images this run's tablet pages draw, for the asset loader to decode ahead of them (request_page_images): the VS
// splash for its table, the boss's words, a lost duel's pages and the ending's. Keep it with the pages above: an image
// missing here is decoded inside its page's repaint, on the frame thread, and logged "WARLOK_LOAD late".
std::vector<std::string> WarlokXrGame::run_page_images(const WarlokRun::FRunState& run) const {
    const std::string ds = "ui_art/DS/";
    std::vector<std::string> v = { ds + "gen_mood_boss_stage.jpg", ds + "portrait_the_ronin.jpg", ds + "fx_crt.png" };
    if (run.Node >= 0 && run.Node < WarlokRun::NumNodes()) {
        const auto& node = WarlokRun::GetNode(run.Node);
        v.push_back(ds + vs_cast(ui::fstr_to_utf8(FString(node.Id))).portrait + ".jpg");
        if (node.bBoss) v.push_back(ds + "gen_mood_grand_hall.jpg");
    }
    if (run.Phase == WarlokRun::EPhase::Defeat) {
        v.push_back(ds + "gen_red_count_wide.jpg");
        v.push_back(ds + "card_w1_back.png");
    }
    if (run.Phase == WarlokRun::EPhase::Summary) {
        for (const char* n : { "gen_mood_grand_hall.jpg", "gen_key_art_duel.jpg", "radial.png", "disc.png", "ring_dashed.png", "ring.png" }) v.push_back(ds + n);
        v.push_back(ds + vs_cast("boss").portrait + ".jpg");
    }
    return v;
}

} // namespace warlok::game
