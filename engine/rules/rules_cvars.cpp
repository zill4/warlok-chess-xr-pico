#include "rules/rules_cvars.h"

#include "core/cvar.h"
#include "HAL/IConsoleManager.h"
#include "WarlokRails.h"
#include "WarlokRulesCore.h"
#include "WarlokRun.h"

#include <cstring>
#include <string>

namespace warlok::rules {

namespace {

struct PresetKnob {
    const char* name;
    const char* v2;
    const char* today;
};

// Exact mirror of Source/WarlokChess/WarlokDuelGameMode.cpp GPresetKnobs (lines 326-368).
constexpr PresetKnob kPresetKnobs[] = {
    { "warlok.Balance.HandSize",           "5",                  "7" },
    { "warlok.Balance.DrawPerTurn",        "2",                  "0" },
    { "warlok.Balance.HandMax",            "7",                  "9" },
    { "warlok.Balance.PlayerDrawAssist",   "0",                  "1" },
    { "warlok.PlayFaceDown",               "0",                  "2" },
    { "warlok.Balance.AllowFaceDown",      "0",                  "1" },
    { "warlok.Balance.BurstFromHand",      "4",                  "1" },
    { "warlok.Balance.BurstChips",         "0",                  "1" },
    { "warlok.Balance.RivalSkill",         "60 70 80 88 95 100", nullptr },
    { "warlok.Balance.RivalDeck",          "20 24 28 32 36 52",  "" },
    { "warlok.Balance.StartDeck",          "13",                 "52" },
    { "warlok.Balance.DraftByRank",        "1",                  "0" },
    { "warlok.Balance.DraftSuitCap",       "4",                  "4" },
    { "warlok.Balance.DraftOffer",         "4",                  "4" },
    { "warlok.Balance.WinPick",            "1",                  "0" },
    { "warlok.Balance.BurnAbove",          "12",                 "20" },
    { "warlok.AI.Bluff",                   "0",                  "15" },
    { "warlok.AI.TrapOnlyThreatened",      "1",                  "0" },
    { "warlok.AI.SummonFirst",             "1",                  "0" },
    { "warlok.AI.WalkDistance",            "1",                  "0" },
    { "warlok.AI.StepWeight",              "100",                "65" },
    { "warlok.AI.Danger",                  "30",                 "65" },
    { "warlok.AI.CaptainReach",            "150",                "0" },
    { "warlok.AI.MisjudgeForward",         "1",                  "0" },
    { "warlok.BattleBlows",                "1",                  "0" },
    { "warlok.HUD.Lean",                   "1",                  "0" },
    { "warlok.Balance.ElementFromMonster", "1",                  "0" },
    { "warlok.UI.CardFace",                "1",                  "0" },
    { "warlok.Balance.MixedDecks",         "1",                  "0" },
    { "warlok.Balance.DraftRandomSuits",   "1",                  "0" },
    { "warlok.Balance.RivalDraft",         "1",                  "0" },
    { "warlok.Balance.DiagonalSteps",      "1",                  "0" },
    { "warlok.Balance.SpellsFree",         "1",                  "0" },
    { "warlok.Balance.RoyalScale",         "50",                 "100" },
    { "warlok.Rails.V2",                   "1",                  "0" },
    { "warlok.BattleIntro",                "0.9",                "1.5" },
    { "warlok.Balance.ShopGoods",          "1",                  "0" },
    { "warlok.UI.Shop3D",                  "1",                  "0" },
    { "warlok.UI.ResultV2",                "1",                  "0" },
    { "warlok.UI.DeckGrid",                "1",                  "0" },
    { "warlok.Music.OneMatchTrack",        "1",                  "0" },
};

int32 g_battle_blows = 0;
int32 g_hud_lean = 0;
int32 g_ui_card_face = 0;
int32 g_ui_shop_3d = 0;
int32 g_ui_result_v2 = 0;
int32 g_ui_deck_grid = 0;
int32 g_music_one_match_track = 0;
float g_battle_intro = 1.5f;

} // namespace

void apply_preset(const char* name) {
    register_balance_cvars();
    if (!name) return;
    std::string low(name);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low != "v2" && low != "today") return;
    const bool is_v2 = (low == "v2");
    auto& reg = warlok::core::CVarRegistry::instance();
    const std::string default_skills = FString(WarlokRun::RivalDefaults::Skills).ToUtf8();
    for (const PresetKnob& k : kPresetKnobs) {
        if (auto* entry = reg.find(k.name)) {
            const char* val = is_v2 ? k.v2 : (k.today ? k.today : default_skills.c_str());
            entry->set_from_string(val);
        }
    }
}

void apply_run_v2_preset() {
    apply_preset("v2");
}

float battle_intro_sec() {
    return FMath::Clamp(g_battle_intro, 0.2f, 3.0f);
}

bool battle_blows_enabled() {
    return g_battle_blows != 0;
}

void register_balance_cvars() {
    static bool registered = false;
    if (registered) return;
    registered = true;

    namespace WC = WarlokCore;
    auto& reg = warlok::core::CVarRegistry::instance();

    auto clamp_all = []() {
        WC::GStartLP             = FMath::Clamp(WC::GStartLP, 1, 9999);
        WC::GTurnLimit           = FMath::Clamp(WC::GTurnLimit, 1, 999);
        WC::GTerrainBonus        = FMath::Clamp(WC::GTerrainBonus, 0, 50);
        WC::GFavorableSteps      = FMath::Clamp(WC::GFavorableSteps, 1, 6);
        WC::GDrawPerTurn         = FMath::Clamp(WC::GDrawPerTurn, 0, 5);
        WC::GHandSize            = FMath::Clamp(WC::GHandSize, 3, 10);
        WC::GHandMax             = FMath::Clamp(WC::GHandMax, 1, 20);
        WC::GPlayerDrawAssist    = FMath::Clamp(WC::GPlayerDrawAssist, 0, 1);
        WC::GBattleConquest      = FMath::Clamp(WC::GBattleConquest, 0, 1);
        WC::GFirstDraw           = FMath::Clamp(WC::GFirstDraw, 0, 1);
        WC::GFusionStats         = FMath::Clamp(WC::GFusionStats, 0, 1);
        WC::GAllowFaceDown       = FMath::Clamp(WC::GAllowFaceDown, 0, 1);
        WC::GBurstFromHand       = FMath::Clamp(WC::GBurstFromHand, 0, 8);
        WC::GBurstChips          = FMath::Clamp(WC::GBurstChips, 0, 1);
        WC::GElementFromMonster  = FMath::Clamp(WC::GElementFromMonster, 0, 1);
        WC::GDiagonalSteps       = FMath::Clamp(WC::GDiagonalSteps, 0, 1);
        WC::GSpellsFree          = FMath::Clamp(WC::GSpellsFree, 0, 1);
        WC::GRoyalScale          = FMath::Clamp(WC::GRoyalScale, 1, 400);
        WC::GRailsV2             = FMath::Clamp(WC::GRailsV2, 0, 1);
        WarlokRun::GBounty       = FMath::Clamp(WarlokRun::GBounty, 0, 99999);
        WarlokRun::GBountyStep   = FMath::Clamp(WarlokRun::GBountyStep, 0, 9999);
        WarlokRun::GPricePercent = FMath::Clamp(WarlokRun::GPricePercent, 0, 1000);
        WarlokRun::GStartDeck    = FMath::Clamp(WarlokRun::GStartDeck, 1, 52);
        WarlokRun::GDraftByRank  = FMath::Clamp(WarlokRun::GDraftByRank, 0, 1);
        WarlokRun::GDraftSuitCap = FMath::Clamp(WarlokRun::GDraftSuitCap, 1, 13);
        WarlokRun::GDraftOffer   = FMath::Clamp(WarlokRun::GDraftOffer, 1, 9);
        WarlokRun::GWinPick      = FMath::Clamp(WarlokRun::GWinPick, 0, 1);
        WarlokRun::GBurnAbove    = FMath::Clamp(WarlokRun::GBurnAbove, 0, 52);
        WarlokRun::GMixedDecks   = FMath::Clamp(WarlokRun::GMixedDecks, 0, 1);
        WarlokRun::GDraftRandomSuits = FMath::Clamp(WarlokRun::GDraftRandomSuits, 0, 1);
        WarlokRun::GRivalDraft   = FMath::Clamp(WarlokRun::GRivalDraft, 0, 1);
        WarlokRun::GShopGoods    = FMath::Clamp(WarlokRun::GShopGoods, 0, 1);
        WC::GAIKeepFree          = FMath::Clamp(WC::GAIKeepFree, 0, 4);
        WC::GAIBluffPercent      = FMath::Clamp(WC::GAIBluffPercent, 0, 100);
        WC::GAITrapOnlyThreatened = FMath::Clamp(WC::GAITrapOnlyThreatened, 0, 1);
        WC::GAISummonFirst       = FMath::Clamp(WC::GAISummonFirst, 0, 1);
        WC::GAIWalkDistance      = FMath::Clamp(WC::GAIWalkDistance, 0, 1);
        WC::GAIStepWeight        = FMath::Clamp(WC::GAIStepWeight, 0, 500);
        WC::GAIDanger            = FMath::Clamp(WC::GAIDanger, 0, 500);
        WC::GAICaptainReach      = FMath::Clamp(WC::GAICaptainReach, 0, 500);
        WC::GAIMisjudgeForward   = FMath::Clamp(WC::GAIMisjudgeForward, 0, 1);
    };

    reg.register_int("warlok.Balance.StartChips",         WC::GStartLP,                "Starting chips per player", &WC::GStartLP, clamp_all);
    reg.register_int("warlok.Balance.TurnLimit",          WC::GTurnLimit,              "Turns each before chip decision", &WC::GTurnLimit, clamp_all);
    reg.register_int("warlok.Balance.TerrainBonus",       WC::GTerrainBonus,           "Home/opposed terrain ATK/DEF bonus", &WC::GTerrainBonus, clamp_all);
    reg.register_int("warlok.Balance.HomeSteps",          WC::GFavorableSteps,         "Steps on home terrain", &WC::GFavorableSteps, clamp_all);
    reg.register_int("warlok.Balance.DrawPerTurn",        WC::GDrawPerTurn,            "Cards drawn per turn (0 = refill to HandSize)", &WC::GDrawPerTurn, clamp_all);
    reg.register_int("warlok.Balance.HandSize",           WC::GHandSize,               "Opening/refill hand size", &WC::GHandSize, clamp_all);
    reg.register_int("warlok.Balance.HandMax",            WC::GHandMax,                "Hand cap", &WC::GHandMax, clamp_all);
    reg.register_int("warlok.Balance.PlayerDrawAssist",   WC::GPlayerDrawAssist,       "Balatro synergy draw for player 0", &WC::GPlayerDrawAssist, clamp_all);
    reg.register_int("warlok.Balance.BattleConquest",     WC::GBattleConquest,         "Winning battle conquers tile + trophy", &WC::GBattleConquest, clamp_all);
    reg.register_int("warlok.Balance.FirstDraw",          WC::GFirstDraw,              "Extra opening card for first player", &WC::GFirstDraw, clamp_all);
    reg.register_int("warlok.Balance.FusionStats",        WC::GFusionStats,            "1 = floor + mult*avg fusion stats", &WC::GFusionStats, clamp_all);
    reg.register_int("warlok.Balance.AllowFaceDown",      WC::GAllowFaceDown,          "0 = face-up only (K still sets)", &WC::GAllowFaceDown, clamp_all);
    reg.register_int("warlok.Balance.BurstFromHand",      WC::GBurstFromHand,          "Minimum poker hand tier for fusion burst", &WC::GBurstFromHand, clamp_all);
    reg.register_int("warlok.Balance.BurstChips",         WC::GBurstChips,             "0 = no burst chip bonus", &WC::GBurstChips, clamp_all);
    reg.register_int("warlok.Balance.ElementFromMonster", WC::GElementFromMonster,     "1 = monster element from monster table", &WC::GElementFromMonster, clamp_all);
    reg.register_int("warlok.Balance.DiagonalSteps",      WC::GDiagonalSteps,          "1 = 8-way unit movement & attacks", &WC::GDiagonalSteps, clamp_all);
    reg.register_int("warlok.Balance.SpellsFree",         WC::GSpellsFree,             "1 = spells/traps free, 1 monster per turn", &WC::GSpellsFree, clamp_all);
    reg.register_int("warlok.Balance.RoyalScale",         WC::GRoyalScale,             "Royal effect percent scale", &WC::GRoyalScale, clamp_all);
    reg.register_int("warlok.Rails.V2",                   WC::GRailsV2,                "1 = Run v2 scripted first-table tutorial", &WC::GRailsV2, clamp_all);
    reg.register_int("warlok.Balance.Bounty",             WarlokRun::GBounty,          "First table bounty chips", &WarlokRun::GBounty, clamp_all);
    reg.register_int("warlok.Balance.BountyStep",         WarlokRun::GBountyStep,      "Bounty increase per table", &WarlokRun::GBountyStep, clamp_all);
    reg.register_int("warlok.Balance.Prices",             WarlokRun::GPricePercent,    "Cashier prices percent", &WarlokRun::GPricePercent, clamp_all);
    reg.register_int("warlok.Balance.StartDeck",          WarlokRun::GStartDeck,       "Opening draft size (52 = full starter)", &WarlokRun::GStartDeck, clamp_all);
    reg.register_int("warlok.Balance.DraftByRank",        WarlokRun::GDraftByRank,     "1 = 13-round A..K draft", &WarlokRun::GDraftByRank, clamp_all);
    reg.register_int("warlok.Balance.DraftSuitCap",       WarlokRun::GDraftSuitCap,    "Max cards per suit in draft", &WarlokRun::GDraftSuitCap, clamp_all);
    reg.register_int("warlok.Balance.DraftOffer",         WarlokRun::GDraftOffer,      "Cards offered per draft/reward round", &WarlokRun::GDraftOffer, clamp_all);
    reg.register_int("warlok.Balance.WinPick",            WarlokRun::GWinPick,         "1 = free pick after each win", &WarlokRun::GWinPick, clamp_all);
    reg.register_int("warlok.Balance.BurnAbove",          WarlokRun::GBurnAbove,       "Minimum deck size to allow burn", &WarlokRun::GBurnAbove, clamp_all);
    reg.register_int("warlok.Balance.MixedDecks",         WarlokRun::GMixedDecks,      "1 = skip deck pick, mix all decks", &WarlokRun::GMixedDecks, clamp_all);
    reg.register_int("warlok.Balance.DraftRandomSuits",   WarlokRun::GDraftRandomSuits,"1 = randomize suits in draft by rank", &WarlokRun::GDraftRandomSuits, clamp_all);
    reg.register_int("warlok.Balance.RivalDraft",         WarlokRun::GRivalDraft,      "1 = rivals draft by player rules", &WarlokRun::GRivalDraft, clamp_all);
    reg.register_int("warlok.Balance.ShopGoods",          WarlokRun::GShopGoods,       "1 = cashier sells 6 cage goods + 2nd talisman", &WarlokRun::GShopGoods, clamp_all);

    reg.register_int("warlok.AI.KeepFree",                WC::GAIKeepFree,             "Free squares AI keeps around leader", &WC::GAIKeepFree, clamp_all);
    reg.register_int("warlok.AI.Bluff",                   WC::GAIBluffPercent,         "AI bluff percent", &WC::GAIBluffPercent, clamp_all);
    reg.register_int("warlok.AI.TrapOnlyThreatened",      WC::GAITrapOnlyThreatened,   "1 = AI only sets trap when threatened", &WC::GAITrapOnlyThreatened, clamp_all);
    reg.register_int("warlok.AI.SummonFirst",             WC::GAISummonFirst,          "1 = AI summons before traps", &WC::GAISummonFirst, clamp_all);
    reg.register_int("warlok.AI.WalkDistance",            WC::GAIWalkDistance,         "1 = AI uses walking distance around walls", &WC::GAIWalkDistance, clamp_all);
    reg.register_int("warlok.AI.StepWeight",              WC::GAIStepWeight,           "AI forward step weight", &WC::GAIStepWeight, clamp_all);
    reg.register_int("warlok.AI.Danger",                  WC::GAIDanger,               "AI danger penalty", &WC::GAIDanger, clamp_all);
    reg.register_int("warlok.AI.CaptainReach",            WC::GAICaptainReach,         "AI leader-reach bonus", &WC::GAICaptainReach, clamp_all);
    reg.register_int("warlok.AI.MisjudgeForward",         WC::GAIMisjudgeForward,      "1 = AI misjudged move never steps back", &WC::GAIMisjudgeForward, clamp_all);
    reg.register_int("warlok.PlayFaceDown",               WC::GPlayFaceDown,           "Default card placement face-down mode", &WC::GPlayFaceDown);

    reg.register_int("warlok.BattleBlows",                g_battle_blows,              "1 = Run v2 1-3 blow battles", &g_battle_blows);
    reg.register_int("warlok.HUD.Lean",                   g_hud_lean,                  "1 = lean HUD", &g_hud_lean);
    reg.register_int("warlok.UI.CardFace",                g_ui_card_face,              "1 = Run v2 card face", &g_ui_card_face);
    reg.register_int("warlok.UI.Shop3D",                  g_ui_shop_3d,                "1 = open briefcase shop", &g_ui_shop_3d);
    reg.register_int("warlok.UI.ResultV2",                g_ui_result_v2,              "1 = Run v2 payout slip", &g_ui_result_v2);
    reg.register_int("warlok.UI.DeckGrid",                g_ui_deck_grid,              "1 = whole-deck 4x13 grid", &g_ui_deck_grid);
    reg.register_int("warlok.Music.OneMatchTrack",        g_music_one_match_track,     "1 = single calm match track", &g_music_one_match_track);
    reg.register_float("warlok.BattleIntro",              g_battle_intro,              "Battle intro duration in seconds", &g_battle_intro);

    // String-backed vector knobs synced on change
    static std::string floors_utf8 = WC::GFusionFloors.ToUtf8();
    static std::string mults_utf8  = WC::GFusionMults.ToUtf8();
    static std::string skills_utf8 = WarlokRun::GRivalSkills.ToUtf8();
    static std::string rdecks_utf8 = WarlokRun::GRivalDeckSizes.ToUtf8();
    reg.register_string("warlok.Balance.FusionFloor", floors_utf8, "9 fusion floor ints", &floors_utf8,
                        []() { WC::GFusionFloors = FString::FromUtf8(floors_utf8); });
    reg.register_string("warlok.Balance.FusionMult", mults_utf8, "9 fusion mult floats", &mults_utf8,
                        []() { WC::GFusionMults = FString::FromUtf8(mults_utf8); });
    reg.register_string("warlok.Balance.RivalSkill", skills_utf8, "6 rival AI skill levels", &skills_utf8,
                        []() { WarlokRun::GRivalSkills = FString::FromUtf8(skills_utf8); });
    reg.register_string("warlok.Balance.RivalDeck", rdecks_utf8, "6 rival deck size caps", &rdecks_utf8,
                        []() { WarlokRun::GRivalDeckSizes = FString::FromUtf8(rdecks_utf8); });

    IConsoleManager::Get().RegisterConsoleCommand(TEXT("warlok.Preset"), [](const TArray<FString>& args) {
        if (args.Num() > 0) apply_preset(args[0].ToUtf8().c_str());
    });
}

} // namespace warlok::rules
