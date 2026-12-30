// Copyright Epic Games, Inc. All Rights Reserved.
//
// Run saves (Oct 31 2026, Justin: "run saves next"; he picked "Resume the duel" and "Keep the run"): the run, and a duel in
// progress, as bytes and back, plus each starter deck's record. Plain C++ on the rules core, so the Warlok.Core tests pin
// it; UWarlokRunSubsystem keeps the bytes in a save slot.

#pragma once

#include "WarlokRun.h"

namespace WarlokRun
{
	/** A duel in progress, kept with the run so it comes back as it was: the rules' state and the duel's own counts, at the
	 *  node it was dealt for. */
	struct WARLOKCHESS_API FDuelSnapshot
	{
		int32 Node = -1;
		WarlokCore::FState State;
		int32 ActionCount = 0;
		int32 FusionCount = 0;
		int32 PlayerFusions = 0;
		int32 PlayerBestHand = -1;
		uint32 TraceHash = 0;
		TArray<FString> Revealed; // the pieces your side has seen face-up
	};

	/** A run on disk: the run, the boss scene's line, and the duel in progress if there is one. */
	struct WARLOKCHESS_API FRunSave
	{
		FRunState Run;
		int32 DialogueLine = 0;
		bool bHasDuel = false;
		FDuelSnapshot Duel;
	};

	/** A starter deck's record (Oct 31): runs started with it, runs won, and the most tables won in one run. */
	struct WARLOKCHESS_API FDeckRecord
	{
		int32 Runs = 0;
		int32 Wins = 0;
		int32 BestTables = 0;
	};

	/** The bytes of a save, versioned: a file from a version this game doesn't read reads as no save. Run v2 (Nov 26 2026):
	 *  version 4 adds the cards on show and the draft's progress (FRunState::PickOffer, DraftRound, DraftPicks); a version 3
	 *  file, a run kept before them, still loads with them at their defaults. A phase this game doesn't have reads as no save. */
	WARLOKCHESS_API void WriteRunSave(const FRunSave& Save, TArray<uint8>& Out);
	/** The same in an older version's bytes (3 to the game's own, 5; others are clamped to those), for the tests that pin an old save
	 *  still loads. Version 5 (Playtest 13, Nov 28 2026) adds the cashier's second talisman (FRunState::TalismanOffer2, bTalisman2Sold). */
	WARLOKCHESS_API void WriteRunSave(const FRunSave& Save, TArray<uint8>& Out, int32 Version);
	WARLOKCHESS_API bool ReadRunSave(const TArray<uint8>& In, FRunSave& Out);
	/** Every starter deck's record (NumStarterDecks of them). */
	WARLOKCHESS_API void WriteRecords(const TArray<FDeckRecord>& Records, TArray<uint8>& Out);
	WARLOKCHESS_API bool ReadRecords(const TArray<uint8>& In, TArray<FDeckRecord>& Out);
	/** The deck's record line on the deck pick: "NOT PLAYED YET", "BEST: 3 OF 6 TABLES", "WON 1 OF 4 RUNS". */
	WARLOKCHESS_API FString RecordLine(const FDeckRecord& Record);
}
