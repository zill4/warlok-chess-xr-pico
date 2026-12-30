#include "game/warlok_xr_game.h"
#include "core/cvar.h"
#include "core/log.h"
#include "WarlokArtMap.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace warlok::game {

using namespace warlok::ui;

namespace {

void draw_frame_header(UiCanvas& c, const std::string& title, const std::string& subtitle, bool large_text) {
    if (c.button_style() == UiCanvas::ButtonStyle::Phosphor) {
        // On the case's lid (a page not ported from Unreal yet): the lid's glass, header and rules (ShowPage's chrome).
        // The glass and its rule on the glass's own layer, the words on theirs, what follows on the press layer.
        const int W = static_cast<int>(c.width());
        c.set_layer(2);
        if (c.layered()) c.clear(Color::rgba(0, 0, 0, 0));
        c.set_layer(0);
        c.clear(Color::hex(0x010402));
        c.fill_rect({ 0, 118, W, 2 }, Color::hex(0x0E3B24));
        c.set_layer(1);
        c.draw_text(FontRole::Pixel, large_text ? 46 : 40, title, 48, 26, W - 96, Align::Left, Color::hex(0x39FF88), false);
        if (!subtitle.empty()) {
            c.draw_text(FontRole::Mono, large_text ? 24 : 21, subtitle, 48, 80, W - 96, Align::Left, Color::hex(0x2BBF68), false);
        }
        c.set_layer(2);
        return;
    }
    c.clear(Color::rgba(0, 0, 0, 0));
    c.fill_rounded_rect({0, 0, static_cast<int>(c.width()), static_cast<int>(c.height())}, 24, Color::hex(0x131018, 250));
    c.fill_gradient_v({8, 8, static_cast<int>(c.width()) - 16, 108}, Color::hex(0x281B2C, 252), Color::hex(0x1B1422, 250));
    c.stroke_rounded_rect({4, 4, static_cast<int>(c.width()) - 8, static_cast<int>(c.height()) - 8}, 22, 4, theme::kGold);
    c.fill_rect({24, 114, static_cast<int>(c.width()) - 48, 2}, theme::kGoldDim);

    const int tpx = large_text ? 56 : 50;
    const int spx = large_text ? 25 : 22;
    c.draw_text(FontRole::Display, tpx, title, 36, 16, static_cast<int>(c.width()) - 72, Align::Left, theme::kGoldBright);
    if (!subtitle.empty()) {
        c.draw_text(FontRole::Body, spx, subtitle, 36, 76, static_cast<int>(c.width()) - 72, Align::Left, theme::kMutedText);
    }
}

const char* win_reason_banner(WarlokCore::EWinReason r) {
    switch (r) {
        case WarlokCore::EWinReason::LP:        return "OUT OF CHIPS";
        case WarlokCore::EWinReason::Checkmate: return "LEADER IS SURROUNDED";
        case WarlokCore::EWinReason::DeckOut:   return "DECK EXHAUSTED";
        case WarlokCore::EWinReason::TurnLimit: return "TURN LIMIT REACHED";
        case WarlokCore::EWinReason::Forfeit:   return "FORFEITED";
        default: return "DUEL COMPLETE";
    }
}

const char* hero_rig_for_deck(WarlokRun::EStarterDeck d) {
    switch (d) {
        case WarlokRun::EStarterDeck::Samurai: return "sam_10s";
        case WarlokRun::EStarterDeck::Dragons: return "drg_10s";
        case WarlokRun::EStarterDeck::Arcane:  return "arc_10s";
        case WarlokRun::EStarterDeck::Undead:  return "und_10s";
        case WarlokRun::EStarterDeck::Golems:  return "gol_10s";
        default: return "sam_10s";
    }
}

// ---- The case's lid screen, as Unreal draws it (Source/WarlokChess/LidScreenWidget.cpp, 2026-12-04) -------------------
// The phosphor palette (WarlokDS Col::Phos and the lid's own): green words on near-black glass, dim green rules, a pale
// green for what's lit. Silkscreen for words, Space Mono for small print; art tinted phosphor, scanlines over everything.
namespace lid {
constexpr Color kGreen = Color::hex(0x39FF88);
constexpr Color kDim = Color::hex(0x2BBF68);
constexpr Color kRule = Color::hex(0x0E3B24);
constexpr Color kLit = Color::hex(0xCFFFE2);
constexpr Color kGlass = Color::hex(0x010402);
constexpr Color kWarnFrame = Color::hex(0xFF7A7A, 204);
constexpr Color kWarnText = Color::hex(0xFFB0B0);
inline Color green(uint8_t a) { return Color::hex(0x39FF88, a); }
inline Color glass(uint8_t a) { return Color::hex(0x010402, a); }

// A line of Silkscreen fitted to a width (Unreal FitPx): the size, smaller until it fits.
int fit(FontBank& f, FontRole role, const std::string& s, int max_w, int px) {
    while (px > 10 && f.measure_text_width(role, px, s) > max_w) px -= 1;
    return px;
}

void term(UiCanvas& c, FontBank& f, const std::string& s, int x, int y, int w, int px, Color col, Align a = Align::Left) {
    c.draw_text(FontRole::Pixel, fit(f, FontRole::Pixel, s, w, px), s, x, y, w, a, col, false);
}

// What is drawn while one of these lives goes to that depth of the lid's layered glass (ULidScreenWidget::Group,
// LidScreenWidget.h:384-388): 0 the glass itself, 1 the words, 3 the rival's portrait. Then back to 2, what you press,
// which is where a page draws unless it says otherwise. On a canvas with no layers it changes nothing.
struct OnLayer {
    UiCanvas& c;
    OnLayer(UiCanvas& cv, int depth) : c(cv) { c.set_layer(depth); }
    ~OnLayer() { c.set_layer(2); }
};

// The glass under every page: near-black, the tube's warm green centre.
void glass_under(UiCanvas& c, FontBank& f) {
    // A page starts here: its press layer, its words and its portrait layer clear, and the glass on its own layer (D0:
    // LidScreenWidget.cpp:1239-1240).
    c.set_layer(2);
    if (c.layered()) c.clear(Color::rgba(0, 0, 0, 0));
    const OnLayer on_glass(c, 0);
    const int W = static_cast<int>(c.width()), H = static_cast<int>(c.height());
    // The glass is the same on every page: painted once for a canvas of this size, then copied in (a pass over every
    // pixel in linear light each repaint was a quarter of a lid repaint; docs/XR_PORT_AUDIT.md E5).
    // It is painted on a canvas of its own (no texture), so the page's canvas takes it as kept pixels whether it draws
    // at once or keeps a list for the painter's thread.
    static std::shared_ptr<const std::vector<uint8_t>> kept;
    static int kept_w = 0, kept_h = 0;
    if (kept_w == W && kept_h == H && kept) { c.clear_to(kept); return; }
    if (const CpuImage* radial = f.load_cpu_image("ui_art/DS/radial.png")) {
        UiCanvas glass;
        glass.init(nullptr, &f, static_cast<uint32_t>(W), static_cast<uint32_t>(H));
        glass.clear(kGlass);
        // P.Img("radial", -200, -300, W + 400, H + 600, 0.9, Col::S(0x0B4A28))
        glass.draw_image_tinted({ -200, -300, W + 400, H + 600 }, radial, 0.00335f, 0.0685f, 0.0212f, 230, false);
        kept = std::make_shared<const std::vector<uint8_t>>(glass.pixel_data());
        kept_w = W; kept_h = H;
        c.clear_to(kept);
        return;
    }
    c.clear(kGlass);
}

// Scanlines over the whole glass (P.Img("fx_crt", 0, 0, W, H, 0.85)): on the glass's own layer, under the words, the
// buttons, the cards and the portrait, which stand in front of it (LidScreenWidget.cpp:1354).
void scanlines_over(UiCanvas& c, FontBank& f) {
    // (WARLOK_LID_SCAN_OVER=1, a development switch: on the nearest layer instead, over everything as it was before the
    // layers, to measure what the layers' blending alone changes.)
    static const bool over_all = std::getenv("WARLOK_LID_SCAN_OVER") != nullptr;
    const OnLayer on_glass(c, over_all ? 3 : 0);
    if (const CpuImage* crt = f.load_cpu_image("ui_art/DS/fx_crt.png")) {
        c.draw_image_tinted({ 0, 0, static_cast<int>(c.width()), static_cast<int>(c.height()) }, crt, 1.0f, 1.0f, 1.0f, 217, false);
    }
}

constexpr Color kGoldHi = Color::hex(0xF0D890);
constexpr Color kDashes = Color::hex(0x1F7A4C);
constexpr Color kRedPrice = Color::hex(0xC42A2F);
inline Color dim(uint8_t a) { return Color::hex(0x2BBF68, a); }
inline Color rule(uint8_t a) { return Color::hex(0x0E3B24, a); }

// Space Mono, wrapped in its box (Unreal's FCanvas::Body).
void body(UiCanvas& c, const std::string& s, Rect box, int px, Color col) {
    c.draw_text_wrapped(FontRole::Mono, px, s, box, col, 6, false);
}

void dashed_frame(UiCanvas& c, Rect r, Color col) {
    for (int x = r.x + 4; x < r.x + r.w - 4; x += 14) {
        const int w = std::min(8, r.x + r.w - 4 - x);
        c.fill_rect({ x, r.y, w, 2 }, col);
        c.fill_rect({ x, r.y + r.h - 2, w, 2 }, col);
    }
    for (int y = r.y + 4; y < r.y + r.h - 4; y += 14) {
        const int h = std::min(8, r.y + r.h - 4 - y);
        c.fill_rect({ r.x, y, 2, h }, col);
        c.fill_rect({ r.x + r.w - 2, y, 2, h }, col);
    }
}

// 8 x 8 pixel art (Unreal PixelRows): the boss's crown and the talismans' icons.
const char* const kCrown[8] = { "........", "X..XX..X", "XX.XX.XX", "XXXXXXXX", "XXXXXXXX", ".XXXXXX.", ".XXXXXX.", "........" };
void pixel_rows(UiCanvas& c, const char* const* rows, int x, int y, int px, Color col) {
    if (!rows) return;
    for (int r = 0; r < 8; ++r) {
        for (int k = 0; k < 8;) {
            if (rows[r][k] != 'X') { ++k; continue; }
            int e = k;
            while (e < 8 && rows[r][e] == 'X') ++e;
            c.fill_rect({ x + k * px, y + r * px, (e - k) * px, px }, col);
            k = e;
        }
    }
}
const char* const* icon_rows(WarlokRun::ETalisman t) {
    using WarlokRun::ETalisman;
    static const char* const pocket[8] = { "XXX.....", "X.XXX...", "X.X.XXX.", "X.X.X.X.", "X.X.X.X.", "XXX.X.X.", "..XXX.X.", "....XXX." };
    static const char* const ward[8] = { "XXXXXXXX", "X......X", "X..XX..X", "X.XXXX.X", "X..XX..X", ".X....X.", "..X..X..", "...XX..." };
    static const char* const thread[8] = { "XXXXXXX.", ".X...X..", ".XXXXX..", ".X...X..", ".XXXXX..", ".X...X..", "XXXXXXX.", "......XX" };
    static const char* const marker[8] = { "..XXXX..", ".X....X.", "X..XX..X", "X.XXXX.X", "X.XXXX.X", "X..XX..X", ".X....X.", "..XXXX.." };
    static const char* const wink[8] = { "XX....X.", "XX...X..", "....X...", "...X....", "..X.....", ".X...XX.", "X....XX.", "........" };
    static const char* const banner[8] = { "X.......", "XXXXXXX.", "XXXXXX..", "XXXXX...", "XXXXXX..", "XXXXXXX.", "X.......", "X......." };
    switch (t) {
        case ETalisman::DeepPocket: return pocket;
        case ETalisman::LacquerWard: return ward;
        case ETalisman::LuckyThread: return thread;
        case ETalisman::HouseMarker: return marker;
        case ETalisman::CroupiersWink: return wink;
        case ETalisman::None:
        case ETalisman::Count: return nullptr;
        default: return banner;
    }
}
Color icon_color(WarlokRun::ETalisman t, uint8_t a) {
    using WarlokRun::ETalisman;
    switch (t) {
        case ETalisman::GaleBanner: return Color::hex(0xD8F4FF, a);
        case ETalisman::TideBanner: return Color::hex(0x4FB3FF, a);
        case ETalisman::StoneBanner: return Color::hex(0xE0B050, a);
        case ETalisman::EmberBanner: return Color::hex(0xFF5A3C, a);
        default: return Color::hex(0xF0D890, a);
    }
}
void pixel_icon(UiCanvas& c, WarlokRun::ETalisman t, int x, int y, int px, uint8_t a = 255) {
    pixel_rows(c, icon_rows(t), x, y, px, icon_color(t, a));
}

// The rival at each table (WarlokHArt::CastForNode): name, title, portrait, venue.
struct Cast { const char* name; const char* title; const char* portrait; const char* venue; };
const Cast& cast_for_node(const std::string& id) {
    static const Cast mira{ "Mira of the Crossroads", "Rival of the Crossroads", "portrait_mira_crossroads", "THE CROSSROADS" };
    static const Cast ottilie{ "Ottilie Vane", "The Velvet Duchess", "portrait_ottilie_vane", "THE VELVET SALON" };
    static const Cast celestine{ "Celestine Ivory", "The Tower Regent", "portrait_celestine_ivory", "THE TOWER" };
    static const Cast hana{ "Hana", "Rook of the Keep", "portrait_hana", "THE KEEP GATE" };
    static const Cast silas{ "Silas Marrow", "Salon Croupier", "portrait_silas_marrow", "THE CARD ROOM" };
    static const Cast vesper{ "Vesper", "Stair Warden", "portrait_vesper", "THE IVORY STAIR" };
    if (id == "c1") return hana;
    if (id == "c2") return silas;
    if (id == "c3") return vesper;
    if (id == "n2") return ottilie;
    if (id == "boss") return celestine;
    return mira;
}
// WarlokDS::ShortName: "The Red Count" -> "Red Count", "Mira of the Crossroads" -> "Mira".
std::string short_name(const std::string& n) {
    if (n.rfind("The ", 0) == 0) return n.substr(4);
    const size_t sp = n.find(' ');
    return sp == std::string::npos ? n : n.substr(0, sp);
}
std::string upper(std::string s) {
    for (auto& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}
const char* wing_name(int castle) {
    static const char* const names[3] = { "CROSSROADS KEEP", "VELVET CHÂTEAU", "THE IVORY TOWER" };
    return names[std::clamp(castle, 0, 2)];
}
// "7H": the card's rank and suit letter (Unreal PlainLabel).
std::string plain_label(const WarlokCore::FCard& cd) {
    return fstr_to_utf8(WarlokCore::RankLabel(cd.Rank)) + std::string(1, static_cast<char>(WarlokCore::SuitLetter(cd.Suit)));
}
std::string pack_line(const WarlokRun::FPack& pk, bool sealed) {
    if (sealed) return fstr_to_utf8(WarlokRun::PackKind(pk));
    if (pk.Cards.Num() == 0) return std::string();
    bool same_rank = true, same_suit = true;
    for (const auto& cd : pk.Cards) { same_rank &= cd.Rank == pk.Cards[0].Rank; same_suit &= cd.Suit == pk.Cards[0].Suit; }
    static const char* const suits[4] = { "SPADES", "HEARTS", "DIAMONDS", "CLUBS" };
    const char* count = pk.Cards.Num() == 2 ? "TWO" : (pk.Cards.Num() == 3 ? "THREE" : "SOME");
    if (same_suit) return std::string(count) + " " + suits[static_cast<int>(pk.Cards[0].Suit) & 3];
    if (same_rank) return std::string(count) + " " + fstr_to_utf8(WarlokCore::RankLabel(pk.Cards[0].Rank)) + "s · A PAIR";
    return std::to_string(pk.Cards.Num()) + " CARDS";
}
// A card on the glass: its face (or back) fitted to the box (Unreal FCanvas::Card, W1 734 x 1024).
constexpr float kCardAspect = 1024.0f / 734.0f;
void card(UiCanvas& c, const CpuImage* img, int x, int y, int w, uint8_t alpha = 255) {
    if (img) c.draw_image({ x, y, w, static_cast<int>(std::lround(w * kCardAspect)) }, img, false, alpha);
}

// The lid's hover look: a faint green fill and the lit frame.
void lit_box(UiCanvas& c, Rect r) {
    c.fill_rect(r, green(41));
    c.frame(r, 3, kLit);
}
} // namespace lid

} // namespace

void WarlokXrGame::rebuild_lid_ui() {
    auto& c = lid_canvas_;
    lid_carets_.clear();
    lid_card_spots_.clear();
    lid_offer_draws_.clear();
    lid_ticker_.scroll = false;   // set again by the page's ticker if its line scrolls
    const bool menu_page = case_ready_ && screen_ == XrScreen::Title;
    if (!menu_page) menu_built_ = false;   // the next main menu is a new one: its motion begins again
    map_beat_.caret = {};
    const int W = static_cast<int>(c.width());
    const int H = static_cast<int>(c.height());
    const bool lt = settings_.large_text;
    auto hov = [&](const std::string& id) { return hovered_btn_id_ == id; };
    auto is_conf = [&](const std::string& act) { return confirm_action_ == act && confirm_timer_ > 0.0f; };

    // The case's lid screen (Unreal's pages, ported one by one). Pages not ported yet keep the engine's layout in the
    // lid's look (UiCanvas phosphor buttons).
    c.set_button_style(case_ready_ ? UiCanvas::ButtonStyle::Phosphor : UiCanvas::ButtonStyle::Casino);
    if (case_ready_ && screen_ == XrScreen::Title) {
        // ---- The main menu (ULidScreenWidget::BuildMenu, Playtest 4): CONTINUE with a run kept, NEW GAME, SETTINGS, QUIT,
        // 3.5 cm targets down the middle of the glass, the lit one in the hover look with the prompt's >.
        lid::glass_under(c, fonts_);
        struct Item { std::string id, name; };
        std::vector<Item> items;
        std::string run_line;
        if (save_store_.has_saved_run()) {
            items.push_back({ "menu_continue", loc_.tr("CONTINUE") });
            WarlokRun::FRunSave sv;
            if (save_store_.load_run(sv)) {
                if (sv.Run.Phase == WarlokRun::EPhase::Draft) {
                    run_line = "DRAFT " + std::to_string(WarlokRun::DraftRoundOnShow(sv.Run)) + " / " +
                               std::to_string(WarlokRun::DraftLength(sv.Run)) + " · " +
                               fstr_to_utf8(WarlokCore::ChipsText(sv.Run.Tokens));
                } else {
                    const std::string head = "TABLE " + std::to_string(sv.Run.Node + 1) + " OF " + std::to_string(WarlokRun::NumNodes());
                    run_line = sv.bHasDuel ? head + " · A DUEL WAITING, TURN " + std::to_string(WarlokCore::TurnShown(sv.Duel.State))
                                           : head + " · " + fstr_to_utf8(WarlokCore::ChipsText(sv.Run.Tokens));
                }
            }
        }
        items.push_back({ "menu_new", loc_.tr("NEW GAME") });
        items.push_back({ "title_settings", loc_.tr("SETTINGS") });
        items.push_back({ "app_quit", loc_.tr("QUIT") });
        const bool confirm = confirm_action_ == "menu_new";
        const int N = static_cast<int>(items.size());
        const int Iw = 820, Ih = 132, Gap = 38, Ix = (W - Iw) / 2;
        const int Iy0 = (H - (N * Ih + (N - 1) * Gap)) / 2;
        // The menu's motion (FWarlokMenuMotion, LidScreenWidget.cpp:610-752): its items rise 12 px into place as they fade in,
        // 0.26 s each and 0.04 s apart, once the screen is lit; the highlight slides to the lit item in 0.14 s; the confirm
        // fades up over the items in 0.24 s, its panel rising 32 px, and its own highlight slides between its two buttons.
        // Transform and opacity only, never the layout: the presses stay where the items rest. Reduced motion keeps the fades
        // and drops the rises and the slides. The page is built again each frame something moves (tick_menu_motion).
        auto& mo = menu_mo_;
        const bool reduced = settings_.reduced_motion;
        auto ease = [](float u) { const float v = 1.0f - std::clamp(u, 0.0f, 1.0f); return 1.0f - v * v * v * v; };   // FWarlokPickMotion::Ease
        if (!menu_built_) {   // a menu new on the screen: its items come in from the start (Begin(true))
            mo = MenuMotion{};
            mo.sel = std::clamp(menu_sel_, 0, N - 1);
            mo.hi_from = mo.hi_to = static_cast<float>(mo.sel);
            mo.confirm = confirm;
            mo.c_from = mo.c_to = confirm ? 1.0f : 0.0f;
            mo.csel = menu_conf_sel_;
            mo.chi_from = mo.chi_to = static_cast<float>(mo.csel);
        }
        menu_built_ = true;
        mo.items = N;
        const int sel = std::clamp(menu_sel_, 0, N - 1);
        if (sel != mo.sel) {   // Select: from where the highlight is drawn now, so a change mid-slide turns it without a jump
            mo.hi_from = mo.hi_from + (mo.hi_to - mo.hi_from) * ease(mo.hi_t);
            mo.hi_to = static_cast<float>(sel);
            mo.hi_t = reduced ? 1.0f : 0.0f;
            mo.sel = sel;
        }
        if (confirm != mo.confirm) {   // SetConfirm: from wherever it is
            mo.c_from = mo.c_from + (mo.c_to - mo.c_from) * ease(mo.c_t);
            mo.c_to = confirm ? 1.0f : 0.0f;
            mo.c_t = 0.0f;
            mo.confirm = confirm;
            if (confirm) { mo.csel = menu_conf_sel_; mo.chi_from = mo.chi_to = static_cast<float>(mo.csel); mo.chi_t = 1.0f; }   // BACK lit at once
        }
        if (menu_conf_sel_ != mo.csel) {   // SelectConfirm
            mo.chi_from = mo.chi_from + (mo.chi_to - mo.chi_from) * ease(mo.chi_t);
            mo.chi_to = static_cast<float>(menu_conf_sel_);
            mo.chi_t = reduced ? 1.0f : 0.0f;
            mo.csel = menu_conf_sel_;
        }
        auto item_a = [&](int i) { return ease((mo.t - static_cast<float>(std::max(0, i)) * 0.04f) / 0.26f); };   // ItemAlpha
        auto rise = [&](float a, float px) { return reduced ? 0 : static_cast<int>(std::lround(px * (1.0f - a))); };
        auto fade = [](Color col, float a) { col.a = static_cast<uint8_t>(std::lround(col.a * std::clamp(a, 0.0f, 1.0f))); return col; };
        auto glow = [&](Rect r, float a) {   // lid::lit_box at an opacity
            c.fill_rect(r, lid::green(static_cast<uint8_t>(std::lround(41.0f * a))));
            c.frame(r, 3, fade(lid::kLit, a));
        };
        const float up = mo.c_from + (mo.c_to - mo.c_from) * ease(mo.c_t);   // ConfirmShown
        for (int i = 0; i < N; ++i) {
            const Rect rest{ Ix, Iy0 + i * (Ih + Gap), Iw, Ih };
            if (!confirm) c.hit_region(items[i].id, rest);   // the items' presses at rest, hidden while the confirm is up
            const float A = item_a(i);
            if (A <= 0.002f) continue;
            const Rect r{ rest.x, rest.y + rise(A, 12.0f), rest.w, rest.h };
            const bool quit = items[i].id == "app_quit"; // last, and smaller
            c.frame(r, 2, fade(quit ? Color::hex(0x0E3B24, 179) : lid::kRule, A));
            if (items[i].id == "menu_continue" && !run_line.empty()) {
                lid::term(c, fonts_, items[i].name, r.x, r.y + 24, Iw, 44, fade(lid::kGreen, A), Align::Center);
                c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, run_line, Iw - 160, 24), run_line, r.x + 80, r.y + 84,
                            Iw - 160, Align::Center, fade(lid::kDim, A), false);
            } else {
                const int px = quit ? 30 : 44;
                lid::term(c, fonts_, items[i].name, r.x, r.y + (Ih - px) / 2, Iw, px, fade(quit ? lid::kDim : lid::kGreen, A), Align::Center);
            }
        }
        {
            // The highlight: comes in with its item, slides to the lit one, and gives way to the confirm's own.
            const float A = item_a(mo.sel) * (1.0f - up);
            if (A > 0.002f) {
                const float at = mo.hi_from + (mo.hi_to - mo.hi_from) * ease(mo.hi_t);
                const Rect r{ Ix, Iy0 + static_cast<int>(std::lround(at * (Ih + Gap))) + rise(item_a(mo.sel), 12.0f), Iw, Ih };
                glow(r, A);
                lid::term(c, fonts_, ">", r.x + 30, r.y + (Ih - 44) / 2, 60, 44, fade(lid::kLit, A));
            }
        }
        if (up > 0.002f || confirm) {
            // NEW GAME with a run kept: the confirm over the items, its buttons clear of where NEW GAME was.
            c.fill_rect({ 0, 0, W, H }, lid::glass(static_cast<uint8_t>(std::lround(199.0f * up))));
            const int Cw = 1240, Ch = 460, Cx = (W - Cw) / 2, Cy = (H - Ch) / 2 + 16 + rise(up, 32.0f);
            c.fill_rect({ Cx, Cy, Cw, Ch }, lid::glass(static_cast<uint8_t>(std::lround(247.0f * up))));
            c.frame({ Cx, Cy, Cw, Ch }, 3, fade(lid::kGreen, up));
            lid::term(c, fonts_, loc_.tr("START A NEW GAME? YOUR SAVED RUN ENDS."), Cx + 40, Cy + 76, Cw - 80, 40, fade(lid::kGreen, up), Align::Center);
            const int Bw = 500, Bh = 132, BGap = 80, Bx0 = Cx + (Cw - (2 * Bw + BGap)) / 2, By = Cy + Ch - 56 - Bh;
            const int ByRest = (H - Ch) / 2 + 16 + Ch - 56 - Bh;
            for (int k = 0; k < 2; ++k) {
                const Rect r{ Bx0 + k * (Bw + BGap), By, Bw, Bh };
                const std::string id = k == 0 ? "menu_new_confirm" : "menu_cancel";
                c.frame(r, 2, fade(k == 0 ? lid::kWarnFrame : lid::kRule, up));
                lid::term(c, fonts_, k == 0 ? loc_.tr("NEW GAME") : loc_.tr("BACK"), r.x, r.y + (Bh - 40) / 2, Bw, 40,
                          fade(k == 0 ? lid::kWarnText : lid::kGreen, up), Align::Center);
                if (confirm) c.hit_region(id, { r.x, ByRest, Bw, Bh });   // its presses come at once, where they rest
            }
            // The confirm's lit button (BACK to begin with, LSH:217; START presses it), sliding between the two.
            const float at = mo.chi_from + (mo.chi_to - mo.chi_from) * ease(mo.chi_t);
            glow({ Bx0 + static_cast<int>(std::lround(at * (Bw + BGap))), By, Bw, Bh }, up);
        }
        if (!lid_notice_.empty()) {
            // The menu's empty ticker at the foot, for a notice (QUIT asks once; LidScreenWidget.cpp:1793-1797): amber, centred.
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, lid_notice_, 48, H - 70, W - 96, 24, Color::hex(0xFFB000), Align::Center);
        }
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward)) {
        // ---- Run v2 Draft & Post-Win Reward Pick (ULidScreenWidget::BuildPick, LidScreenWidget.cpp:1385-1479) ----
        // 4 cards rendered directly as full 734x1024 mipmapped GPU quads in render_lid_motion() so text stays tack-sharp
        // alongside the briefcase; touch a card to read it enlarged, tap fingers together (pinch) to select (Playtest 29).
        lid::glass_under(c, fonts_);
        const bool is_draft = (screen_ == XrScreen::Draft);
        const std::string label = fstr_to_utf8(WarlokRun::PickLabel(run_));
        {
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, label, 120, is_draft ? 28 : 104, W - 240, 56, lid::kGreen, Align::Center);
        }
        const int n = std::min<int>(run_.PickOffer.Num(), 9);
        const int span = W - 96;
        const int Cw = n > 4 ? std::min(250, (span - (n - 1) * 24) / std::max(1, n)) : 276;
        const int Ch = static_cast<int>(std::lround(Cw * lid::kCardAspect));
        const int Gap = n > 1 ? std::min(56, (span - n * Cw) / (n - 1)) : 0;
        const int Oy = is_draft ? 124 : 216;
        const int Ox = (W - (n * Cw + std::max(0, n - 1) * Gap)) / 2;
        const bool reduced = settings_.reduced_motion;
        auto ease_out = [](float u) { const float v = 1.0f - std::clamp(u, 0.0f, 1.0f); return 1.0f - v * v * v; };
        bool hovering_offer = false;
        for (int i = 0; i < n; ++i) {
            const float st = reduced ? 1.0f : ease_out((pick_anim_t_ - i * 0.06f) / 0.76f);
            const int slide_x = reduced ? 0 : static_cast<int>(std::lround(-42.0f * (1.0f - st)));
            const std::string id = "pick_card_" + std::to_string(i);
            const bool hovered = hov(id);
            if (hovered) hovering_offer = true;
            const int lift_y = (hovered && !reduced) ? -14 : 0;
            const int X = Ox + i * (Cw + Gap) + slide_x;
            const int Y = Oy + lift_y;
            const uint8_t card_a = static_cast<uint8_t>(std::lround(255.0f * std::clamp(st, 0.0f, 1.0f)));
            const bool pulled = lid_pull_.out && !lid_pull_.ending && lid_pull_.id == id;
            if (hovered && !pulled) {
                c.fill_rect({ X - 14, Y - 14, Cw + 28, Ch + 28 }, Color::hex(0xCFFFE2, 112));
                c.frame({ X - 14, Y - 14, Cw + 28, Ch + 28 }, 4, lid::kLit);
            }
            // Queue/ensure the card face is painted off the frame thread, and render the offer card itself as a native
            // full-resolution GPU quad in render_lid_motion() (instead of downsampling into lid_canvas_).
            const CpuImage* face_img = card_face_for_page(run_.PickOffer[i], lid_dirty_);
            if (handsim_mode_) {
                lid::card(c, face_img, X, Y, Cw, pulled ? 38 : card_a);
            } else {
                lid_offer_draws_.push_back({ { X, Y, Cw, Ch }, run_.PickOffer[i], pulled ? uint8_t(38) : card_a, pulled });
            }
            c.hit_region(id, { Ox + i * (Cw + Gap) - 10, Oy - 24, Cw + 20, Ch + 34 });
            lid_card_spots_.push_back({ id, run_.PickOffer[i], { X, Y, Cw, Ch } });
        }
        if (is_draft) {
            // Drafted deck so far, sorted by rank then suit, in the row its picks fill (LidScreenWidget.cpp:1439-1475).
            TArray<WarlokCore::FCard> deck = run_.Deck;
            deck.StableSort([](const WarlokCore::FCard& a, const WarlokCore::FCard& b) {
                return a.Rank != b.Rank ? a.Rank < b.Rank : static_cast<int>(a.Suit) < static_cast<int>(b.Suit);
            });
            const int slots = std::max({ static_cast<int>(WarlokRun::DraftLength(run_)), static_cast<int>(deck.Num()), 1 });
            const int Dw = std::clamp((span - 6 * (slots - 1)) / slots, 56, 100);
            const int Step = slots > 1 ? std::min(Dw + 6, (span - Dw) / (slots - 1)) : 0;
            const int Dh = static_cast<int>(std::lround(Dw * lid::kCardAspect));
            const int Dy = 674;
            const int Dx = (W - (Dw + Step * (slots - 1))) / 2;
            for (int k = 0; k < slots; ++k) {
                lid::dashed_frame(c, { Dx + k * Step + 3, Dy + 3, Dw - 6, Dh - 6 }, lid::kDashes);
            }
            for (int k = 0; k < deck.Num(); ++k) {
                const int X = Dx + k * Step;
                const std::string did = "draft_deck_" + std::to_string(k);
                const bool pulled = lid_pull_.out && !lid_pull_.ending && lid_pull_.id == did;
                lid::card(c, card_face_for_page(deck[k], lid_dirty_), X, Dy, Dw, pulled ? 38 : 255);
                lid_card_spots_.push_back({ did, deck[k], { X, Dy, Dw, Dh } });
            }
        }
        {
            std::string tip;
            Color tip_col = lid::kDim;
            if (using_hands_) {
                if (hovering_offer) {
                    tip = is_draft ? "TAP FINGERS TOGETHER TO SELECT THIS CARD"
                                   : "TAP FINGERS TOGETHER TO TAKE THIS FREE CARD";
                    tip_col = lid::kLit;
                } else {
                    tip = is_draft ? "TOUCH A CARD TO READ  ·  TAP FINGERS TOGETHER TO SELECT"
                                   : "FREE PICK FOR WINNING  ·  TOUCH A CARD TO READ  ·  TAP FINGERS TOGETHER TO SELECT";
                    tip_col = lid::kGreen;
                }
            } else {
                tip = is_draft ? "POINT AT A CARD TO READ  ·  PULL TRIGGER TO SELECT"
                               : "FREE PICK FOR WINNING  ·  POINT TO READ  ·  PULL TRIGGER TO TAKE";
            }
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, tip, 48, H - 56, W - 96, hovering_offer ? 26 : 23, tip_col, Align::Center);
        }
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && screen_ == XrScreen::DeckPick) {
        // ---- The deck pick (ULidScreenWidget::BuildDeckPick, Nov 19 2026): one big heading, the five decks as large
        // pictures with their names, and on a first run one wide PLAY button. Language and SETTINGS in the top corners.
        lid::glass_under(c, fonts_);
        auto decks = WarlokRun::PlayerStarterDecks();
        const int n = std::min<int>(decks.Num(), 5);
        bool first_run = true;
        for (int i = 0; i < n; ++i) {
            const int d = static_cast<int>(decks[i]);
            if (d >= 0 && d < records_.Num() && records_[d].Runs > 0) first_run = false;
        }
        { const lid::OnLayer words(c, 1); lid::term(c, fonts_, loc_.tr("PICK YOUR DECK"), 0, 26, W, 64, lid::kGreen, Align::Center); }
        {
            const Rect r{ 40, 24, 320, 84 }; // Unreal 80 px (2.1 cm); 84 keeps the hand sim's 2.2 cm floor
            c.frame(r, 2, lid::kRule); if (hov("set_lang")) lid::lit_box(c, r);   // the glow over the frame (Glow, :161-171)
            const std::string lang = settings_.language == "en" ? "简体中文 / EN" : "ENGLISH / 中文";
            lid::term(c, fonts_, lang, r.x + 14, r.y + 24, r.w - 28, 26, lid::kGreen, Align::Center);
            c.hit_region("set_lang", r);
        }
        {
            const Rect r{ W - 40 - 290, 24, 290, 84 };
            c.frame(r, 2, lid::kRule); if (hov("title_settings")) lid::lit_box(c, r);   // the glow over the frame (Glow, :161-171)
            lid::term(c, fonts_, loc_.tr("SETTINGS"), r.x + 16, r.y + 24, r.w - 32, 26, lid::kGreen, Align::Center);
            c.hit_region("title_settings", r);
        }
        const int Tw = 296, Gap = (W - 96 - 5 * Tw) / 4, Ty = 172, Iw = Tw - 24, ArtH = 344, NameH = 78;
        const int Th = 12 + ArtH + NameH;
        for (int i = 0; i < n; ++i) {
            const int X = 48 + i * (Tw + Gap);
            const std::string bid = "deck_open_" + std::to_string(i);
            const bool start_here = first_run && i == 0;
            const Rect tile{ X, Ty, Tw, Th };
            c.frame(tile, start_here ? 4 : 2, start_here ? lid::kGreen : lid::kRule);
            if (hov(bid)) lid::lit_box(c, tile);   // the glow over the frame, which stays under it (Glow, :161-171)
            if (start_here) {
                c.fill_rect({ X + 20, Ty - 44, Tw - 40, 44 }, lid::kGreen);
                lid::term(c, fonts_, loc_.tr("DEFAULT DECK"), X + 32, Ty - 38, Tw - 64, 26, lid::kGlass, Align::Center);
            }
            const char* rig = hero_rig_for_deck(decks[i]);
            const Rect art{ X + 12, Ty + 12, Iw, ArtH };
            if (const CpuImage* img = fonts_.load_cpu_image(std::string("textures/WarlokChess/Monsters/") + rig + "/T_Card_" + rig + ".png")) {
                c.draw_image_tinted(art, img, 0.10f, 1.0f, 0.50f); // PhosphorTint
                if (const CpuImage* crt = fonts_.load_cpu_image("ui_art/DS/fx_crt.png")) c.draw_image_tinted(art, crt, 1.0f, 1.0f, 1.0f, 230, false);
            }
            const int d = static_cast<int>(decks[i]);
            if (!first_run && d >= 0 && d < records_.Num()) {
                const std::string rec = fstr_to_utf8(WarlokRun::RecordLine(records_[d]));
                c.fill_rect({ art.x, art.y + ArtH - 46, Iw, 46 }, lid::glass(219));
                lid::term(c, fonts_, rec, art.x + 8, art.y + ArtH - 36, Iw - 16, 24, lid::kGreen, Align::Center);
            }
            c.frame(art, 2, lid::kRule);
            const std::string name = fstr_to_utf8(WarlokRun::StarterDeckName(decks[i]).ToUpper());
            lid::term(c, fonts_, name, X + 14, Ty + 12 + ArtH + 16, Tw - 28, 44, lid::kGreen, Align::Center);
            c.hit_region(bid, tile);
        }
        const int By = Ty + Th + 36;
        if (first_run && n > 0) {
            const int Pw = 680, Ph = 100, Px = (W - Pw) / 2;
            const Rect r{ Px, By, Pw, Ph };
            c.fill_rect(r, lid::kGreen);
            if (hov("deck_quick")) c.frame({ Px - 7, By - 7, Pw + 14, Ph + 14 }, 3, lid::kLit);
            const std::string play = "> " + loc_.tr("PLAY") + " " + fstr_to_utf8(WarlokRun::StarterDeckName(decks[0]).ToUpper());
            lid::term(c, fonts_, play, Px + 24, By + 30, Pw - 48, 38, lid::kGlass, Align::Center);
            lid_carets_.push_back({ Px + Pw - 48, By + 36, 14, 28 });   // the blinking block (render_lid_motion)
            c.hit_region("deck_quick", r);
            const std::string sub = using_hands_ ? loc_.tr("OR POKE ANY DECK ABOVE TO PREVIEW AND PICK IT")
                                                 : loc_.tr("OR POINT AT ANY DECK ABOVE TO PICK IT");
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, sub, 90, By + Ph + 18, W - 180, 26, lid::green(217), Align::Center);
        } else {
            const std::string how = using_hands_ ? loc_.tr("POKE A DECK TO SEE ITS CARDS") : loc_.tr("POINT AT A DECK AND PULL THE TRIGGER");
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, how, 100, By + 34, W - 200, 40, lid::kGreen, Align::Center);
        }
        lid::scanlines_over(c, fonts_);
        return;
    }

    // ---- The rest of Unreal's lid pages (2026-12-04): the next table with its floor map, a deck's cards (and the cashier's
    // burn), the cashier, a pack just opened, the credits. Each as ULidScreenWidget builds it; Unreal's line numbers in
    // Source/WarlokChess/LidScreenWidget.cpp.
    auto lid_header = [&](int foot_rule_y) {
        // ShowPage's chrome for a page that isn't bare: the academy and the run's counts, the header and footer rules.
        lid::glass_under(c, fonts_);
        c.set_layer(0);   // the rules are the glass's (LidScreenWidget.cpp:1250-1251)
        c.fill_rect({ 0, 94, W, 2 }, lid::kRule);
        c.fill_rect({ 0, foot_rule_y, W, 2 }, lid::kRule);
        const lid::OnLayer words(c, 1);   // the header's words (:1257)
        lid::term(c, fonts_, "CRIMSON VERA ACADEMY", 48, 32, 700, 26, lid::kGreen);
        const bool run_on = WarlokRun::IsRunActive(run_);
        const int wins = run_on ? run_.DuelsWon : 0;
        const std::string counts = run_on ? std::to_string(run_.Tokens) + " CHIPS · " + std::to_string(run_.Deck.Num()) + " CARDS · " +
                                                std::to_string(wins) + (wins == 1 ? " WIN" : " WINS")
                                          : std::to_string(WarlokRun::StartTokens()) + " CHIPS";
        lid::term(c, fonts_, counts, 780, 32, 852, 26, lid::kGreen, Align::Right);
    };
    auto lid_ticker = [&](const std::string& line, int y) {
        const lid::OnLayer words(c, 1);   // the footer's line is on the words' layer (LidScreenWidget.cpp:1309)
        // A notice (Notice, :3202-3210) takes the line's place, amber and still, until the page is next built.
        if (!lid_notice_.empty()) { lid::term(c, fonts_, lid_notice_, 48, y + 20, W - 96, 24, Color::hex(0xFFB000)); return; }
        const int tw = fonts_.measure_text_width(FontRole::Pixel, 24, line);
        // Unreal's test (:1316-1317): TextWidth(Line, Silk, 24, 1.5), the line's width and 1.5 px of tracking a letter, over the bar's.
        int letters = 0;
        for (const unsigned char ch : line) letters += (ch & 0xC0) != 0x80;
        const int tw_unreal = tw + static_cast<int>(std::lround(1.5f * static_cast<float>(letters)));
        if (tw_unreal <= W - 96) { lid::term(c, fonts_, line, 48, y + 20, W - 96, 24, lid::kGreen); return; }
        // Wider than its bar: the line twice over, scrolling (render_lid_motion draws the bar's window onto it).
        if (lid_ticker_.text != line) WARLOK_LOG_INFO("WARLOK_XRCASE the ticker scrolls: its line is %d px (%d with Unreal's tracking), its bar %d", tw, tw_unreal, W - 96);
        const std::string gap = "   \xC2\xB7   ";
        lid_ticker_.scroll = true;
        lid_ticker_.bar = { 48, y, W - 96, screen_ == XrScreen::Map ? 60 : 64 };
        lid_ticker_.span = static_cast<float>(tw + fonts_.measure_text_width(FontRole::Pixel, 24, gap));
        if (lid_ticker_.text != line) {
            lid_ticker_.text = line;
            if (lid_ticker_canvas_.texture_id() == render::kInvalidTexture) {
                lid_ticker_canvas_.init(tex_mgr_, &fonts_, 4096, 64);
                lid_ticker_canvas_.set_painter(&page_painter_, "lid ticker");
            }
            auto& t = lid_ticker_canvas_;
            t.clear(Color::rgba(0, 0, 0, 0));
            t.draw_text(FontRole::Pixel, 24, line + gap + line, 0, 20, static_cast<int>(t.width()), Align::Left, lid::kGreen, false);
            t.commit();
            if (page_paints_wait_) t.finish_paint();
        }
    };
    auto lit_or_frame = [&](const std::string& id, Rect r, Color frame_col, int t = 2) {
        c.frame(r, t, frame_col); if (hov(id)) lid::lit_box(c, r);   // the glow over the frame (Glow, :161-171)
        c.hit_region(id, r);
    };

    if (case_ready_ && screen_ == XrScreen::Map) {
        // BuildNextTable (1905) + BuildFloorMap (2006).
        lid_header(846);
        const int node = std::clamp(run_.Node, 0, WarlokRun::NumNodes() - 1);
        const auto& N = WarlokRun::GetNode(node);
        const lid::Cast& cast = lid::cast_for_node(fstr_to_utf8(FString(N.Id)));
        // The rival's portrait in phosphor, the deck they play under it. It floats nearest of all (DFloat, :1911).
        {
            const lid::OnLayer portrait(c, 3);
            const int X = 48, Y = 132, Pw = 400, Ph = 600;
            c.fill_rect({ X, Y, Pw, Ph }, lid::kGlass);
            if (const CpuImage* pic = fonts_.load_cpu_image(std::string("ui_art/DS/") + cast.portrait + ".jpg")) {
                c.draw_image_tinted({ X + 10, Y + 10, Pw - 20, 512 }, pic, 0.10f, 1.0f, 0.50f, 235);
            }
            if (const CpuImage* crt = fonts_.load_cpu_image("ui_art/DS/fx_crt.png")) {
                c.draw_image_tinted({ X + 10, Y + 10, Pw - 20, 512 }, crt, 1.0f, 1.0f, 1.0f, 230, false);
            }
            c.frame({ X, Y, Pw, Ph }, 2, lid::kGreen);
            c.frame({ X + 6, Y + 6, Pw - 12, Ph - 12 }, 2, lid::kRule);
            c.fill_rect({ X + 6, Y + 530, Pw - 12, 2 }, lid::kRule);
            lid::term(c, fonts_, "RIVAL DECK", X + 22, Y + 552, 180, 22, lid::kGreen);
            const auto rm = WarlokRun::RivalMonsterDeck(run_, node);
            const std::string deck_word = lid::upper(rm != WarlokMonsters::EDeck::None ? fstr_to_utf8(WarlokMonsters::DeckName(rm))
                                                                                        : fstr_to_utf8(WarlokRun::StarterDeckName(WarlokRun::RivalDeckKind(node))));
            lid::term(c, fonts_, deck_word, X + 170, Y + 552, Pw - 192, 22, lid::kGreen, Align::Right);
        }
        // NEXT TABLE: the table, the rival (the short name when the full one would shrink too far), title, line, stakes.
        const int Mx = 488, Mw = 620;
        c.set_layer(1);   // the words (:1924-1945)
        const std::string table = "NEXT TABLE > " + std::to_string(node + 1) + " OF " + std::to_string(WarlokRun::NumNodes());
        lid::term(c, fonts_, table, Mx, 132, Mw, 28, lid::kGreen);
        std::string name = lid::upper(cast.name);
        int px = lid::fit(fonts_, FontRole::Pixel, name, Mw, 96);
        if (px < 44) { name = lid::upper(lid::short_name(cast.name)); px = lid::fit(fonts_, FontRole::Pixel, name, Mw, 96); }
        lid::term(c, fonts_, name, Mx, 182, Mw, px, lid::kGreen);
        int y = 182 + static_cast<int>(px * 1.12f) + 14;
        lid::term(c, fonts_, lid::upper(cast.title), Mx, y, Mw, 34, lid::kGreen);
        y += 70;
        lid::body(c, fstr_to_utf8(FString(N.Intro)), { Mx, y, Mw, 180 }, 30, lid::kGreen);
        y += 190;
        std::string stakes = N.bBoss ? std::string("STAKES  WIN THE RUN")
                                     : "STAKES  YOUR CHIPS LEFT + " + std::to_string(WarlokRun::BountyFor(run_, node)) + " BOUNTY";
        if (duel_waiting_ && waiting_duel_.Node == run_.Node) {
            // A duel kept at this table: where it stands (LidScreenWidget.cpp:1943-1950).
            const auto& D = waiting_duel_.State;
            stakes = "WAITING · TURN " + std::to_string(WarlokCore::TurnShown(D)) + " · " + std::to_string(D.Players[0].LP) + " VS " +
                     std::to_string(D.Players[1].LP) + " CHIPS";
        }
        lid::term(c, fonts_, stakes, Mx, y, Mw, 30, lid::kGoldHi);
        c.set_layer(2);   // what you press (:1958-1991)
        // The choices: DEAL ME IN 4.3 cm tall and lit, the rest 3 cm, about 1 cm apart.
        const int Rx = 1148, Rw = 484;
        {
            const Rect r{ Rx, 132, Rw, 160 };
            c.fill_rect(r, lid::kGreen);
            if (hov("map_play")) c.frame({ Rx - 7, 125, Rw + 14, 174 }, 3, lid::kLit);
            lid::term(c, fonts_, "> " + (duel_waiting_ ? loc_.tr("BACK TO THE DUEL") : loc_.tr("DEAL ME IN")), Rx + 24, 172, Rw - 48, 34, lid::kGlass);
            lid_carets_.push_back({ Rx + Rw - 44, 232, 14, 28 });
            c.hit_region("map_play", r);
        }
        {
            const Rect r{ Rx, 336, Rw, 112 };
            lit_or_frame("deck_view", r, lid::kRule);
            lid::term(c, fonts_, loc_.tr("VIEW MY CARDS"), Rx + 24, 336 + 42, Rw - 48 - 112, 26, lid::kGreen);
        }
        {
            const int By = 476, Sw = 248, Lw = Rw - Sw - 38, Lx = Rx + Sw + 38;
            lit_or_frame("title_settings", { Rx, By, Sw, 112 }, lid::kRule);
            lid::term(c, fonts_, loc_.tr("SETTINGS"), Rx + 16, By + 42, Sw - 32, 24, lid::kGreen, Align::Center);
            lit_or_frame("set_lang", { Lx, By, Lw, 112 }, lid::kRule);
            lid::term(c, fonts_, settings_.language == "en" ? "简体中文 / EN" : "ENGLISH / 中文", Lx + 12, By + 28, Lw - 24, 24, lid::kGreen, Align::Center);
            c.draw_text(FontRole::Mono, 16, loc_.tr("LANGUAGE"), Lx + 12, By + 70, Lw - 24, Align::Center, lid::kDim, false);
        }
        {
            // LEAVE THE HOUSE keeps the run for CONTINUE; FOLD beside it ends it (it asks once).
            const int By = 616, Lw = 300, Fw = Rw - Lw - 38, Fx = Rx + Lw + 38;
            lit_or_frame("back_to_title", { Rx, By, Lw, 112 }, lid::kRule);
            lid::term(c, fonts_, loc_.tr("LEAVE THE HOUSE"), Rx + 24, By + 28, Lw - 48, 26, lid::kGreen);
            c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, loc_.tr("KEEPS YOUR RUN FOR LATER"), Lw - 48, 17),
                        loc_.tr("KEEPS YOUR RUN FOR LATER"), Rx + 24, By + 70, Lw - 48, Align::Left, lid::kDim, false);
            lit_or_frame("map_fold", { Fx, By, Fw, 112 }, lid::kWarnFrame);
            lid::term(c, fonts_, loc_.tr("FOLD"), Fx + 20, By + 28, Fw - 40, 26, lid::kWarnText, Align::Center);   // it asks by a notice
            c.draw_text(FontRole::Mono, 17, loc_.tr("ENDS THE RUN"), Fx + 12, By + 70, Fw - 24, Align::Center, Color::hex(0xFFB0B0, 191), false);
        }
        // The floor map: three wings, six tables on one road; won ones stamped, the next one lit, the boss last. All of it
        // on the words' layer (BuildFloorMap's groups, :2035-2062).
        {
            const lid::OnLayer words(c, 1);
            const int wings = std::max(1, WarlokRun::NumCastles());
            const int nodes = WarlokRun::NumNodes();
            const int next = WarlokRun::IsRunActive(run_) ? node : 0;
            const int X0 = 48, Span = W - 96, WingGap = 24, WingW = (Span - WingGap * (wings - 1)) / wings;
            const int LabelY = 752, CellY = 782, CellH = 56, CellGap = 40, RoadY = CellY + CellH / 2;
            std::vector<Rect> cells(static_cast<size_t>(nodes));
            static const char* const numerals[3] = { "I", "II", "III" };
            for (int w = 0; w < wings; ++w) {
                std::vector<int> in;
                for (int i = 0; i < nodes; ++i) if (WarlokRun::NodeCastle(i) == w) in.push_back(i);
                const int wx = X0 + w * (WingW + WingGap);
                const int cw = in.empty() ? WingW : (WingW - CellGap * (static_cast<int>(in.size()) - 1)) / static_cast<int>(in.size());
                bool taken = !in.empty(), here = false;
                for (size_t k = 0; k < in.size(); ++k) {
                    cells[static_cast<size_t>(in[k])] = { wx + static_cast<int>(k) * (cw + CellGap), CellY, cw, CellH };
                    taken &= in[k] < next;
                    here |= in[k] == next;
                }
                const std::string label = std::string(numerals[std::clamp(w, 0, 2)]) + " · " + lid::wing_name(w) + (taken ? " · TAKEN" : "");
                lid::term(c, fonts_, label, wx, LabelY, WingW, 20, here || taken ? lid::kGreen : lid::dim(179), Align::Center);
            }
            // The beat (TickFloorMap): once a win, the first time the page shows the table after it, the stamp comes down on the
            // table just won and the road runs on to the next; they're drawn over the glass meanwhile (render_lid_motion).
            if (WarlokRun::IsRunActive(run_) && next > 0 && map_beat_.node != next) { map_beat_.node = next; map_beat_.t = 0.0f; }
            const bool beat = map_beat_.t >= 0.0f && map_beat_.node == next;
            for (int i = 0; i + 1 < nodes; ++i) {
                const int ax = cells[i].x + cells[i].w, bx = cells[i + 1].x;
                if (bx <= ax) continue;
                if (beat && i + 1 == next) { map_beat_.road = { ax, RoadY - 2, bx - ax, 4 }; continue; }
                if (i + 1 <= next) c.fill_rect({ ax, RoadY - 2, bx - ax, 4 }, lid::kGreen);
                else for (int x = ax + 4; x < bx - 4; x += 14) c.fill_rect({ x, RoadY - 1, std::min(8, bx - 4 - x), 2 }, lid::kDashes);
            }
            for (int i = 0; i < nodes; ++i) {
                const Rect r = cells[static_cast<size_t>(i)];
                const bool is_next = i == next, won = i < next;
                const auto& Ni = WarlokRun::GetNode(i);
                if (is_next) c.fill_rect(r, lid::kGreen);
                else if (won) { c.fill_rect(r, lid::green(36)); c.frame(r, 2, lid::kRule); }
                else { c.fill_rect(r, lid::kGlass); lid::dashed_frame(c, r, lid::kDashes); }
                int tx = r.x + 16;
                if (Ni.bBoss) {
                    lid::pixel_rows(c, lid::kCrown, tx, CellY + 16, 3, is_next ? lid::kGlass : Color::hex(0xF0D890, won ? 255 : 179));
                    tx += 34;
                }
                const int tag_w = (won || is_next) ? 76 : 0;
                const std::string nm = lid::upper(lid::short_name(lid::cast_for_node(fstr_to_utf8(FString(Ni.Id))).name));
                lid::term(c, fonts_, nm, tx, CellY + 15, r.x + r.w - 16 - tag_w - tx, 26, is_next ? lid::kGlass : (won ? lid::kGreen : lid::dim(179)));
                if (won && beat && i + 1 == next) {
                    map_beat_.stamp = { r.x + r.w - 76, CellY + 13, 64, 30 };
                } else if (won) {
                    c.fill_rect({ r.x + r.w - 76, CellY + 13, 64, 30 }, lid::kGreen);
                    lid::term(c, fonts_, "WON", r.x + r.w - 76, CellY + 19, 64, 18, lid::kGlass, Align::Center);
                } else if (is_next) {
                    map_beat_.caret = { r.x + r.w - 30, CellY + 14, 14, 28 };   // it blinks once the beat is through
                }
            }
        }
        // The footer's ticker.
        std::string ticker;
        if (!WarlokRun::IsRunActive(run_) || node == 0) {
            ticker = "WELCOME TO CRIMSON VERA ACADEMY · " + std::to_string(WarlokRun::NumCastles()) + " WINGS · " +
                     std::to_string(WarlokRun::NumNodes()) + " TABLES · LOSE ONCE AND THE HOUSE WINS";
        } else {
            const int prev = node - 1;
            const std::string beaten = lid::upper(lid::cast_for_node(fstr_to_utf8(FString(WarlokRun::GetNode(prev).Id))).name);
            ticker = "LAST TABLE · " + beaten + " · WON · " + fstr_to_utf8(WarlokCore::ChipsText(run_.LastLPLeft)) + " LEFT + " +
                     std::to_string(run_.LastBounty) + " BOUNTY";
            if (WarlokRun::TakesCastle(prev)) ticker += std::string(" · ") + lid::wing_name(WarlokRun::NodeCastle(prev)) + " TAKEN";
        }
        lid_ticker(ticker, 840);
        lid::scanlines_over(c, fonts_);
        return;
    }

    const bool burn_page = case_ready_ && screen_ == XrScreen::Shop && burn_mode_;
    if (case_ready_ && screen_ == XrScreen::DeckView && !burn_page && !deck_view_from_pick_) {
        // ---- Run v2 Whole-Deck Grid (ULidScreenWidget::BuildDeckGrid, LidScreenWidget.cpp:2488-2556) ----
        // Every card you hold on one page: 4 suit rows (spades, hearts, diamonds, clubs) x 13 rank columns (A..2).
        lid_header(812);
        const TArray<WarlokCore::FCard>& src = (return_screen_ == XrScreen::Duel) ? duel_.Players[0].Deck : run_.Deck;
        std::vector<int> cells[4][13];
        int by_suit[4] = { 0, 0, 0, 0 };
        int royals = 0;
        for (int i = 0; i < src.Num(); ++i) {
            const int s = std::clamp(static_cast<int>(src[i].Suit), 0, 3);
            const int col = std::clamp(14 - static_cast<int>(src[i].Rank), 0, 12);
            cells[s][col].push_back(i);
            ++by_suit[s];
            if (src[i].Rank >= 11) ++royals;
        }
        const int Cw = 104, Ch = static_cast<int>(std::lround(Cw * lid::kCardAspect));
        const int Lx = 48, X0 = 124, Row0 = 182, RowStep = 157;
        const float Step = static_cast<float>(1632 - X0 - Cw) / 12.0f;
        static const char* const kRankLab[13] = { "A", "K", "Q", "J", "10", "9", "8", "7", "6", "5", "4", "3", "2" };
        static const char* const kSuitLab[4] = { "\xE2\x99\xA0", "\xE2\x99\xA5", "\xE2\x99\xA6", "\xE2\x99\xA3" };
        {
            const lid::OnLayer words(c, 1);
            lid::term(c, fonts_, "YOUR DECK", Lx, 112, 420, 40, lid::kGreen);
            const std::string count = src.Num() > 0
                ? std::to_string(src.Num()) + " CARDS  ·  " + std::to_string(src.Num() - royals) + " MONSTERS  ·  " + std::to_string(royals) + " ROYALS AND ACES"
                : std::string("NO CARDS");
            c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, count, 820, 22), count, 480, 124, 820, Align::Left, lid::kDim, false);
            for (int col = 0; col < 13; ++col) {
                const int cx = X0 + static_cast<int>(std::lround(col * Step));
                c.draw_text(FontRole::Mono, 20, kRankLab[col], cx, 154, Cw, Align::Center, lid::green(217), false);
            }
            for (int s = 0; s < 4; ++s) {
                const int Y = Row0 + s * RowStep;
                const bool red = (s == 1 || s == 2);
                const Color scol = red ? Color::hex(0xFF6A5A, by_suit[s] > 0 ? 255 : 102) : Color::hex(0xF1E6CC, by_suit[s] > 0 ? 255 : 102);
                c.draw_text(FontRole::Body, 40, kSuitLab[s], Lx, Y + 30, 64, Align::Center, scol, false);
                c.draw_text(FontRole::Mono, 22, std::to_string(by_suit[s]), Lx, Y + 90, 64, Align::Center, by_suit[s] > 0 ? lid::kGreen : lid::dim(102), false);
                c.fill_rect({ X0, Y + Ch + 5, 1632 - X0, 1 }, lid::rule(64));
            }
        }
        for (int s = 0; s < 4; ++s) {
            for (int col = 0; col < 13; ++col) {
                const auto& in = cells[s][col];
                const int X = X0 + static_cast<int>(std::lround(col * Step));
                const int Y = Row0 + s * RowStep;
                if (in.empty()) {
                    c.fill_rect({ X + Cw / 2 - 3, Y + Ch / 2 - 3, 6, 6 }, lid::rule(77));
                    continue;
                }
                const int count = static_cast<int>(in.size());
                const float fan = count > 1 ? std::min(14.0f, (Step - Cw + 22.0f) / static_cast<float>(count - 1)) : 0.0f;
                for (int k = 0; k < count; ++k) {
                    const int xx = X + static_cast<int>(std::lround(k * fan - 0.5f * fan * (count - 1)));
                    const int yy = Y + static_cast<int>(std::lround(k * 5.0f - 2.5f * (count - 1)));
                    const int src_i = in[static_cast<size_t>(k)];
                    const std::string id = "deck_inspect_" + std::to_string(src_i);
                    const bool pulled = lid_pull_.out && !lid_pull_.ending && lid_pull_.id == id;
                    lid::card(c, card_face_for_page(src[src_i], lid_dirty_), xx, yy, Cw, pulled ? 38 : 255);
                    lid_card_spots_.push_back({ id, src[src_i], { xx, yy, Cw, Ch } });
                }
            }
        }
        {
            const Rect br{ 1332, 100, 300, 56 };
            lit_or_frame("back_to_prev", br, lid::kRule);
            lid::term(c, fonts_, "< BACK", br.x + 18, br.y + 16, br.w - 36, 24, lid::kGreen);
        }
        const std::string line = using_hands_
            ? "EVERY CARD YOU HOLD  ·  PINCH ONE TO READ IT UP CLOSE"
            : "EVERY CARD YOU HOLD  ·  TRIGGER ONE TO READ IT UP CLOSE";
        lid_ticker(line, 826);
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && (screen_ == XrScreen::DeckView || burn_page)) {
        // BuildCards (2558): ten cards a page on the left, 4.7 cm wide; the deck, the count and the choices on the right.
        lid_header(812);
        const bool pickable = !burn_page && deck_view_from_pick_;
        auto decks = WarlokRun::PlayerStarterDecks();
        const int pick_i = std::clamp(selected_deck_idx_, 0, std::max(0, decks.Num() - 1));
        TArray<WarlokCore::FCard> src = pickable ? WarlokRun::ThemedDeck(decks[pick_i], TEXT("p0"))
                                      : (return_screen_ == XrScreen::Duel && !burn_page ? duel_.Players[0].Deck : run_.Deck);
        // By suit (spades, hearts, diamonds, clubs), then rank, as a reader expects (RunWidgetCase SortedCards); each keeps its
        // index in the deck for the press.
        std::vector<int> order(static_cast<size_t>(src.Num()));
        for (int i = 0; i < src.Num(); ++i) order[static_cast<size_t>(i)] = i;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return src[a].Suit != src[b].Suit ? static_cast<int>(src[a].Suit) < static_cast<int>(src[b].Suit) : src[a].Rank < src[b].Rank;
        });
        const int N = static_cast<int>(order.size()), per = 10;
        const int pages = std::max(1, (N + per - 1) / per);
        deck_view_page_ = std::clamp(deck_view_page_, 0, pages - 1);
        const int first = deck_view_page_ * per, last = std::min(N, first + per);
        const int Cw = 176, Gap = 22, Row0 = 132, RowStep = 320, Ch = static_cast<int>(std::lround(Cw * lid::kCardAspect));
        for (int i = first; i < last; ++i) {
            const int k = i - first, X = 48 + (k % 5) * (Cw + Gap), Y = Row0 + (k / 5) * RowStep;
            const int src_i = order[static_cast<size_t>(i)];
            const std::string id = (burn_page ? "shop_burn_sel_" : "deck_inspect_") + std::to_string(src_i);
            // A card pinched off the glass leaves its slot at 0.15 (SetLiftedCard) until it is back.
            const bool pulled = lid_pull_.out && !lid_pull_.ending && lid_pull_.id == id;
            lid::card(c, card_face_for_page(src[src_i], lid_dirty_), X, Y, Cw, pulled ? 38 : 255);
            if (burn_page) {
                // The burn: each card a press target, lit red with BURN on it when pointed at; the pick stays red.
                if (src_i == burn_sel_idx_) c.fill_rect({ X, Y, Cw, Ch }, Color::hex(0xC42A2F, 71));
                if (hov(id)) {
                    c.fill_rect({ X, Y, Cw, Ch }, Color::hex(0xC42A2F, 89));
                    lid::term(c, fonts_, "BURN", X, Y + static_cast<int>(Ch * 0.42f), Cw, 26, Color::hex(0xFFE0E0), Align::Center);
                }
                c.hit_region(id, { X - 6, Y - 6, Cw + 12, Ch + 12 });
                lid_card_spots_.push_back({ id, src[src_i], { X, Y, Cw, Ch } });   // a pinch pulls it to read (CardBoxes)
            } else {
                c.hit_region(id, { X, Y, Cw, Ch });
                lid_card_spots_.push_back({ id, src[src_i], { X, Y, Cw, Ch } });   // its hover preview (render_lid_motion)
            }
        }
        const int Rx = 1040, Rw = 592;
        std::string title, blurb;
        if (burn_page) {
            title = "BURN A CARD";
            blurb = std::to_string(WarlokRun::PriceOf(run_, WarlokRun::BurnPrice())) +
                    " chips, once a visit. A thinner deck draws its best cards more often; a burned card is gone for the rest of the run.";
        } else if (pickable) {
            title = lid::upper(fstr_to_utf8(WarlokRun::StarterDeckName(decks[pick_i])));
            blurb = fstr_to_utf8(WarlokRun::StarterDeckBlurb(decks[pick_i]));
        } else {
            title = "YOUR DECK";
            blurb = fstr_to_utf8(WarlokRun::StarterDeckName(run_.Starter)) + ". You play it the whole run.";
        }
        c.set_layer(1);   // the words (BuildCards, :2601)
        lid::term(c, fonts_, title, Rx, 132, Rw, 44, lid::kGreen);
        c.draw_text(FontRole::Mono, 24, N > 0 ? "CARDS " + std::to_string(first + 1) + "-" + std::to_string(last) + " OF " + std::to_string(N) : "NO CARDS",
                    Rx, 196, Rw, Align::Left, lid::kDim, false);
        lid::body(c, blurb, { Rx, 240, Rw, 92 }, 22, lid::kGreen);
        c.set_layer(2);
        int By = 340;
        if (pickable) {
            const Rect r{ Rx, By, Rw, 150 };
            c.fill_rect(r, lid::kGreen);
            if (hov("deck_begin")) c.frame({ Rx - 7, By - 7, Rw + 14, 164 }, 3, lid::kLit);
            lid::term(c, fonts_, "> " + loc_.tr("PICK THIS DECK"), Rx + 24, By + 40, Rw - 48, 34, lid::kGlass);
            c.hit_region("deck_begin", r);
            By += 150 + 36;
        } else if (burn_page) {
            const bool picked = burn_sel_idx_ >= 0 && burn_sel_idx_ < src.Num();
            const Rect r{ Rx, By, Rw, 150 };
            if (picked) c.fill_rect(r, Color::hex(0xFF5A5A)); else c.frame(r, 2, lid::rule(153));
            if (hov("shop_burn_confirm") && picked) c.frame({ Rx - 7, By - 7, Rw + 14, 164 }, 3, lid::kLit);
            const std::string label = picked ? "> BURN " + lid::upper(fstr_to_utf8(WarlokCore::MonsterName(src[burn_sel_idx_]))) : std::string("PICK A CARD TO BURN");
            lid::term(c, fonts_, label, Rx + 24, By + 40, Rw - 48, 34, picked ? lid::kGlass : lid::dim(153));
            lid::term(c, fonts_, picked ? "GONE FOR THE REST OF THE RUN" : "PRESS A CARD ON THE LEFT", Rx + 24, By + 100, Rw - 48, 16,
                      picked ? lid::glass(191) : lid::dim(153));
            c.hit_region("shop_burn_confirm", r);
            By += 150 + 38;
        }
        {
            // PREV and NEXT side by side, then BACK.
            const int Hw = (Rw - 30) / 2;
            const bool can_prev = first > 0, can_next = last < N;
            if (can_prev) lit_or_frame("deck_prev", { Rx, By, Hw, 112 }, lid::kRule); else c.frame({ Rx, By, Hw, 112 }, 2, lid::rule(89));
            if (can_next) lit_or_frame("deck_next", { Rx + Hw + 30, By, Hw, 112 }, lid::kRule); else c.frame({ Rx + Hw + 30, By, Hw, 112 }, 2, lid::rule(89));
            lid::term(c, fonts_, "< PREV", Rx, By + 42, Hw, 26, can_prev ? lid::kGreen : lid::dim(102), Align::Center);
            lid::term(c, fonts_, "NEXT >", Rx + Hw + 30, By + 42, Hw, 26, can_next ? lid::kGreen : lid::dim(102), Align::Center);
            By += 112 + 30;
            const std::string back_id = burn_page ? "shop_burn_toggle" : "back_to_prev";
            lit_or_frame(back_id, { Rx, By, Rw, 112 }, lid::kRule);
            lid::term(c, fonts_, pickable ? "< OTHER DECKS" : (burn_page ? "< THE CASHIER" : "< BACK"), Rx + 24, By + 42, Rw - 140, 26, lid::kGreen);
        }
        const std::string line = pickable ? (using_hands_ ? "PICK THIS DECK, OR GO BACK  ·  PINCH A CARD TO READ IT UP CLOSE"
                                                          : "PICK THIS DECK, OR GO BACK  ·  TRIGGER A CARD TO READ IT UP CLOSE")
                               : burn_page ? (using_hands_ ? "POKE A CARD, THEN BURN  ·  PINCH ONE TO READ IT" : "POINT AT A CARD, THEN BURN  ·  GRAB ONE TO READ IT")
                                           : (using_hands_ ? "YOUR RUN DECK  ·  PINCH A CARD TO READ IT UP CLOSE" : "YOUR RUN DECK  ·  TRIGGER A CARD TO READ IT UP CLOSE");
        lid_ticker(line, 826);
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && screen_ == XrScreen::Shop) {
        // ---- Run v2 Cashier (ULidScreenWidget::BuildCashier with GShopGoods = 1, LidScreenWidget.cpp:2658-2957) ----
        // Top-left: Second Talisman; top-middle: 2 Sealed Packs; bottom-left: First Talisman; bottom-middle: Held Talismans
        // + NEXT TABLE >; right column: YOUR CHIPS, detail box, BUY, REROLL / BURN A CARD, and YOUR DECK button.
        lid::glass_under(c, fonts_);
        const auto& run = run_;
        auto price_tag = [&](int cost, bool sold, int x, int y, int w) {
            const bool ok = WarlokRun::CanAfford(run, cost);
            lid::term(c, fonts_, sold ? std::string("SOLD") : std::to_string(cost), x, y, w, 34, sold ? lid::dim(153) : (ok ? lid::kGoldHi : lid::kRedPrice), Align::Center);
        };
        c.set_layer(1);   // headings
        lid::term(c, fonts_, loc_.tr("THE CASHIER"), 48, 30, 900, 46, lid::kGreen);
        lid::term(c, fonts_, "SECOND TALISMAN", 48, 100, 500, 26, lid::kDim);
        lid::term(c, fonts_, "PACKS", 600, 100, 400, 26, lid::kDim);
        c.set_layer(2);   // offers
        {
            // Second talisman (Playtest 13, LidScreenWidget.cpp:2703-2719)
            const int X = 48, Y = 140, Tw = 500, Th = 300;
            const auto t2 = run.TalismanOffer2;
            if (t2 == WarlokRun::ETalisman::None) {
                c.frame({ X, Y, Tw, Th }, 2, lid::kRule);
                lid::body(c, "No second talisman at this cashier.", { X + 24, Y + 60, Tw - 48, 120 }, 24, lid::kDim);
            } else {
                lit_or_frame("shop_sel_talisman_2", { X, Y, Tw, Th }, lid::kRule);
                const uint8_t a = run.bTalisman2Sold ? 77 : 255;
                lid::pixel_icon(c, t2, X + 20, Y + 24, 10, a);
                lid::term(c, fonts_, lid::upper(fstr_to_utf8(WarlokRun::TalismanName(t2))), X + 130, Y + 26, Tw - 150, 34, lid::green(a));
                lid::body(c, fstr_to_utf8(WarlokRun::TalismanText(t2)), { X + 130, Y + 78, Tw - 150, 144 }, 23, lid::green(a));
                price_tag(WarlokRun::PriceOf(run, WarlokRun::TalismanBasePrice(t2), true), run.bTalisman2Sold, X + 130, Y + 236, 160);
                if (shop_sel_kind_ == 4) c.frame({ X - 6, Y - 6, Tw + 12, Th + 12 }, 4, lid::kLit);
            }
        }
        const CpuImage* back = fonts_.load_cpu_image("textures/WarlokChess/Menu/Briefcase/T_Brief_CardBack.png");
        for (int i = 0; i < 2; ++i) {
            const int X = 600 + i * 270, Y = 132, Tw = 252, Th = 356;
            const std::string id = "shop_sel_pack_" + std::to_string(i);
            if (i >= run.Packs.Num()) { c.frame({ X, Y, Tw, Th }, 2, lid::kRule); continue; }
            lit_or_frame(id, { X, Y, Tw, Th }, lid::kRule);
            const auto& pk = run.Packs[i];
            const int n = pk.Cards.Num(), Pw = 100;
            const int step = n > 1 ? std::min(54, (Tw - 28 - Pw) / (n - 1)) : 0;
            const int x0 = X + (Tw - (Pw + step * std::max(0, n - 1))) / 2;
            const bool sealed = !pk.bSold;
            for (int k = 0; k < n; ++k) {
                const int px = x0 + k * step, py = Y + 14 + (k % 2) * 8;
                lid::card(c, sealed ? back : card_face_for_page(pk.Cards[k], lid_dirty_), px, py, Pw, sealed ? 255 : 64);
                if (!sealed) {
                    const int ph = static_cast<int>(std::lround(Pw * lid::kCardAspect));
                    lid_card_spots_.push_back({ "pack_inspect_" + std::to_string(i * 4 + k), pk.Cards[k], { px, py, Pw, ph } });
                }
            }
            if (sealed) {
                c.fill_rect({ X + 10, Y + 88, Tw - 20, 44 }, Color::hex(0x5A0000, 242));
                c.frame({ X + 10, Y + 88, Tw - 20, 44 }, 2, Color::hex(0xF0D890, 217));
                lid::term(c, fonts_, "SEALED", X + 10, Y + 100, Tw - 20, 22, lid::kGoldHi, Align::Center);
            }
            lid::term(c, fonts_, fstr_to_utf8(pk.Name), X + 12, Y + 220, Tw - 24, 30, lid::kGreen, Align::Center);
            const std::string pl = lid::pack_line(pk, sealed);
            c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, pl, Tw - 24, 22), pl, X + 12, Y + 260, Tw - 24, Align::Center, lid::kDim, false);
            price_tag(WarlokRun::PriceOf(run, pk.Price), pk.bSold, X, Y + 306, Tw);
            if (shop_sel_kind_ == 2 && shop_sel_idx_ == i) c.frame({ X - 6, Y - 6, Tw + 12, Th + 12 }, 4, lid::kLit);
        }
        {
            const int X = 48, Y = 504, Tw = 560, Th = 296;
            const auto tl = run.TalismanOffer;
            if (tl == WarlokRun::ETalisman::None) c.frame({ X, Y, Tw, Th }, 2, lid::kRule);
            else lit_or_frame("shop_sel_talisman", { X, Y, Tw, Th }, lid::kRule);
            lid::term(c, fonts_, "TALISMAN · LASTS THE RUN", X + 20, Y + 14, Tw - 40, 24, lid::kDim);
            if (tl == WarlokRun::ETalisman::None) {
                lid::body(c, run.Talismans.Num() >= WarlokRun::MaxTalismans ? "You hold five, the most. None on offer." : "None on offer.",
                          { X + 20, Y + 130, Tw - 40, 120 }, 26, lid::kDim);
            } else {
                const uint8_t a = run.bTalismanSold ? 77 : 255;
                lid::pixel_icon(c, tl, X + 24, Y + 60, 14, a);
                lid::term(c, fonts_, lid::upper(fstr_to_utf8(WarlokRun::TalismanName(tl))), X + 160, Y + 56, Tw - 180, 38, lid::green(a));
                lid::body(c, fstr_to_utf8(WarlokRun::TalismanText(tl)), { X + 160, Y + 110, Tw - 180, 118 }, 25, lid::green(a));
                price_tag(WarlokRun::PriceOf(run, WarlokRun::TalismanBasePrice(tl), true), run.bTalismanSold, X + 160, Y + 238, 160);
                if (shop_sel_kind_ == 3) c.frame({ X - 6, Y - 6, Tw + 12, Th + 12 }, 4, lid::kLit);
            }
        }
        {
            const lid::OnLayer words(c, 1);
            const int X = 636, Y = 504;
            lid::term(c, fonts_, "YOUR TALISMANS " + std::to_string(run.Talismans.Num()) + " / " + std::to_string(WarlokRun::MaxTalismans), X, Y, 486, 24, lid::kDim);
            for (int k = 0; k < WarlokRun::MaxTalismans; ++k) {
                const int ry = Y + 34 + k * 30;
                if (k < run.Talismans.Num()) {
                    lid::pixel_icon(c, run.Talismans[k], X, ry, 3);
                    lid::term(c, fonts_, lid::upper(fstr_to_utf8(WarlokRun::TalismanName(run.Talismans[k]))), X + 36, ry - 1, 450, 23, lid::kGreen);
                } else {
                    c.fill_rect({ X, ry + 11, 24, 2 }, lid::kDashes);
                }
            }
        }
        {
            const Rect r{ 636, 688, 486, 112 };
            c.frame(r, 2, lid::kGreen); if (hov("shop_leave")) lid::lit_box(c, r);
            lid::term(c, fonts_, loc_.tr("NEXT TABLE") + " >", r.x + 24, r.y + 36, r.w - 140, 36, lid::kGreen);
            c.hit_region("shop_leave", r);
        }
        const int Rx = 1160, Rw = 472;
        c.set_layer(1);
        lid::term(c, fonts_, "YOUR CHIPS", Rx, 100, Rw, 26, lid::kDim);
        lid::term(c, fonts_, std::to_string(run.Tokens), Rx, 132, Rw, 72, lid::kGoldHi);
        {
            const int spent = run.LastLPLeft + run.LastBounty - run.Tokens;
            const std::string won = spent > 0 ? "WON " + std::to_string(run.LastLPLeft) + " CHIPS LEFT + " + std::to_string(run.LastBounty) + " · SPENT " + std::to_string(spent)
                                              : fstr_to_utf8(WarlokCore::ChipsText(run.LastLPLeft)) + " LEFT + " + std::to_string(run.LastBounty) + " BOUNTY";
            c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, won, Rw, 23), won, Rx, 218, Rw, Align::Left, lid::kDim, false);
        }
        std::string name, kind, text;
        int cost = 0;
        bool sold = false, picked = false;
        if (shop_sel_kind_ == 4 && run.TalismanOffer2 != WarlokRun::ETalisman::None) {
            name = lid::upper(fstr_to_utf8(WarlokRun::TalismanName(run.TalismanOffer2)));
            kind = "TALISMAN · LASTS THE RUN";
            text = fstr_to_utf8(WarlokRun::TalismanText(run.TalismanOffer2));
            cost = WarlokRun::PriceOf(run, WarlokRun::TalismanBasePrice(run.TalismanOffer2), true);
            sold = run.bTalisman2Sold;
            picked = true;
        } else if (shop_sel_kind_ == 2 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run.Packs.Num()) {
            const auto& pk = run.Packs[shop_sel_idx_];
            name = fstr_to_utf8(pk.Name);
            kind = lid::pack_line(pk, !pk.bSold);
            bool suit = pk.Cards.Num() > 1;
            for (const auto& cd : pk.Cards) suit &= cd.Suit == pk.Cards[0].Suit;
            text = std::string("Sealed until you buy it. Ranks 2 to 10, into your deck for the run. ") + (suit ? "Flush fuel." : "A pair to fuse.");
            cost = WarlokRun::PriceOf(run, pk.Price);
            sold = pk.bSold;
            picked = true;
        } else if (shop_sel_kind_ == 3 && run.TalismanOffer != WarlokRun::ETalisman::None) {
            name = lid::upper(fstr_to_utf8(WarlokRun::TalismanName(run.TalismanOffer)));
            kind = "TALISMAN · LASTS THE RUN";
            text = fstr_to_utf8(WarlokRun::TalismanText(run.TalismanOffer));
            cost = WarlokRun::PriceOf(run, WarlokRun::TalismanBasePrice(run.TalismanOffer), true);
            sold = run.bTalismanSold;
            picked = true;
        }
        {
            const int Y = 252, Ih = 172;
            lid::dashed_frame(c, { Rx, Y, Rw, Ih }, lid::kDashes);
            if (!picked) {
                lid::body(c, "Pick a pack or a talisman, then buy it. Whatever you spend comes off the chips you duel on; you keep at least 1.",
                          { Rx + 20, Y + 18, Rw - 40, Ih - 28 }, 22, lid::kGreen);
            } else {
                lid::term(c, fonts_, name, Rx + 20, Y + 14, Rw - 40, 32, lid::kGreen);
                c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, kind, Rw - 40, 21), kind, Rx + 20, Y + 52, Rw - 40, Align::Left, lid::kDim, false);
                lid::body(c, text, { Rx + 20, Y + 82, Rw - 40, Ih - 90 }, 21, lid::kGreen);
            }
        }
        c.set_layer(2);
        {
            const int Y = 442, Bh = 114;
            const bool can = picked && !sold && WarlokRun::CanAfford(run, cost);
            const Rect r{ Rx, Y, Rw, Bh };
            if (can) c.fill_rect(r, lid::kGreen); else c.frame(r, 2, lid::rule(153));
            if (can && hov("shop_buy_selected")) c.frame({ Rx - 7, Y - 7, Rw + 14, Bh + 14 }, 3, lid::kLit);
            const std::string label = !picked ? std::string("BUY") : (sold ? std::string("SOLD") : "> BUY · " + std::to_string(cost));
            lid::term(c, fonts_, label, Rx + 24, Y + 24, Rw - 48, 34, can ? lid::kGlass : lid::dim(153));
            const std::string sub = !picked ? (using_hands_ ? std::string("POKE AN OFFER FIRST") : std::string("POINT AT AN OFFER FIRST"))
                                  : (sold ? std::string() : (can ? fstr_to_utf8(WarlokCore::ChipsText(run.Tokens - cost)) + " LEFT AFTER"
                                                                 : std::string("NOT ENOUGH: YOU KEEP 1 CHIP")));
            lid::term(c, fonts_, sub, Rx + 24, Y + 74, Rw - 48, 20, can ? lid::glass(179) : (picked && !sold ? lid::kRedPrice : lid::dim(153)));
            c.hit_region("shop_buy_selected", r);
            if (can) lid_carets_.push_back({ Rx + Rw - 44, Y + 70, 14, 28 });
        }
        {
            const int Y = 576, Bh = 104, Hw = (Rw - 38) / 2, Bx = Rx + Hw + 38;
            const int reroll_cost = WarlokRun::PriceOf(run, WarlokRun::RerollPrice()), burn_cost = WarlokRun::PriceOf(run, WarlokRun::BurnPrice());
            const bool can_reroll = WarlokRun::CanAfford(run, reroll_cost), can_burn = WarlokRun::CanBurn(run), burned = run.BurnNode == run.Node;
            lit_or_frame("shop_reroll", { Rx, Y, Hw, Bh }, can_reroll ? lid::kRule : lid::rule(89));
            lit_or_frame("shop_burn_toggle", { Bx, Y, Hw, Bh }, can_burn ? lid::kRule : lid::rule(89));
            lid::term(c, fonts_, "REROLL", Rx, Y + 20, Hw, 28, can_reroll ? lid::kGreen : lid::dim(102), Align::Center);
            lid::term(c, fonts_, std::to_string(reroll_cost), Rx, Y + 58, Hw, 22, can_reroll ? lid::kGoldHi : lid::dim(102), Align::Center);
            lid::term(c, fonts_, burned ? "BURNED" : "BURN A CARD", Bx + 8, Y + 20, Hw - 16, 28, can_burn ? lid::kGreen : lid::dim(102), Align::Center);
            lid::term(c, fonts_, burned ? std::string("ONE A CASHIER") : std::to_string(burn_cost), Bx, Y + 58, Hw, 22, can_burn ? lid::kGoldHi : lid::dim(102), Align::Center);
            // Playtest 13 (LidScreenWidget.cpp:2946-2956): YOUR DECK button under REROLL and BURN A CARD (>= 2.5 cm XR touch target).
            const int Dy = Y + Bh + 20, Dh = 96;
            lit_or_frame("deck_view", { Rx, Dy, Rw, Dh }, lid::kRule);
            lid::term(c, fonts_, "YOUR DECK  ·  " + std::to_string(run.Deck.Num()) + " CARDS", Rx + 24, Dy + 34, Rw - 48, 28, lid::kGreen);
        }
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && screen_ == XrScreen::PackReveal) {
        // BuildPack (3037): the pack just bought, torn open on the glass; its cards turn up one at a time.
        lid_header(812);
        const std::string head = last_pack_name_ + " · OPENED";
        c.set_layer(1);   // words (BuildPack, :3044)
        lid::term(c, fonts_, head, 48, 124, 1060, 40, lid::kGreen);
        c.draw_text(FontRole::Mono, 22, "ITS CARDS ARE IN YOUR DECK FOR THE REST OF THE RUN.", 48, 184, 1060, Align::Left, lid::kDim, false);
        c.set_layer(2);   // the cards (:3055); each one's two lines are words (:3075)
        const int n = last_pack_cards_.Num(), Cw = 236, Gap = 56, Cy = 232, Ch = static_cast<int>(std::lround(Cw * lid::kCardAspect));
        const int x0 = 48 + (1060 - (n * Cw + std::max(0, n - 1) * Gap)) / 2;
        const CpuImage* back = fonts_.load_cpu_image("textures/WarlokChess/Menu/Briefcase/T_Brief_CardBack.png");
        pack_rects_.assign(static_cast<size_t>(n), Rect{});
        for (int k = 0; k < n; ++k) {
            const int X = x0 + k * (Cw + Gap);
            const bool up = k < pack_reveal_shown_;
            const bool turning = k == pack_turning_;   // mid-turn: drawn over the glass (render_lid_motion), its place left empty
            const auto& cd = last_pack_cards_[k];
            const std::string id = "pack_inspect_" + std::to_string(k);
            const bool pulled = lid_pull_.out && !lid_pull_.ending && lid_pull_.id == id;
            pack_rects_[static_cast<size_t>(k)] = { X, Cy, Cw, Ch };
            if (!turning) lid::card(c, up ? card_face_for_page(cd, lid_dirty_) : back, X, Cy, Cw, pulled ? 38 : 255);
            // A face-down card is no press target; one turned up can be pinched off to read (LidScreenWidget.cpp:3066-3069, 3165).
            if (up && !turning) {
                c.hit_region(id, { X, Cy, Cw, Ch });
                lid_card_spots_.push_back({ id, cd, { X, Cy, Cw, Ch } });
            }
            if (up) {
                const lid::OnLayer words(c, 1);
                const bool is_num = WarlokCore::IsNumber(cd);
                const std::string nm = lid::upper(fstr_to_utf8(is_num ? WarlokCore::MonsterName(cd) : WarlokCore::RoyalCardName(cd)));
                const std::string sub = is_num ? lid::plain_label(cd) + " · " + std::to_string(WarlokCore::MonsterAtk(cd)) + " ATK / " + std::to_string(WarlokCore::MonsterDef(cd)) + " DEF"
                                               : lid::plain_label(cd) + " · " + lid::upper(fstr_to_utf8(WarlokCore::RoyalSpellName(cd.Rank)));
                lid::term(c, fonts_, nm, X - 28, Cy + Ch + 18, Cw + 56, 22, lid::kGreen, Align::Center);
                c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, sub, Cw + 56, 18), sub, X - 28, Cy + Ch + 52, Cw + 56, Align::Center, lid::kDim, false);
            }
        }
        const int Rx = 1160, Rw = 472;
        c.set_layer(1);   // words (:3087)
        lid::term(c, fonts_, "YOUR DECK NOW", Rx, 232, Rw, 20, lid::kDim);
        lid::term(c, fonts_, std::to_string(run_.Deck.Num()) + " CARDS", Rx, 260, Rw, 56, lid::kGoldHi);
        c.draw_text(FontRole::Mono, 20, fstr_to_utf8(WarlokCore::ChipsText(run_.Tokens)) + " TO DUEL ON", Rx, 340, Rw, Align::Left, lid::kDim, false);
        c.set_layer(2);   // BACK TO THE CASHIER (:3095)
        {
            const Rect r{ Rx, 452, Rw, 128 };
            c.fill_rect(r, lid::kGreen);
            if (hov("pack_close")) c.frame({ Rx - 7, 445, Rw + 14, 142 }, 3, lid::kLit);
            lid::term(c, fonts_, "> BACK TO THE CASHIER", Rx + 24, 482, Rw - 48, 34, lid::kGlass);
            lid_carets_.push_back({ Rx + Rw - 44, 532, 14, 28 });
            c.hit_region("pack_close", r);
        }
        lid_ticker(using_hands_ ? "POKE BACK TO THE CASHIER  ·  PINCH A CARD TO READ IT UP CLOSE"
                                : "POINT AT BACK TO THE CASHIER  ·  GRAB A CARD TO READ IT UP CLOSE", 826);
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && screen_ == XrScreen::Credits) {
        // BuildCredits (2960): two columns of sections, BACK at the right. The sections say what this build is made with:
        // Unreal's Fab packs and engine notice don't apply to the native engine, which ships neither.
        lid_header(812);
        c.set_layer(1);   // the heading and the two columns are words (BuildCredits, :2969-2977)
        lid::term(c, fonts_, "CREDITS", 48, 116, 900, 40, lid::kGreen);
        c.draw_text(FontRole::Mono, 20, kGameVersion, 1186, 128, 446, Align::Right, lid::kDim, false);
        using Section = CreditSection;
        const auto& all = credit_sections();
        std::vector<Section> left = { { "WARLOK CHESS", { "A WARLOK ENTERTAINMENT GAME", "WORLDS WORTH PLAYING. STORIES WORTH WATCHING.", "WARLOK.NET  ·  justin@warlok.net" } } };
        left.insert(left.end(), all.begin(), all.begin() + kCreditsLeft);
        const std::vector<Section> right(all.begin() + kCreditsLeft, all.end());
        auto column = [&](const std::vector<Section>& secs, int x, int w) {
            int y = 178;
            for (size_t s = 0; s < secs.size(); ++s) {
                if (s > 0) y += 22;
                lid::term(c, fonts_, secs[s].head, x, y, w, 22, lid::kDim);
                y += 38;
                for (const auto& ln : secs[s].lines) {
                    // Wrapped at the column, each line pushing the next down.
                    const int lines = std::max(1, (fonts_.measure_text_width(FontRole::Mono, 19, ln) + w - 1) / w);
                    lid::body(c, ln, { x, y, w, lines * 30 }, 19, lid::kGreen);
                    y += lines * 30 + 6;
                }
            }
        };
        column(left, 48, 760);
        column(right, 872, 760);
        c.set_layer(2);   // BACK (:3020)
        lit_or_frame("back_to_prev", { 1252, 690, 380, 112 }, lid::kRule);
        lid::term(c, fonts_, "< BACK", 1276, 732, 332, 28, lid::kGreen);
        lid_ticker(std::string("WARLOK CHESS ") + kGameVersion + "  ·  A WARLOK ENTERTAINMENT GAME  ·  WARLOK.NET", 826);   // :1288
        lid::scanlines_over(c, fonts_);
        return;
    }

    if (case_ready_ && screen_ == XrScreen::Settings) {
        // ---- Settings (ULidScreenWidget::BuildSettings, XR): tabs down the left, the tab's three rows to their right, every
        // target 3 cm tall and 1 cm apart; BACK, CREDITS, RESET and QUIT THE GAME along the foot. The header and footer of a
        // page that isn't bare (ShowPage): the academy and the run's counts, rules at 94 and 812, the ticker line.
        lid::glass_under(c, fonts_);
        c.set_layer(0);   // the rules are the glass's (LidScreenWidget.cpp:1250-1251)
        c.fill_rect({ 0, 94, W, 2 }, lid::kRule);
        c.fill_rect({ 0, 812, W, 2 }, lid::kRule);
        c.set_layer(1);   // the header's words (:1257) and the page's heading (:2142)
        lid::term(c, fonts_, "CRIMSON VERA ACADEMY", 48, 32, 700, 26, lid::kGreen);
        if (WarlokRun::IsRunActive(run_)) {
            const std::string counts = fstr_to_utf8(WarlokCore::ChipsText(run_.Tokens)) + " · " + std::to_string(run_.Deck.Num()) +
                                       " CARDS · " + std::to_string(run_.Node) + " WINS";
            lid::term(c, fonts_, counts, 780, 32, 852, 26, lid::kGreen, Align::Right);
        }
        lid::term(c, fonts_, loc_.tr("SETTINGS"), 48, 116, 900, 40, lid::kGreen);
        c.draw_text(FontRole::Mono, 20, loc_.tr("KEPT FOR NEXT TIME"), 1186, 128, 446, Align::Right, lid::kDim, false);
        c.set_layer(2);   // the tabs, the rows and the foot are pressed (:2152-2447)

        const int Tx = 48, Tw = 380, Th = 112, X = 476, Rw = 1156, Rh = 112, Step = 150;
        const int tab = std::clamp(settings_tab_, 0, 3);
        const char* tab_names[4] = { "GAME", "SOUND", "SEAT", "HELP" };
        for (int t = 0; t < 4; ++t) {
            const Rect r{ Tx, 176 + t * 150, Tw, Th };
            const std::string id = "set_tab_" + std::to_string(t);
            if (t == tab) c.fill_rect(r, lid::kGreen);
            else { c.frame(r, 2, lid::kRule); if (hov(id)) lid::lit_box(c, r); }   // the glow over the frame
            lid::term(c, fonts_, loc_.tr(tab_names[t]), r.x + 28, r.y + 40, Tw - 110, 30, t == tab ? lid::kGlass : lid::kGreen);
            c.hit_region(id, r);
        }
        // A row: its frame, name, and the line under it in the room its controls leave.
        auto row = [&](int y, const std::string& name, const std::string& line, int line_w) {
            c.frame({ X, y, Rw, Rh }, 2, lid::kRule);
            lid::term(c, fonts_, name, X + 28, y + static_cast<int>(Rh * 0.18f), line_w, 30, lid::kGreen);
            c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, line, line_w, 18), line, X + 28, y + static_cast<int>(Rh * 0.6f),
                        line_w, Align::Left, lid::kDim, false);
        };
        // Choices side by side at the row's right end, the live one lit. Returns their left edge.
        auto choices = [&](int y, const std::vector<std::string>& labels, int lit_i, int cw, const std::vector<std::string>& ids) {
            const int n = static_cast<int>(labels.size()), gap = 12, ch = Rh - 40, cy = y + 20;
            const int cx0 = X + Rw - 28 - n * cw - (n - 1) * gap;
            for (int i = 0; i < n; ++i) {
                const Rect r{ cx0 + i * (cw + gap), cy, cw, ch };
                const bool on = i == lit_i;
                if (on) c.fill_rect(r, lid::kGreen);
                else { c.frame(r, 2, lid::kRule); if (!ids.empty() && hov(ids[i])) lid::lit_box(c, r); }   // the glow over the frame
                lid::term(c, fonts_, labels[i], r.x + 8, cy + ch / 2 - 13, cw - 16, 26, on ? lid::kGlass : lid::kGreen, Align::Center);
                if (!ids.empty()) c.hit_region(ids[i], { r.x, y, cw, Rh });
            }
            return cx0;
        };
        auto line_room = [&](int left) { return left - (X + 28) - 24; };
        // - and + as their own targets the row's height, at its right end.
        auto stepper = [&](int y, const std::string& dn, const std::string& up, const std::string& dl, const std::string& ul, int bw) {
            const int gap = 38, mx = X + Rw - 2 * bw - gap;
            for (int k = 0; k < 2; ++k) {
                const Rect r{ mx + k * (bw + gap), y, bw, Rh };
                const std::string& id = k == 0 ? dn : up;
                c.fill_rect(r, lid::green(31));
                c.frame(r, hov(id) ? 3 : 2, hov(id) ? lid::kLit : lid::kGreen);
                lid::term(c, fonts_, k == 0 ? dl : ul, r.x, y + Rh / 2 - 17, bw, 34, lid::kGreen, Align::Center);
                c.hit_region(id, r);
            }
            return mx;
        };
        // A half tile: the name over its choices, the whole tile one 3 cm target that switches it.
        auto half_tile = [&](int half, int y, const std::string& name, const std::vector<std::string>& labels, int lit_i, const std::string& id) {
            const int between = 38, hw = (Rw - between) / 2, hx = X + half * (hw + between), in = 28;
            const Rect tile{ hx, y, hw, Rh };
            c.frame(tile, 2, lid::kRule); if (hov(id)) lid::lit_box(c, tile);   // the glow over the frame (Glow, :161-171)
            lid::term(c, fonts_, name, hx + in, y + 10, hw - 2 * in, 28, lid::kGreen);
            const int n = std::max<int>(1, static_cast<int>(labels.size())), gap = 12, cw = (hw - 2 * in - (n - 1) * gap) / n, ch = 46, cy = y + Rh - ch - 12;
            for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
                const Rect r{ hx + in + i * (cw + gap), cy, cw, ch };
                if (i == lit_i) c.fill_rect(r, lid::kGreen); else c.frame(r, 2, lid::kRule);
                lid::term(c, fonts_, labels[i], r.x + 8, cy + ch / 2 - 13, cw - 16, 26, i == lit_i ? lid::kGlass : lid::kGreen, Align::Center);
            }
            c.hit_region(id, tile);
        };

        if (tab == 0) {
            half_tile(0, 176, loc_.tr("BATTLE SCENES"), { "ON", "OFF" }, settings_.battle_scenes ? 0 : 1, "set_battle_scenes");
            half_tile(1, 176, loc_.tr("REDUCED MOTION"), { "OFF", "ON" }, settings_.reduced_motion ? 1 : 0, "set_reduced_motion");
            const int sp = settings_.game_speed < 1.3f ? 0 : (settings_.game_speed < 1.8f ? 1 : 2);
            const int left = choices(176 + Step, { "NORMAL", "FAST", "FASTER" }, sp, 170, { "set_game_speed_0", "set_game_speed_1", "set_game_speed_2" });
            row(176 + Step, loc_.tr("GAME SPEED"), loc_.tr("THE WHOLE DUEL PLAYS OUT QUICKER"), line_room(left));
            half_tile(0, 176 + 2 * Step, loc_.tr("TEXT SIZE"), { "NORMAL", "LARGE" }, settings_.large_text ? 1 : 0, "set_text_size");
            half_tile(1, 176 + 2 * Step, "LANGUAGE · 语言", { "ENGLISH", "简体中文" }, settings_.language == "en" ? 0 : 1, "set_lang");
        } else if (tab == 1) {
            // MUSIC, SOUND and VOICE (the narrator's level, kept so the dial is there when a voice is recorded).
            const float levels[3] = { settings_.music_vol, settings_.sfx_vol, settings_.voice_vol };
            const char* names[3] = { "MUSIC", "SOUND", "VOICE" };
            const char* lines[3] = { "THE TRACKS UNDER EVERY SCREEN", "CARDS, BATTLES AND THE MENUS", "THE NARRATOR, ONCE ONE IS RECORDED" };
            const char* ids[3][2] = { { "set_mus_dn", "set_mus_up" }, { "set_sfx_dn", "set_sfx_up" }, { "set_voice_dn", "set_voice_up" } };
            for (int r = 0; r < 3; ++r) {
                const int y = 176 + r * Step;
                const int mx = stepper(y, ids[r][0], ids[r][1], "-", "+", 112);
                const int bx = mx - 40 - 5 * 36;
                const int lit_n = static_cast<int>(std::lround(levels[r] * 5.0f));
                for (int b = 0; b < 5; ++b) c.fill_rect({ bx + b * 36, y + Rh / 2 - 13, 28, 26 }, b < lit_n ? lid::kGreen : lid::green(38));
                row(y, loc_.tr(names[r]), loc_.tr(lines[r]), line_room(bx));
            }
        } else if (tab == 2) {
            // SEAT, as Unreal's three rows (LidScreenWidget.cpp:2417-2441): CARD HAND (the whole row toggles), EYE HEIGHT (- 5 and
            // + 5; each change recenters at once), RECENTER VIEW (the whole row: the view again, and the placement step). Where
            // you play (the hall or your room) is the placement step's IN HALL / IN ROOM plaque, as Unreal's.
            // Waiting on Justin's word (warlok.Case.SeatExtras): 1 puts back the port's own ROOM and PLACE TABLE tiles beside
            // CARD HAND and RECENTER VIEW.
            static int seat_extras = 0;
            static const bool seat_extras_registered = [] {
                core::CVarRegistry::instance().register_int("warlok.Case.SeatExtras", 0,
                    "The lid's SEAT tab: 0 = Unreal's three rows (today); 1 = the port's ROOM (hall / passthrough) and PLACE TABLE tiles as well.", &seat_extras);
                return true;
            }();
            (void)seat_extras_registered;
            if (seat_extras == 1) {
                half_tile(0, 176, loc_.tr("CARD HAND"), { "LEFT", "RIGHT" }, settings_.left_handed ? 1 : 0, "set_handedness");
                half_tile(1, 176, loc_.tr("ROOM"), { "HALL", "PASSTHROUGH" }, settings_.passthrough ? 1 : 0, "set_passthrough");
                const int ye = 176 + Step;
                const int mxe = stepper(ye, "set_eye_dn", "set_eye_up", "- 5", "+ 5", 150);
                lid::term(c, fonts_, std::to_string(static_cast<int>(std::lround(settings_.seat_height_m * 100.0f))) + " CM", mxe - 200, ye + Rh / 2 - 15, 160, 30,
                          lid::kGreen, Align::Center);
                row(ye, loc_.tr("EYE HEIGHT"), loc_.tr("SEATED, ABOVE THE FLOOR"), line_room(mxe - 200));
                const int between = 38, hw = (Rw - between) / 2, y2 = 176 + 2 * Step;
                for (int k = 0; k < 2; ++k) {
                    const Rect r{ X + k * (hw + between), y2, hw, Rh };
                    const std::string id = k == 0 ? "pause_recenter" : "title_place";
                    c.frame(r, 2, lid::kRule);
                    if (hov(id)) lid::lit_box(c, r);
                    lid::term(c, fonts_, k == 0 ? loc_.tr("RECENTER VIEW") : loc_.tr("PLACE TABLE"), r.x + 28, y2 + 20, hw - 56, 30, lid::kGreen);
                    const std::string ln = k == 0 ? loc_.tr("THE TABLE IN FRONT OF YOU AGAIN") : loc_.tr("MOVE IT IN YOUR ROOM");
                    c.draw_text(FontRole::Mono, lid::fit(fonts_, FontRole::Mono, ln, hw - 56, 18), ln, r.x + 28, y2 + 66, hw - 56, Align::Left, lid::kDim, false);
                    c.hit_region(id, r);
                }
            } else {
                const int left = choices(176, { "LEFT", "RIGHT" }, settings_.left_handed ? 1 : 0, 140, {});
                row(176, loc_.tr("CARD HAND"), loc_.tr("THE HAND THAT HOLDS YOUR FAN OF CARDS"), line_room(left));
                c.hit_region("set_handedness", { X, 176, Rw, Rh });
                if (hov("set_handedness")) lid::lit_box(c, { X, 176, Rw, Rh });
                const int y = 176 + Step;
                const int mx = stepper(y, "set_eye_dn", "set_eye_up", "- 5", "+ 5", 150);
                lid::term(c, fonts_, std::to_string(static_cast<int>(std::lround(settings_.seat_height_m * 100.0f))) + " CM", mx - 200, y + Rh / 2 - 15, 160, 30,
                          lid::kGreen, Align::Center);
                row(y, loc_.tr("EYE HEIGHT"), loc_.tr("SEATED, ABOVE THE FLOOR"), line_room(mx - 200));
                const int y2 = 176 + 2 * Step;
                row(y2, loc_.tr("RECENTER VIEW"), loc_.tr("THE TABLE IN FRONT OF YOU AGAIN"), 700);
                c.hit_region("pause_recenter", { X, y2, Rw, Rh });
                if (hov("pause_recenter")) lid::lit_box(c, { X, y2, Rw, Rh });
            }
        } else {
            const int left = choices(176, { "ON", "OFF" }, settings_.tips_enabled ? 0 : 1, 140, {});
            row(176, loc_.tr("TIPS"), loc_.tr("A WORD THE FIRST TIME YOU MEET EACH THING"), line_room(left));
            c.hit_region("set_tips", { X, 176, Rw, Rh });
            // What does what (controls_help, Unreal's ControlsHelp) in two columns under TIPS, the first section on the left:
            // heads in Silkscreen dim, lines in Space Mono green, a line's items (four spaces apart) wrapping whole; the type
            // fitted to the room above the foot.
            const int cy = 176 + Rh + 30, cw = Rw / 2 - 20, ch = 660 - 16 - cy;
            const auto& help = controls_help();
            auto column = [&](int col, float scale, bool draw) {
                int y = cy;
                const int x = X + col * (cw + 40);
                const int lp = std::max(11, static_cast<int>(std::lround(17 * scale)));
                for (size_t sct = 0; sct < help.size(); ++sct) {
                    if ((sct == 0) != (col == 0)) continue;
                    if (y > cy) y += 16;
                    if (draw) lid::term(c, fonts_, help[sct].first, x, y, cw, 20, lid::kDim);
                    y += 30;
                    for (const auto& ln : help[sct].second) {
                        std::string cur;
                        size_t at = 0;
                        std::vector<std::string> out;
                        while (true) {
                            const size_t nx = ln.find("    ", at);
                            const std::string item = ln.substr(at, nx == std::string::npos ? std::string::npos : nx - at);
                            const std::string trial = cur.empty() ? item : cur + "   " + item;
                            if (!cur.empty() && fonts_.measure_text_width(FontRole::Mono, lp, trial) > cw) { out.push_back(cur); cur = item; }
                            else cur = trial;
                            if (nx == std::string::npos) break;
                            at = nx + 4;
                        }
                        out.push_back(cur);
                        for (const auto& o : out) {
                            // a sentence longer than the column wraps in itself
                            std::string acc;
                            size_t i = 0;
                            std::vector<std::string> rows;
                            while (i <= o.size()) {
                                size_t sp = o.find(' ', i);
                                if (sp == std::string::npos) sp = o.size();
                                const std::string w = o.substr(i, sp - i);
                                const std::string t2 = acc.empty() ? w : acc + " " + w;
                                if (!acc.empty() && fonts_.measure_text_width(FontRole::Mono, lp, t2) > cw) { rows.push_back(acc); acc = w; }
                                else acc = t2;
                                i = sp + 1;
                            }
                            rows.push_back(acc);
                            for (const auto& r2 : rows) {
                                if (draw) c.draw_text(FontRole::Mono, lp, r2, x, y, cw, Align::Left, lid::kGreen, false);
                                y += static_cast<int>(lp * 1.5f);
                            }
                        }
                        y += 4;
                    }
                }
                return y - cy;
            };
            float scale = settings_.large_text ? 1.2f : 1.0f;
            while (scale > 0.6f && std::max(column(0, scale, false), column(1, scale, false)) > ch) scale -= 0.04f;
            c.set_layer(1);   // HELP's two columns are words (:2300)
            column(0, scale, true);
            column(1, scale, true);
            c.set_layer(2);
        }
        // Along the foot: BACK, CREDITS, RESET (the open tab; it asks once) and QUIT THE GAME (it asks once).
        const int By = 660, Bh = 120, Bw = 224, Gap = 48;
        auto foot = [&](int bx, int bw, const std::string& label, const std::string& id, bool warn) {
            const Rect r{ bx, By, bw, Bh };
            c.frame(r, 2, warn ? lid::kWarnFrame : lid::kRule); if (hov(id)) lid::lit_box(c, r);   // the glow over the frame (Glow, :161-171)
            lid::term(c, fonts_, label, bx + 24, By + 44, bw - 48, 28, warn ? lid::kWarnText : lid::kGreen);
            c.hit_region(id, r);
        };
        foot(X, Bw, "< " + loc_.tr("BACK"), "back_to_prev", false);
        foot(X + (Bw + Gap), Bw, loc_.tr("CREDITS"), "title_credits", false);
        foot(X + 2 * (Bw + Gap), Bw, loc_.tr("RESET"), "set_reset", false);            // RESET and QUIT ask once by a notice (the
        foot(X + 3 * (Bw + Gap), Rw - 3 * (Bw + Gap), loc_.tr("QUIT THE GAME"), "app_quit", true);   // ticker), their words unchanged
        lid_ticker(loc_.tr("SETTINGS ARE KEPT FOR NEXT TIME") + "  ·  " + kGameVersion, 826);
        lid::scanlines_over(c, fonts_);
        return;
    }


    if (screen_ == XrScreen::Title) {
        const std::string prompt = using_hands_
                                       ? loc_.tr("POKE START TO OPEN THE CASE")
                                       : loc_.tr("AIM AT START AND PULL THE TRIGGER");
        draw_frame_header(c, loc_.tr("WARLOK CHESS XR"), prompt, lt);

        Rect hero_box{ 48, 142, 460, 566 };
        c.fill_rounded_rect(hero_box, 18, theme::kPanelElevated);
        if (const CpuImage* art = fonts_.load_cpu_image("textures/WarlokChess/Monsters/sam_10s/T_Card_sam_10s.png")) {
            c.draw_image({ hero_box.x + 12, hero_box.y + 12, hero_box.w - 24, hero_box.h - 24 }, art, true);
        }
        c.stroke_rounded_rect(hero_box, 18, 4, theme::kGold);

        const int bx = 556, bw = 668;
        int by = 152;
        if (save_store_.has_saved_run()) {
            WarlokRun::FRunSave preview_sv;
            std::string sub = loc_.tr("Continue your saved table");
            if (save_store_.load_run(preview_sv)) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "CONTINUE: TABLE %d OF 6  •  %d CHIPS",
                              preview_sv.Run.Node + 1, preview_sv.Run.Tokens);
                sub = buf;
            }
            c.button("title_resume", {bx, by, bw, 102}, loc_.tr("RESUME RUN"), hov("title_resume"), true, true, sub);
            by += 120;
        }
        c.button("title_start", {bx, by, bw, 104}, loc_.tr("START — NEW RUN"), hov("title_start"), !save_store_.has_saved_run(), true,
                 loc_.tr("Open briefcase and pick a 52-card Monster Deck"));
        by += 122;
        c.button("title_place", {bx, by, bw, 88}, loc_.tr("PLACE TABLE"), hov("title_place"), false, true,
                 loc_.tr("Position table & toggle passthrough"));
        by += 108;
        c.button("title_settings", {bx, by, 322, 86}, loc_.tr("SETTINGS"), hov("title_settings"));
        c.button("title_credits",  {bx + 346, by, 322, 86}, loc_.tr("CREDITS"), hov("title_credits"));

        c.draw_text(FontRole::Mono, 16, std::string(kGameVersion) + " NATIVE OPENXR + VULKAN", bx, H - 46, bw, Align::Right, theme::kMutedText);
        return;
    }

    if (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward) {
        const bool is_draft = (screen_ == XrScreen::Draft);
        char sub[128];
        if (is_draft) {
            std::snprintf(sub, sizeof(sub), "ROUND %d OF %d  •  PICK ONE CARD FOR YOUR DECK",
                          WarlokRun::DraftRoundOnShow(run_), WarlokRun::DraftLength(run_));
        } else {
            std::snprintf(sub, sizeof(sub), "TABLE %d WON  •  PICK ONE FREE CARD FOR YOUR DECK", run_.Node);
        }
        draw_frame_header(c, is_draft ? loc_.tr("BUILD YOUR DECK") : loc_.tr("FREE PICK"), sub, lt);
        const int n = std::min<int>(run_.PickOffer.Num(), 4);
        const int cw = 260, gap = 24;
        const int sx = (W - (n * cw + (n - 1) * gap)) / 2;
        for (int i = 0; i < n; ++i) {
            const auto& card = run_.PickOffer[i];
            const std::string bid = "pick_card_" + std::to_string(i);
            const Rect box{ sx + i * (cw + gap), 152, cw, 430 };
            c.fill_rounded_rect(box, 14, theme::kPanelElevated);
            c.stroke_rounded_rect(box, 14, hov(bid) ? 4 : 2, hov(bid) ? theme::kGoldBright : theme::kGold);
            const std::string nm = WarlokCore::IsNumber(card) ? fstr_to_utf8(WarlokCore::MonsterName(card)) : fstr_to_utf8(WarlokCore::RoyalCardName(card));
            c.draw_text(FontRole::Title, 42, fstr_to_utf8(WarlokCore::CardLabel(card)), box.x + 12, box.y + 24, cw - 24, Align::Center, theme::kGoldBright);
            c.draw_text(FontRole::Display, 24, nm, box.x + 12, box.y + 92, cw - 24, Align::Center, theme::kIvory);
            c.button(bid, { box.x + 16, box.y + 344, cw - 32, 66 }, loc_.tr("PICK"), hov(bid), true);
        }
        return;
    }

    if (screen_ == XrScreen::DeckPick) {
        draw_frame_header(c, loc_.tr("CHOOSE YOUR MONSTER DECK"), loc_.tr("ANY DECK IS A GOOD START — 52 CARDS, TODAY'S RULESET"), lt);
        auto decks = WarlokRun::PlayerStarterDecks();
        const int n = std::min<int>(decks.Num(), 5);
        selected_deck_idx_ = std::clamp(selected_deck_idx_, 0, std::max(0, n - 1));

        const int card_w = 224, gap = 18;
        const int start_x = (W - (n * card_w + (n - 1) * gap)) / 2;

        for (int i = 0; i < n; ++i) {
            const auto d = decks[i];
            const int x = start_x + i * (card_w + gap);
            const int y = 136;
            const bool sel = (i == selected_deck_idx_);
            const std::string bid = "deck_pick_" + std::to_string(i);

            Rect tile{ x, y, card_w, 434 };
            c.fill_rounded_rect(tile, 14, sel ? Color::hex(0x2E2235, 255) : theme::kPanelElevated);
            const char* rig = hero_rig_for_deck(d);
            if (const CpuImage* art = fonts_.load_cpu_image(std::string("textures/WarlokChess/Monsters/") + rig + "/T_Card_" + rig + ".png")) {
                c.draw_image({ x + 12, y + 12, card_w - 24, 224 }, art, true);
            }
            c.stroke_rounded_rect(tile, 14, sel ? 5 : 2, sel ? theme::kGoldBright : (hov(bid) ? theme::kGold : theme::kGoldDim));

            const std::string dname = fstr_to_utf8(WarlokRun::StarterDeckName(d));
            const std::string look  = fstr_to_utf8(WarlokRun::StarterDeckLook(d));
            const int ridx = static_cast<int>(d);
            const std::string rec = (ridx >= 0 && ridx < records_.Num()) ? fstr_to_utf8(WarlokRun::RecordLine(records_[ridx])) : "NOT PLAYED YET";

            c.draw_text(FontRole::Title, 30, dname, x + 8, y + 244, card_w - 16, Align::Center, sel ? theme::kGoldBright : theme::kIvory);
            c.draw_text_wrapped(FontRole::Body, 16, look, { x + 12, y + 282, card_w - 24, 46 }, theme::kMutedText, 3);
            c.draw_text(FontRole::Mono, 14, rec, x + 8, y + 336, card_w - 16, Align::Center, theme::kGold);
            c.button(bid, { x + 10, y + 362, card_w - 20, 60 }, sel ? loc_.tr("SELECTED") : loc_.tr("SELECT"), hov(bid), sel);
        }

        // Bottom bar includes BACK, SETTINGS (G7!), VIEW CARDS (Step 3!), PICK THIS DECK
        c.button("back_to_title",   { 44, H - 114, 210, 84 }, loc_.tr("BACK"), hov("back_to_title"));
        c.button("title_settings",  { 274, H - 114, 230, 84 }, loc_.tr("SETTINGS"), hov("title_settings"));
        c.button("deck_pick_cards", { 524, H - 114, 260, 84 }, loc_.tr("VIEW CARDS"), hov("deck_pick_cards"));
        c.button("deck_begin",      { W - 444, H - 114, 400, 84 }, loc_.tr("PICK THIS DECK"), hov("deck_begin"), true);
        return;
    }

    if (screen_ == XrScreen::Map) {
        const auto& cur = WarlokRun::CurrentNode(run_);
        char sub[160];
        std::snprintf(sub, sizeof(sub), "Table %d of 6  •  Deck: %d cards  •  Talismans: %d/5",
                      run_.Node + 1, run_.Deck.Num(), run_.Talismans.Num());
        draw_frame_header(c, loc_.tr("NEXT TABLE — THE THREE CASTLES"), sub, lt);
        c.draw_vfd({ W - 260, 22, 224, 72 }, std::to_string(run_.Tokens) + " CHIPS", theme::kVfdAmber);

        static const char* kCastles[3] = { "CROSSROADS KEEP", "VELVET CHATEAU", "IVORY TOWER" };
        for (int i = 0; i < 6; ++i) {
            const int col = i % 3;
            const int row = i / 3;
            const int x = 44 + col * 402;
            const int y = 138 + row * 212;
            const bool won = (i < run_.Node);
            const bool active = (i == run_.Node);
            const bool fresh_stamp = (won && won_stamp_node_ == i && won_stamp_timer_ > 0.0f);
            Rect box{ x, y, 384, 194 };

            Color bg = active ? Color::hex(0x2F202B, 255) : (won ? Color::hex(0x162921, 245) : theme::kPanelElevated);
            c.fill_rounded_rect(box, 14, bg);
            c.stroke_rounded_rect(box, 14, active ? 5 : 2, active ? theme::kGoldBright : (won ? theme::kSuccessGreen : theme::kGoldDim));

            char tbl[64];
            std::snprintf(tbl, sizeof(tbl), "TABLE %d  •  %s", i + 1, kCastles[i / 2]);
            c.draw_text(FontRole::Mono, 16, tbl, x + 16, y + 12, 352, Align::Left, theme::kGold);

            if (active) {
                c.draw_text(FontRole::Display, 32, fstr_to_utf8(FString(cur.RivalName)), x + 16, y + 40, 352, Align::Left, theme::kIvory);
                c.draw_text_wrapped(FontRole::Body, 17, fstr_to_utf8(FString(cur.Intro)), { x + 16, y + 82, 352, 56 }, theme::kMutedText, 4);
                char bty[80];
                std::snprintf(bty, sizeof(bty), "BOUNTY +%d CHIPS  •  %s",
                              WarlokRun::BountyFor(run_, i),
                              fstr_to_utf8(WarlokRun::StarterDeckName(WarlokRun::RivalDeckKind(i))).c_str());
                c.draw_text(FontRole::Title, 24, bty, x + 16, y + 146, 352, Align::Left, theme::kVfdAmber);
            } else if (won) {
                Rect stamp{ x + 96, y + 66, 192, 74 };
                c.fill_rounded_rect(stamp, 10, fresh_stamp ? theme::kGoldBright : Color::hex(0x1D3B2B, 255));
                c.stroke_rounded_rect(stamp, 10, 4, theme::kGoldBright);
                c.draw_text(FontRole::Title, 44, "WON", stamp.x, stamp.y + 12, stamp.w, Align::Center,
                            fresh_stamp ? theme::kObsidian : theme::kSuccessGreen);
            } else {
                c.draw_text(FontRole::Title, 28, (i == 5) ? "GRAND BOSS" : "LOCKED", x + 16, y + 76, 352, Align::Center, theme::kMutedText);
            }
        }

        // Complete Next Table action bar (Step 4: LEAVE THE HOUSE, FOLD, VIEW MY CARDS, SETTINGS, DEAL ME IN!)
        c.button("back_to_title",  { 44, H - 114, 210, 84 }, loc_.tr("LEAVE"), hov("back_to_title"), false, true, loc_.tr("Keeps save"));
        c.button("map_fold",       { 272, H - 114, 200, 84 }, is_conf("map_fold") ? loc_.tr("CONFIRM FOLD?") : loc_.tr("FOLD RUN"),
                 hov("map_fold"), is_conf("map_fold"), true, loc_.tr("Deletes save"));
        c.button("deck_view",      { 490, H - 114, 210, 84 }, loc_.tr("MY CARDS"), hov("deck_view"));
        c.button("title_settings", { 718, H - 114, 180, 84 }, loc_.tr("SETTINGS"), hov("title_settings"));
        c.button("map_play",       { W - 360, H - 114, 316, 84 }, duel_waiting_ ? loc_.tr("BACK TO THE DUEL") : loc_.tr("DEAL ME IN"), hov("map_play"), true);
        return;
    }

    if (screen_ == XrScreen::Shop) {
        char sub[128];
        std::snprintf(sub, sizeof(sub), "Tap an item to inspect & select, then tap BUY  •  Deck: %d cards  •  Talismans: %d/5",
                      run_.Deck.Num(), run_.Talismans.Num());
        draw_frame_header(c, loc_.tr("THE CASHIER"), sub, lt);
        c.draw_vfd({ W - 260, 22, 224, 72 }, std::to_string(run_.Tokens) + " CHIPS", theme::kVfdAmber);

        if (burn_mode_) {
            // 2-step Burn Safety (G3): 1st poke frames card red; dedicated red CONFIRM BURN button executes!
            c.draw_text(FontRole::Title, 30, loc_.tr("STEP 1: PICK A CARD TO BURN  •  STEP 2: PRESS BURN"), 44, 130, W - 88, Align::Left, theme::kDangerRed);
            const int per_page = 12;
            const int max_page = std::max(0, (run_.Deck.Num() - 1) / per_page);
            deck_view_page_ = std::clamp(deck_view_page_, 0, max_page);
            const int start = deck_view_page_ * per_page;
            const int end = std::min<int>(run_.Deck.Num(), start + per_page);

            for (int i = start; i < end; ++i) {
                const int local = i - start;
                const int col = local % 4;
                const int row = local / 4;
                const bool sel = (burn_sel_idx_ == i);
                const std::string bid = "shop_burn_sel_" + std::to_string(i);
                const auto& card = run_.Deck[i];
                const std::string nm = WarlokCore::IsNumber(card) ? fstr_to_utf8(WarlokCore::MonsterName(card)) : fstr_to_utf8(WarlokCore::RoyalCardName(card));
                c.button(bid, { 44 + col * 300, 176 + row * 124, 284, 108 },
                         fstr_to_utf8(WarlokCore::CardLabel(card)) + " " + nm, hov(bid), sel, true,
                         sel ? "SELECTED TO BURN" : "TAP TO SELECT");
            }
            const int bprice = WarlokRun::PriceOf(run_, WarlokRun::BurnPrice(), false);
            c.button("shop_burn_toggle", { 44, H - 114, 240, 84 }, loc_.tr("CANCEL"), hov("shop_burn_toggle"));
            c.button("deck_prev", { 304, H - 114, 150, 84 }, "PREV", hov("deck_prev"), false, deck_view_page_ > 0);
            c.button("deck_next", { 474, H - 114, 150, 84 }, "NEXT", hov("deck_next"), false, deck_view_page_ < max_page);
            c.button("shop_burn_confirm", { W - 404, H - 114, 360, 84 },
                     loc_.tr("BURN SELECTED CARD"), hov("shop_burn_confirm"), true,
                     burn_sel_idx_ >= 0 && burn_sel_idx_ < run_.Deck.Num() && WarlokRun::CanBurn(run_),
                     std::to_string(bprice) + " CHIPS  •  " + std::to_string(run_.Tokens - bprice) + " LEFT AFTER");
            return;
        }

        // Row 1: 3 Single Card Offers (2-step Select -> BUY!)
        c.draw_text(FontRole::Mono, 18, "SINGLE CARDS (TAP TO SELECT)", 44, 128, 520, Align::Left, theme::kGold);
        for (int i = 0; i < run_.Offers.Num() && i < 3; ++i) {
            const auto& of = run_.Offers[i];
            const int price = WarlokRun::PriceOf(run_, of.Price, false);
            const bool can = !of.bSold && WarlokRun::CanAfford(run_, price);
            const bool sel = (shop_sel_kind_ == 1 && shop_sel_idx_ == i);
            const std::string bid = "shop_sel_card_" + std::to_string(i);
            const std::string lbl = of.bSold ? "SOLD" : fstr_to_utf8(WarlokCore::CardLabel(of.Card)) + "  " +
                                    fstr_to_utf8(WarlokCore::IsNumber(of.Card) ? WarlokCore::MonsterName(of.Card) : WarlokCore::RoyalCardName(of.Card));
            const std::string sub_txt = of.bSold ? "" : (std::to_string(price) + " CHIPS (" + std::to_string(std::max(0, run_.Tokens - price)) + " LEFT)");
            c.button(bid, { 44 + i * 400, 156, 384, 126 }, lbl, hov(bid), sel, !of.bSold, sub_txt);
            if (!can && !of.bSold) {
                c.draw_text(FontRole::Mono, 14, "NEED MORE CHIPS", 44 + i * 400, 260, 384, Align::Center, theme::kDangerRed);
            }
        }

        // Row 2: Sealed Pair Pack + Suit Pack + 1 Talisman
        c.draw_text(FontRole::Mono, 18, "SEALED PACKS & TALISMAN", 44, 298, 600, Align::Left, theme::kGold);
        for (int i = 0; i < run_.Packs.Num() && i < 2; ++i) {
            const auto& pk = run_.Packs[i];
            const int price = WarlokRun::PriceOf(run_, pk.Price, false);
            const bool sel = (shop_sel_kind_ == 2 && shop_sel_idx_ == i);
            const std::string bid = "shop_sel_pack_" + std::to_string(i);
            c.button(bid, { 44 + i * 400, 326, 384, 134 },
                     pk.bSold ? "OPENED" : fstr_to_utf8(pk.Name), hov(bid), sel, !pk.bSold,
                     pk.bSold ? "" : (fstr_to_utf8(WarlokRun::PackKind(pk)) + "  •  " + std::to_string(price) + " CHIPS"));
        }

        const auto tal = run_.TalismanOffer;
        if (tal != WarlokRun::ETalisman::None) {
            const int price = WarlokRun::PriceOf(run_, WarlokRun::TalismanBasePrice(tal), true);
            const bool sel = (shop_sel_kind_ == 3);
            c.button("shop_sel_talisman", { 44 + 2 * 400, 326, 384, 134 },
                     run_.bTalismanSold ? "CLAIMED" : fstr_to_utf8(WarlokRun::TalismanName(tal)),
                     hov("shop_sel_talisman"), sel, !run_.bTalismanSold,
                     run_.bTalismanSold ? "" : (std::to_string(price) + " CHIPS  •  PASSIVE"));
        }

        // Row 3: Selection Details + Dedicated BUY & INSPECT (G2 + G11!)
        Rect det{ 44, 478, W - 88, 126 };
        c.fill_rounded_rect(det, 14, theme::kPanelElevated);
        c.stroke_rounded_rect(det, 14, 2, theme::kGoldDim);

        std::string det_title = loc_.tr("SELECT ANY CARD, SEALED PACK, OR TALISMAN ABOVE");
        std::string det_body = loc_.tr("Two-step buying keeps your chips safe from accidental pokes.");
        int buy_price = 0;
        bool can_buy_sel = false;
        bool can_inspect_sel = false;

        if (shop_sel_kind_ == 1 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run_.Offers.Num() && !run_.Offers[shop_sel_idx_].bSold) {
            const auto& of = run_.Offers[shop_sel_idx_];
            buy_price = WarlokRun::PriceOf(run_, of.Price, false);
            can_buy_sel = WarlokRun::CanAfford(run_, buy_price);
            can_inspect_sel = true;
            det_title = fstr_to_utf8(WarlokRun::CardTitle(of.Card));
            det_body = WarlokCore::IsNumber(of.Card)
                           ? (fstr_to_utf8(WarlokCore::MonsterEffectText(of.Card)) + "  " + fstr_to_utf8(WarlokCore::HomeTerrainHint(WarlokCore::CardElement(of.Card))))
                           : fstr_to_utf8(WarlokCore::RoyalCardText(of.Card));
        } else if (shop_sel_kind_ == 2 && shop_sel_idx_ >= 0 && shop_sel_idx_ < run_.Packs.Num() && !run_.Packs[shop_sel_idx_].bSold) {
            const auto& pk = run_.Packs[shop_sel_idx_];
            buy_price = WarlokRun::PriceOf(run_, pk.Price, false);
            can_buy_sel = WarlokRun::CanAfford(run_, buy_price);
            det_title = fstr_to_utf8(pk.Name) + " — SEALED";
            det_body = fstr_to_utf8(WarlokRun::PackKind(pk)) + ". Cards reveal one by one when opened.";
        } else if (shop_sel_kind_ == 3 && tal != WarlokRun::ETalisman::None && !run_.bTalismanSold) {
            buy_price = WarlokRun::PriceOf(run_, WarlokRun::TalismanBasePrice(tal), true);
            can_buy_sel = WarlokRun::CanAfford(run_, buy_price);
            det_title = fstr_to_utf8(WarlokRun::TalismanName(tal)) + " (TALISMAN)";
            det_body = fstr_to_utf8(WarlokRun::TalismanText(tal));
        }

        c.draw_text(FontRole::Title, 28, det_title, det.x + 20, det.y + 14, 660, Align::Left, theme::kGoldBright);
        c.draw_text_wrapped(FontRole::Body, 18, det_body, { det.x + 20, det.y + 52, 660, 62 }, theme::kIvory, 4);

        if (can_inspect_sel) {
            c.button("shop_inspect", { det.x + det.w - 486, det.y + 20, 210, 86 }, loc_.tr("PULL CARD"), hov("shop_inspect"));
        }
        char buy_sub[64];
        std::snprintf(buy_sub, sizeof(buy_sub), "%d CHIPS (%d LEFT)", buy_price, std::max(0, run_.Tokens - buy_price));
        c.button("shop_buy_selected", { det.x + det.w - 256, det.y + 20, 236, 86 },
                 loc_.tr("BUY"), hov("shop_buy_selected"), true, can_buy_sel, buy_price > 0 ? buy_sub : "");

        // Row 4: REROLL, BURN CARD, MY DECK, NEXT TABLE (generous >= 1 cm XR gaps per G2!)
        const int rprice = WarlokRun::PriceOf(run_, WarlokRun::RerollPrice(), false);
        c.button("shop_reroll", { 44, H - 118, 250, 88 }, loc_.tr("REROLL"), hov("shop_reroll"), false,
                 WarlokRun::CanAfford(run_, rprice), std::to_string(rprice) + " CHIPS");

        const int bprice = WarlokRun::PriceOf(run_, WarlokRun::BurnPrice(), false);
        c.button("shop_burn_toggle", { 324, H - 118, 260, 88 }, loc_.tr("BURN A CARD"), hov("shop_burn_toggle"), false,
                 WarlokRun::CanBurn(run_), std::to_string(bprice) + " CHIPS");

        c.button("deck_view",  { 614, H - 118, 230, 88 }, loc_.tr("MY DECK"), hov("deck_view"));
        c.button("shop_leave", { W - 364, H - 118, 320, 88 }, loc_.tr("NEXT TABLE"), hov("shop_leave"), true);
        return;
    }

    if (screen_ == XrScreen::DeckView) {
        // Paginated Deck View (8/page, sorted inside Duel to hide draw order, G10!)
        TArray<WarlokCore::FCard> cards;
        std::string hdr_sub;
        if (deck_view_from_pick_) {
            auto decks = WarlokRun::PlayerStarterDecks();
            int idx = std::clamp(selected_deck_idx_, 0, std::max<int>(0, decks.Num() - 1));
            auto d = decks.IsEmpty() ? WarlokRun::EStarterDeck::Samurai : decks[idx];
            cards = WarlokRun::ThemedDeck(d, WarlokMonsters::IdPrefix(TEXT("p0"), WarlokRun::MonsterDeckOf(d)));
            hdr_sub = fstr_to_utf8(WarlokRun::StarterDeckName(d)) + " — " + std::to_string(cards.Num()) + " starter cards (tap any to inspect)";
        } else if (return_screen_ == XrScreen::Duel) {
            cards = duel_.Players[0].Deck;
            std::sort(cards.GetData(), cards.GetData() + cards.Num(), [](const WarlokCore::FCard& a, const WarlokCore::FCard& b) {
                if (a.Rank != b.Rank) return a.Rank < b.Rank;
                return static_cast<int>(a.Suit) < static_cast<int>(b.Suit);
            });
            char sb[128];
            std::snprintf(sb, sizeof(sb), "REMAINING DECK: %d (SORTED)  •  HAND: %d  •  GRAVE: %d",
                          duel_.Players[0].Deck.Num(), duel_.Players[0].Hand.Num(), duel_.Players[0].Grave.Num());
            hdr_sub = sb;
        } else {
            cards = run_.Deck;
            hdr_sub = std::to_string(cards.Num()) + " cards in run deck (tap any card to inspect)";
        }

        const int per_page = 8;
        const int max_page = std::max(0, (cards.Num() - 1) / per_page);
        deck_view_page_ = std::clamp(deck_view_page_, 0, max_page);
        char pg[96];
        std::snprintf(pg, sizeof(pg), "%s  •  Page %d / %d", hdr_sub.c_str(), deck_view_page_ + 1, max_page + 1);
        draw_frame_header(c, loc_.tr("DECK ROSTER"), pg, lt);

        const int start = deck_view_page_ * per_page;
        const int end = std::min<int>(cards.Num(), start + per_page);
        for (int i = start; i < end; ++i) {
            const int local = i - start;
            const int col = local % 2;
            const int row = local / 2;
            const auto& card = cards[i];
            const std::string bid = "deck_inspect_" + std::to_string(i);
            std::string nm = WarlokCore::IsNumber(card) ? fstr_to_utf8(WarlokCore::MonsterName(card)) : fstr_to_utf8(WarlokCore::RoyalCardName(card));
            std::string sub;
            if (WarlokCore::IsNumber(card)) {
                char st[64];
                std::snprintf(st, sizeof(st), "ATK %d / DEF %d  •  %s", WarlokCore::MonsterAtk(card), WarlokCore::MonsterDef(card),
                              fstr_to_utf8(WarlokCore::ElementName(WarlokCore::CardElement(card))).c_str());
                sub = st;
            } else {
                sub = fstr_to_utf8(WarlokCore::RoyalCardText(card));
            }
            c.button(bid, { 44 + col * 604, 140 + row * 116, 588, 102 },
                     fstr_to_utf8(WarlokCore::CardLabel(card)) + "  " + nm, hov(bid), false, true, sub);
        }

        c.button("back_to_prev", { 44, H - 112, 260, 82 }, loc_.tr("BACK"), hov("back_to_prev"), true);
        c.button("deck_prev",    { W - 460, H - 112, 190, 82 }, loc_.tr("PREV"), hov("deck_prev"), false, deck_view_page_ > 0);
        c.button("deck_next",    { W - 250, H - 112, 206, 82 }, loc_.tr("NEXT"), hov("deck_next"), false, deck_view_page_ < max_page);
        return;
    }

    if (screen_ == XrScreen::Defeat) {
        draw_frame_header(c, loc_.tr("THE HOUSE WINS"),
                          "Table " + std::to_string(run_.Node + 1) + " of 6  •  " + win_reason_banner(duel_result_reason_), lt);
        char lines[5][96];
        std::snprintf(lines[0], sizeof(lines[0]), "Tables Cleared:   %d / 6", run_.DuelsWon);
        std::snprintf(lines[1], sizeof(lines[1]), "Total Turns:      %d", run_.TotalTurns);
        std::snprintf(lines[2], sizeof(lines[2]), "Poker Fusions:    %d", run_.Fusions);
        std::snprintf(lines[3], sizeof(lines[3]), "Cards Bought:     %d", run_.CardsBought);
        std::snprintf(lines[4], sizeof(lines[4]), "Deck Used:        %s (%d cards)",
                      fstr_to_utf8(WarlokRun::StarterDeckName(run_.Starter)).c_str(), run_.Deck.Num());
        c.set_layer(1);   // on the lid: words
        for (int i = 0; i < 5; ++i) {
            c.draw_text(FontRole::Mono, 30, lines[i], 96, 176 + i * 74, W - 192, Align::Left, i == 0 ? theme::kGoldBright : theme::kIvory);
        }
        c.set_layer(2);
        // Defeat's NEW RUN keeps your deck (G4!)
        c.button("defeat_retry_deck", { 48, H - 118, 420, 86 }, loc_.tr("NEW RUN (SAME DECK)"), hov("defeat_retry_deck"), true);
        c.button("summary_new_run",   { 492, H - 118, 340, 86 }, loc_.tr("PICK NEW DECK"), hov("summary_new_run"));
        c.button("back_to_title",     { W - 348, H - 118, 300, 86 }, loc_.tr("MAIN MENU"), hov("back_to_title"));
        return;
    }

    if (screen_ == XrScreen::Settings) {
        draw_frame_header(c, loc_.tr("SETTINGS"), loc_.tr("All changes save automatically"), lt);

        // 4 Settings Tabs: GAME / SOUND / SEAT / HELP (Step 2 + G5 + G8 + D8!)
        const char* tab_names[4] = { "GAME", "SOUND", "SEAT", "HELP" };
        for (int t = 0; t < 4; ++t) {
            std::string tid = "set_tab_" + std::to_string(t);
            c.button(tid, { 44 + t * 298, 134, 282, 72 }, loc_.tr(tab_names[t]), hov(tid), settings_tab_ == t);
        }

        if (settings_tab_ == 0) {
            // GAME tab: Battle Scenes, Game Speed, Text Size, Language
            c.draw_text(FontRole::Title, 32, "BATTLE SCENES", 64, 242, 480, Align::Left, theme::kIvory);
            c.button("set_battle_scenes", { 600, 228, 600, 76 }, settings_.battle_scenes ? "ON (CINEMATIC CLASHES)" : "OFF (FAST RESOLVE)", hov("set_battle_scenes"));

            c.draw_text(FontRole::Title, 32, "GAME SPEED", 64, 340, 480, Align::Left, theme::kIvory);
            char sp[32]; std::snprintf(sp, sizeof(sp), "%.1fx SPEED", settings_.game_speed);
            c.button("set_game_speed", { 600, 326, 600, 76 }, sp, hov("set_game_speed"));

            c.draw_text(FontRole::Title, 32, "TEXT SIZE", 64, 438, 480, Align::Left, theme::kIvory);
            c.button("set_text_size", { 600, 424, 600, 76 }, settings_.large_text ? "LARGE (XR COMFORT)" : "NORMAL", hov("set_text_size"));

            c.draw_text(FontRole::Title, 32, "LANGUAGE / 语言", 64, 536, 480, Align::Left, theme::kIvory);
            c.button("set_lang", { 600, 522, 600, 76 }, settings_.language == "en" ? "ENGLISH" : "简体中文", hov("set_lang"));
        } else if (settings_tab_ == 1) {
            // SOUND tab: Master / Music / SFX in fifths + Reduced Motion
            auto pct = [](float v) { return std::to_string(static_cast<int>(v * 100.0f + 0.5f)) + "%"; };
            c.draw_text(FontRole::Title, 32, "MASTER VOLUME: " + pct(settings_.master_vol), 64, 242, 500, Align::Left, theme::kIvory);
            c.button("set_vol_dn", { 640, 228, 260, 76 }, "- 20%", hov("set_vol_dn"));
            c.button("set_vol_up", { 920, 228, 280, 76 }, "+ 20%", hov("set_vol_up"));

            c.draw_text(FontRole::Title, 32, "MUSIC VOLUME: " + pct(settings_.music_vol), 64, 340, 500, Align::Left, theme::kIvory);
            c.button("set_mus_dn", { 640, 326, 260, 76 }, "- 20%", hov("set_mus_dn"));
            c.button("set_mus_up", { 920, 326, 280, 76 }, "+ 20%", hov("set_mus_up"));

            c.draw_text(FontRole::Title, 32, "SFX VOLUME: " + pct(settings_.sfx_vol), 64, 438, 500, Align::Left, theme::kIvory);
            c.button("set_sfx_dn", { 640, 424, 260, 76 }, "- 20%", hov("set_sfx_dn"));
            c.button("set_sfx_up", { 920, 424, 280, 76 }, "+ 20%", hov("set_sfx_up"));

            c.draw_text(FontRole::Title, 32, "REDUCED MOTION", 64, 536, 500, Align::Left, theme::kIvory);
            c.button("set_reduced_motion", { 640, 522, 560, 76 }, settings_.reduced_motion ? "ON (INSTANT SNAP)" : "OFF (SILKY EASED)", hov("set_reduced_motion"));
        } else if (settings_tab_ == 2) {
            // SEAT tab: Card Hand Left/Right (D8!), Eye Height +-5cm (G5!), Passthrough, Recenter View
            c.draw_text(FontRole::Title, 32, "CARD HAND (MIRRORS TABLE)", 64, 242, 520, Align::Left, theme::kIvory);
            c.button("set_handedness", { 640, 228, 560, 76 }, settings_.left_handed ? "RIGHT HAND FAN (LEFT-HANDED)" : "LEFT HAND FAN (RIGHT-HANDED)", hov("set_handedness"));

            char eh[64];
            std::snprintf(eh, sizeof(eh), "EYE HEIGHT: %d CM", static_cast<int>(settings_.seat_height_m * 100.0f + 0.5f));
            c.draw_text(FontRole::Title, 32, eh, 64, 340, 520, Align::Left, theme::kIvory);
            c.button("set_eye_dn", { 640, 326, 260, 76 }, "- 5 CM", hov("set_eye_dn"));
            c.button("set_eye_up", { 920, 326, 280, 76 }, "+ 5 CM", hov("set_eye_up"));

            c.draw_text(FontRole::Title, 32, "ROOM PASSTHROUGH", 64, 438, 520, Align::Left, theme::kIvory);
            c.button("set_passthrough", { 640, 424, 560, 76 }, settings_.passthrough ? "IN ROOM (PASSTHROUGH ON)" : "IN GOTHIC HALL", hov("set_passthrough"));

            c.draw_text(FontRole::Title, 32, "TABLE POSITION & LEVEL", 64, 536, 520, Align::Left, theme::kIvory);
            c.button("title_place", { 640, 522, 560, 76 }, loc_.tr("RECENTER VIEW & PLACE TABLE"), hov("title_place"), true);
        } else {
            // HELP tab: Tips, Controls (dynamic hands vs controller), Credits, Reset, Quit (G8!)
            c.draw_text(FontRole::Title, 32, "FIRST-TIME TIPS & COACH", 64, 240, 520, Align::Left, theme::kIvory);
            c.button("set_tips", { 640, 226, 560, 76 }, settings_.tips_enabled ? "TIPS ON" : "TIPS OFF", hov("set_tips"));

            const std::string ctrl_hint = using_hands_
                ? "HANDS: Pinch & drag cards onto gold squares (flip palm for face-down), pinch pieces to move/attack, pinch brass rim to spin board, tap Hourglass to end turn."
                : "CONTROLLERS: Aim + Trigger to pick/play cards & move pieces, Grip to spin board, B/Y to toggle stance, Menu button to pause.";
            c.draw_text_wrapped(FontRole::Body, 22, ctrl_hint, { 64, 326, W - 128, 120 }, theme::kGold, 8);

            c.button("title_credits", { 64, 478, 350, 84 }, loc_.tr("CREDITS"), hov("title_credits"));
            c.button("set_reset", { 446, 478, 360, 84 },
                     is_conf("set_reset") ? loc_.tr("TAP AGAIN TO RESET") : loc_.tr("RESET DEFAULTS"),
                     hov("set_reset"), is_conf("set_reset"));
            c.button("app_quit", { 838, 478, 378, 84 },
                     is_conf("app_quit") ? loc_.tr("CONFIRM QUIT GAME") : loc_.tr("QUIT THE GAME"),
                     hov("app_quit"), is_conf("app_quit"));
        }

        c.button("back_to_prev", { 44, H - 112, 300, 82 }, loc_.tr("BACK"), hov("back_to_prev"), true);
        return;
    }

    if (screen_ == XrScreen::Credits) {
        draw_frame_header(c, loc_.tr("CREDITS"), loc_.tr("Warlok Chess XR — Native OpenXR + Vulkan Engine"), lt);
        c.draw_text(FontRole::Display, 38, "CREATED BY JUSTIN CRISP", 64, 168, W - 128, Align::Center, theme::kGoldBright);
        c.draw_text(FontRole::Body, 24, "Native C++20 Engine: Direct Vulkan 1.3 Multiview + Khronos OpenXR 1.1", 64, 244, W - 128, Align::Center, theme::kIvory);
        c.draw_text(FontRole::Body, 22, "Built for Samsung Galaxy XR & PICO 4 Ultra from a unified arm64 codebase", 64, 290, W - 128, Align::Center, theme::kMutedText);
        c.draw_text(FontRole::Mono, 18, "Open Source: volk, VMA, cgltf, FreeType, Opus, miniaudio, GLM, OpenXR SDK", 64, 368, W - 128, Align::Center, theme::kGold);
        c.draw_text(FontRole::Mono, 18, "Fonts: Bodoni Moda, Bebas Neue, Poppins, Space Mono, Silkscreen, Noto Sans (SIL OFL)", 64, 412, W - 128, Align::Center, theme::kMutedText);
        c.button("back_to_prev", { W / 2 - 160, H - 118, 320, 84 }, loc_.tr("BACK"), hov("back_to_prev"), true);
    }
}

void WarlokXrGame::rebuild_tablet_ui() {
    auto& c = tablet_canvas_;
    const int W = static_cast<int>(c.width());
    const int H = static_cast<int>(c.height());
    const bool lt = settings_.large_text;
    auto hov = [&](const std::string& id) { return hovered_btn_id_ == id; };

    if (screen_ == XrScreen::PackReveal) {
        draw_frame_header(c, last_pack_name_, loc_.tr("SEALED PACK — CARDS REVEAL ONE BY ONE"), lt);
        const int n = std::min<int>(last_pack_cards_.Num(), 3);
        const int cw = 310, gap = 28;
        const int sx = (W - (n * cw + (n - 1) * gap)) / 2;
        for (int i = 0; i < n; ++i) {
            Rect box{ sx + i * (cw + gap), 156, cw, 388 };
            if (i >= pack_reveal_shown_) {
                // Sealed face-down Warlok card back
                c.fill_rounded_rect(box, 16, Color::hex(0x6E1823, 255));
                c.stroke_rounded_rect(box, 16, 4, theme::kGold);
                c.draw_text(FontRole::Display, 42, "WARLOK", box.x + 12, box.y + 150, cw - 24, Align::Center, theme::kGoldBright);
                c.draw_text(FontRole::Mono, 18, "SEALED", box.x + 12, box.y + 220, cw - 24, Align::Center, theme::kGold);
                continue;
            }
            const auto& card = last_pack_cards_[i];
            c.fill_rounded_rect(box, 16, theme::kPanelElevated);
            c.stroke_rounded_rect(box, 16, 4, theme::kGoldBright);
            c.draw_text(FontRole::Title, 46, fstr_to_utf8(WarlokCore::CardLabel(card)), box.x + 12, box.y + 22, cw - 24, Align::Center, theme::kGoldBright);
            std::string nm = WarlokCore::IsNumber(card) ? fstr_to_utf8(WarlokCore::MonsterName(card)) : fstr_to_utf8(WarlokCore::RoyalCardName(card));
            c.draw_text(FontRole::Display, 26, nm, box.x + 16, box.y + 92, cw - 32, Align::Center, theme::kIvory);
            if (WarlokCore::IsNumber(card)) {
                char st[48];
                std::snprintf(st, sizeof(st), "ATK %d  /  DEF %d", WarlokCore::MonsterAtk(card), WarlokCore::MonsterDef(card));
                c.draw_text(FontRole::Title, 30, st, box.x + 16, box.y + 174, cw - 32, Align::Center, theme::kVfdAmber);
            }
            c.button("pack_inspect_" + std::to_string(i), { box.x + 24, box.y + 296, cw - 48, 68 }, loc_.tr("INSPECT"), hov("pack_inspect_" + std::to_string(i)));
        }

        if (pack_reveal_shown_ < n) {
            c.button("pack_reveal_all", { W / 2 - 200, H - 118, 400, 84 }, loc_.tr("REVEAL ALL"), hov("pack_reveal_all"), true);
        } else {
            c.button("pack_close", { W / 2 - 200, H - 118, 400, 84 }, loc_.tr("RETURN TO CASHIER"), hov("pack_close"), true);
        }
        return;
    }
}

void WarlokXrGame::rebuild_placer_ui() {
    // The placement step's words and plaques (AWarlokXRPlacer::Init, SetWords, UpdateRoomLabel; WarlokXRPlacer.cpp:21-28, 133-227):
    // the words on a plate of their own, 32 cm wide (1200 x 420, 44 px), and each plaque a label of its own, 11 cm wide
    // (440 x 172, 84 px), both wrapping at their draw width less 40 px. KEEP in GoldHi, the rest Ivory; the room plaque says
    // where the game is played after KEEP, IN ROOM in GoldHi. They are drawn and pressed in the world (case_hands.cpp).
    placer_canvas_.clear(Color::rgba(0, 0, 0, 0));   // the one plate it used to be, empty
    if (!sign_placer_words_.ready) {
        init_sign(sign_placer_words_, 32.0f, 44, 1200, 420, 0.94f);
        sign_placer_words_.wrap_px = 1200 - 40;
        for (auto& p : sign_plaque_) { init_sign(p, 11.0f, 84, 440, 172, 0.94f); p.wrap_px = 440 - 40; }
    }
    static const char* const kWords[4] = { "HOLD ONE HAND FLAT, PALM DOWN\nWHERE YOU WANT THE TABLE\nOR POKE KEEP",   // AskWords
                                           "MOVE YOUR HAND TO PLACE\nHOLD STILL TO LOCK",                              // MoveWords
                                           "HOLD STILL TO LOCK",                                                        // HoldWords
                                           "TABLE SET" };                                                               // DoneWords
    paint_sign(sign_placer_words_, loc_.tr(kWords[std::clamp(placer_.words, 0, 3)]), Color::hex(0xF0D890));
    const Color ivory = Color::hex(0xE7E7E4), gold_hi = Color::hex(0xF0D890);
    paint_sign(sign_plaque_[0], loc_.tr("RESET"), ivory);
    paint_sign(sign_plaque_[1], loc_.tr("CENTER"), ivory);
    paint_sign(sign_plaque_[2], settings_.passthrough ? loc_.tr("IN ROOM") : loc_.tr("IN HALL"), settings_.passthrough ? gold_hi : ivory);
    paint_sign(sign_plaque_[3], loc_.tr("KEEP"), gold_hi);
}

void WarlokXrGame::rebuild_menu_plaque_ui() {
    auto& c = menu_plaque_canvas_;
    c.clear(Color::rgba(0, 0, 0, 0));
    c.button("duel_pause", { 6, 6, static_cast<int>(c.width()) - 12, static_cast<int>(c.height()) - 12 },
             loc_.tr("MENU"), hovered_btn_id_ == "duel_pause");
}

void WarlokXrGame::rebuild_inspect_ui() {
    // The details beside an inspected card (UpdateInspect: DetailForPiece for a board piece, else the card's); a pinch on
    // them closes the view.
    const WarlokCore::FPiece* piece = inspect_piece_id_.empty() ? nullptr : WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(inspect_piece_id_));
    paint_detail(inspect_canvas_, piece ? detail_for_piece(*piece) : detail_for_card(inspect_card_, screen_ == XrScreen::Duel));
    inspect_canvas_.hit_region("inspect_close", { 0, 0, static_cast<int>(inspect_canvas_.width()), static_cast<int>(inspect_canvas_.height()) });
}

// The images the lid's pages and the card details draw, for the asset loader to decode at start-up (request_title_assets):
// the five decks' hero cards on the deck pick, the rivals' portraits on the floor map, a sealed pack's back, the suit
// icons. Keep it with the pages above: an image missing here is decoded inside its page's repaint, on the frame thread, and
// logged "WARLOK_LOAD late".
std::vector<std::string> WarlokXrGame::menu_page_images() const {
    std::vector<std::string> v;
    for (const auto d : WarlokRun::PlayerStarterDecks()) {
        const std::string rig = hero_rig_for_deck(d);
        v.push_back("textures/WarlokChess/Monsters/" + rig + "/T_Card_" + rig + ".png");
    }
    for (int i = 0; i < WarlokRun::NumNodes(); ++i) {
        v.push_back(std::string("ui_art/DS/") + lid::cast_for_node(fstr_to_utf8(FString(WarlokRun::GetNode(i).Id))).portrait + ".jpg");
    }
    v.push_back("textures/WarlokChess/Menu/Briefcase/T_Brief_CardBack.png");
    for (const char* n : { "ic_spade.png", "ic_heart.png", "ic_diamond.png", "ic_club.png", "radial.png", "fx_crt.png", "portrait_the_ronin.jpg" }) {
        v.push_back(std::string("ui_art/DS/") + n);
    }
    return v;
}

// What a lifted part of the case says over it (ABriefcaseMenu::PartLabel, BriefcaseMenu.cpp:344-372): the deck's name and its
// size, your leader, the next table and its rival on the map, a chip stack's chips and what you hold in all.
std::string WarlokXrGame::case_part_label(int part) const {
    const bool run = WarlokRun::IsRunActive(run_);
    switch (part) {
        case kPartDeck:
            if (run_.Phase == WarlokRun::EPhase::Draft) {
                return lid::upper(fstr_to_utf8(WarlokRun::StarterDeckName(run_.Starter))) + " · " +
                       std::to_string(run_.Deck.Num()) + " OF " + std::to_string(WarlokRun::DraftLength(run_)) + " CARDS";
            }
            return run ? lid::upper(fstr_to_utf8(WarlokRun::StarterDeckName(run_.Starter))) + " · " + std::to_string(run_.Deck.Num()) + " CARDS"
                       : std::string(WarlokRun::GMixedDecks > 0 ? "YOUR DECK · CARDS FROM ALL FIVE DECKS" : "YOUR DECK · PICK ONE ON THE LID");
        case kPartLeader:
            return "YOUR LEADER · " + lid::upper(fstr_to_utf8(WarlokArt::LeaderName(0)));
        case kPartMap: {
            if (!run) return "THE MAP · SIX TABLES TO THE HOUSE";
            const int node = std::clamp(run_.Node, 0, WarlokRun::NumNodes() - 1);
            const lid::Cast& cast = lid::cast_for_node(fstr_to_utf8(FString(WarlokRun::GetNode(node).Id)));
            return "NEXT TABLE > " + std::to_string(node + 1) + " OF " + std::to_string(WarlokRun::NumNodes()) + " · " +
                   lid::upper(lid::short_name(cast.name));
        }
        case kPartChips25: case kPartChips10: case kPartChips5: case kPartChips1: {
            static const int kValue[4] = { 25, 10, 5, 1 };
            int stacks[4]{};
            const int tokens = run ? run_.Tokens : WarlokRun::StartTokens();
            WarlokCore::ChipStacks(tokens, stacks);
            const int k = part - kPartChips25;
            return std::to_string(std::min(stacks[k], 16)) + " x " + std::to_string(kValue[k]) + " · " + fstr_to_utf8(WarlokCore::ChipsText(tokens));   // the chips the stack shows (kMaxStack)
        }
        default: return {};
    }
}

} // namespace warlok::game
