// The duel's first-time tips (Source/WarlokChess/WarlokTips.cpp; AWarlokPlayerController::TickTips, WarlokPlayerController.cpp
// :2397-2530). Off the rails, one new thing a turn on your turn: TO WIN on the first, then BATTLE, FUSION, SPELLS, TRAPS,
// FACE-DOWN CARDS and TERRAIN each when its thing first comes up (WarlokTips::NextTip), and SPELLS or TRAPS the first time
// you pick such a card up. YOUR HAND, ONE CARD A TURN and MOVE AND ATTACK are the coach's three steps, so they show only
// with the coach off (warlok.Coach 0; CoachTeaches). In XR a tip takes the coach's words plate for its reading time
// (WarlokXRDuelControls.cpp:965-977, render_words_plate) and counts as seen when it goes: its thing done after 2.5 s
// (SPELLS and TRAPS: 8 s), 8 s for the goal, 10 s for the rest, or the turn going to the rival. Seen tips are kept with
// the case's three (settings_.tips_seen, a bit each in Unreal's ETip order); TIPS on again clears them.

#include "game/warlok_xr_game.h"

#include "core/log.h"
#include "WarlokPlays.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace warlok::game {

namespace {

// Unreal's ETip order (WarlokTips.h:15): Run, Chips, Cashier, Goal, Hand, OneCard, Move, Battle, Fusion, Spells, Traps,
// FaceDown, Terrain.
enum Tip : int { kRun = 0, kChips, kCashier, kGoal, kHand, kOneCard, kMove, kBattle, kFusion, kSpells, kTraps, kFaceDown, kTerrain, kTipCount };
const char* const kTipName[kTipCount] = { "run", "chips", "cashier", "goal", "hand", "onecard", "move", "battle", "fusion", "spells", "traps",
                                          "facedown", "terrain" };

// WarlokTips::Get for XR, with the live balance numbers.
std::pair<std::string, std::string> tip_words(int t) {
    namespace WC = WarlokCore;
    switch (t) {
        case kGoal:
            return { "TO WIN", "RUN THE RIVAL OUT OF CHIPS, OR HOLD EVERY SQUARE AROUND THEIR LEADER. AFTER " + std::to_string(WC::GTurnLimit) +
                               " TURNS, MORE CHIPS WINS. YOUR LEADER NEVER ATTACKS: KEEP IT SAFE." };
        case kHand:
            return { "YOUR HAND", "2 TO 10 ARE MONSTERS: SUMMON ONE NEXT TO YOUR LEADER. ALONE IT'S ONLY A HIGH CARD, AND THE WEAKEST PAIR BEATS ANY OF THEM." };
        case kOneCard:
            if (WC::GSpellsFree) {
                return { "ONE MONSTER A TURN", "A SUMMON OR A FUSION: ONE A TURN. SPELLS AND TRAPS ARE FREE: PLAY AS MANY AS YOU LIKE. THEN MOVE YOUR MONSTERS, AND TURN THE HOURGLASS OVER TO END THE TURN." };
            }
            return { "ONE CARD A TURN", "A SUMMON, A FUSION, A SPELL OR A TRAP: ONE A TURN. THEN MOVE YOUR MONSTERS, AND TURN THE HOURGLASS OVER TO END THE TURN." };
        case kMove:
            return { "MOVE AND ATTACK", WC::GDiagonalSteps
                     ? "EACH MONSTER STEPS ONE SQUARE A TURN, DIAGONALS TOO, EVEN ONE YOU JUST PLAYED. STEP ONTO A RIVAL TO ATTACK IT: BOTH CARDS TURN FACE-UP."
                     : "EACH MONSTER STEPS ONE SQUARE A TURN, EVEN ONE YOU JUST PLAYED. STEP ONTO A RIVAL TO ATTACK IT: BOTH CARDS TURN FACE-UP." };
        case kBattle:
            return { "BATTLE", "THE LOWER ATK FALLS; ITS OWNER LOSES THE DIFFERENCE IN CHIPS. AGAINST DEF, FALLING SHORT COSTS THE ATTACKER THE DIFFERENCE. A HIT ON A LEADER COSTS ITS OWNER THE ATTACKER'S ATK." };
        case kFusion:
            return { "FUSION", "CARDS THAT MAKE A POKER HAND, LIKE A PAIR, FUSE INTO ONE MONSTER. EVERY CARD YOU PICK MUST BE PART OF THE HAND: GOLD MARKS SHOW WHICH CARDS FUSE." };
        case kSpells:
            return { "SPELLS", std::string("J SURGES A MONSTER & SHIFTS A TERRAIN CROSS. Q RESHAPES A 3X3 CENTER ZONE. A STRIKES HARD OR SHATTERS FOES. ") +
                               (WC::GSpellsFree ? (WC::GAllowFaceDown ? "CAST NOW OR SET FACE-DOWN, AS MANY A TURN AS YOU LIKE." : "CAST AS MANY A TURN AS YOU LIKE.")
                                                : (WC::GAllowFaceDown ? "CAST NOW OR SET FACE-DOWN." : "CAST THEM FROM YOUR HAND.")) };
        case kTraps:
            return { "TRAPS", "KINGS ARE TRAPS: SET ONE FACE-DOWN NEXT TO YOUR LEADER. A SPADE OR DIAMOND KING CATCHES A RIVAL THAT STEPS ON IT; A HEART OR CLUB KING STOPS AN ATTACK BESIDE IT." };
        case kFaceDown:
            if (!WC::GAllowFaceDown) {
                return { "FACE-DOWN CARDS", "ONLY KINGS ARE SET FACE-DOWN: A HIDDEN CARD BESIDE A LEADER IS A TRAP. EVERY OTHER CARD PLAYS FACE-UP." };
            }
            return { "FACE-DOWN CARDS", "A CARD SET FACE-DOWN HIDES WHAT IT IS UNTIL IT MOVES, BATTLES OR FLIPS. THE RIVAL SETS THEM TOO: A HIDDEN CARD CAN BE STRONGER THAN IT LOOKS." };
        case kTerrain:
            return { "TERRAIN", "HOME TERRAIN GIVES +" + std::to_string(WC::GTerrainBonus) + " ATK/DEF AND " + std::to_string(WC::GFavorableSteps) +
                                "-STEP SPEED; RIVAL TERRAIN IS -" + std::to_string(WC::GTerrainBonus) +
                                ". WINNING A BATTLE CONQUERS THAT SQUARE FOR YOUR ELEMENT (+2 ATK/DEF)!" };
        default:
            return {};
    }
}

} // namespace

void WarlokXrGame::tick_duel_tips(float dt) {
    auto seen = [this](int t) { return (settings_.tips_seen & (1 << t)) != 0; };
    auto want = [&](int t) { return settings_.tips_enabled && !seen(t); };
    auto hide = [this](const char* why) {
        if (duel_tip_ < 0) return;
        settings_.tips_seen |= 1 << duel_tip_;   // MarkSeen
        save_store_.save_settings(settings_);
        WARLOK_LOG_INFO("WARLOK_TIP done %s after %.1fs (%s)", kTipName[duel_tip_], duel_tip_t_, why);
        duel_tip_ = -1;
        duel_tip_text_.clear();
        duel_tip_gap_ = 0.8f;
    };
    const bool in_duel = screen_ == XrScreen::Duel && !duel_.IsOver();
    if (!in_duel) {
        // Off a duel (or at its end): a tip up ends with it; the next duel's turns start their lessons over, and every duel
        // opens with YOUR TURN first, the tips waiting 2 s (TipGap, bDuelOpening).
        if (duel_tip_ >= 0) hide("the duel ended");
        duel_tip_turn_ = -1;
        duel_saw_battle_ = false;
        duel_tip_gap_ = 2.0f;
        return;
    }
    if (pause_open_) return;   // the pause holds the tip as it is
    if (battle_.active) duel_saw_battle_ = true;
    const auto& S = duel_;
    const bool mine = S.Current == 0 && !battle_.active;
    const auto& me = S.Players[0];
    // The card picked up now (PickedUpTip): a king is a trap, a J, Q or A a spell.
    int picked = -1;
    if (dragging_card_idx_ >= 0 && dragging_card_idx_ < me.Hand.Num()) {
        const auto& c = me.Hand[dragging_card_idx_];
        if (WarlokCore::IsTrapCard(c)) picked = kTraps;
        else if (WarlokCore::IsRoyal(c)) picked = kSpells;
    }
    if (duel_tip_ >= 0) {
        duel_tip_t_ += dt;
        bool acted = false;
        for (const auto& p : S.Pieces) acted |= p.Owner == 0 && p.Kind != WarlokCore::EPieceKind::Leader && p.bActed;
        const bool card_tip = duel_tip_ == kSpells || duel_tip_ == kTraps;
        const float min_up = card_tip ? 8.0f : 2.5f;   // warlok.TipPickedUpSeconds 8
        const bool spell_down = WarlokCore::GSpellsFree ? me.SpellsPlayed > 0 : me.bCardPlayed;
        const bool staged = !drawer_card_ids_.empty();
        const bool done = duel_tip_t_ > min_up &&
                          ((duel_tip_ == kHand && (staged || me.bCardPlayed)) || (duel_tip_ == kFusion && (drawer_card_ids_.size() >= 2 || fusion_stack_ready_ || me.bCardPlayed)) ||
                           (duel_tip_ == kSpells && ((!duel_tip_pulled_ && picked == kSpells) || spell_down)) ||
                           (duel_tip_ == kTraps && ((!duel_tip_pulled_ && picked == kTraps) || spell_down)) || (duel_tip_ == kMove && acted));
        const float longest = duel_tip_ == kGoal ? 8.0f : 10.0f;   // XR: the label has no button
        if (done) hide("its thing done");
        else if (duel_tip_t_ > longest) hide("read");
        else if (S.Current != 0) hide("the rival's turn");
        return;
    }
    duel_tip_gap_ = std::max(0.0f, duel_tip_gap_ - dt);
    if (!mine || duel_tip_gap_ > 0.0f || !helper_text_on() || rails_on()) return;
    // What the duel knows on your turn (FPace).
    bool pair = false, royal = false, king = false;
    std::map<int, int> ranks;
    for (const auto& c : me.Hand) {
        if (WarlokCore::IsTrapCard(c)) king = true;
        else if (WarlokCore::IsRoyal(c)) royal = true;
        else if (++ranks[c.Rank] >= 2) pair = true;
    }
    bool unit_ready = false, face_down = false, home = false;
    for (const auto& p : S.Pieces) {
        face_down |= p.bFaceDown;
        if (p.Owner != 0 || p.Kind != WarlokCore::EPieceKind::Monster) continue;
        unit_ready |= !p.bSick && !p.bActed && p.Bound == 0;
        home |= !p.bFaceDown && WarlokCore::TerrainMod(p, S.Terrain[p.Y][p.X]) > 0;
    }
    const bool coach_teaches = true;   // CoachTeaches(): the coach's steps stand in for YOUR HAND, ONE CARD A TURN, MOVE AND ATTACK
    const bool turn_taught = duel_tip_turn_ == S.Turn || (coach_on() && settings_.coach_turns == WarlokCore::CoachDefenseTurn);
    const bool spell_playable = !me.bCardPlayed || WarlokCore::GSpellsFree != 0;
    // NextTip (WarlokTips.cpp:242-276).
    int next = -1;
    bool lesson = false;
    if (want(kGoal)) { next = kGoal; lesson = true; }
    else if ((picked == kSpells || picked == kTraps) && spell_playable && want(picked)) { next = picked; lesson = true; }
    else if (!coach_teaches && !me.bCardPlayed && want(kHand)) { next = kHand; }
    else {
        if (!turn_taught) {
            const std::pair<int, bool> lessons[] = { { kBattle, duel_saw_battle_ }, { kFusion, pair && !me.bCardPlayed }, { kSpells, royal && spell_playable },
                                                     { kTraps, king && spell_playable }, { kFaceDown, face_down }, { kTerrain, home } };
            for (const auto& l : lessons) {
                if (l.second && want(l.first)) { next = l.first; lesson = true; break; }
            }
        }
        if (next < 0 && !coach_teaches) {
            if (me.bCardPlayed && want(kOneCard)) next = kOneCard;
            else if (unit_ready && want(kMove)) next = kMove;
        }
    }
    if (next < 0) return;
    duel_tip_ = next;
    duel_tip_t_ = 0.0f;
    duel_tip_pulled_ = next == picked;
    if (lesson) duel_tip_turn_ = S.Turn;
    const auto words = tip_words(next);
    duel_tip_text_ = "TIP \xC2\xB7 " + words.first + "\n" + words.second;   // ShowTip: "TIP · <TITLE>" over its words
    ++duel_tips_shown_;
    WARLOK_LOG_INFO("WARLOK_TIP show %s (turn %d%s)", kTipName[next], WarlokCore::TurnShown(S),
                    duel_tip_pulled_ ? ", its card picked up" : (lesson ? ", the turn's lesson" : ""));
}

} // namespace warlok::game
