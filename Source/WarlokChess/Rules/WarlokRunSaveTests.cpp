// Automation tests for run saves (Oct 31 2026), under "Warlok.Core.Run.Save.*". Headless like Warlok.Core.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRunSave.h"

#define WRS_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRunSaveTests
{
using namespace WarlokRun;
using WarlokCore::FState;
using WarlokCore::FAction;

/** A Samurai run two tables in, with a talisman and a bought card: the third table's duel a few actions in, or (bAtCashier) the
 *  cashier after the second win, its wares out. */
static FRunSave MakeSave(bool bAtCashier = false)
{
	FRunSave S;
	S.Run = StartRun(4242u, EStarterDeck::Samurai);
	for (int32 Won = 0; Won < 2; ++Won)
	{
		EnterNode(S.Run);
		FState Final = MakeDuel(S.Run);
		Final.Winner = 0;
		Final.WinReason = WarlokCore::EWinReason::LP;
		RecordDuel(S.Run, Final, 1, 2);
		if (Won == 0) { S.Run.Talismans.Add(ETalisman::LuckyThread); }
		BuyOffer(S.Run, 0);
		if (bAtCashier && Won == 1) { return S; }
		LeaveShop(S.Run);
	}
	EnterNode(S.Run);
	S.bHasDuel = true;
	S.Duel.Node = S.Run.Node;
	S.Duel.State = MakeDuel(S.Run);
	for (int32 i = 0; i < 14 && !S.Duel.State.IsOver(); ++i)
	{
		const WarlokCore::FResult R = WarlokCore::ApplyAction(S.Duel.State, WarlokCore::AINextAction(S.Duel.State));
		S.Duel.State = R.Ok() ? R.State : WarlokCore::ApplyAction(S.Duel.State, FAction::EndTurn()).State;
		++S.Duel.ActionCount;
	}
	S.Duel.FusionCount = 1;
	S.Duel.PlayerFusions = 1;
	S.Duel.PlayerBestHand = 3;
	S.Duel.TraceHash = 0x1234abcdu;
	S.Duel.Revealed = { TEXT("L1"), TEXT("p1-7H") };
	S.DialogueLine = 1;
	return S;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSRoundTrip, "Warlok.Core.Run.Save.RoundTripKeepsTheRunAndItsDuel", WRS_TEST_FLAGS)
bool FWRSRoundTrip::RunTest(const FString&)
{
	const FRunSave S = MakeSave();
	TestTrue(TEXT("the duel is under way"), S.Duel.ActionCount > 0 && !S.Duel.State.IsOver());
	TArray<uint8> Bytes;
	WriteRunSave(S, Bytes);
	FRunSave Back;
	if (!TestTrue(TEXT("it reads back"), ReadRunSave(Bytes, Back)))
	{
		return false;
	}
	// Every field written comes back: the bytes of the copy are the bytes of the save.
	TArray<uint8> Again;
	WriteRunSave(Back, Again);
	TestTrue(TEXT("the copy writes the same bytes"), Again == Bytes);
	// The run, field by field where it shows.
	TestEqual(TEXT("seed"), Back.Run.Seed, S.Run.Seed);
	TestTrue(TEXT("phase"), Back.Run.Phase == S.Run.Phase);
	TestEqual(TEXT("table"), Back.Run.Node, S.Run.Node);
	TestTrue(TEXT("deck"), Back.Run.Starter == EStarterDeck::Samurai);
	TestEqual(TEXT("chips"), Back.Run.Tokens, S.Run.Tokens);
	TestEqual(TEXT("wins"), Back.Run.DuelsWon, 2);
	TestEqual(TEXT("cards"), Back.Run.Deck.Num(), S.Run.Deck.Num());
	for (int32 i = 0; i < FMath::Min(Back.Run.Deck.Num(), S.Run.Deck.Num()); ++i)
	{
		if (Back.Run.Deck[i].Id != S.Run.Deck[i].Id) { AddError(FString::Printf(TEXT("card %d: %s, was %s"), i, *Back.Run.Deck[i].Id, *S.Run.Deck[i].Id)); break; }
	}
	TestEqual(TEXT("talismans"), Back.Run.Talismans.Num(), 1);
	TestEqual(TEXT("the boss scene's line"), Back.DialogueLine, 1);
	// The duel: its counts, and its state plays on the same: the AI from both copies to the end, action for action.
	TestTrue(TEXT("a duel"), Back.bHasDuel);
	TestEqual(TEXT("the duel's table"), Back.Duel.Node, S.Run.Node);
	TestEqual(TEXT("actions"), Back.Duel.ActionCount, S.Duel.ActionCount);
	TestEqual(TEXT("best hand"), Back.Duel.PlayerBestHand, 3);
	TestEqual(TEXT("trace"), Back.Duel.TraceHash, 0x1234abcdu);
	TestEqual(TEXT("revealed"), Back.Duel.Revealed.Num(), 2);
	TestEqual(TEXT("turn"), Back.Duel.State.Turn, S.Duel.State.Turn);
	TestEqual(TEXT("whose turn"), Back.Duel.State.Current, S.Duel.State.Current);
	TestEqual(TEXT("pieces"), Back.Duel.State.Pieces.Num(), S.Duel.State.Pieces.Num());
	TestEqual(TEXT("my chips"), Back.Duel.State.Players[0].LP, S.Duel.State.Players[0].LP);
	TestEqual(TEXT("my hand"), Back.Duel.State.Players[0].Hand.Num(), S.Duel.State.Players[0].Hand.Num());
	TestEqual(TEXT("their deck"), Back.Duel.State.Players[1].Deck.Num(), S.Duel.State.Players[1].Deck.Num());
	// The rival's skill isn't saved: the duel level takes it from the run's table again, as here.
	WarlokCore::FState Resumed = Back.Duel.State;
	ApplyRivalSkill(Back.Run, Resumed);
	const WarlokCore::FSimSummary A = WarlokCore::SimulateAIGameFrom(S.Duel.State);
	const WarlokCore::FSimSummary B = WarlokCore::SimulateAIGameFrom(Resumed);
	TestEqual(TEXT("the same winner"), B.Winner, A.Winner);
	TestEqual(TEXT("the same last turn"), B.Turn, A.Turn);
	TestEqual(TEXT("the same chips left"), B.LP0 * 1000 + B.LP1, A.LP0 * 1000 + A.LP1);
	TestEqual(TEXT("the same actions"), B.TraceHash, A.TraceHash);
	AddInfo(FString::Printf(TEXT("WARLOK_SAVE_TEST %d bytes, duel at action %d turn %d; both play out to turn %d (trace 0x%08x)"), Bytes.Num(),
		S.Duel.ActionCount, S.Duel.State.Turn, A.Turn, A.TraceHash));
	// A save with no duel reads back without one.
	FRunSave NoDuel = S;
	NoDuel.bHasDuel = false;
	WriteRunSave(NoDuel, Bytes);
	FRunSave Back2;
	TestTrue(TEXT("no duel reads back"), ReadRunSave(Bytes, Back2) && !Back2.bHasDuel && Back2.Run.Node == S.Run.Node);
	// At the cashier: its cards, packs and talisman come back too.
	const FRunSave Cashier = MakeSave(true);
	TestTrue(TEXT("the cashier has its wares out"), Cashier.Run.Phase == EPhase::Shop && Cashier.Run.Offers.Num() > 0);
	WriteRunSave(Cashier, Bytes);
	FRunSave Back3;
	TestTrue(TEXT("the cashier reads back"), ReadRunSave(Bytes, Back3));
	WriteRunSave(Back3, Again);
	TestTrue(TEXT("the cashier writes the same bytes"), Again == Bytes);
	TestEqual(TEXT("its cards"), Back3.Run.Offers.Num(), Cashier.Run.Offers.Num());
	TestEqual(TEXT("its packs"), Back3.Run.Packs.Num(), Cashier.Run.Packs.Num());
	TestTrue(TEXT("its talisman"), Back3.Run.TalismanOffer == Cashier.Run.TalismanOffer);
	TestTrue(TEXT("a bought card stays bought"), Back3.Run.Offers.Num() > 0 && Back3.Run.Offers[0].bSold == Cashier.Run.Offers[0].bSold);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSReject, "Warlok.Core.Run.Save.OtherVersionsAndJunkReadAsNoSave", WRS_TEST_FLAGS)
bool FWRSReject::RunTest(const FString&)
{
	const FRunSave S = MakeSave();
	TArray<uint8> Good;
	WriteRunSave(S, Good);
	FRunSave Out;
	TestFalse(TEXT("nothing"), ReadRunSave(TArray<uint8>(), Out));
	TArray<uint8> Bad = Good;
	Bad[0] ^= 0xFF;
	TestFalse(TEXT("another file's magic"), ReadRunSave(Bad, Out));
	Bad = Good;
	Bad[4] += 1;
	TestFalse(TEXT("another version"), ReadRunSave(Bad, Out));
	for (const int32 Keep : { 8, 64, Good.Num() / 2, Good.Num() - 1 })
	{
		TArray<uint8> Cut(Good.GetData(), Keep);
		TestFalse(*FString::Printf(TEXT("cut at %d of %d bytes"), Keep, Good.Num()), ReadRunSave(Cut, Out));
	}
	FRunSave NoDeck = S;
	NoDeck.Run.Starter = static_cast<EStarterDeck>(NumStarterDecks);
	WriteRunSave(NoDeck, Bad);
	TestFalse(TEXT("a deck this game doesn't have"), ReadRunSave(Bad, Out));
	TestTrue(TEXT("the good one still reads"), ReadRunSave(Good, Out));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSRecords, "Warlok.Core.Run.Save.DeckRecords", WRS_TEST_FLAGS)
bool FWRSRecords::RunTest(const FString&)
{
	TArray<FDeckRecord> Records;
	Records.SetNum(NumStarterDecks);
	Records[static_cast<int32>(EStarterDeck::Samurai)] = { 4, 1, 6 };
	Records[static_cast<int32>(EStarterDeck::Dragons)] = { 3, 0, 2 };
	TArray<uint8> Bytes;
	WriteRecords(Records, Bytes);
	TArray<FDeckRecord> Back;
	TestTrue(TEXT("records read back"), ReadRecords(Bytes, Back));
	TestEqual(TEXT("one per deck"), Back.Num(), NumStarterDecks);
	if (Back.Num() == NumStarterDecks)
	{
		const FDeckRecord& Sam = Back[static_cast<int32>(EStarterDeck::Samurai)];
		TestTrue(TEXT("samurai's record"), Sam.Runs == 4 && Sam.Wins == 1 && Sam.BestTables == 6);
		const FDeckRecord& Dra = Back[static_cast<int32>(EStarterDeck::Dragons)];
		TestTrue(TEXT("dragons' record"), Dra.Runs == 3 && Dra.Wins == 0 && Dra.BestTables == 2);
	}
	// A file from before a deck was added: the new deck starts clean.
	TArray<FDeckRecord> Fewer = Records;
	Fewer.SetNum(NumStarterDecks - 2);
	WriteRecords(Fewer, Bytes);
	TestTrue(TEXT("a shorter file reads"), ReadRecords(Bytes, Back) && Back.Num() == NumStarterDecks && Back.Last().Runs == 0);
	Bytes[0] ^= 0xFF;
	TestFalse(TEXT("another file's magic"), ReadRecords(Bytes, Back));
	// What the deck pick says.
	TestEqual(TEXT("never played"), RecordLine({ 0, 0, 0 }), FString(TEXT("NOT PLAYED YET")));
	TestEqual(TEXT("no win yet"), RecordLine({ 3, 0, 2 }), FString::Printf(TEXT("BEST: 2 OF %d TABLES"), NumNodes()));
	TestEqual(TEXT("won one of four"), RecordLine({ 4, 1, 6 }), FString(TEXT("WON 1 OF 4 RUNS")));
	TestEqual(TEXT("won its only run"), RecordLine({ 1, 1, 6 }), FString(TEXT("WON 1 OF 1 RUN")));
	return true;
}

} // namespace WarlokRunSaveTests

#endif // WITH_DEV_AUTOMATION_TESTS
