// Copyright Epic Games, Inc. All Rights Reserved.

#include "WarlokRunSave.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace WarlokRun
{
	using namespace WarlokCore;

	namespace
	{
		constexpr uint32 SaveMagic = 0x56535257u;    // "WRSV"
		constexpr uint32 RecordsMagic = 0x43455257u; // "WREC"
		// Bump on any change to what's written below: a file older than OldestSaveVersion (or newer than this game) then reads as
		// no save, never as a broken run.
		constexpr int32 SaveVersion = 5; // 5: Nov 28 2026, Playtest 13, the cashier's second talisman (TalismanOffer2, bTalisman2Sold). 4: Nov 26 2026, run v2's draft and free pick (PickOffer, DraftRound, DraftPicks). 3: Nov 22 2026, 7-card Balatro hand, terrain spells, bScriptedDeal
		// Run v2: a run kept before the draft (version 3) still loads, its new fields at their defaults. Version 4 only appends to
		// the run, so a version 3 file is read by the same code with those fields left out.
		constexpr int32 OldestSaveVersion = 3;
		constexpr int32 RecordsVersion = 1;
		constexpr int32 MaxCount = 4096; // a corrupt count reads as an error, not a huge allocation

		template <typename E> void SerEnum(FArchive& Ar, E& Value)
		{
			uint8 V = static_cast<uint8>(Value);
			Ar << V;
			Value = static_cast<E>(V);
		}

		template <typename T, typename F> void SerArray(FArchive& Ar, TArray<T>& Items, F&& Each)
		{
			int32 N = Items.Num();
			Ar << N;
			if (Ar.IsLoading())
			{
				if (N < 0 || N > MaxCount) { Ar.SetError(); return; }
				Items.SetNum(N);
			}
			for (T& Item : Items)
			{
				if (Ar.IsError()) { return; }
				Each(Ar, Item);
			}
		}

		void Ser(FArchive& Ar, FCard& C)
		{
			Ar << C.Id;
			Ar << C.Rank;
			SerEnum(Ar, C.Suit);
		}

		void SerCards(FArchive& Ar, TArray<FCard>& Cards) { SerArray(Ar, Cards, [](FArchive& A, FCard& C) { Ser(A, C); }); }

		void Ser(FArchive& Ar, FPiece& P)
		{
			Ar << P.Id << P.Owner;
			SerEnum(Ar, P.Kind);
			Ar << P.Name << P.X << P.Y << P.BaseAtk << P.BaseDef << P.PowerUp << P.DefBonus << P.bFaceDown << P.Moves;
			SerEnum(Ar, P.Element);
			SerEnum(Ar, P.Stance);
			Ar << P.bActed << P.bDefSwitched << P.bSick << P.Bound << P.bHasCard;
			Ser(Ar, P.Card);
			Ar << P.bFusion;
			SerEnum(Ar, P.FusionHand);
			SerCards(Ar, P.FusionCards);
		}

		void Ser(FArchive& Ar, FPlayer& Pl)
		{
			Ar << Pl.LP << Pl.MaxLP;
			SerCards(Ar, Pl.Deck);
			SerCards(Ar, Pl.Hand);
			SerCards(Ar, Pl.Grave);
			Ar << Pl.TurnsTaken << Pl.bCardPlayed;
			for (int32& B : Pl.Perks.ElementBonus) { Ar << B; }
			Ar << Pl.Perks.LeaderGuard << Pl.Perks.bLastStand;
		}

		void Ser(FArchive& Ar, FState& S)
		{
			Ar << S.MapId;
			for (int32 Y = 0; Y < Board; ++Y)
			{
				for (int32 X = 0; X < Board; ++X) { SerEnum(Ar, S.Terrain[Y][X]); }
			}
			SerArray(Ar, S.Pieces, [](FArchive& A, FPiece& P) { Ser(A, P); });
			Ser(Ar, S.Players[0]);
			Ser(Ar, S.Players[1]);
			Ar << S.Current << S.Turn << S.Winner;
			SerEnum(Ar, S.WinReason);
			SerArray(Ar, S.Log, [](FArchive& A, FString& L) { A << L; });
			Ar << S.NextId << S.Seed << S.bScriptedDeal;
		}

		void Ser(FArchive& Ar, FRunState& R, int32 Version)
		{
			Ar << R.Seed;
			SerEnum(Ar, R.Phase);
			Ar << R.Node;
			SerCards(Ar, R.Deck);
			Ar << R.Tokens << R.Serial << R.Rerolls;
			SerArray(Ar, R.Offers, [](FArchive& A, FOffer& O) { Ser(A, O.Card); A << O.Price << O.bSold; });
			SerArray(Ar, R.Packs, [](FArchive& A, FPack& K) { A << K.Name; SerCards(A, K.Cards); A << K.Price << K.bSold; });
			SerEnum(Ar, R.TalismanOffer);
			Ar << R.bTalismanSold;
			SerArray(Ar, R.Talismans, [](FArchive& A, ETalisman& T) { SerEnum(A, T); });
			Ar << R.DuelsWon << R.TotalTurns << R.Fusions << R.BestHand << R.CardsBought << R.TokensSpent << R.LastLPLeft << R.LastBounty;
			SerEnum(Ar, R.Starter);
			Ar << R.BurnNode << R.CardsBurned;
			if (Version >= 4)
			{
				// Run v2: the cards on show (the draft's round or the free pick) and the draft's progress.
				SerCards(Ar, R.PickOffer);
				Ar << R.DraftRound << R.DraftPicks;
			}
			if (Version >= 5)
			{
				// Playtest 13: the cashier's second talisman. An older run loads with none there.
				SerEnum(Ar, R.TalismanOffer2);
				Ar << R.bTalisman2Sold;
			}
		}

		void Ser(FArchive& Ar, FDuelSnapshot& D)
		{
			Ar << D.Node;
			Ser(Ar, D.State);
			Ar << D.ActionCount << D.FusionCount << D.PlayerFusions << D.PlayerBestHand << D.TraceHash;
			SerArray(Ar, D.Revealed, [](FArchive& A, FString& Id) { A << Id; });
		}
	}

	void WriteRunSave(const FRunSave& Save, TArray<uint8>& Out) { WriteRunSave(Save, Out, SaveVersion); }

	void WriteRunSave(const FRunSave& Save, TArray<uint8>& Out, int32 InVersion)
	{
		Out.Reset();
		FMemoryWriter Ar(Out);
		FRunSave S = Save; // the archive takes references
		uint32 Magic = SaveMagic;
		int32 Version = FMath::Clamp(InVersion, OldestSaveVersion, SaveVersion);
		Ar << Magic << Version;
		Ser(Ar, S.Run, Version);
		Ar << S.DialogueLine << S.bHasDuel;
		if (S.bHasDuel) { Ser(Ar, S.Duel); }
	}

	bool ReadRunSave(const TArray<uint8>& In, FRunSave& Out)
	{
		if (In.Num() < 8) { return false; }
		FMemoryReader Ar(In);
		uint32 Magic = 0;
		int32 Version = 0;
		Ar << Magic << Version;
		if (Magic != SaveMagic || Version < OldestSaveVersion || Version > SaveVersion) { return false; }
		FRunSave S;
		Ser(Ar, S.Run, Version);
		Ar << S.DialogueLine << S.bHasDuel;
		if (S.bHasDuel) { Ser(Ar, S.Duel); }
		if (Ar.IsError() || static_cast<uint8>(S.Run.Starter) >= NumStarterDecks || static_cast<uint8>(S.Run.Phase) >= NumPhases) { return false; }
		Out = MoveTemp(S);
		return true;
	}

	void WriteRecords(const TArray<FDeckRecord>& Records, TArray<uint8>& Out)
	{
		Out.Reset();
		FMemoryWriter Ar(Out);
		uint32 Magic = RecordsMagic;
		int32 Version = RecordsVersion;
		int32 N = Records.Num();
		Ar << Magic << Version << N;
		for (FDeckRecord R : Records) { Ar << R.Runs << R.Wins << R.BestTables; }
	}

	bool ReadRecords(const TArray<uint8>& In, TArray<FDeckRecord>& Out)
	{
		if (In.Num() < 12) { return false; }
		FMemoryReader Ar(In);
		uint32 Magic = 0;
		int32 Version = 0, N = 0;
		Ar << Magic << Version << N;
		if (Magic != RecordsMagic || Version != RecordsVersion || N < 0 || N > MaxCount) { return false; }
		TArray<FDeckRecord> R;
		R.SetNum(N);
		for (FDeckRecord& D : R) { Ar << D.Runs << D.Wins << D.BestTables; }
		if (Ar.IsError()) { return false; }
		R.SetNum(NumStarterDecks); // decks added since keep a clean record
		Out = MoveTemp(R);
		return true;
	}

	FString RecordLine(const FDeckRecord& Record)
	{
		if (Record.Runs <= 0) { return TEXT("NOT PLAYED YET"); }
		if (Record.Wins > 0) { return FString::Printf(TEXT("WON %d OF %d RUN%s"), Record.Wins, Record.Runs, Record.Runs == 1 ? TEXT("") : TEXT("S")); }
		return FString::Printf(TEXT("BEST: %d OF %d TABLES"), Record.BestTables, NumNodes());
	}
}
