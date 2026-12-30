#pragma once

#include "CoreMinimal.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"

/**
 * The first match on rails (playtest 26, 2026-11-20). Justin: "the tutorial should be so guided that the player literally cannot
 * move forward without following it, the first match must be on RAILS like this is how you play the game teaching each mechanic
 * visually", and "It's like the guide is telling you to play cards but let's you play other cards, and the guide isn't helping you
 * win".
 *
 * Five scripted turns, holding your hand step by step so the first match teaches every core mechanic visually:
 *  - turn 1: play a monster FACE-UP onto its home terrain (+3), then MOVE YOUR CAPTAIN forward to extend your summon zone, end;
 *  - turn 2: play a monster FACE-DOWN onto your forward summon zone, move your empowered monster (3 steps on home terrain!), end;
 *  - turn 3: no hand? BURN weak cards behind your strongest card (1st card lands, rest burn -> draw 4 fresh cards next turn), move, end;
 *  - turn 4: FUSE the new pair you just drew by burning weak cards into a stronger monster, battle/move, end;
 *  - turn 5: cast a JACK spell to power up your strongest monster, ATTACK a weaker monster, end.
 * The duel's two decks are stacked so each lesson has its exact cards (RailDeal), and the rival plays a scripted weak game while the
 * rails run (RailRivalAction): a low card, then it walks toward your monsters without attacking. After turn 5 the rails end and
 * the duel goes on as any other, the coach still on.
 *
 * Pure rules, on FState, for both screens: the duel game mode refuses any of your actions the step doesn't allow
 * (ExecuteCoreAction), and the 2D HUD and XR read the step to glow its cards and squares and lock the rest. Player 0 is you.
 */
namespace WarlokCore
{
	enum class ERailLesson : uint8 { None, Summon, MoveCaptain, SummonFaceDown, Burn, Fusion, Spell, Move, Battle, EndTurn, Done };

	/** Your turns on rails. */
	constexpr int32 RailTurns = 5;

	struct WARLOKCHESS_API FRailStep
	{
		ERailLesson Lesson = ERailLesson::None;
		TArray<int32> Cards;                // the hand cards it plays, in the order to pick them (a fusion's order)
		FIntPoint From = FIntPoint(-1, -1); // MoveCaptain / Move / Battle: the piece that goes
		FIntPoint To = FIntPoint(-1, -1);   // where the card(s) or the piece go; Spell: the monster powered up
		FString TargetId;                   // Spell: that monster's piece id
		int32 Turn = 0;                     // your turn on rails, 0 to RailTurns - 1
		// Run v2's script (GRailsV2) works its numbers out once, as the step is made, by playing the step on a copy of the duel, so
		// the words under it are what the board will show: Summon / Fusion: N1 the ATK it lands at, N2 its ATK off terrain, N3 the
		// square's bonus; Spell: N1 the monster's ATK before, N2 after; Battle: N1 your ATK, N2 theirs, N3 the chips she loses.
		int32 N1 = 0, N2 = 0, N3 = 0;
		FString Name;                       // the monster the step is about (the fusion it makes, the one powered up, the mover)
		bool bLeaderHit = false;            // Battle: the square is her leader's
		bool IsLesson() const { return Lesson != ERailLesson::None && Lesson != ERailLesson::Done; }
		bool IsCardLesson() const { return Lesson == ERailLesson::Summon || Lesson == ERailLesson::SummonFaceDown || Lesson == ERailLesson::Fusion || Lesson == ERailLesson::Burn || Lesson == ERailLesson::Spell; }
		bool IsMoveLesson() const { return Lesson == ERailLesson::MoveCaptain || Lesson == ERailLesson::Move || Lesson == ERailLesson::Battle; }
	};

	/** The step the rails are on: None off your turn or when the duel is over, Done after your fourth turn. */
	WARLOKCHESS_API FRailStep RailStep(const FState& S);

	/** Whether the rails let you take this action now; Why says what the step wants instead. Every action passes after the rails. */
	WARLOKCHESS_API bool RailAllows(const FState& S, const FAction& A, FString& Why);

	/** Stacks both decks for the lessons (call once, right after the deal): your hand 9 6 6 2 4, then 10, J, 3, ...; the rival's
	 *  hand low and unpaired. Cards keep their ids and suits; only the order changes, and a rank a deck lacks is skipped. */
	WARLOKCHESS_API void RailDeal(FState& S);

	/** The rival's scripted action while the rails run (true), else false (the AI plays). */
	WARLOKCHESS_API bool RailRivalAction(const FState& S, FAction& Out);

	/** The step as the coach shows it (the gold pointer in 2D, the gold teacher hand in XR): a card step carries its next card to be
	 *  picked to the glowing square (Picked: the hand indices already staged, in order), a move step its monster, the turn's end the
	 *  hourglass or END TURN. Only the step's square is lit. */
	WARLOKCHESS_API FCoachDemo RailDemo(const FState& S, const FRailStep& St, const TArray<int32>& Picked);
	/** The coach's step kind for a lesson (PlayCard for every card lesson, MoveUnits for a move or a battle). */
	WARLOKCHESS_API ECoachStep RailCoachStep(ERailLesson L);
	/** Keeps only the step's own square among a staged preview's plays, so only the glowing square lights and takes the cards. */
	WARLOKCHESS_API void RailFilterPlays(const FState& S, FPlaysResult& R);
	/** Whether the step lets you pick this hand card next, with the cards already staged (in order); Why says what to do instead. */
	WARLOKCHESS_API bool RailCardPick(const FState& S, int32 HandIndex, const TArray<int32>& Picked, FString& Why);
	/** Live, single-action tutorial prompt that updates after each click/pinch so a new player never sees a wall of text. */
	struct WARLOKCHESS_API FRailPrompt
	{
		FString Title;      // e.g. "TUTORIAL 1/5  ·  PLAY A MONSTER FACE-UP"
		FString Action;     // e.g. "STEP 1/2: CLICK THE GLOWING 9♠"
		FString Why;        // e.g. "MOUNTAIN GIVES +5 ATK/DEF & 3-STEP SPEED"
		int32 SubStep = 1;
		int32 SubTotal = 1;
	};

	/** The panel's title: "TUTORIAL 1/5  ·  PLAY A MONSTER FACE-UP". */
	WARLOKCHESS_API FString RailPanelTitle(const FRailStep& St);
	/** Live sub-step prompt for both 2D and XR based on what the player has picked/flipped/selected/opened so far. */
	WARLOKCHESS_API FRailPrompt RailLivePrompt(const FState& S, const FRailStep& St, const TArray<int32>& Picked,
		bool bPendingFaceDown, bool bPieceSelected, bool bXR, bool bDrawerOpen = true, const TCHAR* RivalName = TEXT("HANA"));

	/** Playtest 12 (Justin, 2026-11-27, on the pointer lessons of Playtest 10: "the tutorial is super buggy lacking logic and rules").
	 *  The rails for run v2's rules, which docs/RUN_V2_PLAN.md left as "Not yet: the tutorial's v2 lessons": a face-up-only duel
	 *  skipped the rails, and the first table showed the AI's own move with words under it instead. That had a Queen take your
	 *  monster's home square away, a Jack of Ember go on a Tide monster (+3, then -5 on the Volcano it made), and a lone monster
	 *  walk into a Rupture. GRailsV2 (warlok.Rails.V2): 0 (today) = as it was; 1 (warlok.Preset v2) = run v2's first table is on
	 *  rails with this script, locked as the first rails are, one rule a step, each number worked out by playing the step:
	 *   - turn 1: play your 10 onto its home terrain ("YOUR 10 FIGHTS AT 15 ATK HERE: 10, +5 ON ITS HOME TERRAIN"), end the turn;
	 *   - turn 2: fuse the Straight the stacked deal gives you (2 3 4 5 6), then attack what you beat or step toward her leader;
	 *   - turns 3 to 5: a monster, the Jack where it raises a monster and lowers none, then hit her leader, attack or step up.
	 *  The stacked deal (RailDeal) goes by rank: a v2 deck holds one card of each rank on any suit. Her hand is stacked low and she
	 *  plays the rails' scripted game: a weak monster that walks up and never attacks. RailsV2(): the knob, in a face-up-only duel. */
	WARLOKCHESS_API extern int32 GRailsV2;
	WARLOKCHESS_API bool RailsV2();

	/** The step's title where the step itself is known: as RailTitle, and run v2's hit on her leader is "HIT HER LEADER". */
	WARLOKCHESS_API const TCHAR* RailStepTitle(const FRailStep& St);
	/** "PLAY A MONSTER", "FUSE A PAIR" ... the step's title, both screens. */
	WARLOKCHESS_API const TCHAR* RailTitle(ERailLesson L);
	/** The step's how-to in each screen's words ("CLICK THE GLOWING CARD, THEN THE GLOWING SQUARE" / "PINCH THE GLOWING CARD ..."). */
	WARLOKCHESS_API const TCHAR* RailHowTo(ERailLesson L, bool bXR);
	/** Why it's worth doing, one short line. */
	WARLOKCHESS_API const TCHAR* RailWhy(ERailLesson L);

	/** How a played card starts before the player turns it (Justin, playtest 1 on the Mac, 2026-11-24: "By default we want to play
	 *  cards face down ... defaulting to face down and then you can press a button to flip it up or change it to set (defense
	 *  position)"). GPlayFaceDown (warlok.PlayFaceDown): 0 = face-up, as before; 1 = a single monster starts face-down in attack and a
	 *  fusion face-up, since its Fusion Burst only fires face-up; 2 (the default since 2026-11-25, as the web duel: "make Unreal start
	 *  fusions face-down too") = fusions face-down too, and flipping one face-up before it lands keeps its burst. A trap is always face-down
	 *  and a J / Q / A face-up (a cast). On rails (bRails) the burn and fusion lessons start face-up, the lessons' own play, so the
	 *  face-up summon lesson's flip is its second step. Both screens: the 2D stack and XR's held card. */
	WARLOKCHESS_API extern int32 GPlayFaceDown;
	WARLOKCHESS_API bool PlayStartsFaceDown(const FState& S, bool bRails, bool bTrap, bool bSpell, bool bFusion);
}
