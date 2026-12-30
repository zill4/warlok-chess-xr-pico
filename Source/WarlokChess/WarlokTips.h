// Copyright Epic Games, Inc. All Rights Reserved.
//
// First-time tips (Oct 31 2026). Justin: "I think tool tips is the best way to do things, the first duel is kind of a practice
// duel, but ... we can briefly explain what everything is the first time someone experiences it." Each tip shows once, the
// first time its thing comes up: three on the case's lid (the run, your chips, the cashier; URunWidget::CaseTip) and ten in
// a duel (AWarlokPlayerController::TickTips), one new thing a turn (Nov 9 2026: NextTip). SETTINGS' TIPS turns them off; turning
// it on starts them over. Kept in GameUserSettings [Warlok]; off in the hands-free demo and with -WarlokNoTips.

#pragma once

#include "CoreMinimal.h"

namespace WarlokTips
{
	enum class ETip : uint8 { Run, Chips, Cashier, Goal, Hand, OneCard, Move, Battle, Fusion, Spells, Traps, FaceDown, Terrain, Count };
	struct FTip
	{
		FString Title;
		FString Body;
	};
	/** A tip's words, in the mode's own terms (the 2D keys, XR's hourglass) and with the live balance numbers. */
	WARLOKCHESS_API FTip Get(ETip Tip);
	/** "goal", for the logs. */
	WARLOKCHESS_API const TCHAR* Name(ETip Tip);
	/** SETTINGS' TIPS. */
	WARLOKCHESS_API bool On();
	/** Switching them on starts them over: every tip shows again. */
	WARLOKCHESS_API void SetOn(bool bOn);
	WARLOKCHESS_API bool Seen(ETip Tip);
	WARLOKCHESS_API void MarkSeen(ETip Tip);
	/** On, and not seen yet: show it now. */
	inline bool Want(ETip Tip) { return On() && !Seen(Tip); }

	/** The first-turn coach (Nov 7 2026, the UX audit; George: "teach the first match one move at a time"): each turn's next
	 *  step, one at a time, while tips are on, until you've ended CoachTurns turns with your card played. Turning TIPS on again
	 *  starts it over; warlok.Coach 1 / 0 forces it on or off (captures, checks). */
	WARLOKCHESS_API bool CoachOn();
	/** One of your turns ended with its card played (the duel's End action): the coach steps back once you've done enough. */
	WARLOKCHESS_API void CoachTurnDone();
	/** How many coached turns you've ended (0 on a new player's first turn). */
	WARLOKCHESS_API int32 CoachTurnsDone();
	/** Playtest 26 (Justin: "the hand animation for that button should stop appear after it's been shown once"): the gold hand
	 *  has shown START on the shut briefcase; it never shows it again (turning TIPS on again starts it over). */
	WARLOKCHESS_API bool StartHandShown();
	WARLOKCHESS_API void MarkStartHandShown();
	/** Playtest 26 (Justin: "the first match must be on RAILS"): the first duel's rails have been walked to the end (or skipped from
	 *  the pause menu); a new run's first duel isn't on rails again (turning TIPS on again starts them over). */
	WARLOKCHESS_API bool RailsDone();
	WARLOKCHESS_API void MarkRailsDone(const TCHAR* Why);
	/** Playtest 10 (Justin, 2026-11-27: "the first opponent is a little tough and there should be a tutorial guiding to how to beat
	 *  her"): the guided first duel (run v2's first table, face-up rules) teaches the plan that beats Hana (WarlokCore::CoachLesson),
	 *  the coach on whatever its turns, until you beat her once (turning TIPS on again starts it over). warlok.Lessons -1 / 1 / 0. */
	WARLOKCHESS_API bool LessonsOn();
	WARLOKCHESS_API void MarkLessonsDone(const TCHAR* Why);
	/** The coach's three steps stand in for YOUR HAND, ONE CARD A TURN and MOVE AND ATTACK (Nov 9 2026): it teaches them now, or
	 *  has already (it only steps back once you've played eight turns with it). False only with warlok.Coach 0, where the three
	 *  tips teach them as before. */
	WARLOKCHESS_API bool CoachTeaches();

	/** One new thing a turn (Nov 9 2026, the first-run timeline; Justin: "Yes, build pacing"). With a pair, a spell card and a king
	 *  in the first hand, five tips opened before the first card and seven in turn 1. Now a turn opens one lesson: TO WIN takes
	 *  turn 1's, and BATTLE, FUSION, SPELLS, TRAPS, FACE-DOWN CARDS and TERRAIN each wait for a later turn of their own. SPELLS and
	 *  TRAPS also open the first time you pick such a card up, whatever the turn has shown.
	 *  What the duel knows on your turn, with no tip up (AWarlokPlayerController::TickTips fills it, for both screens): */
	struct FPace
	{
		bool bCoachTeaches = true;   // CoachTeaches()
		bool bTurnTaught = false;    // this turn has opened its lesson
		bool bCardPlayed = false;    // the turn's one card is down (Run v2, GSpellsFree: its monster; spells and kings stay playable)
		bool bPair = false;          // in your hand: two monsters of a rank ...
		bool bSpell = false;         // ... a J, Q or A ...
		bool bKing = false;          // ... a king
		ETip Picked = ETip::Count;   // Spells / Traps: the one card picked up right now is a spell card / a king
		bool bUnitReady = false;     // a monster of yours can act
		bool bSawBattle = false;     // this duel has had a battle
		bool bFaceDown = false;      // a card lies face-down on the board
		bool bHome = false;          // a face-up monster of yours stands on its home terrain
	};
	/** The tip to open now, or ETip::Count for none. Wants: not seen yet (Want; a test brings its own). bLesson: it's the turn's
	 *  lesson (the three the coach stands in for aren't). */
	WARLOKCHESS_API ETip NextTip(const FPace& P, TFunctionRef<bool(ETip)> Wants, bool* bLesson = nullptr);
}
