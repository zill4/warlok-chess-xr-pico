#pragma once

#include "CoreMinimal.h"
#include "WarlokRulesCore.h"

/**
 * Card plays: what playing the staged card(s) on each square would do, by the rules themselves.
 *
 * Written for the XR hand (Oct 24 2026: each square for the held cards, previewed while you hold them) and shared with the
 * flat 2D game on 2026-10-28, so both play cards by the same rules. Justin: "my goal for the 2d version is to keep as much
 * of the xr version as possible so we don't have to redo work, the main difference being the screen and ui/ux".
 *
 * For each square it tries the actions a drop there can mean, on a copy of the state:
 *  - a King sets a trap; a J/Q/A face-down sets a spell (playtest 4);
 *  - a summon, which on your own monster is a fusion into it;
 *  - a face-up J on a monster powers it up;
 *  - two or more cards fuse there.
 * The first clean play wins; a failed fusion (no hand: the first card is played, playtest 26) only when nothing clean fits. A
 * face-up Q / A (or a J with no monster of yours) casts without a square: AnyPlay. Player 0 is the human.
 */
namespace WarlokCore
{
	struct WARLOKCHESS_API FPlay
	{
		FAction Action;
		FString Label;
		bool bFusion = false;
		bool bFailed = false; // the fusion makes no hand; its first card is played (playtest 26; DotR's last before)
		bool bAnywhere = false; // ... and that card is cast, whichever square it is: nothing to light (Nov 3 2026), as a lone Q / A
	};

	/** One rules preview: every square for the staged card(s) in one stance (bDef) and face (bSet). */
	struct WARLOKCHESS_API FPlaysResult
	{
		TMap<FIntPoint, FPlay> Plays;
		TMap<FIntPoint, FString> Errors;
		bool bAnyPlay = false;
		FPlay AnyPlay;
		FString AnyError;
		double Ms = 0.0;
	};

	/** The one- or two-line label for a play ("SUMMON ...", "FUSE INTO ...", "SET TRAP ...", a spell's effect). */
	WARLOKCHESS_API FString DescribePlay(const FResult& R, const FAction& A);

	/** Every square's play for the staged card ids (hand order = fusion order). bCanPlay false: only AnyError is set. */
	WARLOKCHESS_API FPlaysResult PlanPlays(const FState& St, const TArray<FString>& Ids, bool bDef, bool bSet, bool bCanPlay);

	/** What a stack makes, before any square (Nov 3 2026, the Lift: "the numbers you pick are the fusion order"). One preview for
	 *  both screens: the 2D line over the lifted cards and XR's drawer label read it, and each adds its own instruction. */
	enum class EStackKind : uint8 { None, Monster, Spell, Trap, Fusion, Failed };
	struct WARLOKCHESS_API FStackPreview
	{
		EStackKind Kind = EStackKind::None;
		FString Head;   // "PAIR -> SQUIRE", "NO HAND", "ONE CARD, A HIGH CARD"
		FString Result; // "ATK 18 · DEF 17", "2♠ IS PLAYED, 5♠ 5♦ GO TO THE GRAVE"
		FString Fix;    // a failed stack: the card to drop for a hand ("DROP 2♠ AND IT'S A PAIR"), when one does
	};
	WARLOKCHESS_API FStackPreview PreviewStack(const TArray<FCard>& Cards);

	/** Element of the monster this staged stack would summon (single number card, valid fusion, or first card on a failed stack). */
	WARLOKCHESS_API EElement StagedMonsterElement(const TArray<FCard>& Cards);

	/** Nov 19 2026 (the player journey walk): what a spell can't do right now, said before it's cast (a Q of hearts at full chips
	 *  recovers nothing; a J with no monster of yours powers up nothing). Empty when it does what its text says. Both screens read it. */
	WARLOKCHESS_API FString SpellNowNote(const FState& St, int32 Me, const FCard& Card);

	/** What a player can still do this turn (Nov 7 2026, the UX audit; Justin: "Build the top five"), for the turn tracker and
	 *  the first-turn coach, read by both screens. A monster is ready while it hasn't acted, isn't spellbound and has a square
	 *  to step to (a monster in DEF holds its square). The leader isn't counted: it may always move, and never attacks. */
	struct WARLOKCHESS_API FTurnLeft
	{
		bool bMine = false;          // the player's own turn
		bool bCardPlayed = false;    // the turn's one card is down (Run v2, GSpellsFree: its monster; spells stay free after it)
		bool bCardLeft = false;      // not yet, and there's a card in hand to play
		TArray<FIntPoint> Ready;     // the squares of the monsters that can still act
		int32 Monsters = 0;          // the player's monsters on the board (none yet: "NO MONSTERS", not "MOVES DONE")
		bool NothingLeft() const { return bMine && !bCardLeft && Ready.Num() == 0; }
		/** The tracker's first cell, both screens: "PLAY A CARD", "CARD PLAYED", "NO CARDS"; "MONSTER PLAYED" with Run v2's
		 *  GSpellsFree, where only the monster is one a turn. */
		FString CardWord() const
		{
			return bCardPlayed ? FString(GSpellsFree ? TEXT("MONSTER PLAYED") : TEXT("CARD PLAYED")) : FString(bCardLeft ? TEXT("PLAY A CARD") : TEXT("NO CARDS"));
		}
		/** The tracker's second cell, both screens: "2 CAN MOVE", "MOVES DONE", "NO MONSTERS". */
		FString MovesWord() const
		{
			return Ready.Num() > 0 ? FString::Printf(TEXT("%d CAN MOVE"), Ready.Num()) : FString(Monsters > 0 ? TEXT("MOVES DONE") : TEXT("NO MONSTERS"));
		}
	};
	WARLOKCHESS_API FTurnLeft TurnLeft(const FState& S, int32 Player);

	/** The coach's step, one at a time: the card, then the moves, then the turn's end (the rules take either order; a new
	 *  player is walked through them in this one). */
	enum class ECoachStep : uint8 { None, PlayCard, MoveUnits, EndTurn };
	WARLOKCHESS_API ECoachStep CoachStep(const FTurnLeft& T);
	/** "PLAY ONE CARD", "MOVE OR ATTACK", "END YOUR TURN". */
	WARLOKCHESS_API const TCHAR* CoachTitle(ECoachStep Step);
	/** The one more clause a step's line carries (Nov 9 2026, one new thing a turn: the coach's steps stand in for the YOUR HAND
	 *  tip): "NEXT TO YOUR LEADER" for the card while you have no monster on the board, where every square a card can be set on
	 *  is one of those; else "". Both screens end the step's how-to with it: "... A LIT SQUARE NEXT TO YOUR LEADER". */
	WARLOKCHESS_API const TCHAR* CoachWhere(const FTurnLeft& T, ECoachStep Step);

	/** What the coach's step shows, both screens (Nov 11 2026; Justin: the tutorial "should have played an animation and literally
	 *  shown and pointed and glowed the things you need to interact with. Then the text explaining it should be in the center of
	 *  the screen."): the card or monster a demonstration carries, where it goes, and the squares lit before anything is picked
	 *  up. XR's gold teacher hand and the 2D game's gold pointer both play it. */
	struct WARLOKCHESS_API FCoachDemo
	{
		ECoachStep Step = ECoachStep::None;
		int32 HandIndex = -1;                 // PlayCard: the hand card carried
		FIntPoint From = FIntPoint(-1, -1);   // MoveUnits: the monster's square
		FIntPoint To = FIntPoint(-1, -1);     // where the card or the monster goes
		TArray<FIntPoint> Lit;                // the squares lit before a pick
		bool IsValid() const { return Step != ECoachStep::None; }
		bool operator==(const FCoachDemo& O) const { return Step == O.Step && HandIndex == O.HandIndex && From == O.From && To == O.To; }
	};
	WARLOKCHESS_API FCoachDemo CoachDemo(const FState& S, int32 Player, ECoachStep Step);
	/** The centred words of a step, one short line each screen: "PINCH A CARD, SET IT ON A LIT SQUARE" (XR), "CLICK A CARD, THEN
	 *  A LIT SQUARE" (2D). The title is CoachTitle. */
	WARLOKCHESS_API const TCHAR* CoachHowTo(ECoachStep Step, bool bXR);
	/** Nov 19 2026 (the player journey goal; Justin's loop, step 2: "I want to do this thing because X does Y for me"): why the step
	 *  is worth doing, one short line. Both screens show it under the how-to on the first coached turn. */
	WARLOKCHESS_API const TCHAR* CoachWhy(ECoachStep Step);

	/** Which cards in a hand fuse (Nov 7 2026, the UX audit): for each hand card, the best poker hand it's part of with others in
	 *  the hand (every card scoring, FusionCategory), and with cards picked, the cards that complete the best hand holding every
	 *  picked card. The 2D row and XR's fan tag the cards with it before any pick. */
	struct WARLOKCHESS_API FFusionHint
	{
		TArray<int32> Best;     // per hand card: the best EHand it's part of (as a number), or -1
		TArray<bool> Partner;   // per hand card: in the best hand holding every picked card (all false with nothing picked)
		int32 PickedBest = -1;  // that hand, or -1 when the picked cards fit none
	};
	WARLOKCHESS_API FFusionHint HintFusions(const TArray<FCard>& Hand, const TArray<int32>& Picked);
	/** "PAIR", "TWO PAIR" ... for a hint's hand number. */
	WARLOKCHESS_API FString HintLabel(int32 Hand);
	/** Playtest 18 (2026-11-11, Justin: "hovering your hand over the fusion area should automatically put the highest quality
	 *  material in"): the hand cards to add for the strongest fusion. Nothing picked: the strongest fusion in the hand (its
	 *  hand's ATK, the fewest cards on a tie); cards picked: the rest of the best hand holding all of them. Hand indices, in hand
	 *  order, five cards at most with the picks; empty when there's none. XR's drawer and the 2D hand row both use it. */
	WARLOKCHESS_API TArray<int32> BestFusionPicks(const TArray<FCard>& Hand, const TArray<int32>& Picked);
	/** Playtest 18 (Justin: "it's not clear when I want to play monster how I can play it in defense position the ghost hand guide
	 *  would help with teaching people how to play their hand"): the coached turn that also teaches defense (the second), and
	 *  its line in the words of each screen. */
	constexpr int32 CoachDefenseTurn = 1;
	WARLOKCHESS_API const TCHAR* CoachDefense(bool bXR);

	/** Playtest 10 (Justin, 2026-11-27: "the first opponent is a little tough and there should be a tutorial guiding to how to beat
	 *  her. If you can't reason a good way to beat her that means we need to really think about how we can balance and improve the
	 *  game design"). The guided first duel: the coach shows the full AI's own move from your seat and says why it's the move, so a
	 *  player who follows it plays the plan that beats Hana (measured over 400 duels of table 1, Warlok.Report.TableOne: the full AI's
	 *  moves win 79%; hand-written lesson moves won 56%, the old coach's pointer 30%). The plan, as the words say it: summon your
	 *  strongest on its home terrain; a Straight is a Lancer nothing of hers beats (one card of each rank in a deck: the one hand there
	 *  is, and at her skill she never fuses); spells are free, so power up and answer her strongest; attack only what you beat; keep
	 *  your leader out of her reach; hit hers. One exception to the AI: it can't see a face-down card, and in run v2 hers is a trap, so
	 *  an attack beside one shows the coach's own move (MIND HER FACE-DOWN CARD). Recomputed from the state each time (nothing kept);
	 *  the words are built from the rules' numbers. Invalid at END TURN: the coach's own step says it. */
	enum class ECoachLesson : uint8 { None, Summon, Straight, PowerUp, Answer, Spell, SetTrap, Guard, Advance, Hit, Attack, Move, Defend, Trap };
	struct WARLOKCHESS_API FCoachLesson
	{
		ECoachLesson Kind = ECoachLesson::None;
		FString Title;    // "GUARD YOUR LEADER"
		FString How;      // "CLICK YOUR LEADER, THEN A LIT SQUARE"
		FString Why;      // "HER SAMURAI (12 ATK) CAN HIT YOUR LEADER NEXT TURN"
		FCoachDemo Demo;  // the move it shows; invalid: words only, the coach's own move shows
		bool IsValid() const { return Kind != ECoachLesson::None; }
	};
	WARLOKCHESS_API FCoachLesson CoachLesson(const FState& S, int32 Player, bool bXR, const TCHAR* RivalName = TEXT("HANA"));
	/** Playtest 11 (a first-timer's walk, 2026-11-27): what a face-down card of the other side's can be, as the rules stand. With
	 *  face-down play off (run v2, GAllowFaceDown 0) only a K is set, so it's a trap; the screens said "A MONSTER, A SPELL OR A TRAP ...
	 *  Attack it to see what it is" under both. Kind: what it may be. Advice: one sentence on what to do about it. Short: the two
	 *  words under "A FACE-DOWN CARD" on a plate. Both screens read these. */
	WARLOKCHESS_API FString HiddenCardKind();
	WARLOKCHESS_API FString HiddenCardAdvice();
	WARLOKCHESS_API FString HiddenCardShort();
	/** Playtest 11: the turn a screen shows. The rules count each side's go (Turn 1 and 2 are both sides' first turn); the top bar has
	 *  counted by rounds since Nov 7 2026 ("TURN 5 OF 30"), while the win screen and the pause menu still showed the rules' count
	 *  ("TURNS 9" for the same duel). Every screen reads this: 1 on both sides' first go, never past the turn limit. */
	WARLOKCHESS_API int32 TurnShown(const FState& S);
	/** The rival monsters that can reach P's leader on their next turn (not bound; a face-down one only from beside it). */
	WARLOKCHESS_API TArray<const FPiece*> LeaderReachedBy(const FState& S, int32 P);
	/** Every square a monster could step or attack onto on its next turn, as LegalMoves walks it from where it stands. */
	WARLOKCHESS_API TArray<FIntPoint> ReachOf(const FState& S, const FPiece& Piece);

	/** Live tactical preview for moving/attacking with PieceId onto (ToX, ToY), shared by 2D and XR so players see
	 *  exact terrain-adjusted combat outcomes, Battle Conquest payoffs, lethal direct hits, and Crush hazards before committing. */
	enum class EMoveOutcome : uint8 { None, Move, Win, Lose, Trade, Stalemate, Direct, Lethal, Hidden, CrushDanger, OwnStep };
	struct WARLOKCHESS_API FMovePreview
	{
		EMoveOutcome Outcome = EMoveOutcome::None;
		FString Top;          // headline: "WIN (19 VS 12)  ·  HANA -7", "DIRECT HIT  ·  HANA -19", "LETHAL HIT!  ·  HANA -19"
		FString Bottom;       // secondary payoff/warning: "CONQUER MOUNTAIN  ·  +2 ATK/DEF TROPHY", "MOUNTAIN +5  ·  3-STEP SPEED"
		int32 MyAtk = 0;
		int32 TheirVal = 0;
		int32 ChipDelta = 0;  // positive = rival loses chips, negative = you lose chips
		bool bConquers = false;
	};
	WARLOKCHESS_API FMovePreview PreviewMove(const FState& S, const FString& PieceId, int32 ToX, int32 ToY, const FString& RivalShortName = TEXT("RIVAL"));

	/** Predicts which tiles a staged spell (J/Q/A) or face-up poker fusion will transform, so both 2D and XR can
	 *  glow the exact blast zone (+ cross or 3x3 center) in the target element's color before the player commits. */
	struct WARLOKCHESS_API FTerrainShiftPreview
	{
		ETerrainKind Terrain = ETerrainKind::Normal;
		TArray<FIntPoint> Squares;
	};
	WARLOKCHESS_API FTerrainShiftPreview PreviewTerrainShift(const FState& S, const TArray<FString>& CardIds, int32 X, int32 Y, bool bFaceDown);

	/** Short uppercase payoff badge for a fusion's burst effect, shown on the 2D FUSE pill and XR fan callout (empty for Pair). Run v2:
	 *  empty for a hand whose fusion fires no burst (BurstFires, as FusionBurstText), and no chips named with GBurstChips 0. */
	WARLOKCHESS_API FString ShortBurstTag(EHand Hand);

	/** Concise uppercase live-status strip for a visible board monster: home terrain +5 / 3-step speed, rival -5,
	 *  PowerUp / Battle Trophy boosts, Spellbound turns, and Crush hazard warning when Crush tiles exist on this board. */
	WARLOKCHESS_API FString DescribePieceStatus(const FState& S, const FPiece& P);

	/** Strongest legal Field Fusion upgrading one of Player's monsters adjacent to their leader using 1..4 hand cards. */
	struct WARLOKCHESS_API FFieldFusionOffer
	{
		TArray<int32> HandIndices;
		FIntPoint HostSquare = FIntPoint(-1, -1);
		FString HostName;
		FFusionResult Result;
		bool IsValid() const { return HandIndices.Num() > 0 && HostSquare.X >= 0; }
	};
	WARLOKCHESS_API FFieldFusionOffer BestFieldFusion(const FState& S, int32 Player);
}
