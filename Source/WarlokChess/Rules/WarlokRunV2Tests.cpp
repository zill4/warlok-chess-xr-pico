// Run v2's run (docs/RUN_V2_PLAN.md in warlok-chess-web, §2.1, §2.2, §2.5 and Q5; Justin, 2026-11-25: "Use your picks"), under
// "Warlok.Core.RunV2.Run.*": the opening draft, the free pick after a win, the rival decks cut by table, the burn above 12 and
// the save's new fields. Each switch defaults to today's run (Warlok.Core.Run.* pins that); every test here starts from the
// defaults and puts the switches back as they were. Headless like Warlok.Core. Playtest 4's draft by rank is ByRank*, Playtest 5's
// mixed decks (GMixedDecks) Mixed*, Playtest 7's random suits in the draft (GDraftRandomSuits) RandomSuits*, the rivals' decks built by
// the player's rules (GRivalDraft) RivalDraft*.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "WarlokRun.h"
#include "WarlokPlays.h"
#include "WarlokRails.h"
#include "WarlokRunSave.h"

#define WRV2_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRunV2Tests
{
using namespace WarlokRun;
using WarlokCore::FCard;
using WarlokCore::ESuit;
using WarlokCore::FState;

/** The run switches (and the rival skills) for one test: today's run to start from, and as they were again after it. */
struct FRunSwitches
{
	int32 StartDeck = GStartDeck, DraftOffer = GDraftOffer, WinPick = GWinPick, BurnAbove = GBurnAbove;
	int32 DraftByRank = GDraftByRank, DraftSuitCap = GDraftSuitCap, MixedDecks = GMixedDecks, DraftRandomSuits = GDraftRandomSuits;
	int32 RivalDraft = GRivalDraft;
	FString RivalDeckSizes = GRivalDeckSizes, RivalSkills = GRivalSkills;
	FRunSwitches()
	{
		GStartDeck = RunV2Defaults::StartDeck;
		GDraftOffer = RunV2Defaults::DraftOffer;
		GWinPick = RunV2Defaults::WinPick;
		GBurnAbove = RunV2Defaults::BurnAbove;
		GRivalDeckSizes = RunV2Defaults::RivalDeckSizes;
		GRivalSkills = RivalDefaults::Skills;
		GDraftByRank = RunV2Defaults::DraftByRank;
		GDraftSuitCap = RunV2Defaults::DraftSuitCap;
		GMixedDecks = RunV2Defaults::MixedDecks;
		GDraftRandomSuits = RunV2Defaults::DraftRandomSuits;
		GRivalDraft = RunV2Defaults::RivalDraft;
	}
	~FRunSwitches()
	{
		GStartDeck = StartDeck;
		GDraftOffer = DraftOffer;
		GWinPick = WinPick;
		GBurnAbove = BurnAbove;
		GRivalDeckSizes = RivalDeckSizes;
		GRivalSkills = RivalSkills;
		GDraftByRank = DraftByRank;
		GDraftSuitCap = DraftSuitCap;
		GMixedDecks = MixedDecks;
		GDraftRandomSuits = DraftRandomSuits;
		GRivalDraft = RivalDraft;
	}
	/** Every run switch as `warlok.Preset v2` set it with the 15-pick draft (§2.1). */
	static void V2()
	{
		GStartDeck = 15;
		GDraftOffer = 4;
		GWinPick = 1;
		GBurnAbove = 12;
		GRivalDeckSizes = TEXT("20 24 28 32 36 52");
		GRivalSkills = TEXT("60 70 80 88 95 100");
	}
	/** The same with Playtest 4's draft by rank, as `warlok.Preset v2` sets it from 2026-11-26: 13 picks, A to K, at most 4 a suit.
	 *  (The preset mixes the decks too since Playtest 5: V2Mixed.) */
	static void V2ByRank()
	{
		V2();
		GStartDeck = 13;
		GDraftByRank = 1;
		GDraftSuitCap = 4;
	}
	/** Every run switch as `warlok.Preset v2` sets it from Playtest 5 (2026-11-26): the draft by rank, and no deck pick, the decks mixed. */
	static void V2Mixed()
	{
		V2ByRank();
		GMixedDecks = 1;
	}
};

/** "7H", "JS": a card's face. */
static FString Face(const FCard& C) { return FString::Printf(TEXT("%s%c"), *WarlokCore::RankLabel(C.Rank), WarlokCore::SuitLetter(C.Suit)); }
static FString Faces(const TArray<FCard>& Cards) { return FString::JoinBy(Cards, TEXT(" "), [](const FCard& C) { return Face(C); }); }
static FString Ids(const TArray<FCard>& Cards) { return FString::JoinBy(Cards, TEXT(" "), [](const FCard& C) { return C.Id; }); }

/** The same cards in the same order: ids, ranks and suits. */
static bool SameCards(const TArray<FCard>& A, const TArray<FCard>& B)
{
	if (A.Num() != B.Num()) { return false; }
	for (int32 i = 0; i < A.Num(); ++i)
	{
		if (A[i].Id != B[i].Id || A[i].Rank != B[i].Rank || A[i].Suit != B[i].Suit) { return false; }
	}
	return true;
}

static int32 CountFace(const TArray<FCard>& Cards, int32 Rank, ESuit Suit)
{
	int32 N = 0;
	for (const FCard& C : Cards) { N += C.Rank == Rank && C.Suit == Suit ? 1 : 0; }
	return N;
}

static const ESuit GSuits[4] = { ESuit::S, ESuit::H, ESuit::D, ESuit::C };

/** The suit a deck holds most, ties to spades, hearts, diamonds, clubs. */
static ESuit MostHeld(const TArray<FCard>& Deck)
{
	int32 Count[4] = {};
	for (const FCard& C : Deck) { ++Count[static_cast<int32>(C.Suit) & 3]; }
	int32 Best = 0;
	for (int32 s = 1; s < 4; ++s) { if (Count[s] > Count[Best]) { Best = s; } }
	return GSuits[Best];
}

/** "5S", "KH": a card with that face (and that id, after Prefix). */
static FCard CardOf(const FString& Code, const TCHAR* Prefix = TEXT(""))
{
	const TCHAR SuitCh = Code[Code.Len() - 1];
	const FString R = Code.Left(Code.Len() - 1);
	const int32 Rank = R == TEXT("J") ? 11 : R == TEXT("Q") ? 12 : R == TEXT("K") ? 13 : R == TEXT("A") ? 14 : FCString::Atoi(*R);
	const ESuit Suit = SuitCh == TEXT('S') ? ESuit::S : SuitCh == TEXT('H') ? ESuit::H : SuitCh == TEXT('D') ? ESuit::D : ESuit::C;
	return WarlokCore::MakeCard(FString(Prefix) + Code, Rank, Suit);
}

/** A run picking from these cards (the draft by default) with this deck. */
static FRunState Picking(const TArray<FString>& Deck, const TArray<FString>& Offer, EPhase Phase = EPhase::Draft)
{
	FRunState R;
	R.Phase = Phase;
	for (const FString& Code : Deck) { R.Deck.Add(CardOf(Code, TEXT("d-"))); }
	for (const FString& Code : Offer) { R.PickOffer.Add(CardOf(Code, TEXT("o-"))); }
	return R;
}

/** Wins the table the run is at, on the chips it brought (the boss's scene first). */
static void WinTable(FRunState& Run)
{
	EnterNode(Run);
	FinishDialogue(Run);
	FState Won = MakeDuel(Run);
	Won.Winner = 0;
	Won.WinReason = WarlokCore::EWinReason::LP;
	RecordDuel(Run, Won, 0, -1);
}

/** Ways to draft: the auto picks, the first card on show, the last, a royal whenever one shows, never a royal. */
enum class EDraftWay : uint8 { Auto, First, Last, Royals, NoRoyals };
static const EDraftWay GWays[5] = { EDraftWay::Auto, EDraftWay::First, EDraftWay::Last, EDraftWay::Royals, EDraftWay::NoRoyals };
static const TCHAR* WayName(EDraftWay Way)
{
	switch (Way)
	{
	case EDraftWay::Auto:     return TEXT("the auto picks");
	case EDraftWay::First:    return TEXT("the first card");
	case EDraftWay::Last:     return TEXT("the last card");
	case EDraftWay::Royals:   return TEXT("every royal");
	default:                  return TEXT("no royal");
	}
}

static int32 PickBy(EDraftWay Way, const FRunState& Run)
{
	const TArray<FCard>& O = Run.PickOffer;
	switch (Way)
	{
	case EDraftWay::Auto: return AutoPickIndex(Run);
	case EDraftWay::Last: return O.Num() - 1;
	case EDraftWay::Royals:
	case EDraftWay::NoRoyals:
	{
		const bool bRoyal = Way == EDraftWay::Royals;
		const int32 i = O.IndexOfByPredicate([bRoyal](const FCard& Cd) { return (Cd.Rank >= 11) == bRoyal; });
		return i == INDEX_NONE ? 0 : i;
	}
	default: return 0;
	}
}

/** Every round of a draft as it was shown: its cards, and the deck before its pick. */
struct FDraftLog
{
	TArray<TArray<FCard>> Offers;
	TArray<TArray<FCard>> DeckBefore;
};

/** Drafts to the end (the map), picking with Pick, and logs every round. */
static FDraftLog DraftAll(FRunState& Run, TFunctionRef<int32(const FRunState&)> Pick)
{
	FDraftLog Log;
	for (int32 Guard = 0; Guard < 64 && Run.Phase == EPhase::Draft; ++Guard)
	{
		Log.Offers.Add(Run.PickOffer);
		Log.DeckBefore.Add(Run.Deck);
		if (!PickCard(Run, Pick(Run))) { break; }
	}
	return Log;
}

static FDraftLog DraftAll(FRunState& Run, EDraftWay Way) { return DraftAll(Run, [Way](const FRunState& R) { return PickBy(Way, R); }); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Today, "Warlok.Core.RunV2.Run.EverySwitchAtItsDefaultIsTodaysRun", WRV2_TEST_FLAGS)
bool FWRV2Today::RunTest(const FString&)
{
	const FRunSwitches Keep;
	TestEqual(TEXT("the starter's 52"), RunV2Defaults::StartDeck, 52);
	TestEqual(TEXT("4 on show"), RunV2Defaults::DraftOffer, 4);
	TestEqual(TEXT("no free pick"), RunV2Defaults::WinPick, 0);
	TestEqual(TEXT("burn above 20"), RunV2Defaults::BurnAbove, 20);
	TestTrue(TEXT("full rival decks"), FString(RunV2Defaults::RivalDeckSizes).IsEmpty());

	// StartRun: the starter deck on the map, nothing on show, no card made but the deck's.
	for (const EStarterDeck D : { EStarterDeck::Standard, EStarterDeck::Samurai, EStarterDeck::TwinSuits, EStarterDeck::Golems })
	{
		const FRunState Run = StartRun(11, D);
		const FString N = StarterDeckName(D);
		TestTrue(*FString::Printf(TEXT("%s: on the map"), *N), Run.Phase == EPhase::Map);
		TestEqual(*FString::Printf(TEXT("%s: 52 cards"), *N), Run.Deck.Num(), 52);
		TestTrue(*FString::Printf(TEXT("%s: no draft"), *N), Run.PickOffer.Num() == 0 && Run.DraftRound == 0 && Run.DraftPicks == 0);
		TestEqual(*FString::Printf(TEXT("%s: no words"), *N), PickLabel(Run), FString());
		TestEqual(*FString::Printf(TEXT("%s: the deck's cards only"), *N), Run.Serial, D == EStarterDeck::Standard ? 0 : 52);
		TestEqual(*FString::Printf(TEXT("%s: chips"), *N), Run.Tokens, StartTokens());
	}
	const FRunState Std = StartRun(11);
	TestEqual(TEXT("the House Standard is the classic 52, in order"), Ids(Std.Deck), Ids(WarlokCore::MakeDeck(TEXT("p0"))));
	TestEqual(TEXT("a monster deck's cards are the run's own"), StartRun(11, EStarterDeck::Samurai).Deck[0].Id, FString(TEXT("p0.sam-x1-2S")));

	// RecordDuel: a win opens the cashier at once; nothing to pick.
	FRunState Run = StartRun(7, EStarterDeck::Samurai);
	WinTable(Run);
	TestTrue(TEXT("a win -> the cashier"), Run.Phase == EPhase::Shop);
	TestEqual(TEXT("3 cards"), Run.Offers.Num(), 3);
	TestEqual(TEXT("2 packs"), Run.Packs.Num(), 2);
	TestTrue(TEXT("a talisman"), Run.TalismanOffer != ETalisman::None);
	TestEqual(TEXT("no free card"), Run.Deck.Num(), 52);
	TestEqual(TEXT("nothing on show"), Run.PickOffer.Num(), 0);
	TestEqual(TEXT("the cashier's 8 cards are the only ones made"), Run.Serial, 52 + 3 + 2 + 3);
	TestFalse(TEXT("no pick at the cashier"), PickCard(Run, 0));
	TestEqual(TEXT("no auto pick"), AutoPickIndex(Run), static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("nor a pick by it"), AutoPick(Run));
	FRunState Lost = StartRun(3);
	EnterNode(Lost);
	FState L = MakeDuel(Lost);
	L.Winner = 1;
	RecordDuel(Lost, L, 0, -1);
	TestTrue(TEXT("a loss -> defeat, nothing on show"), Lost.Phase == EPhase::Defeat && Lost.PickOffer.Num() == 0);

	// Every rival plays its full themed deck; the burn needs more than 20 cards.
	FRunState R = StartRun(7, EStarterDeck::Samurai);
	for (int32 N = 0; N < NumNodes(); ++N)
	{
		R.Node = N;
		TestEqual(*FString::Printf(TEXT("table %d: the full deck"), N + 1), RivalDeck(R).Num(), 52);
		TestEqual(*FString::Printf(TEXT("table %d: no cut"), N + 1), RivalDeckSize(N), 0);
	}
	Run.Tokens = 50;
	Run.Deck.SetNum(21);
	TestTrue(TEXT("21 cards burn"), CanBurn(Run));
	Run.Deck.SetNum(20);
	TestFalse(TEXT("20 don't"), CanBurn(Run));

	// The whole run still ends on the summary or a loss, never between.
	for (uint32 Seed = 1; Seed <= 5; ++Seed)
	{
		const FRunSim Sim = SimulateRun(Seed);
		TestTrue(*FString::Printf(TEXT("seed %u ends (%s)"), Seed, *PhaseName(Sim.EndPhase)), Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2DraftFlow, "Warlok.Core.RunV2.Run.TheDraftFillsTheDeckThenTheMapComesUp", WRV2_TEST_FLAGS)
bool FWRV2DraftFlow::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GStartDeck = 15;
	FRunState Run = StartRun(42, EStarterDeck::Samurai);
	TestTrue(TEXT("the draft first"), Run.Phase == EPhase::Draft);
	TestEqual(TEXT("an empty deck"), Run.Deck.Num(), 0);
	TestTrue(TEXT("a run is on while its deck is empty (saves and menus)"), IsRunActive(Run));
	TestTrue(TEXT("the deck pick picks the look"), Run.Starter == EStarterDeck::Samurai);
	TestEqual(TEXT("chips"), Run.Tokens, StartTokens());
	TestEqual(TEXT("4 on show"), Run.PickOffer.Num(), 4);
	TestEqual(TEXT("15 picks"), DraftLength(Run), 15);
	TestEqual(TEXT("its words"), PickLabel(Run), FString(TEXT("PICK 1 \u00B7 1 / 15")));
	EnterNode(Run);
	TestTrue(TEXT("no table while drafting"), Run.Phase == EPhase::Draft);
	TestFalse(TEXT("no card past the last"), PickCard(Run, 4));
	TestFalse(TEXT("nor before the first"), PickCard(Run, -1));
	TestEqual(TEXT("nothing taken"), Run.Deck.Num(), 0);
	for (int32 Pick = 1; Pick <= 15; ++Pick)
	{
		TestEqual(*FString::Printf(TEXT("pick %d: the round"), Pick), DraftRoundOnShow(Run), Pick);
		TestEqual(*FString::Printf(TEXT("pick %d: the words"), Pick), PickLabel(Run), FString::Printf(TEXT("PICK 1 \u00B7 %d / 15"), Pick));
		if (!TestEqual(*FString::Printf(TEXT("pick %d: 4 on show"), Pick), Run.PickOffer.Num(), 4)) { return false; }
		const int32 I = Pick % 4;
		const FCard Took = Run.PickOffer[I];
		if (!TestTrue(*FString::Printf(TEXT("pick %d"), Pick), PickCard(Run, I))) { return false; }
		TestTrue(*FString::Printf(TEXT("pick %d: into the deck"), Pick), Run.Deck.Num() == Pick && Run.Deck.Last().Id == Took.Id);
		TestEqual(*FString::Printf(TEXT("pick %d: picks made"), Pick), Run.DraftRound, Pick);
		TestTrue(*FString::Printf(TEXT("pick %d: what comes next"), Pick), Pick < 15 ? Run.Phase == EPhase::Draft : Run.Phase == EPhase::Map);
	}
	TestTrue(TEXT("Draft -> Map"), Run.Phase == EPhase::Map);
	TestEqual(TEXT("the deck drafted"), Run.Deck.Num(), 15);
	TestEqual(TEXT("nothing on show"), Run.PickOffer.Num(), 0);
	TestEqual(TEXT("no words"), PickLabel(Run), FString());
	TestEqual(TEXT("no round"), DraftRoundOnShow(Run), 0);
	TestEqual(TEXT("the draft's length kept"), DraftLength(Run), 15);
	TestFalse(TEXT("no pick on the map"), PickCard(Run, 0));
	TSet<FString> DeckIds;
	for (const FCard& Cd : Run.Deck)
	{
		DeckIds.Add(Cd.Id);
		TestTrue(*FString::Printf(TEXT("%s: a run card's id"), *Cd.Id), Cd.Id.StartsWith(TEXT("p0.sam-x")) && Cd.Id.EndsWith(Face(Cd)));
		TestTrue(*FString::Printf(TEXT("%s: a Samurai card"), *Cd.Id), WarlokMonsters::DeckOfCard(Cd) == WarlokMonsters::EDeck::Samurai);
	}
	TestEqual(TEXT("unique ids"), DeckIds.Num(), 15);
	EnterNode(Run);
	TestTrue(TEXT("then the first table"), Run.Phase == EPhase::Duel);
	const FState Duel = MakeDuel(Run);
	TestEqual(TEXT("the duel deals the 15"), Duel.Players[0].Hand.Num() + Duel.Players[0].Deck.Num(), 15);

	// The House Standard's look: classic ids ("p0-x3-5H").
	FRunState Plain = StartRun(42);
	DraftAll(Plain, EDraftWay::Auto);
	TestTrue(TEXT("the House Standard drafts plain cards"), Plain.Deck.Num() == 15 && Plain.Deck[0].Id.StartsWith(TEXT("p0-x"))
		&& WarlokMonsters::DeckOfCard(Plain.Deck[0]) == WarlokMonsters::EDeck::None);
	// One pick; other offers; 52 is no draft.
	GStartDeck = 1;
	FRunState One = StartRun(42);
	TestTrue(TEXT("a one-pick draft"), One.Phase == EPhase::Draft && PickCard(One, 0) && One.Phase == EPhase::Map && One.Deck.Num() == 1);
	GStartDeck = 15;
	for (const int32 Offer : { 2, 6 })
	{
		GDraftOffer = Offer;
		FRunState O = StartRun(9);
		const FDraftLog Log = DraftAll(O, EDraftWay::First);
		bool bSize = Log.Offers.Num() == 15;
		for (const TArray<FCard>& Shown : Log.Offers) { bSize &= Shown.Num() == Offer; }
		TestTrue(*FString::Printf(TEXT("%d on show, every round"), Offer), bSize && O.Deck.Num() == 15);
	}
	GDraftOffer = 4;
	GStartDeck = 52;
	TestTrue(TEXT("52: no draft"), StartRun(42).Phase == EPhase::Map);
	// A draft longer than the pool ends when it runs dry: 48 numbers; with the three royals, 51.
	GStartDeck = 51;
	FRunState Dry = StartRun(5);
	DraftAll(Dry, EDraftWay::NoRoyals);
	TestTrue(*FString::Printf(TEXT("no royal: the 48 numbers, then the map (%d cards)"), Dry.Deck.Num()), Dry.Phase == EPhase::Map && Dry.Deck.Num() == 48);
	FRunState Full = StartRun(5);
	DraftAll(Full, EDraftWay::Royals);
	TestTrue(*FString::Printf(TEXT("every royal: 51 (%d cards)"), Full.Deck.Num()), Full.Phase == EPhase::Map && Full.Deck.Num() == 51);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2DraftSeed, "Warlok.Core.RunV2.Run.TheSameSeedAndPicksShowTheSameCards", WRV2_TEST_FLAGS)
bool FWRV2DraftSeed::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GStartDeck = 15;
	int32 Differ = 0;
	for (uint32 Seed = 1; Seed <= 20; ++Seed)
	{
		for (const EDraftWay Way : { EDraftWay::Auto, EDraftWay::First, EDraftWay::Last })
		{
			FRunState A = StartRun(Seed, EStarterDeck::Dragons);
			FRunState B = StartRun(Seed, EStarterDeck::Dragons);
			const FDraftLog LA = DraftAll(A, Way);
			const FDraftLog LB = DraftAll(B, Way);
			bool bSame = LA.Offers.Num() == 15 && LB.Offers.Num() == 15;
			for (int32 r = 0; bSame && r < LA.Offers.Num(); ++r) { bSame = SameCards(LA.Offers[r], LB.Offers[r]); }
			TestTrue(*FString::Printf(TEXT("seed %u, %s: the same cards every round, the same deck"), Seed, WayName(Way)), bSame && SameCards(A.Deck, B.Deck));
			// The look is presentation only: the House Standard sees the same faces.
			FRunState P = StartRun(Seed);
			const FDraftLog LP = DraftAll(P, Way);
			bool bFaces = LP.Offers.Num() == LA.Offers.Num();
			for (int32 r = 0; bFaces && r < LP.Offers.Num(); ++r) { bFaces = Faces(LP.Offers[r]) == Faces(LA.Offers[r]); }
			TestTrue(*FString::Printf(TEXT("seed %u, %s: the look doesn't change the cards"), Seed, WayName(Way)), bFaces);
		}
		Differ += Faces(StartRun(Seed).PickOffer) != Faces(StartRun(Seed + 1000).PickOffer) ? 1 : 0;
	}
	TestTrue(*FString::Printf(TEXT("another seed, another draft (%d of 20 first rounds differ)"), Differ), Differ >= 18);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Pool, "Warlok.Core.RunV2.Run.TheDraftShowsRanks2To7AndARoyalInRounds5_10And15", WRV2_TEST_FLAGS)
bool FWRV2Pool::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GStartDeck = 15;
	int32 Bad = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	int32 MostRoyals[5] = {}, FewestRoyals[5] = { 99, 99, 99, 99, 99 };
	for (uint32 Seed = 1; Seed <= 60; ++Seed)
	{
		for (int32 w = 0; w < 5; ++w)
		{
			const EDraftWay Way = GWays[w];
			FRunState Run = StartRun(Seed * 7u, EStarterDeck::Arcane);
			const FDraftLog Log = DraftAll(Run, Way);
			const FString At = FString::Printf(TEXT("seed %u, %s"), Seed * 7u, WayName(Way));
			if (Log.Offers.Num() != 15 || Run.Phase != EPhase::Map || Run.Deck.Num() != 15) { Fail(At + TEXT(": not 15 rounds to the map")); continue; }
			for (int32 r = 0; r < Log.Offers.Num(); ++r)
			{
				const TArray<FCard>& Shown = Log.Offers[r];
				const TArray<FCard>& Deck = Log.DeckBefore[r];
				const int32 Round = r + 1;
				const FString Where = FString::Printf(TEXT("%s, round %d [%s]"), *At, Round, *Faces(Shown));
				if (Shown.Num() != 4) { Fail(Where + TEXT(": not 4 on show")); }
				int32 RoyalsShown = 0;
				TSet<FString> Seen;
				for (const FCard& Cd : Shown)
				{
					const bool bNumber = Cd.Rank >= 2 && Cd.Rank <= 7, bRoyal = Cd.Rank >= 11 && Cd.Rank <= 13;
					if (!bNumber && !bRoyal) { Fail(Where + TEXT(": ") + Face(Cd) + TEXT(" isn't in the pool (2-7, J, Q, K)")); }
					RoyalsShown += bRoyal ? 1 : 0;
					bool bAgain = false;
					Seen.Add(Face(Cd), &bAgain);
					if (bAgain) { Fail(Where + TEXT(": ") + Face(Cd) + TEXT(" twice")); }
					if (CountFace(Deck, Cd.Rank, Cd.Suit) >= (bRoyal ? 1 : 2)) { Fail(Where + TEXT(": ") + Face(Cd) + TEXT(" left the pool")); }
					if (Deck.ContainsByPredicate([&Cd](const FCard& D) { return D.Id == Cd.Id; })) { Fail(Where + TEXT(": an id already in the deck")); }
				}
				const int32 WantRoyals = (Round == 5 || Round == 10 || Round == 15) ? 1 : 0;
				if (RoyalsShown != WantRoyals) { Fail(FString::Printf(TEXT("%s: %d royals, not %d"), *Where, RoyalsShown, WantRoyals)); }
			}
			int32 Royals = 0;
			TSet<FString> DeckIds;
			for (const FCard& Cd : Run.Deck)
			{
				Royals += Cd.Rank >= 11 ? 1 : 0;
				DeckIds.Add(Cd.Id);
				if (CountFace(Run.Deck, Cd.Rank, Cd.Suit) > (Cd.Rank >= 11 ? 1 : 2)) { Fail(At + TEXT(": more copies of ") + Face(Cd) + TEXT(" than the pool has")); }
			}
			if (DeckIds.Num() != Run.Deck.Num()) { Fail(At + TEXT(": ids not unique")); }
			MostRoyals[w] = FMath::Max(MostRoyals[w], Royals);
			FewestRoyals[w] = FMath::Min(FewestRoyals[w], Royals);
		}
	}
	TestEqual(TEXT("at most three royals a deck"), FMath::Max(FMath::Max(MostRoyals[0], MostRoyals[1]), FMath::Max(MostRoyals[2], FMath::Max(MostRoyals[3], MostRoyals[4]))), 3);
	TestTrue(TEXT("taking every royal shown makes three"), MostRoyals[3] == 3 && FewestRoyals[3] == 3);
	TestEqual(TEXT("taking none makes none"), MostRoyals[4], 0);
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Packs, "Warlok.Core.RunV2.Run.FromRound2APackHoldsAPairAndTheMainSuit", WRV2_TEST_FLAGS)
bool FWRV2Packs::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GStartDeck = 15;
	int32 Bad = 0, Rounds = 0, NoPairLeft = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	for (uint32 Seed = 1; Seed <= 60; ++Seed)
	{
		for (const EDraftWay Way : GWays)
		{
			FRunState Run = StartRun(Seed * 13u);
			const FDraftLog Log = DraftAll(Run, Way);
			for (int32 r = 1; r < Log.Offers.Num(); ++r) // from round 2
			{
				const TArray<FCard>& Shown = Log.Offers[r];
				const TArray<FCard>& Deck = Log.DeckBefore[r];
				const FString Where = FString::Printf(TEXT("seed %u, %s, round %d [%s] for [%s]"), Seed * 13u, WayName(Way), r + 1, *Faces(Shown), *Faces(Deck));
				++Rounds;
				// A card that pairs one in the deck, whenever the pool still has one.
				const bool bPairs = Shown.ContainsByPredicate([&Deck](const FCard& Cd) { return Deck.ContainsByPredicate([&Cd](const FCard& D) { return D.Rank == Cd.Rank; }); });
				bool bPairLeft = false;
				for (const FCard& D : Deck)
				{
					for (const ESuit S : GSuits) { bPairLeft |= D.Rank >= 2 && D.Rank <= 7 && CountFace(Deck, D.Rank, S) < 2; }
				}
				NoPairLeft += bPairLeft ? 0 : 1;
				if (bPairLeft && !bPairs) { Fail(Where + TEXT(": no card that pairs")); }
				// And one of the deck's main suit.
				const ESuit Main = MostHeld(Deck);
				bool bMainLeft = false;
				for (int32 Rank = 2; Rank <= 7; ++Rank) { bMainLeft |= CountFace(Deck, Rank, Main) < 2; }
				if (bMainLeft && !Shown.ContainsByPredicate([Main](const FCard& Cd) { return Cd.Suit == Main; }))
				{
					Fail(FString::Printf(TEXT("%s: none of the main suit (%c)"), *Where, WarlokCore::SuitLetter(Main)));
				}
			}
		}
	}
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 %d draft rounds from round 2 checked (%d with no pairing card left)"), Rounds, NoPairLeft));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2AutoPick, "Warlok.Core.RunV2.Run.TheAutoPickScoresLikeTheWebDraft", WRV2_TEST_FLAGS)
bool FWRV2AutoPick::RunTest(const FString&)
{
	const FRunSwitches Keep;
	// The web's draftDeck picker: a pair +6, a third +3, a fourth -2; a royal +5; the main suit +2; 0.6 a rank above 2.
	TestEqual(TEXT("a card that pairs (5D: 7.8) over higher ones"), AutoPickIndex(Picking({ TEXT("5S") }, { TEXT("7H"), TEXT("5D"), TEXT("3S"), TEXT("6C") })), 1);
	TestEqual(TEXT("a main-suit 7 (5.0) over a third 5 (4.8); a tie in suits goes to spades"), AutoPickIndex(Picking({ TEXT("5S"), TEXT("5H") }, { TEXT("5D"), TEXT("7S") })), 1);
	TestEqual(TEXT("a fourth is worth less than a 2"), AutoPickIndex(Picking({ TEXT("5S"), TEXT("5H"), TEXT("5D") }, { TEXT("5C"), TEXT("2D") })), 1);
	TestEqual(TEXT("a royal (5) over a 7 (3)"), AutoPickIndex(Picking({ TEXT("5S") }, { TEXT("7D"), TEXT("KH") })), 1);
	TestEqual(TEXT("an empty deck has no main suit: a tie, the first"), AutoPickIndex(Picking({}, { TEXT("4S"), TEXT("4H"), TEXT("3C") })), 0);
	TestEqual(TEXT("the main suit breaks it"), AutoPickIndex(Picking({ TEXT("2H") }, { TEXT("4S"), TEXT("4H") })), 1);
	TestEqual(TEXT("the free pick scores alike"), AutoPickIndex(Picking({ TEXT("5S") }, { TEXT("9H"), TEXT("5D") }, EPhase::Reward)), 1);
	TestEqual(TEXT("nothing on show"), AutoPickIndex(Picking({ TEXT("5S") }, {})), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("not picking"), AutoPickIndex(Picking({ TEXT("5S") }, { TEXT("5D") }, EPhase::Map)), static_cast<int32>(INDEX_NONE));
	FRunState OnMap = Picking({ TEXT("5S") }, { TEXT("5D") }, EPhase::Map);
	TestFalse(TEXT("no pick on the map"), AutoPick(OnMap));
	TestEqual(TEXT("the map's deck untouched"), OnMap.Deck.Num(), 1);

	// An auto-drafted deck is built round pairs: the second round always holds one, and the picker takes it.
	GStartDeck = 15;
	int32 Pairs = 0, Fewest = 99, Most = 0;
	for (uint32 Seed = 1; Seed <= 50; ++Seed)
	{
		FRunState Run = StartRun(Seed);
		DraftAll(Run, EDraftWay::Auto);
		TMap<int32, int32> ByRank;
		for (const FCard& Cd : Run.Deck) { ++ByRank.FindOrAdd(Cd.Rank); }
		int32 P = 0;
		for (const TPair<int32, int32>& KV : ByRank) { P += KV.Value >= 2 ? 1 : 0; }
		Pairs += P;
		Fewest = FMath::Min(Fewest, P);
		Most = FMath::Max(Most, P);
	}
	TestTrue(*FString::Printf(TEXT("every auto-drafted deck holds a pair (fewest %d)"), Fewest), Fewest >= 1);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 auto-drafted 15s, seeds 1-50: %.1f ranks held twice or more (%d to %d)"), Pairs / 50.f, Fewest, Most));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Saves, "Warlok.Core.RunV2.Run.SavesKeepTheDraftAndTheFreePickAndOldSavesLoad", WRV2_TEST_FLAGS)
bool FWRV2Saves::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GStartDeck = 15;
	// The first round, the deck still empty: kept and back.
	FRunSave First;
	First.Run = StartRun(4242u, EStarterDeck::Undead);
	TArray<uint8> Bytes, Again;
	WriteRunSave(First, Bytes);
	FRunSave Back;
	if (!TestTrue(TEXT("the draft's first round reads back"), ReadRunSave(Bytes, Back))) { return false; }
	TestTrue(TEXT("a run on, its deck empty"), Back.Run.Phase == EPhase::Draft && Back.Run.Deck.Num() == 0 && IsRunActive(Back.Run));
	TestTrue(TEXT("the same cards on show"), SameCards(Back.Run.PickOffer, First.Run.PickOffer));

	// Seven picks in.
	FRunSave Mid = First;
	for (int32 i = 0; i < 7; ++i) { AutoPick(Mid.Run); }
	TestTrue(TEXT("seven in"), Mid.Run.Phase == EPhase::Draft && Mid.Run.Deck.Num() == 7 && Mid.Run.DraftRound == 7);
	WriteRunSave(Mid, Bytes);
	if (!TestTrue(TEXT("a draft seven picks in reads back"), ReadRunSave(Bytes, Back))) { return false; }
	WriteRunSave(Back, Again);
	TestTrue(TEXT("the copy writes the same bytes"), Again == Bytes);
	TestTrue(TEXT("phase"), Back.Run.Phase == EPhase::Draft);
	TestTrue(TEXT("deck"), SameCards(Back.Run.Deck, Mid.Run.Deck));
	TestTrue(TEXT("the cards on show"), SameCards(Back.Run.PickOffer, Mid.Run.PickOffer));
	TestEqual(TEXT("picks made"), Back.Run.DraftRound, 7);
	TestEqual(TEXT("picks in all"), Back.Run.DraftPicks, 15);
	TestEqual(TEXT("serial"), Back.Run.Serial, Mid.Run.Serial);
	TestTrue(TEXT("the look"), Back.Run.Starter == EStarterDeck::Undead);
	TestEqual(TEXT("the words"), PickLabel(Back.Run), FString(TEXT("PICK 1 \u00B7 8 / 15")));
	// The resumed draft goes on as the kept one did, even in a game without the v2 switches on: it keeps its 15 picks.
	GStartDeck = 52;
	DraftAll(Mid.Run, EDraftWay::Auto);
	DraftAll(Back.Run, EDraftWay::Auto);
	TestTrue(TEXT("both drafts end on the map with the same 15"), Mid.Run.Phase == EPhase::Map && Back.Run.Phase == EPhase::Map
		&& Back.Run.Deck.Num() == 15 && SameCards(Back.Run.Deck, Mid.Run.Deck));

	// The free pick after a win, kept and back, then the same cashier.
	GWinPick = 1;
	FRunSave Pick;
	Pick.Run = StartRun(99u, EStarterDeck::Golems);
	WinTable(Pick.Run);
	if (!TestTrue(TEXT("a free pick"), Pick.Run.Phase == EPhase::Reward)) { return false; }
	WriteRunSave(Pick, Bytes);
	if (!TestTrue(TEXT("the free pick reads back"), ReadRunSave(Bytes, Back))) { return false; }
	WriteRunSave(Back, Again);
	TestTrue(TEXT("the same bytes"), Again == Bytes);
	TestTrue(TEXT("on the free pick"), Back.Run.Phase == EPhase::Reward && SameCards(Back.Run.PickOffer, Pick.Run.PickOffer));
	TestTrue(TEXT("both pick"), PickCard(Pick.Run, 2) && PickCard(Back.Run, 2));
	bool bSameCashier = Back.Run.Phase == EPhase::Shop && Back.Run.Offers.Num() == Pick.Run.Offers.Num();
	for (int32 i = 0; bSameCashier && i < Back.Run.Offers.Num(); ++i) { bSameCashier = Back.Run.Offers[i].Card.Id == Pick.Run.Offers[i].Card.Id; }
	TestTrue(TEXT("the same cashier"), bSameCashier && Back.Run.TalismanOffer == Pick.Run.TalismanOffer);

	// A run kept before run v2 (version 3) still loads, its new fields at their defaults: version 4 only appends them.
	GWinPick = 0;
	FRunSave Old;
	Old.Run = StartRun(77u, EStarterDeck::Samurai);
	WinTable(Old.Run);
	TestTrue(TEXT("at the cashier"), Old.Run.Phase == EPhase::Shop);
	TArray<uint8> V3, V4;
	WriteRunSave(Old, V3, 3);
	WriteRunSave(Old, V4);
	TestEqual(TEXT("version 3 in its header"), static_cast<int32>(V3[4]), 3);
	// Playtest 13 (2026-11-28): version 5 appends the cashier's second talisman and its sold mark (5 bytes) to version 4's 12.
	TestEqual(TEXT("version 5 in the game's"), static_cast<int32>(V4[4]), 5);
	TestEqual(TEXT("versions 4 and 5 add 17 bytes: no cards on show, the round, the picks; the second talisman, its sold mark"), V4.Num() - V3.Num(), 17);
	{
		TArray<uint8> Four;
		WriteRunSave(Old, Four, 4);
		FRunSave Back4;
		TestEqual(TEXT("a version 4 save is 12 bytes more than version 3"), Four.Num() - V3.Num(), 12);
		TestTrue(TEXT("a version 4 save loads, no second talisman in it"), ReadRunSave(Four, Back4) && Back4.Run.Phase == EPhase::Shop
			&& Back4.Run.TalismanOffer2 == ETalisman::None && !Back4.Run.bTalisman2Sold);
	}
	FRunSave Back3;
	if (!TestTrue(TEXT("a version 3 save loads"), ReadRunSave(V3, Back3))) { return false; }
	TestTrue(TEXT("its cashier"), Back3.Run.Phase == EPhase::Shop && Back3.Run.Offers.Num() == 3 && Back3.Run.Deck.Num() == 52);
	TestTrue(TEXT("its new fields at their defaults"), Back3.Run.PickOffer.Num() == 0 && Back3.Run.DraftRound == 0 && Back3.Run.DraftPicks == 0);
	WriteRunSave(Back3, Again);
	TestTrue(TEXT("the run it was"), Again == V4);
	// With a duel in progress.
	FRunSave OldDuel = Old;
	LeaveShop(OldDuel.Run);
	EnterNode(OldDuel.Run);
	OldDuel.bHasDuel = true;
	OldDuel.Duel.Node = OldDuel.Run.Node;
	OldDuel.Duel.State = MakeDuel(OldDuel.Run);
	OldDuel.Duel.ActionCount = 3;
	OldDuel.DialogueLine = 1;
	WriteRunSave(OldDuel, V3, 3);
	FRunSave BackDuel;
	TestTrue(TEXT("a version 3 save with its duel loads"), ReadRunSave(V3, BackDuel) && BackDuel.bHasDuel && BackDuel.Duel.ActionCount == 3
		&& BackDuel.Duel.State.Pieces.Num() == OldDuel.Duel.State.Pieces.Num() && BackDuel.Duel.State.Players[0].Hand.Num() == OldDuel.Duel.State.Players[0].Hand.Num()
		&& BackDuel.DialogueLine == 1);
	// Versions this game doesn't read, and a phase it doesn't have.
	TArray<uint8> Bad = V4;
	Bad[4] = 2;
	TestFalse(TEXT("version 2"), ReadRunSave(Bad, Back));
	Bad[4] = 6;
	TestFalse(TEXT("version 6, one this game doesn't know yet"), ReadRunSave(Bad, Back));
	FRunSave Odd = Old;
	Odd.Run.Phase = static_cast<EPhase>(NumPhases);
	WriteRunSave(Odd, Bad);
	TestFalse(TEXT("a phase this game doesn't have"), ReadRunSave(Bad, Back));
	TestTrue(TEXT("the good one still reads"), ReadRunSave(V4, Back));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2WinPick, "Warlok.Core.RunV2.Run.AFreePickAfterEachWinThenTodaysCashier", WRV2_TEST_FLAGS)
bool FWRV2WinPick::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GWinPick = 1;
	const int32 WantLo[5] = { 4, 5, 6, 6, 6 }, WantHi[5] = { 9, 10, 14, 14, 14 };
	int32 SeenLo[5] = { 99, 99, 99, 99, 99 }, SeenHi[5] = {};
	int32 Royals = 0, Aces = 0, Bad = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	for (uint32 Seed = 1; Seed <= 30; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Golems);
		FRunState Twin = StartRun(Seed, EStarterDeck::Golems);  // the same picks: the same cards on show
		FRunState Today = StartRun(Seed, EStarterDeck::Golems); // no free pick: today's cashier, to compare
		for (int32 N = 0; N < NumNodes() - 1; ++N)
		{
			const FString At = FString::Printf(TEXT("seed %u table %d"), Seed, N + 1);
			WinTable(Run);
			WinTable(Twin);
			GWinPick = 0;
			WinTable(Today);
			GWinPick = 1;
			if (!TestTrue(*(At + TEXT(": a win -> the free pick")), Run.Phase == EPhase::Reward)) { return false; }
			TestEqual(*(At + TEXT(": 4 on show")), Run.PickOffer.Num(), 4);
			TestEqual(*(At + TEXT(": the words")), PickLabel(Run), FString(TEXT("PICK 1 \u00B7 FREE")));
			TestTrue(*(At + TEXT(": the cashier not open yet")), Run.Offers.Num() == 0 && Run.Packs.Num() == 0 && Run.TalismanOffer == ETalisman::None);
			TestFalse(*(At + TEXT(": nothing to buy")), BuyOffer(Run, 0) || BuyPack(Run, 0) || Reroll(Run) || CanBurn(Run) || BuyTalisman(Run));
			LeaveShop(Run);
			EnterNode(Run);
			TestTrue(*(At + TEXT(": the pick first")), Run.Phase == EPhase::Reward);
			TestTrue(*(At + TEXT(": the same seed and table, the same cards")), SameCards(Run.PickOffer, Twin.PickOffer));
			int32 Lo = 0, Hi = 0;
			WinPickRanks(N, Lo, Hi);
			if (Lo != WantLo[N] || Hi != WantHi[N]) { Fail(FString::Printf(TEXT("%s: ranks %d-%d"), *At, Lo, Hi)); }
			TSet<FString> Seen;
			for (const FCard& Cd : Run.PickOffer)
			{
				if (Cd.Rank < WantLo[N] || Cd.Rank > WantHi[N]) { Fail(At + TEXT(": ") + Face(Cd) + TEXT(" outside its ranks")); }
				bool bAgain = false;
				Seen.Add(Face(Cd), &bAgain);
				if (bAgain) { Fail(At + TEXT(": ") + Face(Cd) + TEXT(" twice")); }
				if (!Cd.Id.StartsWith(TEXT("p0.gol-x")) || Run.Deck.Contains(Cd)) { Fail(At + TEXT(": ") + Cd.Id + TEXT(" isn't a new run card")); }
				SeenLo[N] = FMath::Min(SeenLo[N], Cd.Rank);
				SeenHi[N] = FMath::Max(SeenHi[N], Cd.Rank);
				Royals += N >= 2 && Cd.Rank >= 11 ? 1 : 0;
				Aces += Cd.Rank == 14 ? 1 : 0;
			}
			const int32 Index = static_cast<int32>(Seed % 4);
			const FCard Took = Run.PickOffer[Index];
			const int32 Cards = Run.Deck.Num();
			TestTrue(*(At + TEXT(": picked")), PickCard(Run, Index) && PickCard(Twin, Index));
			TestTrue(*(At + TEXT(": Reward -> the cashier")), Run.Phase == EPhase::Shop);
			TestTrue(*(At + TEXT(": the card in the deck")), Run.Deck.Num() == Cards + 1 && Run.Deck.Contains(Took) && Run.PickOffer.Num() == 0);
			TestFalse(*(At + TEXT(": one pick")), PickCard(Run, 0));
			// Today's cashier: the same cards, packs and talisman as a run with no free pick.
			bool bToday = Today.Phase == EPhase::Shop && Run.Offers.Num() == Today.Offers.Num() && Run.Packs.Num() == Today.Packs.Num()
				&& Run.TalismanOffer == Today.TalismanOffer && Run.Rerolls == 0 && Run.Tokens == Today.Tokens;
			for (int32 i = 0; bToday && i < Run.Offers.Num(); ++i)
			{
				bToday = Face(Run.Offers[i].Card) == Face(Today.Offers[i].Card) && Run.Offers[i].Price == Today.Offers[i].Price && !Run.Offers[i].bSold;
			}
			for (int32 i = 0; bToday && i < Run.Packs.Num(); ++i)
			{
				bToday = Run.Packs[i].Name == Today.Packs[i].Name && Faces(Run.Packs[i].Cards) == Faces(Today.Packs[i].Cards) && Run.Packs[i].Price == Today.Packs[i].Price;
			}
			if (!bToday) { Fail(At + TEXT(": not today's cashier")); }
			LeaveShop(Run);
			LeaveShop(Twin);
			LeaveShop(Today);
		}
		// The boss's win ends the run: no pick.
		WinTable(Run);
		TestTrue(*FString::Printf(TEXT("seed %u: the boss's win -> the summary"), Seed), Run.Phase == EPhase::Summary && Run.PickOffer.Num() == 0);
	}
	for (int32 N = 0; N < 5; ++N)
	{
		TestTrue(*FString::Printf(TEXT("after table %d: ranks %d-%d shown (%d-%d)"), N + 1, WantLo[N], WantHi[N], SeenLo[N], SeenHi[N]), SeenLo[N] == WantLo[N] && SeenHi[N] == WantHi[N]);
	}
	TestTrue(*FString::Printf(TEXT("from table 3, royals among them (%d, %d Aces)"), Royals, Aces), Royals > 0 && Aces > 0);
	// From the seed and the table: the look changes the ids, never the cards.
	FRunState A = StartRun(5), B = StartRun(5, EStarterDeck::Undead);
	WinTable(A);
	WinTable(B);
	TestEqual(TEXT("the same cards for another look"), Faces(A.PickOffer), Faces(B.PickOffer));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RivalDecks, "Warlok.Core.RunV2.Run.RivalDecksAreCutToTheirLowestCardsByTable", WRV2_TEST_FLAGS)
bool FWRV2RivalDecks::RunTest(const FString&)
{
	const FRunSwitches Keep;
	const FString Sizes = TEXT("20 24 28 32 36 52");
	GRivalDeckSizes = Sizes;
	const int32 Want[6] = { 20, 24, 28, 32, 36, 52 };
	for (const EStarterDeck Look : { EStarterDeck::Standard, EStarterDeck::Samurai })
	{
		FRunState Run = StartRun(7, Look);
		for (int32 N = 0; N < NumNodes(); ++N)
		{
			Run.Node = N;
			const FString At = FString::Printf(TEXT("%s, table %d (%s)"), *StarterDeckName(Look), N + 1, *StarterDeckName(RivalDeckKind(N)));
			TestEqual(*(At + TEXT(": its size")), RivalDeckSize(N), Want[N]);
			const TArray<FCard> Cut = RivalDeck(Run);
			TestEqual(*(At + TEXT(": the cut deck")), Cut.Num(), Want[N]);
			GRivalDeckSizes.Reset();
			const TArray<FCard> Full = RivalDeck(Run);
			GRivalDeckSizes = Sizes;
			TestEqual(*(At + TEXT(": the full deck")), Full.Num(), 52);
			// In the full deck's order, and its lowest cards: none left out is below one kept (rank, then spades, hearts, diamonds, clubs).
			int32 From = 0;
			bool bInOrder = true;
			for (const FCard& Cd : Cut)
			{
				while (From < Full.Num() && Full[From].Id != Cd.Id) { ++From; }
				bInOrder &= From < Full.Num();
				++From;
			}
			TestTrue(*(At + TEXT(": the deck's order kept")), bInOrder);
			TSet<FString> Kept;
			int32 MaxKept = -1, MinLeft = MAX_int32, Royals = 0, LowRank = 99;
			for (const FCard& Cd : Cut)
			{
				Kept.Add(Cd.Id);
				MaxKept = FMath::Max(MaxKept, Cd.Rank * 4 + static_cast<int32>(Cd.Suit));
				Royals += Cd.Rank >= 11 ? 1 : 0;
				LowRank = FMath::Min(LowRank, Cd.Rank);
			}
			for (const FCard& Cd : Full)
			{
				if (!Kept.Contains(Cd.Id)) { MinLeft = FMath::Min(MinLeft, Cd.Rank * 4 + static_cast<int32>(Cd.Suit)); }
			}
			TestTrue(*(At + TEXT(": the lowest kept")), MaxKept <= MinLeft);
			TestEqual(*(At + TEXT(": unique ids")), Kept.Num(), Cut.Num());
			const FState Duel = MakeDuel(Run);
			TestEqual(*(At + TEXT(": the duel deals it")), Duel.Players[1].Hand.Num() + Duel.Players[1].Deck.Num(), Want[N]);
			if (Look == EStarterDeck::Standard)
			{
				AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 %s: %d cards, ranks %d-%d, %d royals"), *At, Cut.Num(), LowRank, MaxKept / 4, Royals));
			}
		}
	}
	// The web's cutDeck, card for card.
	const TArray<FCard> Classic = WarlokCore::MakeDeck(TEXT("p1"));
	TArray<int32> Ranks;
	for (const FCard& Cd : CutDeck(Classic, 20)) { Ranks.Add(Cd.Rank); }
	Ranks.Sort();
	TestEqual(TEXT("20 of the classic 52: the 2s to the 6s"), FString::JoinBy(Ranks, TEXT(" "), [](int32 R) { return FString::FromInt(R); }),
		FString(TEXT("2 2 2 2 3 3 3 3 4 4 4 4 5 5 5 5 6 6 6 6")));
	TestEqual(TEXT("six: ties broken spades, hearts, diamonds, clubs, kept in the deck's order"), Ids(CutDeck(Classic, 6)), FString(TEXT("p1-2S p1-3S p1-2H p1-3H p1-2D p1-2C")));
	TestEqual(TEXT("two copies of a card: the first in the deck first"), Ids(CutDeck(ThemedDeck(EStarterDeck::TwinSuits, TEXT("p1")), 3)), FString(TEXT("p1-2H p1-2D p1-2Hb")));
	TestEqual(TEXT("0 keeps the deck"), CutDeck(Classic, 0).Num(), 52);
	TestEqual(TEXT("as many as the deck keeps it"), Ids(CutDeck(Classic, 52)), Ids(Classic));
	TestEqual(TEXT("more than the deck keeps it"), CutDeck(Classic, 60).Num(), 52);
	// A missing number, or 0, keeps the full deck; the empty switch is today.
	FRunState R = StartRun(7);
	GRivalDeckSizes = TEXT("20");
	TestTrue(TEXT("one number: the first table only"), RivalDeckSize(0) == 20 && RivalDeckSize(1) == 0);
	R.Node = 1;
	TestEqual(TEXT("a missing number: the full deck"), RivalDeck(R).Num(), 52);
	GRivalDeckSizes = TEXT("0 99");
	R.Node = 0;
	TestEqual(TEXT("0: the full deck"), RivalDeck(R).Num(), 52);
	R.Node = 1;
	TestEqual(TEXT("more than the deck: the full deck"), RivalDeck(R).Num(), 52);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Burn, "Warlok.Core.RunV2.Run.TheBurnNeedsMoreThanBurnAboveCards", WRV2_TEST_FLAGS)
bool FWRV2Burn::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunState Run = StartRun(7);
	WinTable(Run);
	if (!TestTrue(TEXT("at the cashier"), Run.Phase == EPhase::Shop)) { return false; }
	Run.Tokens = 50;
	Run.Deck.SetNum(21);
	TestTrue(TEXT("today: 21 cards burn"), CanBurn(Run));
	Run.Deck.SetNum(20);
	TestFalse(TEXT("today: 20 don't"), CanBurn(Run));
	GBurnAbove = 12;
	TestTrue(TEXT("v2: 20 burn"), CanBurn(Run));
	Run.Deck.SetNum(13);
	TestTrue(TEXT("v2: 13 burn"), CanBurn(Run));
	const FCard First = Run.Deck[0];
	TestTrue(TEXT("v2: burned"), BurnCard(Run, First.Suit, First.Rank));
	TestEqual(TEXT("12 left"), Run.Deck.Num(), 12);
	Run.BurnNode = -1; // as at the next cashier
	TestFalse(TEXT("v2: 12 don't"), CanBurn(Run));
	TestFalse(TEXT("nor does a burn"), BurnCard(Run, Run.Deck[0].Suit, Run.Deck[0].Rank));
	TestEqual(TEXT("still 12"), Run.Deck.Num(), 12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2Sim, "Warlok.Core.RunV2.Run.AWholeV2RunPlaysToItsEnd", WRV2_TEST_FLAGS)
bool FWRV2Sim::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2();
	// The auto picks through the draft, the duels (AI vs AI), the free picks and the cashiers, as -WarlokRunAutoPlay plays it.
	auto Series = [this](const TCHAR* What)
	{
		int32 Wins = 0, Tables = 0, Deck = 0, Turns = 0, Duels = 0;
		int32 Cleared[7] = {};
		const int32 Drafted = StartDraftPicks() > 0 ? StartDraftPicks() : 52; // the draft's picks (13 by rank), or the starter's 52
		for (uint32 Seed = 1; Seed <= 40; ++Seed)
		{
			const FRunSim S = SimulateRun(Seed);
			const FString At = FString::Printf(TEXT("%s, seed %u"), What, Seed);
			TestTrue(*FString::Printf(TEXT("%s: ends on the summary or a loss, not %s"), *At, *PhaseName(S.EndPhase)), S.EndPhase == EPhase::Summary || S.EndPhase == EPhase::Defeat);
			TestTrue(*(At + TEXT(": won is the summary")), S.bWon == (S.EndPhase == EPhase::Summary));
			const int32 FreePicks = GWinPick > 0 ? FMath::Min(S.NodesCleared, NumNodes() - 1) : 0;
			TestTrue(*FString::Printf(TEXT("%s: the %d drafted and a free card a win (%d cards, %d tables)"), *At, Drafted, S.DeckSize, S.NodesCleared),
				S.DeckSize >= Drafted + FreePicks);
			Wins += S.bWon ? 1 : 0;
			Tables += S.NodesCleared;
			Deck += S.DeckSize;
			++Cleared[FMath::Clamp(S.NodesCleared, 0, 6)];
			for (int32 n = 0; n < FMath::Min(S.NodesCleared + 1, NumNodes()); ++n) { Turns += S.DuelTurns[n]; ++Duels; }
		}
		AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 %s, seeds 1-40: runs won %d/40, tables cleared %.2f a run (0..6: %d %d %d %d %d %d %d), %.1f turns a duel, the deck ends on %.1f"),
			What, Wins, Tables / 40.f, Cleared[0], Cleared[1], Cleared[2], Cleared[3], Cleared[4], Cleared[5], Cleared[6], Turns / FMath::Max(1.f, (float)Duels), Deck / 40.f));
	};
	Series(TEXT("the run's v2 switches"));
	// With the duel's v2 numbers too (`warlok.Preset v2`, where this game has it): all of v2, AI vs AI. "today" puts the duel's back.
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	if (IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr)
	{
		Cmd->Execute({ TEXT("v2") }, nullptr, *GLog);
		ON_SCOPE_EXIT { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); };
		Series(TEXT("all of v2 (warlok.Preset v2)"));
	}
	else
	{
		AddInfo(TEXT("WARLOK_RUNV2 no warlok.Preset in this build: the duel's v2 numbers not tried"));
	}
	return true;
}

// ---------- Playtest 4: the draft by rank (GDraftByRank, GDraftSuitCap; Justin, 2026-11-26) ----------

/** Justin's order, in his words (Playtest 4: "Should give someone 1 of each A, 2, 3, 4, 5, 6, 7, 8, 9, 10, J, Q, K"). */
static TArray<FString> JustinsRanks()
{
	TArray<FString> Out;
	FString(TEXT("A, 2, 3, 4, 5, 6, 7, 8, 9, 10, J, Q, K")).ParseIntoArray(Out, TEXT(", "));
	return Out;
}

/** "A, 2, 3": the cards' ranks, in their order. */
static FString RankLine(const TArray<FCard>& Cards) { return FString::JoinBy(Cards, TEXT(", "), [](const FCard& Cd) { return WarlokCore::RankLabel(Cd.Rank); }); }

/** How many of each suit the cards hold: spades, hearts, diamonds, clubs. */
struct FSuitCount
{
	int32 N[4] = {};
	explicit FSuitCount(const TArray<FCard>& Cards) { for (const FCard& Cd : Cards) { ++N[static_cast<int32>(Cd.Suit) & 3]; } }
	int32 Most() const { return FMath::Max(FMath::Max(N[0], N[1]), FMath::Max(N[2], N[3])); }
	int32 Fewest() const { return FMath::Min(FMath::Min(N[0], N[1]), FMath::Min(N[2], N[3])); }
};

/** Ways to draft by rank: the auto picks, the first card on show, the last, or one at random from the seed (a round's cards are one
 *  rank, so the royal ways above are the first card's). */
static constexpr int32 NumByRankWays = 4;
static int32 PickByRank(int32 Way, uint32 Seed, const FRunState& R)
{
	switch (Way)
	{
	case 0: return AutoPickIndex(R);
	case 1: return 0;
	case 2: return R.PickOffer.Num() - 1;
	default: return static_cast<int32>(WarlokCore::Fnv1a(FString::Printf(TEXT("%u:%d"), Seed, R.DraftRound)) % static_cast<uint32>(FMath::Max(1, R.PickOffer.Num())));
	}
}
static const TCHAR* ByRankWayName(int32 Way)
{
	switch (Way)
	{
	case 0: return TEXT("the auto picks");
	case 1: return TEXT("the first card");
	case 2: return TEXT("the last card");
	default: return TEXT("a card at random");
	}
}
static FDraftLog DraftByRankAll(FRunState& Run, int32 Way, uint32 Seed) { return DraftAll(Run, [Way, Seed](const FRunState& R) { return PickByRank(Way, Seed, R); }); }

/** What's wrong with a draft by rank (nothing: an empty list). Each round: its rank in Justin's order, in every suit the deck holds
 *  fewer than Cap of, spades to clubs (with none, the suits it holds fewest of), never nothing, new run cards. Then the map, and 13
 *  cards: one of each rank A to K in that order, unique ids, at most Cap of a suit (4 for a cap under 4: as even as 13 go). */
static TArray<FString> ByRankFaults(const FRunState& Run, const FDraftLog& Log, int32 Cap)
{
	TArray<FString> Bad;
	const TArray<FString> Ranks = JustinsRanks();
	if (Log.Offers.Num() != Ranks.Num()) { Bad.Add(FString::Printf(TEXT("%d rounds, not %d"), Log.Offers.Num(), Ranks.Num())); }
	for (int32 r = 0; r < Log.Offers.Num() && r < Ranks.Num(); ++r)
	{
		const TArray<FCard>& Shown = Log.Offers[r];
		const TArray<FCard>& Before = Log.DeckBefore[r];
		const FString Where = FString::Printf(TEXT("round %d [%s] for [%s]"), r + 1, *Faces(Shown), *Faces(Before));
		const FSuitCount Held(Before);
		TArray<ESuit> Want, Got;
		for (int32 s = 0; s < 4; ++s)
		{
			const bool bOnShow = Held.Fewest() < Cap ? (Held.N[s] < Cap) : (Held.N[s] == Held.Fewest()); // the open suits, or those held fewest
			if (bOnShow) { Want.Add(GSuits[s]); }
		}
		for (const FCard& Cd : Shown)
		{
			Got.Add(Cd.Suit);
			if (WarlokCore::RankLabel(Cd.Rank) != Ranks[r]) { Bad.Add(Where + TEXT(": ") + Face(Cd) + TEXT(" isn't a ") + Ranks[r]); }
			if (!Cd.Id.Contains(TEXT("-x")) || !Cd.Id.EndsWith(Face(Cd))) { Bad.Add(Where + TEXT(": ") + Cd.Id + TEXT(" isn't a run card's id")); }
			if (Before.ContainsByPredicate([&Cd](const FCard& D) { return D.Id == Cd.Id; })) { Bad.Add(Where + TEXT(": an id already in the deck")); }
		}
		if (Shown.Num() == 0) { Bad.Add(Where + TEXT(": nothing on show")); }
		else if (Got != Want) { Bad.Add(Where + TEXT(": not the open suits, spades to clubs")); }
	}
	if (Run.Phase != EPhase::Map) { Bad.Add(TEXT("not on the map but ") + PhaseName(Run.Phase)); }
	if (RankLine(Run.Deck) != FString::Join(Ranks, TEXT(", "))) { Bad.Add(TEXT("not one of each rank, A to K: ") + Faces(Run.Deck)); }
	TSet<FString> IdSet;
	for (const FCard& Cd : Run.Deck) { IdSet.Add(Cd.Id); }
	if (IdSet.Num() != Run.Deck.Num()) { Bad.Add(TEXT("ids not unique: ") + Ids(Run.Deck)); }
	const int32 Most = FSuitCount(Run.Deck).Most();
	if (Most > FMath::Max(Cap, 4)) { Bad.Add(FString::Printf(TEXT("%d of a suit: %s"), Most, *Faces(Run.Deck))); }
	return Bad;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankOff, "Warlok.Core.RunV2.Run.ByRankIsOffByDefaultAndNeedsADraft", WRV2_TEST_FLAGS)
bool FWRV2ByRankOff::RunTest(const FString&)
{
	const FRunSwitches Keep;
	TestEqual(TEXT("off by default"), RunV2Defaults::DraftByRank, 0);
	TestEqual(TEXT("at most 4 of a suit"), RunV2Defaults::DraftSuitCap, 4);
	TestTrue(TEXT("each test starts from them"), GDraftByRank == 0 && GDraftSuitCap == 4);
	TestEqual(TEXT("today: no draft, no picks"), StartDraftPicks(), 0);
	// On, with no draft (today's 52): today's run card for card, and today's whole run.
	for (const EStarterDeck D : { EStarterDeck::Standard, EStarterDeck::Dragons })
	{
		const FRunState Off = StartRun(11, D);
		GDraftByRank = 1;
		const FRunState On = StartRun(11, D);
		const int32 Picks = StartDraftPicks();
		GDraftByRank = 0;
		TestTrue(*FString::Printf(TEXT("%s: the switch alone drafts nothing"), *StarterDeckName(D)), Picks == 0 && On.Phase == EPhase::Map
			&& SameCards(On.Deck, Off.Deck) && On.Serial == Off.Serial && On.DraftPicks == 0 && On.PickOffer.Num() == 0 && !DraftsByRank(On));
	}
	for (uint32 Seed = 1; Seed <= 2; ++Seed)
	{
		const FRunSim Off = SimulateRun(Seed);
		GDraftByRank = 1;
		const FRunSim On = SimulateRun(Seed);
		GDraftByRank = 0;
		bool bSame = On.bWon == Off.bWon && On.NodesCleared == Off.NodesCleared && On.Tokens == Off.Tokens && On.DeckSize == Off.DeckSize
			&& On.Fusions == Off.Fusions && On.Talismans == Off.Talismans && On.EndPhase == Off.EndPhase;
		for (int32 n = 0; n < 8; ++n) { bSame &= On.DuelTurns[n] == Off.DuelTurns[n]; }
		TestTrue(*FString::Printf(TEXT("seed %u: today's whole run"), Seed), bSame);
	}
	// Off, with a draft: GStartDeck's picks from the pool, never an Ace on show, and the suit cap leaves it alone.
	GStartDeck = 15;
	TestEqual(TEXT("15 picks"), StartDraftPicks(), 15);
	for (uint32 Seed = 1; Seed <= 10; ++Seed)
	{
		FRunState A = StartRun(Seed);
		TestFalse(*FString::Printf(TEXT("seed %u: not by rank"), Seed), DraftsByRank(A));
		const FDraftLog LA = DraftAll(A, EDraftWay::Auto);
		GDraftSuitCap = 1;
		FRunState B = StartRun(Seed);
		const FDraftLog LB = DraftAll(B, EDraftWay::Auto);
		GDraftSuitCap = 4;
		bool bSame = LA.Offers.Num() == 15 && LB.Offers.Num() == 15 && SameCards(A.Deck, B.Deck);
		bool bAce = false;
		for (int32 r = 0; r < LA.Offers.Num(); ++r)
		{
			bSame &= LB.Offers.IsValidIndex(r) && SameCards(LA.Offers[r], LB.Offers[r]);
			bAce |= LA.Offers[r].ContainsByPredicate([](const FCard& Cd) { return Cd.Rank == 14; });
		}
		TestTrue(*FString::Printf(TEXT("seed %u: the suit cap leaves the 15-pick draft as it is"), Seed), bSame);
		TestFalse(*FString::Printf(TEXT("seed %u: no Ace on show"), Seed), bAce);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankFlow, "Warlok.Core.RunV2.Run.ByRankDraftsOneOfEachRankAToKThenTheMap", WRV2_TEST_FLAGS)
bool FWRV2ByRankFlow::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2ByRank();
	const TArray<FString> Ranks = JustinsRanks();
	TestEqual(TEXT("Justin's 13"), Ranks.Num(), 13);
	FRunState Run = StartRun(42, EStarterDeck::Samurai);
	TestTrue(TEXT("the draft first, by rank"), Run.Phase == EPhase::Draft && DraftsByRank(Run));
	TestEqual(TEXT("an empty deck"), Run.Deck.Num(), 0);
	TestTrue(TEXT("a run is on while its deck is empty (saves and menus)"), IsRunActive(Run));
	TestTrue(TEXT("the deck pick picks the look"), Run.Starter == EStarterDeck::Samurai);
	TestEqual(TEXT("chips"), Run.Tokens, StartTokens());
	TestEqual(TEXT("13 picks"), DraftLength(Run), 13);
	TestEqual(TEXT("its words"), PickLabel(Run), FString(TEXT("PICK 1 \u00B7 1 / 13")));
	TestEqual(TEXT("the four Aces, spades to clubs"), Faces(Run.PickOffer), FString(TEXT("AS AH AD AC")));
	EnterNode(Run);
	TestTrue(TEXT("no table while drafting"), Run.Phase == EPhase::Draft);
	TestFalse(TEXT("no card past the last"), PickCard(Run, 4));
	TestFalse(TEXT("nor before the first"), PickCard(Run, -1));
	TestEqual(TEXT("nothing taken"), Run.Deck.Num(), 0);
	for (int32 Pick = 1; Pick <= 13; ++Pick)
	{
		const FString At = FString::Printf(TEXT("pick %d (%s)"), Pick, *Ranks[Pick - 1]);
		TestEqual(*(At + TEXT(": the round")), DraftRoundOnShow(Run), Pick);
		TestEqual(*(At + TEXT(": the words")), PickLabel(Run), FString::Printf(TEXT("PICK 1 \u00B7 %d / 13"), Pick));
		if (!TestTrue(*(At + TEXT(": 1 to 4 on show")), Run.PickOffer.Num() >= 1 && Run.PickOffer.Num() <= 4)) { return false; }
		const FString& Want = Ranks[Pick - 1];
		TestFalse(*(At + TEXT(": its rank only")), Run.PickOffer.ContainsByPredicate([&Want](const FCard& Cd) { return WarlokCore::RankLabel(Cd.Rank) != Want; }));
		const int32 I = Pick % Run.PickOffer.Num();
		const FCard Took = Run.PickOffer[I];
		if (!TestTrue(*At, PickCard(Run, I))) { return false; }
		TestTrue(*(At + TEXT(": into the deck")), Run.Deck.Num() == Pick && Run.Deck.Last().Id == Took.Id);
		TestEqual(*(At + TEXT(": picks made")), Run.DraftRound, Pick);
		TestTrue(*(At + TEXT(": what comes next")), Pick < 13 ? Run.Phase == EPhase::Draft : Run.Phase == EPhase::Map);
	}
	TestTrue(TEXT("Draft -> Map"), Run.Phase == EPhase::Map);
	TestEqual(TEXT("one of each rank, A to K"), RankLine(Run.Deck), FString::Join(Ranks, TEXT(", ")));
	TestTrue(*FString::Printf(TEXT("at most 4 of a suit (%s)"), *Faces(Run.Deck)), FSuitCount(Run.Deck).Most() <= 4);
	TestEqual(TEXT("nothing on show"), Run.PickOffer.Num(), 0);
	TestEqual(TEXT("no words"), PickLabel(Run), FString());
	TestEqual(TEXT("no round"), DraftRoundOnShow(Run), 0);
	TestEqual(TEXT("the draft's length kept"), DraftLength(Run), 13);
	TestFalse(TEXT("drafted: not drafting any more"), DraftsByRank(Run));
	TestFalse(TEXT("no pick on the map"), PickCard(Run, 0));
	TSet<FString> IdSet;
	for (const FCard& Cd : Run.Deck)
	{
		IdSet.Add(Cd.Id);
		TestTrue(*FString::Printf(TEXT("%s: a run card's id"), *Cd.Id), Cd.Id.StartsWith(TEXT("p0.sam-x")) && Cd.Id.EndsWith(Face(Cd)));
		TestTrue(*FString::Printf(TEXT("%s: a Samurai card"), *Cd.Id), WarlokMonsters::DeckOfCard(Cd) == WarlokMonsters::EDeck::Samurai);
	}
	TestEqual(TEXT("unique ids"), IdSet.Num(), 13);
	EnterNode(Run);
	TestTrue(TEXT("then the first table"), Run.Phase == EPhase::Duel);
	const FState Duel = MakeDuel(Run);
	TestEqual(TEXT("the duel deals the 13"), Duel.Players[0].Hand.Num() + Duel.Players[0].Deck.Num(), 13);

	// The free pick after a win stays as it is: the cards a 15-pick run is shown there, then the cashier.
	WinTable(Run);
	if (!TestTrue(TEXT("a win -> the free pick"), Run.Phase == EPhase::Reward)) { return false; }
	TestEqual(TEXT("its words"), PickLabel(Run), FString(TEXT("PICK 1 \u00B7 FREE")));
	TestFalse(TEXT("the free pick isn't the draft"), DraftsByRank(Run));
	GDraftByRank = 0;
	GStartDeck = 15;
	FRunState Today = StartRun(42, EStarterDeck::Samurai);
	DraftAll(Today, EDraftWay::Auto);
	WinTable(Today);
	FRunSwitches::V2ByRank();
	TestTrue(*FString::Printf(TEXT("the free pick's cards as a 15-pick run's (%s)"), *Faces(Run.PickOffer)), Today.Phase == EPhase::Reward
		&& Run.PickOffer.Num() == 4 && Faces(Run.PickOffer) == Faces(Today.PickOffer));
	const int32 Cards = Run.Deck.Num();
	TestTrue(TEXT("Reward -> the cashier"), PickCard(Run, 0) && Run.Phase == EPhase::Shop && Run.Deck.Num() == Cards + 1);

	// 13 picks whatever GStartDeck says (1-51 turns the draft on); 52 drafts nothing.
	for (const int32 Start : { 1, 13, 15, 51 })
	{
		GStartDeck = Start;
		FRunState Started = StartRun(7);
		const bool bOpens = Started.Phase == EPhase::Draft && Started.DraftPicks == 13 && StartDraftPicks() == 13 && PickLabel(Started) == TEXT("PICK 1 \u00B7 1 / 13");
		const FDraftLog Log = DraftAll(Started, EDraftWay::First);
		const TArray<FString> Faults = ByRankFaults(Started, Log, 4);
		TestTrue(*FString::Printf(TEXT("GStartDeck %d: 13 picks, one of each rank (%s)"), Start, Faults.Num() ? *Faults[0] : TEXT("fine")), bOpens && Faults.Num() == 0);
	}
	GStartDeck = 52;
	TestTrue(TEXT("52: no draft"), StartRun(7).Phase == EPhase::Map && StartDraftPicks() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankRounds, "Warlok.Core.RunV2.Run.ByRankEachRoundIsOneRankInOrderAndACappedSuitIsLeftOut", WRV2_TEST_FLAGS)
bool FWRV2ByRankRounds::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2ByRank();
	int32 Bad = 0, Drafts = 0, Short = 0, Capped = 0, NoneOpen = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	// The cap of 4 (the switch's), and others: under 4 the suits run out late on (the suits held fewest then), over 4 they never do.
	for (const int32 Cap : { 4, 1, 2, 3, 5, 13 })
	{
		GDraftSuitCap = Cap;
		for (uint32 Seed = 1; Seed <= 12; ++Seed)
		{
			for (int32 Way = 0; Way < NumByRankWays; ++Way)
			{
				FRunState Run = StartRun(Seed * 11u, (Seed % 2u) != 0u ? EStarterDeck::Undead : EStarterDeck::Standard);
				const FDraftLog Log = DraftByRankAll(Run, Way, Seed);
				++Drafts;
				const FString At = FString::Printf(TEXT("cap %d, seed %u, %s"), Cap, Seed * 11u, ByRankWayName(Way));
				for (const FString& Why : ByRankFaults(Run, Log, Cap)) { Fail(At + TEXT(": ") + Why); }
				for (int32 r = 0; r < Log.Offers.Num(); ++r)
				{
					const FSuitCount Held(Log.DeckBefore[r]);
					Short += (Cap == 4 && Log.Offers[r].Num() < 4) ? 1 : 0;
					Capped += (Cap == 4 && Held.Most() >= 4) ? 1 : 0;
					NoneOpen += Held.Fewest() >= Cap ? 1 : 0;
					if (Cap >= 4 && Held.Fewest() >= Cap) { Fail(FString::Printf(TEXT("%s, round %d: no suit under a cap of %d"), *At, r + 1, Cap)); }
				}
			}
		}
	}
	GDraftSuitCap = 4;
	TestTrue(*FString::Printf(TEXT("at a cap of 4 a full suit is left out (%d rounds), so a round may show fewer than 4 (%d)"), Capped, Short), Capped > 0 && Short > 0);
	TestTrue(*FString::Printf(TEXT("under 4, the suits run out late on and the round shows those held fewest (%d rounds)"), NoneOpen), NoneOpen > 0);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 %d drafts by rank checked round by round"), Drafts));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankSeed, "Warlok.Core.RunV2.Run.ByRankTheSameSeedAndPicksGiveTheSameDeck", WRV2_TEST_FLAGS)
bool FWRV2ByRankSeed::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2ByRank();
	int32 Bad = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	FRunState First = StartRun(1, EStarterDeck::Dragons);
	const FDraftLog FirstLog = DraftByRankAll(First, 0, 1);
	TestEqual(TEXT("13 rounds"), FirstLog.Offers.Num(), 13);
	for (uint32 Seed = 1; Seed <= 20; ++Seed)
	{
		for (int32 Way = 0; Way < NumByRankWays; ++Way)
		{
			const FString At = FString::Printf(TEXT("seed %u, %s"), Seed, ByRankWayName(Way));
			FRunState A = StartRun(Seed, EStarterDeck::Dragons);
			FRunState B = StartRun(Seed, EStarterDeck::Dragons);
			const FDraftLog LA = DraftByRankAll(A, Way, Seed);
			const FDraftLog LB = DraftByRankAll(B, Way, Seed);
			bool bSame = LA.Offers.Num() == 13 && LB.Offers.Num() == 13;
			for (int32 r = 0; bSame && r < LA.Offers.Num(); ++r) { bSame = SameCards(LA.Offers[r], LB.Offers[r]); }
			if (!bSame || !SameCards(A.Deck, B.Deck)) { Fail(At + TEXT(": not the same cards every round and the same deck")); }
			// The look is presentation only: the House Standard is shown the same faces.
			FRunState P = StartRun(Seed);
			const FDraftLog LP = DraftByRankAll(P, Way, Seed);
			bool bFaces = LP.Offers.Num() == LA.Offers.Num();
			for (int32 r = 0; bFaces && r < LP.Offers.Num(); ++r) { bFaces = Faces(LP.Offers[r]) == Faces(LA.Offers[r]); }
			if (!bFaces) { Fail(At + TEXT(": another look, other cards")); }
		}
		// No chance in it: the same picks show the same cards whatever the seed (the ids count the run's cards, not the seed).
		FRunState Other = StartRun(Seed * 1000u + 7u, EStarterDeck::Dragons);
		const FDraftLog OtherLog = DraftByRankAll(Other, 0, Seed);
		bool bSame = OtherLog.Offers.Num() == FirstLog.Offers.Num() && SameCards(Other.Deck, First.Deck);
		for (int32 r = 0; bSame && r < OtherLog.Offers.Num(); ++r) { bSame = SameCards(OtherLog.Offers[r], FirstLog.Offers[r]); }
		if (!bSame) { Fail(FString::Printf(TEXT("seed %u: the auto picks drafted [%s], not [%s]"), Seed * 1000u + 7u, *Faces(Other.Deck), *Faces(First.Deck))); }
	}
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankAuto, "Warlok.Core.RunV2.Run.ByRankAutoPickBuildsTheSuitItHoldsMostUnderTheCap", WRV2_TEST_FLAGS)
bool FWRV2ByRankAuto::RunTest(const FString&)
{
	const FRunSwitches Keep;
	// A draft that opened on the Aces is by rank whatever the switch says now (it is read as a run starts): the suit the deck holds
	// most while under the cap, ties spades, hearts, diamonds, clubs.
	TestEqual(TEXT("an empty deck: the Ace of spades"), AutoPickIndex(Picking({}, { TEXT("AS"), TEXT("AH"), TEXT("AD"), TEXT("AC") })), 0);
	TestEqual(TEXT("hearts, held twice"), AutoPickIndex(Picking({ TEXT("AS"), TEXT("2H"), TEXT("3H") }, { TEXT("4S"), TEXT("4H"), TEXT("4D"), TEXT("4C") })), 1);
	TestEqual(TEXT("a tie in suits goes to spades"), AutoPickIndex(Picking({ TEXT("AD"), TEXT("2S") }, { TEXT("3S"), TEXT("3H"), TEXT("3D"), TEXT("3C") })), 0);
	TestEqual(TEXT("wherever spades shows"), AutoPickIndex(Picking({ TEXT("AD"), TEXT("2S") }, { TEXT("3D"), TEXT("3S") })), 1);
	const FRunState Full = Picking({ TEXT("AH"), TEXT("2H"), TEXT("3H"), TEXT("4H"), TEXT("5S") }, { TEXT("6S"), TEXT("6H"), TEXT("6D"), TEXT("6C") });
	TestEqual(TEXT("hearts at the cap: spades, held once"), AutoPickIndex(Full), 0);
	GDraftSuitCap = 5;
	TestEqual(TEXT("a cap of 5: hearts again"), AutoPickIndex(Full), 1);
	GDraftSuitCap = 4;
	// The free pick after a win scores as today (the web's draftDeck): the 5 that pairs, not a suit.
	TestEqual(TEXT("the free pick scores as today"), AutoPickIndex(Picking({ TEXT("AS"), TEXT("5S") }, { TEXT("9H"), TEXT("5D") }, EPhase::Reward)), 1);

	// A whole auto-draft: spades to the cap, then hearts, then diamonds; the King's round shows the clubs alone.
	FRunSwitches::V2ByRank();
	FRunState Run = StartRun(1);
	const FDraftLog Log = DraftAll(Run, EDraftWay::Auto);
	TestEqual(TEXT("the auto-drafted 13"), Faces(Run.Deck), FString(TEXT("AS 2S 3S 4S 5H 6H 7H 8H 9D 10D JD QD KC")));
	TestTrue(TEXT("the fifth round: spades full"), Log.Offers.Num() == 13 && Faces(Log.Offers[4]) == TEXT("5H 5D 5C"));
	TestTrue(TEXT("the King's round: the clubs alone"), Log.Offers.Num() == 13 && Faces(Log.Offers[12]) == TEXT("KC"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankSave, "Warlok.Core.RunV2.Run.ByRankSavesRoundTripMidDraft", WRV2_TEST_FLAGS)
bool FWRV2ByRankSave::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2ByRank();
	// The first round, the deck still empty: the Aces kept and back.
	FRunSave First;
	First.Run = StartRun(4242u, EStarterDeck::Undead);
	TArray<uint8> Bytes, Again;
	WriteRunSave(First, Bytes);
	FRunSave Back;
	if (!TestTrue(TEXT("the Aces read back"), ReadRunSave(Bytes, Back))) { return false; }
	TestTrue(TEXT("a run on, drafting by rank, its deck empty"), Back.Run.Phase == EPhase::Draft && Back.Run.Deck.Num() == 0 && IsRunActive(Back.Run)
		&& DraftsByRank(Back.Run));
	TestTrue(TEXT("the same Aces on show"), SameCards(Back.Run.PickOffer, First.Run.PickOffer));
	TestEqual(TEXT("13 picks"), Back.Run.DraftPicks, 13);

	// Six picks in, the first card each time: spades are full from the fourth, so the sevens show without them.
	FRunSave Mid = First;
	for (int32 i = 0; i < 6; ++i) { PickCard(Mid.Run, 0); }
	TestEqual(TEXT("six in"), Faces(Mid.Run.Deck), FString(TEXT("AS 2S 3S 4S 5H 6H")));
	TestEqual(TEXT("the sevens, spades left out"), Faces(Mid.Run.PickOffer), FString(TEXT("7H 7D 7C")));
	WriteRunSave(Mid, Bytes);
	if (!TestTrue(TEXT("a draft six picks in reads back"), ReadRunSave(Bytes, Back))) { return false; }
	WriteRunSave(Back, Again);
	TestTrue(TEXT("the copy writes the same bytes"), Again == Bytes);
	TestTrue(TEXT("phase"), Back.Run.Phase == EPhase::Draft);
	TestTrue(TEXT("deck"), SameCards(Back.Run.Deck, Mid.Run.Deck));
	TestTrue(TEXT("the cards on show"), SameCards(Back.Run.PickOffer, Mid.Run.PickOffer));
	TestEqual(TEXT("picks made"), Back.Run.DraftRound, 6);
	TestEqual(TEXT("picks in all"), Back.Run.DraftPicks, 13);
	TestEqual(TEXT("serial"), Back.Run.Serial, Mid.Run.Serial);
	TestTrue(TEXT("the look"), Back.Run.Starter == EStarterDeck::Undead);
	TestEqual(TEXT("the words"), PickLabel(Back.Run), FString(TEXT("PICK 1 \u00B7 7 / 13")));
	TestTrue(TEXT("still by rank"), DraftsByRank(Back.Run));
	// Resumed in a game with the switches off (today's 52), it goes on by rank as the kept one does: the run's cards say which draft
	// it is, as DraftPicks keeps its length.
	GStartDeck = RunV2Defaults::StartDeck;
	GDraftByRank = RunV2Defaults::DraftByRank;
	const FDraftLog LogMid = DraftAll(Mid.Run, EDraftWay::Auto);
	const FDraftLog LogBack = DraftAll(Back.Run, EDraftWay::Auto);
	TestTrue(TEXT("both end on the map with the same 13"), Mid.Run.Phase == EPhase::Map && Back.Run.Phase == EPhase::Map && SameCards(Back.Run.Deck, Mid.Run.Deck));
	TestTrue(TEXT("the last seven rounds by rank"), LogBack.Offers.Num() == 7 && LogMid.Offers.Num() == 7 && Faces(LogBack.Offers[0]) == TEXT("7H 7D 7C"));
	TestEqual(TEXT("one of each rank, A to K"), RankLine(Back.Run.Deck), FString::Join(JustinsRanks(), TEXT(", ")));
	TestTrue(*FString::Printf(TEXT("at most 4 of a suit (%s)"), *Faces(Back.Run.Deck)), FSuitCount(Back.Run.Deck).Most() <= 4);

	// The other way: a 15-pick draft kept, then resumed with the draft by rank on, stays the draft it began as.
	GStartDeck = 15;
	FRunSave Kept;
	Kept.Run = StartRun(4242u, EStarterDeck::Undead);
	for (int32 i = 0; i < 6; ++i) { AutoPick(Kept.Run); }
	WriteRunSave(Kept, Bytes);
	FRunSave KeptBack;
	if (!TestTrue(TEXT("a 15-pick draft six picks in reads back"), ReadRunSave(Bytes, KeptBack))) { return false; }
	DraftAll(Kept.Run, EDraftWay::Auto); // on in its own game, the draft by rank off
	FRunSwitches::V2ByRank();
	TestFalse(TEXT("a 15-pick draft isn't by rank"), DraftsByRank(KeptBack.Run));
	DraftAll(KeptBack.Run, EDraftWay::Auto);
	TestTrue(TEXT("it keeps its 15, the cards it would have had"), KeptBack.Run.Phase == EPhase::Map && KeptBack.Run.Deck.Num() == 15
		&& SameCards(KeptBack.Run.Deck, Kept.Run.Deck));
	TestFalse(TEXT("no Ace in it"), KeptBack.Run.Deck.ContainsByPredicate([](const FCard& Cd) { return Cd.Rank == 14; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2ByRankSim, "Warlok.Core.RunV2.Run.ByRankWholeRunsPlayToTheirEnd", WRV2_TEST_FLAGS)
bool FWRV2ByRankSim::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2ByRank();
	TestEqual(TEXT("13 picks"), StartDraftPicks(), 13);
	TestEqual(TEXT("the free pick after a win"), GWinPick, 1);
	// The auto picks through the draft by rank, the duels (AI vs AI), the free picks and the cashiers, as -WarlokRunAutoPlay plays it.
	int32 Wins = 0, Tables = 0, DeckCards = 0;
	int32 Cleared[7] = {};
	for (uint32 Seed = 1; Seed <= 20; ++Seed)
	{
		const FRunSim Sim = SimulateRun(Seed);
		const FString At = FString::Printf(TEXT("seed %u"), Seed);
		TestTrue(*FString::Printf(TEXT("%s: ends on the summary or a loss, not %s"), *At, *PhaseName(Sim.EndPhase)), Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
		TestTrue(*(At + TEXT(": won is the summary")), Sim.bWon == (Sim.EndPhase == EPhase::Summary));
		const int32 FreePicks = FMath::Min(Sim.NodesCleared, NumNodes() - 1);
		TestTrue(*FString::Printf(TEXT("%s: the 13 drafted and a free card a win (%d cards, %d tables)"), *At, Sim.DeckSize, Sim.NodesCleared), Sim.DeckSize >= 13 + FreePicks);
		Wins += Sim.bWon ? 1 : 0;
		Tables += Sim.NodesCleared;
		DeckCards += Sim.DeckSize;
		++Cleared[FMath::Clamp(Sim.NodesCleared, 0, 6)];
	}
	const FRunSim A = SimulateRun(7), B = SimulateRun(7);
	TestTrue(TEXT("seed 7 twice: the same run"), A.bWon == B.bWon && A.NodesCleared == B.NodesCleared && A.Tokens == B.Tokens && A.DeckSize == B.DeckSize
		&& A.Fusions == B.Fusions && A.EndPhase == B.EndPhase);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 the draft by rank (13, A to K), seeds 1-20: runs won %d/20, tables cleared %.2f a run (0..6: %d %d %d %d %d %d %d), the deck ends on %.1f"),
		Wins, Tables / 20.f, Cleared[0], Cleared[1], Cleared[2], Cleared[3], Cleared[4], Cleared[5], Cleared[6], DeckCards / 20.f));
	return true;
}

// ---------- Playtest 5: the decks mixed (GMixedDecks; Justin, 2026-11-26: "You don't choose a deck now we just mix cards from all
// decks so you can have some wizard/dragon/samurai etc. hybrid it also adds variety so not every card is exactly the same") ----------

using WarlokMonsters::EDeck;

/** The monster deck a card wears (None: a classic card, or a Mixed run's royal). */
static EDeck DeckOf(const FCard& C) { return WarlokMonsters::DeckOfCard(C); }

/** The monster decks these cards wear, each once. */
static TSet<int32> DecksOf(const TArray<FCard>& Cards)
{
	TSet<int32> Out;
	for (const FCard& C : Cards)
	{
		if (DeckOf(C) != EDeck::None) { Out.Add(static_cast<int32>(DeckOf(C))); }
	}
	return Out;
}

/** What's wrong with a card a Mixed run made (nothing: empty). A number card wears a monster deck: its tag after the owner in its id
 *  ("p0.drg-x3-9C"), the deck DeckOfCard reads, and that deck's monster. A royal (no monster) is the plain royal card ("p0-x3-JS"). */
static FString MixedCardFault(const FCard& C)
{
	const EDeck D = DeckOf(C);
	if (!C.Id.EndsWith(Face(C))) { return C.Id + TEXT(": its id isn't its face"); }
	if (!WarlokCore::IsNumber(C))
	{
		return D == EDeck::None && C.Id.StartsWith(TEXT("p0-x")) ? FString() : C.Id + TEXT(": a royal in a monster deck");
	}
	if (D == EDeck::None) { return C.Id + TEXT(": a number card in no monster deck"); }
	if (!C.Id.StartsWith(FString::Printf(TEXT("p0.%s-x"), WarlokMonsters::Tag(D)))) { return C.Id + TEXT(": its deck's tag isn't after the owner"); }
	if (WarlokMonsters::MonsterName(WarlokMonsters::MonsterIdOfCard(C)).IsEmpty()) { return C.Id + TEXT(": no monster of its deck"); }
	return FString();
}

/** What's wrong with cards made together, a round's on show or a pack (nothing: empty): each is a Mixed run's card, and while five or
 *  fewer show (the five decks), no two number cards wear one deck. */
static FString MixedBatchFault(const TArray<FCard>& Cards)
{
	int32 Numbers = 0;
	for (const FCard& C : Cards)
	{
		const FString Why = MixedCardFault(C);
		if (!Why.IsEmpty()) { return Why; }
		Numbers += WarlokCore::IsNumber(C) ? 1 : 0;
	}
	if (Cards.Num() <= WarlokMonsters::NumDecks && DecksOf(Cards).Num() != Numbers)
	{
		return FString::Printf(TEXT("%d number cards in %d decks [%s]"), Numbers, DecksOf(Cards).Num(), *Ids(Cards));
	}
	return FString();
}

/** "1:0 2:0 3:6 4:11 5:23": how many seeds' decks wear 1 to 5 monster decks (Seeds indexed by that count). */
static FString DeckHist(const TArray<int32>& Seeds)
{
	TArray<FString> Parts;
	for (int32 n = 1; n <= WarlokMonsters::NumDecks; ++n) { Parts.Add(FString::Printf(TEXT("%d:%d"), n, Seeds.IsValidIndex(n) ? Seeds[n] : 0)); }
	return FString::Join(Parts, TEXT(" "));
}

static TArray<FCard> OfferedCards(const FRunState& Run)
{
	TArray<FCard> Out;
	for (const FOffer& O : Run.Offers) { Out.Add(O.Card); }
	return Out;
}

static bool SameSim(const FRunSim& A, const FRunSim& B)
{
	bool bSame = A.bWon == B.bWon && A.NodesCleared == B.NodesCleared && A.Tokens == B.Tokens && A.DeckSize == B.DeckSize && A.Fusions == B.Fusions
		&& A.Talismans == B.Talismans && A.EndPhase == B.EndPhase && A.MonsterDecks == B.MonsterDecks;
	for (int32 n = 0; n < 8; ++n) { bSame &= A.DuelTurns[n] == B.DuelTurns[n]; }
	return bSame;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedOff, "Warlok.Core.RunV2.Run.MixedIsOffByDefaultAndChangesNoRunOfOneDeck", WRV2_TEST_FLAGS)
bool FWRV2MixedOff::RunTest(const FString&)
{
	const FRunSwitches Keep;
	TestEqual(TEXT("off by default: you pick a deck"), RunV2Defaults::MixedDecks, 0);
	TestEqual(TEXT("each test starts from it"), GMixedDecks, 0);
	// Mixed comes last: a saved deck number keeps its deck.
	TestEqual(TEXT("the House Standard still 0"), static_cast<int32>(EStarterDeck::Standard), 0);
	TestEqual(TEXT("Samurai still 6"), static_cast<int32>(EStarterDeck::Samurai), 6);
	TestEqual(TEXT("Golems still 10"), static_cast<int32>(EStarterDeck::Golems), 10);
	TestEqual(TEXT("Mixed the last"), static_cast<int32>(EStarterDeck::Mixed), NumStarterDecks - 1);
	TestEqual(TEXT("its name"), StarterDeckName(EStarterDeck::Mixed), FString(TEXT("Mixed")));
	TestFalse(TEXT("its blurb"), StarterDeckBlurb(EStarterDeck::Mixed).IsEmpty());
	TestFalse(TEXT("its look"), StarterDeckLook(EStarterDeck::Mixed).IsEmpty());
	TestTrue(TEXT("no one monster deck of its own"), MonsterDeckOf(EStarterDeck::Mixed) == EDeck::None);
	TestEqual(TEXT("still the five monster decks to pick from"), PlayerStarterDecks().Num(), 5);
	TestFalse(TEXT("Mixed isn't one of them"), PlayerStarterDecks().Contains(EStarterDeck::Mixed));

	// Off, SimulateRun is the House Standard's run, as it was.
	for (uint32 Seed = 1; Seed <= 3; ++Seed)
	{
		const FRunSim Sim = SimulateRun(Seed);
		TestTrue(*FString::Printf(TEXT("seed %u: the House Standard's run"), Seed), SameSim(Sim, SimulateRunFrom(StartRun(Seed))) && Sim.MonsterDecks == 0);
	}
	// StartRun deals the deck it's given, the switch on or off (the switch only gives a new run its deck: UWarlokRunSubsystem::NewRun,
	// SimulateRun): every deck of one, on today's 52 and on the v2 draft by rank.
	for (const bool bByRank : { false, true })
	{
		if (bByRank) { FRunSwitches::V2ByRank(); }
		for (int32 d = 0; d < static_cast<int32>(EStarterDeck::Mixed); ++d)
		{
			const EStarterDeck D = static_cast<EStarterDeck>(d);
			const FRunState Off = StartRun(11, D);
			GMixedDecks = 1;
			const FRunState On = StartRun(11, D);
			GMixedDecks = 0;
			TestTrue(*FString::Printf(TEXT("%s%s: the same run, the switch on or off"), *StarterDeckName(D), bByRank ? TEXT(", by rank") : TEXT("")),
				On.Starter == D && On.Phase == Off.Phase && SameCards(On.Deck, Off.Deck) && SameCards(On.PickOffer, Off.PickOffer) && On.Serial == Off.Serial);
		}
	}
	// Every rival against a deck of one plays what it did: Mira mirrors it (a classic deck: the classic cards).
	int32 Wrong = 0;
	for (int32 d = 0; d < static_cast<int32>(EStarterDeck::Mixed); ++d)
	{
		FRunState R = StartRun(3, static_cast<EStarterDeck>(d));
		for (int32 N = 0; N < NumNodes(); ++N)
		{
			R.Node = N;
			const EDeck Want = WarlokMonsters::RivalDeck(GetNode(N).Id, MonsterDeckOf(R.Starter));
			const TArray<FCard> Deck = RivalDeck(R);
			if (RivalMonsterDeck(R, N) != Want || Deck.ContainsByPredicate([Want](const FCard& Cd) { return DeckOf(Cd) != Want; }))
			{
				if (++Wrong <= 6) { AddError(FString::Printf(TEXT("%s, table %d: not the rival's deck it was"), *StarterDeckName(R.Starter), N + 1)); }
			}
		}
	}
	TestEqual(TEXT("every rival as it was"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedByRank, "Warlok.Core.RunV2.Run.MixedByRankEachRoundShowsDifferentDecks", WRV2_TEST_FLAGS)
bool FWRV2MixedByRank::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	int32 Bad = 0, FullRounds = 0, LowRounds = 0, RoyalRounds = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	TSet<int32> BySuit[4]; // the decks a suit's card wore, every round of every draft
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		for (int32 Way = 0; Way < NumByRankWays; ++Way)
		{
			const FString At = FString::Printf(TEXT("seed %u, %s"), Seed, ByRankWayName(Way));
			FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
			if (!(Run.Starter == EStarterDeck::Mixed && Run.Phase == EPhase::Draft && DraftsByRank(Run))) { Fail(At + TEXT(": not a mixed draft by rank")); continue; }
			const FDraftLog Log = DraftByRankAll(Run, Way, Seed);
			for (const FString& Why : ByRankFaults(Run, Log, 4)) { Fail(At + TEXT(": ") + Why); } // still the draft by rank
			// The decks change no card: the House Standard drafted the same way is shown the same faces.
			FRunState Plain = StartRun(Seed);
			const FDraftLog PlainLog = DraftByRankAll(Plain, Way, Seed);
			for (int32 r = 0; r < Log.Offers.Num(); ++r)
			{
				const TArray<FCard>& Shown = Log.Offers[r];
				const FString Where = FString::Printf(TEXT("%s, round %d [%s]"), *At, r + 1, *Ids(Shown));
				const FString Why = MixedBatchFault(Shown);
				if (!Why.IsEmpty()) { Fail(Where + TEXT(": ") + Why); }
				if (!PlainLog.Offers.IsValidIndex(r) || Faces(PlainLog.Offers[r]) != Faces(Shown)) { Fail(Where + TEXT(": not the House Standard's cards")); }
				if (Shown.Num() == 0) { continue; }
				if (!WarlokCore::IsNumber(Shown[0])) { ++RoyalRounds; continue; } // the Aces and the royals: the royal cards
				FullRounds += Shown.Num() == 4 ? 1 : 0;
				if (Shown[0].Rank <= 4)
				{
					// The 2s to 4s are one monster a deck for every suit: as many monsters as decks.
					TSet<FString> Monsters;
					for (const FCard& Cd : Shown) { Monsters.Add(WarlokMonsters::MonsterIdOfCard(Cd)); }
					if (Monsters.Num() != Shown.Num()) { Fail(Where + TEXT(": one monster twice")); }
					LowRounds += Shown.Num() == 4 ? 1 : 0;
				}
				for (const FCard& Cd : Shown) { BySuit[static_cast<int32>(Cd.Suit) & 3].Add(static_cast<int32>(DeckOf(Cd))); }
			}
			for (const FCard& Cd : Run.Deck)
			{
				const FString Why = MixedCardFault(Cd);
				if (!Why.IsEmpty()) { Fail(At + TEXT(", the deck: ") + Why); }
			}
		}
	}
	for (int32 s = 0; s < 4; ++s)
	{
		TestEqual(*FString::Printf(TEXT("%c: its cards wore every one of the five decks"), WarlokCore::SuitLetter(GSuits[s])), BySuit[s].Num(), WarlokMonsters::NumDecks);
	}
	TestTrue(*FString::Printf(TEXT("rounds of four on show, four decks (%d), four monsters among the 2s to 4s (%d)"), FullRounds, LowRounds), FullRounds > 0 && LowRounds > 0);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 mixed, the draft by rank, seeds 1-40, %d ways: %d number rounds of four (%d of the 2s to 4s), %d royal rounds"),
		NumByRankWays, FullRounds, LowRounds, RoyalRounds));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedCards, "Warlok.Core.RunV2.Run.MixedEveryCardTheRunMakesWearsItsOwnDeck", WRV2_TEST_FLAGS)
bool FWRV2MixedCards::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GMixedDecks = 1;
	int32 Bad = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	// No draft (today's 52): the House Standard's 52 in its order, each rank's four suits in four decks, the royals the royal cards.
	for (uint32 Seed = 1; Seed <= 10; ++Seed)
	{
		const FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		const FString At = FString::Printf(TEXT("the mixed 52, seed %u"), Seed);
		if (Run.Phase != EPhase::Map || Run.Deck.Num() != 52) { Fail(At + TEXT(": not 52 cards on the map")); continue; }
		if (Faces(Run.Deck) != Faces(WarlokCore::MakeDeck(TEXT("p0")))) { Fail(At + TEXT(": not the House Standard's 52")); }
		TSet<FString> IdSet;
		for (const FCard& Cd : Run.Deck)
		{
			IdSet.Add(Cd.Id);
			const FString Why = MixedCardFault(Cd);
			if (!Why.IsEmpty()) { Fail(At + TEXT(": ") + Why); }
		}
		if (IdSet.Num() != 52) { Fail(At + TEXT(": ids not unique")); }
		for (int32 Rank = 2; Rank <= 10; ++Rank)
		{
			const TArray<FCard> OfRank = Run.Deck.FilterByPredicate([Rank](const FCard& Cd) { return Cd.Rank == Rank; });
			if (DecksOf(OfRank).Num() != 4) { Fail(FString::Printf(TEXT("%s: its %ds in %d decks"), *At, Rank, DecksOf(OfRank).Num())); }
		}
		if (DecksOf(Run.Deck).Num() != WarlokMonsters::NumDecks) { Fail(At + TEXT(": not all five decks")); }
	}
	// The 15-pick draft (§2.1): a round's cards on show are different decks, and the cards the House Standard is shown.
	FRunSwitches::V2();
	for (uint32 Seed = 1; Seed <= 30; ++Seed)
	{
		for (const EDraftWay Way : GWays)
		{
			FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
			FRunState Plain = StartRun(Seed);
			const FDraftLog Log = DraftAll(Run, Way);
			const FDraftLog PlainLog = DraftAll(Plain, Way);
			const FString At = FString::Printf(TEXT("the 15-pick draft, seed %u, %s"), Seed, WayName(Way));
			if (Log.Offers.Num() != 15 || Run.Deck.Num() != 15) { Fail(At + TEXT(": not 15 picks")); continue; }
			for (int32 r = 0; r < Log.Offers.Num(); ++r)
			{
				const FString Why = MixedBatchFault(Log.Offers[r]);
				if (!Why.IsEmpty()) { Fail(FString::Printf(TEXT("%s, round %d: %s"), *At, r + 1, *Why)); }
				if (!PlainLog.Offers.IsValidIndex(r) || Faces(PlainLog.Offers[r]) != Faces(Log.Offers[r])) { Fail(FString::Printf(TEXT("%s, round %d: not the House Standard's cards"), *At, r + 1)); }
			}
		}
	}
	// The free pick after each win, and the cashier: its three cards, its packs, a reroll's cards. Different decks, the cards a Samurai
	// run on the same seed is shown.
	int32 Picks = 0, PicksOfTwo = 0, LowPairs = 0;
	for (uint32 Seed = 1; Seed <= 30; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		FRunState Sam = StartRun(Seed, EStarterDeck::Samurai);
		DraftAll(Run, EDraftWay::Auto);
		DraftAll(Sam, EDraftWay::Auto);
		for (int32 N = 0; N < NumNodes() - 1; ++N)
		{
			const FString At = FString::Printf(TEXT("seed %u, table %d"), Seed, N + 1);
			WinTable(Run);
			WinTable(Sam);
			if (Run.Phase != EPhase::Reward || Sam.Phase != EPhase::Reward) { Fail(At + TEXT(": no free pick")); break; }
			const FString PickWhy = MixedBatchFault(Run.PickOffer);
			if (!PickWhy.IsEmpty()) { Fail(At + TEXT(", the free pick: ") + PickWhy); }
			if (Faces(Run.PickOffer) != Faces(Sam.PickOffer)) { Fail(At + TEXT(": the free pick isn't the Samurai run's cards")); }
			++Picks;
			PicksOfTwo += DecksOf(Run.PickOffer).Num() >= 2 ? 1 : 0;
			const int32 Take = AutoPickIndex(Run);
			if (!(PickCard(Run, Take) && PickCard(Sam, Take) && Run.Phase == EPhase::Shop)) { Fail(At + TEXT(": no cashier")); break; }
			const FString OfferWhy = MixedBatchFault(OfferedCards(Run));
			if (!OfferWhy.IsEmpty()) { Fail(At + TEXT(", the cashier's cards: ") + OfferWhy); }
			if (Faces(OfferedCards(Run)) != Faces(OfferedCards(Sam))) { Fail(At + TEXT(": the cashier's cards aren't the Samurai run's")); }
			for (int32 p = 0; p < Run.Packs.Num(); ++p)
			{
				const TArray<FCard>& Pack = Run.Packs[p].Cards;
				const FString PackWhy = MixedBatchFault(Pack);
				if (!PackWhy.IsEmpty()) { Fail(At + TEXT(", ") + Run.Packs[p].Name + TEXT(": ") + PackWhy); }
				if (!Sam.Packs.IsValidIndex(p) || Faces(Pack) != Faces(Sam.Packs[p].Cards)) { Fail(At + TEXT(": the packs aren't the Samurai run's")); }
				if (Run.Packs[p].Name == TEXT("PAIR PACK") && Pack.Num() == 2 && Pack[0].Rank <= 4)
				{
					// A pair of 2s to 4s: two monsters, not one twice.
					++LowPairs;
					if (WarlokMonsters::MonsterIdOfCard(Pack[0]) == WarlokMonsters::MonsterIdOfCard(Pack[1])) { Fail(At + TEXT(": a pair pack of one monster twice")); }
				}
			}
			// A reroll's cards are different decks too; the packs stay as they were.
			Run.Tokens = Sam.Tokens = 100;
			const TArray<FPack> Packs = Run.Packs;
			if (Reroll(Run) && Reroll(Sam))
			{
				const FString RerollWhy = MixedBatchFault(OfferedCards(Run));
				if (!RerollWhy.IsEmpty()) { Fail(At + TEXT(", the reroll: ") + RerollWhy); }
				if (Faces(OfferedCards(Run)) != Faces(OfferedCards(Sam))) { Fail(At + TEXT(": the reroll's cards aren't the Samurai run's")); }
				bool bKept = Packs.Num() == Run.Packs.Num();
				for (int32 p = 0; bKept && p < Packs.Num(); ++p) { bKept = SameCards(Packs[p].Cards, Run.Packs[p].Cards); }
				if (!bKept) { Fail(At + TEXT(": the reroll changed the packs")); }
			}
			else { Fail(At + TEXT(": no reroll on 100 chips")); }
			LeaveShop(Run);
			LeaveShop(Sam);
		}
	}
	// From the third table the free pick's ranks run to the Ace, and a royal is the royal card: a pick of royals shows fewer decks.
	TestTrue(*FString::Printf(TEXT("free picks of two decks or more: %d of %d"), PicksOfTwo, Picks), Picks > 0 && PicksOfTwo * 4 >= Picks * 3);
	TestTrue(*FString::Printf(TEXT("pair packs of 2s to 4s seen (%d), each two monsters"), LowPairs), LowPairs > 0);
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedSeed, "Warlok.Core.RunV2.Run.MixedTheSameSeedAndPicksGiveTheSameDecks", WRV2_TEST_FLAGS)
bool FWRV2MixedSeed::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	int32 Bad = 0, Differ = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	for (uint32 Seed = 1; Seed <= 20; ++Seed)
	{
		for (int32 Way = 0; Way < NumByRankWays; ++Way)
		{
			const FString At = FString::Printf(TEXT("seed %u, %s"), Seed, ByRankWayName(Way));
			FRunState A = StartRun(Seed, EStarterDeck::Mixed);
			FRunState B = StartRun(Seed, EStarterDeck::Mixed);
			const FDraftLog LA = DraftByRankAll(A, Way, Seed);
			const FDraftLog LB = DraftByRankAll(B, Way, Seed);
			bool bSame = LA.Offers.Num() == 13 && LB.Offers.Num() == 13;
			for (int32 r = 0; bSame && r < LA.Offers.Num(); ++r) { bSame = SameCards(LA.Offers[r], LB.Offers[r]); }
			if (!bSame || !SameCards(A.Deck, B.Deck)) { Fail(At + TEXT(": not the same cards in the same decks every round, and the same deck")); continue; }
			// Then the free pick and the cashier after the first table: the same again, decks and all.
			WinTable(A);
			WinTable(B);
			if (!(A.Phase == EPhase::Reward && B.Phase == EPhase::Reward && SameCards(A.PickOffer, B.PickOffer))) { Fail(At + TEXT(": not the same free pick")); continue; }
			const int32 I = Way % A.PickOffer.Num();
			bool bCashier = PickCard(A, I) && PickCard(B, I) && A.Phase == EPhase::Shop && SameCards(OfferedCards(A), OfferedCards(B)) && A.Packs.Num() == B.Packs.Num();
			for (int32 p = 0; bCashier && p < A.Packs.Num(); ++p) { bCashier = SameCards(A.Packs[p].Cards, B.Packs[p].Cards); }
			if (!bCashier || !SameCards(A.Deck, B.Deck)) { Fail(At + TEXT(": not the same cashier")); }
		}
		// Another seed, other decks: the draft by rank has no chance in its cards, so the 2s are the same four, in other decks.
		FRunState X = StartRun(Seed, EStarterDeck::Mixed), Y = StartRun(Seed * 1000u + 7u, EStarterDeck::Mixed);
		AutoPick(X);
		AutoPick(Y);
		if (Faces(X.PickOffer) != Faces(Y.PickOffer)) { Fail(FString::Printf(TEXT("seed %u: another seed's 2s aren't the same cards"), Seed)); }
		Differ += Ids(X.PickOffer) != Ids(Y.PickOffer) ? 1 : 0;
	}
	TestTrue(*FString::Printf(TEXT("another seed, other decks (the 2s in other decks for %d of 20 seeds)"), Differ), Differ >= 18);
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedMix, "Warlok.Core.RunV2.Run.MixedDecksHoldThreeDecksOrMoreOnMostSeeds", WRV2_TEST_FLAGS)
bool FWRV2MixedMix::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	constexpr int32 N = WarlokMonsters::NumDecks;
	TArray<int32> Drafted, AtEnd, Pool;
	Drafted.Init(0, N + 1);
	AtEnd.Init(0, N + 1);
	Pool.Init(0, N + 1);
	int32 PerDeck[N + 1] = {};
	int32 Wins = 0, Cards = 0;
	// The v2 run: the draft by rank (auto picks), then played to its end (SimulateRun: the duels, the free picks, the cashiers).
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		DraftAll(Run, EDraftWay::Auto);
		++Drafted[FMath::Clamp(DecksOf(Run.Deck).Num(), 0, N)];
		for (const FCard& Cd : Run.Deck) { ++PerDeck[FMath::Clamp(static_cast<int32>(DeckOf(Cd)), 0, N)]; }
		const FRunSim Sim = SimulateRun(Seed);
		TestTrue(*FString::Printf(TEXT("seed %u: ends on the summary or a loss, not %s"), Seed, *PhaseName(Sim.EndPhase)), Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
		TestTrue(*FString::Printf(TEXT("seed %u: no fewer decks at the end than drafted"), Seed), Sim.MonsterDecks >= DecksOf(Run.Deck).Num());
		++AtEnd[FMath::Clamp(Sim.MonsterDecks, 0, N)];
		Wins += Sim.bWon ? 1 : 0;
		Cards += Sim.DeckSize;
	}
	const int32 DraftedThree = Drafted[3] + Drafted[4] + Drafted[5], EndThree = AtEnd[3] + AtEnd[4] + AtEnd[5];
	TestTrue(*FString::Printf(TEXT("the drafted 13 wear three decks or more on most seeds (%d of 40)"), DraftedThree), DraftedThree >= 36);
	TestTrue(*FString::Printf(TEXT("and the deck at the run's end (%d of 40)"), EndThree), EndThree >= 36);
	// The 15-pick draft (§2.1) mixes as well.
	GStartDeck = 15;
	GDraftByRank = 0;
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		DraftAll(Run, EDraftWay::Auto);
		++Pool[FMath::Clamp(DecksOf(Run.Deck).Num(), 0, N)];
	}
	const int32 PoolThree = Pool[3] + Pool[4] + Pool[5];
	TestTrue(*FString::Printf(TEXT("the 15-pick draft too (%d of 40)"), PoolThree), PoolThree >= 36);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 mixed decks, seeds 1-40 (decks worn: seeds): the drafted 13 %s; at the run's end %s; the 15-pick draft %s"),
		*DeckHist(Drafted), *DeckHist(AtEnd), *DeckHist(Pool)));
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 mixed decks, the drafted 13s' cards by deck: Samurai %d, Dragons %d, Arcane %d, Undead %d, Golems %d, royals %d; whole runs won %d/40, the deck ends on %.1f"),
		PerDeck[static_cast<int32>(EDeck::Samurai)], PerDeck[static_cast<int32>(EDeck::Dragons)], PerDeck[static_cast<int32>(EDeck::Arcane)],
		PerDeck[static_cast<int32>(EDeck::Undead)], PerDeck[static_cast<int32>(EDeck::Golems)], PerDeck[0], Wins, Cards / 40.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedMira, "Warlok.Core.RunV2.Run.MixedMiraPlaysOneMonsterDeckFromTheSeed", WRV2_TEST_FLAGS)
bool FWRV2MixedMira::RunTest(const FString&)
{
	const FRunSwitches Keep;
	GMixedDecks = 1;
	int32 Bad = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	// Table by table: Hana's Samurai, Mira (the seed's), Silas's Arcane, Ottilie's Undead, Vesper's Golems, Celestine's Dragons.
	const EDeck Theirs[6] = { EDeck::Samurai, EDeck::None, EDeck::Arcane, EDeck::Undead, EDeck::Golems, EDeck::Dragons };
	int32 Seen[WarlokMonsters::NumDecks + 1] = {};
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		FRunState Sam = StartRun(Seed, EStarterDeck::Samurai);
		for (int32 N = 0; N < NumNodes() && N < 6; ++N)
		{
			Run.Node = Sam.Node = N;
			const FString At = FString::Printf(TEXT("seed %u, table %d (%s)"), Seed, N + 1, GetNode(N).RivalName);
			const EDeck Hers = RivalMonsterDeck(Run, N);
			const TArray<FCard> Deck = RivalDeck(Run);
			if (Deck.Num() == 0 || Deck.ContainsByPredicate([Hers](const FCard& Cd) { return DeckOf(Cd) != Hers; })) { Fail(At + TEXT(": not one monster deck")); }
			if (N == 1)
			{
				if (Hers == EDeck::None) { Fail(At + TEXT(": Mira plays the classic cards")); continue; }
				if (RivalMonsterDeck(StartRun(Seed, EStarterDeck::Mixed), 1) != Hers) { Fail(At + TEXT(": another deck for the same seed")); }
				++Seen[static_cast<int32>(Hers)];
				const FState Duel = MakeDuel(Run); // her duel deals it
				TArray<FCard> Dealt = Duel.Players[1].Deck;
				Dealt.Append(Duel.Players[1].Hand);
				if (Dealt.Num() != Deck.Num() || Dealt.ContainsByPredicate([Hers](const FCard& Cd) { return DeckOf(Cd) != Hers; })) { Fail(At + TEXT(": her duel deals another deck")); }
			}
			else if (Hers != Theirs[N] || !SameCards(Deck, RivalDeck(Sam)))
			{
				Fail(At + TEXT(": not the deck this rival plays against a deck of one"));
			}
		}
	}
	for (int32 d = 1; d <= WarlokMonsters::NumDecks; ++d)
	{
		TestTrue(*FString::Printf(TEXT("Mira plays %s on some seeds (%d of 40)"), *WarlokMonsters::DeckName(static_cast<EDeck>(d)), Seen[d]), Seen[d] > 0);
	}
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 mixed decks: Mira's deck over seeds 1-40: Samurai %d, Dragons %d, Arcane %d, Undead %d, Golems %d"),
		Seen[1], Seen[2], Seen[3], Seen[4], Seen[5]));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2MixedSaves, "Warlok.Core.RunV2.Run.MixedRunsSaveLoadAndPlayToTheirEnd", WRV2_TEST_FLAGS)
bool FWRV2MixedSaves::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	// The draft's first round, the deck still empty, kept and back.
	FRunSave First;
	First.Run = StartRun(4242u, EStarterDeck::Mixed);
	TArray<uint8> Bytes, Again;
	WriteRunSave(First, Bytes);
	FRunSave Back;
	if (!TestTrue(TEXT("a mixed draft's first round reads back"), ReadRunSave(Bytes, Back))) { return false; }
	TestTrue(TEXT("Mixed, drafting by rank, its deck empty"), Back.Run.Starter == EStarterDeck::Mixed && Back.Run.Phase == EPhase::Draft && Back.Run.Deck.Num() == 0
		&& IsRunActive(Back.Run) && DraftsByRank(Back.Run));
	TestTrue(TEXT("the same Aces"), SameCards(Back.Run.PickOffer, First.Run.PickOffer));
	TestEqual(TEXT("its name on the title's line (\"MIXED \u00B7 DRAFT 1 / 13\")"), StarterDeckName(Back.Run.Starter).ToUpper(), FString(TEXT("MIXED")));

	// Six picks in: kept and back, the cards' decks and all.
	FRunSave Mid = First;
	for (int32 i = 0; i < 6; ++i) { AutoPick(Mid.Run); }
	TArray<uint8> MidBytes;
	WriteRunSave(Mid, MidBytes);
	FRunSave MidBack;
	if (!TestTrue(TEXT("six picks in reads back"), ReadRunSave(MidBytes, MidBack))) { return false; }
	WriteRunSave(MidBack, Again);
	TestTrue(TEXT("the copy writes the same bytes"), Again == MidBytes);
	TestTrue(TEXT("the same deck and cards on show, in their decks"), SameCards(MidBack.Run.Deck, Mid.Run.Deck) && SameCards(MidBack.Run.PickOffer, Mid.Run.PickOffer)
		&& MidBack.Run.Serial == Mid.Run.Serial && MidBack.Run.DraftRound == 6 && MidBack.Run.DraftPicks == 13);
	TestTrue(*FString::Printf(TEXT("still Mixed, its cards in more than one deck (%s)"), *Ids(MidBack.Run.Deck)), MidBack.Run.Starter == EStarterDeck::Mixed && DecksOf(MidBack.Run.Deck).Num() >= 2);
	TestEqual(TEXT("the words"), PickLabel(MidBack.Run), FString(TEXT("PICK 1 \u00B7 7 / 13")));
	{
		// Resumed in a game with every switch off (today's 52, a deck to pick): it drafts on mixed, as the kept one does.
		const FRunSwitches Today;
		FRunState A = Mid.Run, B = MidBack.Run;
		DraftAll(A, EDraftWay::Auto);
		DraftAll(B, EDraftWay::Auto);
		TestTrue(TEXT("both end on the map with the same 13"), A.Phase == EPhase::Map && B.Phase == EPhase::Map && B.Deck.Num() == 13 && SameCards(A.Deck, B.Deck));
		bool bMixed = DecksOf(B.Deck).Num() >= 2;
		for (const FCard& Cd : B.Deck) { bMixed &= MixedCardFault(Cd).IsEmpty(); }
		TestTrue(TEXT("every card still a mixed run's"), bMixed);
	}

	// The free pick after a win, kept and back, then the same cashier; the cashier kept and back.
	FRunSave Pick;
	Pick.Run = StartRun(99u, EStarterDeck::Mixed);
	DraftAll(Pick.Run, EDraftWay::Auto);
	WinTable(Pick.Run);
	if (!TestTrue(TEXT("a free pick"), Pick.Run.Phase == EPhase::Reward)) { return false; }
	WriteRunSave(Pick, Bytes);
	if (!TestTrue(TEXT("the free pick reads back"), ReadRunSave(Bytes, Back))) { return false; }
	TestTrue(TEXT("its cards, in their decks"), Back.Run.Phase == EPhase::Reward && SameCards(Back.Run.PickOffer, Pick.Run.PickOffer));
	TestTrue(TEXT("both pick"), PickCard(Pick.Run, 0) && PickCard(Back.Run, 0));
	bool bCashier = Back.Run.Phase == EPhase::Shop && SameCards(OfferedCards(Back.Run), OfferedCards(Pick.Run)) && Back.Run.Packs.Num() == Pick.Run.Packs.Num();
	for (int32 p = 0; bCashier && p < Back.Run.Packs.Num(); ++p) { bCashier = SameCards(Back.Run.Packs[p].Cards, Pick.Run.Packs[p].Cards); }
	TestTrue(TEXT("the same cashier, in the same decks"), bCashier);
	WriteRunSave(Pick, Bytes);
	FRunSave AtCashier;
	bool bKept = ReadRunSave(Bytes, AtCashier) && AtCashier.Run.Phase == EPhase::Shop && SameCards(OfferedCards(AtCashier.Run), OfferedCards(Pick.Run))
		&& SameCards(AtCashier.Run.Deck, Pick.Run.Deck) && AtCashier.Run.Packs.Num() == Pick.Run.Packs.Num();
	for (int32 p = 0; bKept && p < AtCashier.Run.Packs.Num(); ++p) { bKept = SameCards(AtCashier.Run.Packs[p].Cards, Pick.Run.Packs[p].Cards); }
	TestTrue(TEXT("the cashier reads back, its cards and packs in their decks"), bKept);

	// Played to its end: the kept run and the one the save brought back are the same run, to the last table.
	const FRunSim FromKept = SimulateRunFrom(Mid.Run);
	const FRunSim FromBack = SimulateRunFrom(MidBack.Run);
	TestTrue(*FString::Printf(TEXT("from six picks in, kept or brought back: the same run (%s, %d tables)"), *PhaseName(FromBack.EndPhase), FromBack.NodesCleared),
		SameSim(FromKept, FromBack) && (FromBack.EndPhase == EPhase::Summary || FromBack.EndPhase == EPhase::Defeat));
	// SimulateRun plays mixed runs (the autoplay's) to their end over several seeds.
	for (uint32 Seed = 1; Seed <= 8; ++Seed)
	{
		const FRunSim Sim = SimulateRun(Seed);
		const FString At = FString::Printf(TEXT("seed %u"), Seed);
		TestTrue(*FString::Printf(TEXT("%s: ends on the summary or a loss, not %s"), *At, *PhaseName(Sim.EndPhase)), Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
		TestTrue(*FString::Printf(TEXT("%s: the 13 drafted and a free card a win (%d cards, %d tables)"), *At, Sim.DeckSize, Sim.NodesCleared),
			Sim.DeckSize >= 13 + FMath::Min(Sim.NodesCleared, NumNodes() - 1));
		TestTrue(*FString::Printf(TEXT("%s: the deck in three decks or more (%d)"), *At, Sim.MonsterDecks), Sim.MonsterDecks >= 3);
	}

	{
		// Old saves still load: a run of one deck kept by version 3 or 4 keeps its deck's number. Mixed is a deck this game has; one past
		// it reads as no save. A records file from before Mixed (eleven decks) reads, Mixed's record clean.
		const FRunSwitches Today;
		FRunSave Old;
		Old.Run = StartRun(77u, EStarterDeck::Samurai);
		WinTable(Old.Run);
		TArray<uint8> V3, V4;
		WriteRunSave(Old, V3, 3);
		WriteRunSave(Old, V4);
		FRunSave B3, B4;
		TestTrue(TEXT("a Samurai run kept by version 3 loads, Samurai"), ReadRunSave(V3, B3) && B3.Run.Starter == EStarterDeck::Samurai && SameCards(B3.Run.Deck, Old.Run.Deck));
		TestTrue(TEXT("and by version 4"), ReadRunSave(V4, B4) && B4.Run.Starter == EStarterDeck::Samurai && SameCards(B4.Run.Deck, Old.Run.Deck));
		FRunSave Mx = Old;
		Mx.Run.Starter = EStarterDeck::Mixed;
		TArray<uint8> MxBytes;
		WriteRunSave(Mx, MxBytes, 3);
		FRunSave MxBack;
		TestTrue(TEXT("a Mixed run loads, by version 3 too"), ReadRunSave(MxBytes, MxBack) && MxBack.Run.Starter == EStarterDeck::Mixed);
		Mx.Run.Starter = static_cast<EStarterDeck>(NumStarterDecks);
		WriteRunSave(Mx, MxBytes);
		TestFalse(TEXT("a deck past Mixed reads as no save"), ReadRunSave(MxBytes, MxBack));
		TArray<FDeckRecord> Eleven;
		Eleven.SetNum(static_cast<int32>(EStarterDeck::Mixed));
		Eleven[static_cast<int32>(EStarterDeck::Golems)] = { 2, 1, 6 };
		TArray<uint8> Rec;
		WriteRecords(Eleven, Rec);
		TArray<FDeckRecord> RecBack;
		TestTrue(TEXT("eleven decks' records read as twelve, Mixed's clean"), ReadRecords(Rec, RecBack) && RecBack.Num() == NumStarterDecks
			&& RecBack[static_cast<int32>(EStarterDeck::Golems)].Runs == 2 && RecBack[static_cast<int32>(EStarterDeck::Mixed)].Runs == 0);
	}
	return true;
}

// ---------- Playtest 7: random suits in the draft (GDraftRandomSuits; Justin, 2026-11-26: "maybe we should randomize the suits a bit ...
// Note every card could have a heart, diamond, spade, or club suit so the randomizer could push other cards not just cards in the premade
// decks"; his pick: "Add random suits") ----------

/** What's wrong with a number round the draft by rank shows with random suits (nothing: empty; a royal round: nothing to say), Held the
 *  suits the deck held before it: four cards of the round's rank, four different monsters of that rank, each carried in its card's id,
 *  every suit under the cap, spades to clubs. */
static FString RandomRoundFault(const TArray<FCard>& Shown, const int32 (&Held)[4])
{
	const int32 Rank = Shown.Num() > 0 ? Shown[0].Rank : 0;
	if (Rank < 2 || Rank > 10) { return FString(); }
	if (Shown.Num() != 4) { return FString::Printf(TEXT("%d cards on show, not 4 [%s]"), Shown.Num(), *Ids(Shown)); }
	TSet<FString> Monsters;
	int32 Last = -1;
	for (const FCard& C : Shown)
	{
		const FString M = WarlokMonsters::MonsterIdOfCard(C);
		if (C.Rank != Rank || WarlokMonsters::MonsterRank(M) != Rank) { return C.Id + TEXT(": not a monster of the round's rank"); }
		if (WarlokMonsters::MonsterName(M).IsEmpty()) { return C.Id + TEXT(": no monster of the 105"); }
		if (!C.Id.StartsWith(FString::Printf(TEXT("p0.%s-x"), *M)) || !C.Id.EndsWith(Face(C))) { return C.Id + TEXT(": its monster and face aren't its id"); }
		const int32 S = static_cast<int32>(C.Suit) & 3;
		if (Held[S] >= GDraftSuitCap) { return C.Id + TEXT(": a suit at the cap"); }
		if (S < Last) { return FString::Printf(TEXT("not spades to clubs [%s]"), *Ids(Shown)); }
		Last = S;
		Monsters.Add(M);
	}
	return Monsters.Num() == Shown.Num() ? FString() : FString::Printf(TEXT("a monster twice [%s]"), *Ids(Shown));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RandomSuitsOff, "Warlok.Core.RunV2.Run.RandomSuitsIsOffByDefaultAndLeavesOtherDrafts", WRV2_TEST_FLAGS)
bool FWRV2RandomSuitsOff::RunTest(const FString&)
{
	const FRunSwitches Keep;
	TestEqual(TEXT("off by default"), GDraftRandomSuits, 0);
	FRunSwitches::V2Mixed();
	// Off, a Mixed draft by rank is Playtest 5's: each open suit once a round, its card its deck's monster for that suit.
	FRunState Run = StartRun(31u, EStarterDeck::Mixed);
	int32 Rounds = 0;
	while (Run.Phase == EPhase::Draft && Rounds < 20)
	{
		++Rounds;
		TSet<int32> Suits;
		for (const FCard& C : Run.PickOffer)
		{
			TestFalse(*FString::Printf(TEXT("%s: no monster of its own in its id"), *C.Id), C.Id.Contains(TEXT("_")));
			TestFalse(*FString::Printf(TEXT("%s: a suit once a round"), *C.Id), Suits.Contains(static_cast<int32>(C.Suit)));
			Suits.Add(static_cast<int32>(C.Suit));
		}
		if (!AutoPick(Run)) { break; }
	}
	TestEqual(TEXT("13 rounds"), Rounds, 13);
	// On, a run of one monster deck drafts as before: only a Mixed run's cards come from any deck.
	GDraftRandomSuits = 1;
	FRunState One = StartRun(31u, EStarterDeck::Dragons);
	for (int32 r = 0; r < 3 && One.Phase == EPhase::Draft; ++r)
	{
		for (const FCard& C : One.PickOffer) { TestFalse(*FString::Printf(TEXT("%s: a Dragons draft keeps its cards"), *C.Id), C.Id.Contains(TEXT("_"))); }
		AutoPick(One);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RandomSuitsRounds, "Warlok.Core.RunV2.Run.RandomSuitsShowFourMonstersOfTheRankOnOpenSuits", WRV2_TEST_FLAGS)
bool FWRV2RandomSuitsRounds::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	int32 Rounds = 0, SuitTwice = 0, OffDeckSuit = 0;
	TSet<FString> Seen;
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
		while (Run.Phase == EPhase::Draft)
		{
			int32 Held[4] = {};
			for (const FCard& C : Run.Deck) { ++Held[static_cast<int32>(C.Suit) & 3]; }
			const TArray<FCard> Shown = Run.PickOffer;
			if (Shown.Num() > 0 && WarlokCore::IsNumber(Shown[0]))
			{
				++Rounds;
				const FString Why = RandomRoundFault(Shown, Held);
				if (!TestTrue(*FString::Printf(TEXT("seed %u: %s"), Seed, *Why), Why.IsEmpty())) { return false; }
				TSet<int32> Suits;
				for (const FCard& C : Shown)
				{
					const int32 S = static_cast<int32>(C.Suit) & 3;
					SuitTwice += Suits.Contains(S) ? 1 : 0;
					Suits.Add(S);
					const FString M = WarlokMonsters::MonsterIdOfCard(C);
					Seen.Add(M);
					OffDeckSuit += M != WarlokMonsters::MonsterId(WarlokMonsters::DeckOfCard(C), C.Rank, C.Suit) ? 1 : 0;
				}
			}
			else
			{
				// The royals' rounds (each suit its own spell or trap) as before: each open suit once, the plain royal card.
				TSet<int32> Suits;
				for (const FCard& C : Shown)
				{
					TestTrue(*FString::Printf(TEXT("%s: a royal round as before"), *C.Id), !C.Id.Contains(TEXT("_")) && !Suits.Contains(static_cast<int32>(C.Suit)));
					Suits.Add(static_cast<int32>(C.Suit));
				}
			}
			if (!AutoPick(Run)) { break; }
		}
		int32 Held[4] = {};
		for (const FCard& C : Run.Deck) { ++Held[static_cast<int32>(C.Suit) & 3]; }
		TestEqual(*FString::Printf(TEXT("seed %u: 13 cards"), Seed), Run.Deck.Num(), 13);
		for (int32 s = 0; s < 4; ++s) { TestTrue(*FString::Printf(TEXT("seed %u: at most %d of a suit"), Seed, GDraftSuitCap), Held[s] <= GDraftSuitCap); }
	}
	TestEqual(TEXT("40 drafts' number rounds, 2 to 10"), Rounds, 40 * 9);
	TestTrue(TEXT("a round may show a suit twice"), SuitTwice > 0);
	TestTrue(TEXT("monsters come on suits their decks don't give them"), OffDeckSuit > 0);
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 random suits, seeds 1-40: %d number rounds; %d cards on a suit already shown that round; %d of %d cards on a suit their deck doesn't give them; %d of the 105 monsters on show"),
		Rounds, SuitTwice, OffDeckSuit, Rounds * 4, Seen.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RandomSuitsSeed, "Warlok.Core.RunV2.Run.RandomSuitsTheSameSeedAndPicksGiveTheSameCards", WRV2_TEST_FLAGS)
bool FWRV2RandomSuitsSeed::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	FRunState A = StartRun(777u, EStarterDeck::Mixed);
	FRunState B = StartRun(777u, EStarterDeck::Mixed);
	for (int32 r = 0; r < 13 && A.Phase == EPhase::Draft; ++r)
	{
		TestEqual(*FString::Printf(TEXT("round %d on show"), r + 1), Ids(A.PickOffer), Ids(B.PickOffer));
		const int32 Pick = r % FMath::Max(1, A.PickOffer.Num());
		PickCard(A, Pick);
		PickCard(B, Pick);
	}
	TestTrue(TEXT("the same 13"), SameCards(A.Deck, B.Deck));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RandomSuitsIds, "Warlok.Core.RunV2.Run.RandomSuitsCardsCarryTheirMonster", WRV2_TEST_FLAGS)
bool FWRV2RandomSuitsIds::RunTest(const FString&)
{
	using namespace WarlokMonsters;
	const FCard Drake = WarlokCore::MakeCard(TEXT("p0.drg_7b-x5-7H"), 7, ESuit::H);
	TestEqual(TEXT("its monster: the black Dragons 7, on a heart"), MonsterIdOfCard(Drake), FString(TEXT("drg_7b")));
	TestEqual(TEXT("its deck"), static_cast<int32>(DeckOfCard(Drake)), static_cast<int32>(EDeck::Dragons));
	TestEqual(TEXT("the deck's own 7 of hearts is the red one"), MonsterIdOfCard(WarlokCore::MakeCard(TEXT("p0.drg-x6-7H"), 7, ESuit::H)), FString(TEXT("drg_7r")));
	TestEqual(TEXT("a monster of another rank: the deck's for the card"), MonsterIdOfCard(WarlokCore::MakeCard(TEXT("p0.drg_7b-x7-9H"), 9, ESuit::H)), FString(TEXT("drg_9h")));
	TestEqual(TEXT("not one of the 105: the deck's for the card"), MonsterIdOfCard(WarlokCore::MakeCard(TEXT("p0.drg_77-x8-7H"), 7, ESuit::H)), FString(TEXT("drg_7r")));
	TestEqual(TEXT("its prefix"), MonsterPrefix(TEXT("p0"), TEXT("drg_7b")), FString(TEXT("p0.drg_7b")));
	TestEqual(TEXT("no monster, no tag"), MonsterPrefix(TEXT("p0"), TEXT("nope_7")), FString(TEXT("p0")));
	TestEqual(TEXT("the traces leave it out, as a deck's tag"), ClassicIds(TEXT("p0.drg_7b-x5-7H+p1.sam-3H+p0-x2-AS")), FString(TEXT("p0-x5-7H+p1-3H+p0-x2-AS")));
	TestEqual(TEXT("2-4: one a deck"), MonstersOfRank(3).Num(), 5);
	TestEqual(TEXT("5-7: one a colour"), MonstersOfRank(6).Num(), 10);
	TestEqual(TEXT("8-10: one a suit"), MonstersOfRank(9).Num(), 20);
	const int32 KeepElement = WarlokCore::GElementFromMonster;
	WarlokCore::GElementFromMonster = 1;
	TestEqual(TEXT("its element is its monster's, whatever its suit"), static_cast<int32>(WarlokCore::CardElement(Drake)), static_cast<int32>(MonsterElement(TEXT("drg_7b"))));
	WarlokCore::GElementFromMonster = KeepElement;
	// Kept and back, a card wearing its own monster among the picks.
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	FRunSave Kept;
	Kept.Run = StartRun(99u, EStarterDeck::Mixed);
	AutoPick(Kept.Run); // an Ace
	AutoPick(Kept.Run); // a 2, its monster in its id
	TArray<uint8> Bytes;
	WriteRunSave(Kept, Bytes);
	FRunSave Back;
	TestTrue(TEXT("a random-suit draft reads back"), ReadRunSave(Bytes, Back) && SameCards(Back.Run.Deck, Kept.Run.Deck) && Ids(Back.Run.PickOffer) == Ids(Kept.Run.PickOffer));
	bool bOwn = false;
	for (const FCard& C : Back.Run.Deck) { bOwn |= C.Id.StartsWith(FString::Printf(TEXT("p0.%s-x"), *MonsterIdOfCard(C))); }
	TestTrue(TEXT("with a card wearing its own monster"), bOwn);
	return true;
}

// ---------- The rivals' decks by the player's rules (GRivalDraft; Justin, 2026-11-26: "The enemy deck needs to be balanced closer to the
// rules we changed", after Hana's 20 cards fused two pairs and a three of a kind against his 13 of one each and won) ----------

/** The cards' ids in alphabetical order: the same cards in any order read the same. */
static FString SortedIds(const TArray<FCard>& Cards)
{
	TArray<FString> Out;
	for (const FCard& Cd : Cards) { Out.Add(Cd.Id); }
	Out.Sort();
	return FString::Join(Out, TEXT(" "));
}

/** What's wrong with the deck the rival at table Node of Run plays while GRivalDraft is on (nothing: an empty list). It holds 13 + Node
 *  cards. The first 13 are one of each rank in the draft by rank's order (A, 2 ... K); then comes a card for each table before this
 *  one, of the free-pick ranks that table gives (WinPickRanks). The suits, in the 13 and in the whole deck: at most GDraftSuitCap of
 *  one while four caps hold the cards; past that, every suit at the cap and the rest as even as can be. A number card wears the rival's
 *  monster deck, the deck's own monster for its rank and suit; a royal is the plain royal card. Each id is "p1", the deck's tag, then
 *  the card's face, and a second copy's ends in "b" ("p1.sam-7Hb"), so no id comes twice. */
static TArray<FString> RivalDraftFaults(const FRunState& Run, int32 Node, const TArray<FCard>& Deck)
{
	TArray<FString> Bad;
	if (Deck.Num() != 13 + Node) { Bad.Add(FString::Printf(TEXT("%d cards, not 13 + %d [%s]"), Deck.Num(), Node, *Ids(Deck))); }
	TArray<FCard> First13 = Deck;
	First13.SetNum(FMath::Min(13, Deck.Num()));
	if (RankLine(First13) != FString::Join(JustinsRanks(), TEXT(", "))) { Bad.Add(TEXT("the 13 aren't one of each rank, A to K: ") + Faces(First13)); }
	for (int32 t = 0; 13 + t < Deck.Num(); ++t)
	{
		int32 Lo = 0, Hi = 0;
		WinPickRanks(t, Lo, Hi);
		const FCard& Cd = Deck[13 + t];
		if (Cd.Rank < Lo || Cd.Rank > Hi) { Bad.Add(FString::Printf(TEXT("the card for table %d, %s, isn't of its free pick's ranks (%d-%d)"), t + 1, *Face(Cd), Lo, Hi)); }
	}
	const int32 Cap = GDraftSuitCap;
	auto CheckSuits = [Cap, &Bad](const TArray<FCard>& Cards)
	{
		const FSuitCount Count(Cards);
		const bool bOk = Cards.Num() <= 4 * Cap ? Count.Most() <= Cap : (Count.Fewest() >= Cap && Count.Most() - Count.Fewest() <= 1);
		if (!bOk) { Bad.Add(FString::Printf(TEXT("%d cards with the cap at %d: suits %d %d %d %d [%s]"), Cards.Num(), Cap, Count.N[0], Count.N[1], Count.N[2], Count.N[3], *Faces(Cards))); }
	};
	CheckSuits(First13); // the 13
	CheckSuits(Deck);    // and the whole deck
	const EDeck Theirs = RivalMonsterDeck(Run, Node);
	TMap<FString, int32> Copies;
	TSet<FString> IdSet;
	for (const FCard& Cd : Deck)
	{
		const bool bNumber = WarlokCore::IsNumber(Cd);
		const FString Base = FString::Printf(TEXT("%s-%s"), *WarlokMonsters::IdPrefix(TEXT("p1"), bNumber ? Theirs : EDeck::None), *Face(Cd));
		const int32 Copy = Copies.FindOrAdd(Base)++;
		const FString Want = Copy > 0 ? FString::Printf(TEXT("%s%c"), *Base, TCHAR('a' + Copy)) : Base;
		if (Cd.Id != Want) { Bad.Add(FString::Printf(TEXT("%s isn't %s"), *Cd.Id, *Want)); }
		if (bNumber && DeckOf(Cd) != Theirs) { Bad.Add(Cd.Id + TEXT(": not the rival's monster deck")); }
		if (!bNumber && DeckOf(Cd) != EDeck::None) { Bad.Add(Cd.Id + TEXT(": a royal in a monster deck")); }
		if (bNumber && Theirs != EDeck::None && WarlokMonsters::MonsterIdOfCard(Cd) != WarlokMonsters::MonsterId(Theirs, Cd.Rank, Cd.Suit))
		{
			Bad.Add(Cd.Id + TEXT(": not its deck's own monster for its rank and suit"));
		}
		IdSet.Add(Cd.Id);
	}
	if (IdSet.Num() != Deck.Num()) { Bad.Add(TEXT("an id twice: ") + Ids(Deck)); }
	return Bad;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RivalDraftOff, "Warlok.Core.RunV2.Run.RivalDraftIsOffByDefaultAndLeavesTodaysDecks", WRV2_TEST_FLAGS)
bool FWRV2RivalDraftOff::RunTest(const FString&)
{
	const FRunSwitches Keep;
	TestEqual(TEXT("off by default: the rivals' themed decks"), RunV2Defaults::RivalDraft, 0);
	TestEqual(TEXT("each test starts from it"), GRivalDraft, 0);
	int32 Bad = 0, Decks = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	// Off, a rival plays today's deck: its themed deck in its monster deck, cut by table (warlok.Balance.RivalDeck) or not, for every
	// look. Turning the switch on and off again leaves nothing behind.
	const int32 Cut[6] = { 20, 24, 28, 32, 36, 52 };
	for (const FString& Sizes : { FString(), FString(TEXT("20 24 28 32 36 52")) })
	{
		GRivalDeckSizes = Sizes;
		for (const EStarterDeck Look : { EStarterDeck::Standard, EStarterDeck::Samurai, EStarterDeck::Golems, EStarterDeck::Mixed })
		{
			for (const uint32 Seed : { 7u, 42u })
			{
				FRunState Run = StartRun(Seed, Look);
				for (int32 N = 0; N < NumNodes(); ++N)
				{
					Run.Node = N;
					const FString At = FString::Printf(TEXT("%s, seed %u, table %d, the cut \"%s\""), *StarterDeckName(Look), Seed, N + 1, *Sizes);
					const TArray<FCard> Today = CutDeck(ThemedDeck(RivalDeckKind(N), WarlokMonsters::IdPrefix(TEXT("p1"), RivalMonsterDeck(Run, N))), RivalDeckSize(N));
					const TArray<FCard> Off = RivalDeck(Run);
					GRivalDraft = 1;
					const TArray<FCard> On = RivalDeck(Run);
					GRivalDraft = 0;
					++Decks;
					if (!SameCards(Off, Today)) { Fail(At + TEXT(": not today's deck")); }
					if (Off.Num() != (Sizes.IsEmpty() ? 52 : Cut[FMath::Min(N, 5)])) { Fail(FString::Printf(TEXT("%s: %d cards"), *At, Off.Num())); }
					if (!SameCards(RivalDeck(Run), Today)) { Fail(At + TEXT(": the switch on and off again changed it")); }
					if (SameCards(On, Today)) { Fail(At + TEXT(": on, still today's deck")); }
					const FState Duel = MakeDuel(Run);
					TArray<FCard> Dealt = Duel.Players[1].Deck;
					Dealt.Append(Duel.Players[1].Hand);
					if (SortedIds(Dealt) != SortedIds(Today)) { Fail(At + TEXT(": the duel deals another deck")); }
				}
			}
		}
	}
	// Today's ids, as they were: the boss's Low Court in Dragons, its second 2 of spades with its "b".
	GRivalDeckSizes.Reset();
	FRunState Sam = StartRun(7, EStarterDeck::Samurai);
	Sam.Node = NumNodes() - 1;
	const TArray<FCard> Boss = RivalDeck(Sam);
	TestTrue(*FString::Printf(TEXT("the boss: the Low Court's 52 in Dragons, p1.drg-2S then p1.drg-2Sb (%d cards, %s first)"), Boss.Num(), Boss.Num() > 0 ? *Boss[0].Id : TEXT("none")),
		Boss.Num() == 52 && Boss[0].Id == TEXT("p1.drg-2S") && Boss.ContainsByPredicate([](const FCard& Cd) { return Cd.Id == TEXT("p1.drg-2Sb"); }));
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 the rival draft off: %d rival decks are today's (4 looks, 2 seeds, 6 tables, the cut off and on)"), Decks));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RivalDraftDecks, "Warlok.Core.RunV2.Run.RivalDraftDeals13AndACardATableByThePlayersRules", WRV2_TEST_FLAGS)
bool FWRV2RivalDraftDecks::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	GRivalDraft = 1;
	TestEqual(TEXT("v2's cut is set (and must not apply)"), GRivalDeckSizes, FString(TEXT("20 24 28 32 36 52")));
	int32 Bad = 0, Decks = 0, Differ = 0;
	auto Fail = [this, &Bad](const FString& Why) { if (++Bad <= 12) { AddError(Why); } };
	TSet<int32> AceSuits;
	for (const EStarterDeck Look : { EStarterDeck::Mixed, EStarterDeck::Samurai, EStarterDeck::Standard })
	{
		for (uint32 Seed = 1; Seed <= 40; ++Seed)
		{
			FRunState Run = StartRun(Seed, Look);
			// The same run later on: drafted, its chips and wins moved on.
			FRunState Later = Run;
			DraftAll(Later, EDraftWay::Auto);
			Later.Tokens = 7;
			Later.DuelsWon = 3;
			for (int32 N = 0; N < NumNodes(); ++N)
			{
				Run.Node = Later.Node = N;
				const FString At = FString::Printf(TEXT("%s, seed %u, table %d (%s)"), *StarterDeckName(Look), Seed, N + 1, GetNode(N).RivalName);
				const TArray<FCard> Deck = RivalDeck(Run);
				++Decks;
				for (const FString& Why : RivalDraftFaults(Run, N, Deck)) { Fail(At + TEXT(": ") + Why); }
				// Only the run seed and the table choose: a fresh run of the seed, the same run later on, and the cut off all meet this deck.
				FRunState Fresh = StartRun(Seed, Look);
				Fresh.Node = N;
				if (!SameCards(RivalDeck(Fresh), Deck)) { Fail(At + TEXT(": another deck for the same seed and table")); }
				if (!SameCards(RivalDeck(Later), Deck)) { Fail(At + TEXT(": another deck later in the same run")); }
				GRivalDeckSizes.Reset();
				if (!SameCards(RivalDeck(Run), Deck)) { Fail(At + TEXT(": the cut changes it")); }
				GRivalDeckSizes = TEXT("20 24 28 32 36 52");
				// Its duel deals every card of it.
				const FState Duel = MakeDuel(Later);
				TArray<FCard> Dealt = Duel.Players[1].Deck;
				Dealt.Append(Duel.Players[1].Hand);
				if (SortedIds(Dealt) != SortedIds(Deck)) { Fail(At + TEXT(": its duel deals another deck")); }
				if (N == 0 && Look == EStarterDeck::Mixed && Deck.Num() > 0)
				{
					AceSuits.Add(static_cast<int32>(Deck[0].Suit));
					FRunState Other = StartRun(Seed + 1000u, Look);
					Differ += Faces(RivalDeck(Other)) != Faces(Deck) ? 1 : 0;
				}
			}
		}
	}
	TestTrue(*FString::Printf(TEXT("another seed, other suits (%d of 40 first tables)"), Differ), Differ >= 38);
	TestEqual(TEXT("the suits are drawn: the Ace comes on all four over the seeds"), AceSuits.Num(), 4);
	// Other caps: under 4 the 13 can't keep to it and come as even as they can (4 3 3 3); at 5 a suit may hold five.
	for (const int32 Cap : { 1, 2, 3, 5 })
	{
		GDraftSuitCap = Cap;
		for (uint32 Seed = 1; Seed <= 10; ++Seed)
		{
			FRunState Run = StartRun(Seed, EStarterDeck::Mixed);
			for (int32 N = 0; N < NumNodes(); ++N)
			{
				Run.Node = N;
				for (const FString& Why : RivalDraftFaults(Run, N, RivalDeck(Run))) { Fail(FString::Printf(TEXT("the cap at %d, seed %u, table %d: %s"), Cap, Seed, N + 1, *Why)); }
			}
		}
	}
	GDraftSuitCap = 4;
	{
		// The player's switches don't move it: a run of today's (the 52, no draft, no free pick) meets the same rival decks.
		TArray<TArray<FCard>> V2Decks;
		for (uint32 Seed = 1; Seed <= 5; ++Seed)
		{
			FRunState R = StartRun(Seed, EStarterDeck::Samurai);
			for (int32 N = 0; N < NumNodes(); ++N) { R.Node = N; V2Decks.Add(RivalDeck(R)); }
		}
		const FRunSwitches Today;
		GRivalDraft = 1;
		int32 i = 0;
		for (uint32 Seed = 1; Seed <= 5; ++Seed)
		{
			FRunState R = StartRun(Seed, EStarterDeck::Samurai);
			for (int32 N = 0; N < NumNodes(); ++N, ++i)
			{
				R.Node = N;
				if (!V2Decks.IsValidIndex(i) || !SameCards(RivalDeck(R), V2Decks[i])) { Fail(FString::Printf(TEXT("seed %u, table %d: another deck in today's run"), Seed, N + 1)); }
			}
		}
	}
	FRunState R = StartRun(1u, EStarterDeck::Mixed);
	const TArray<FCard> Hana = RivalDeck(R);
	R.Node = NumNodes() - 1;
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 the rivals' decks by the player's rules, seed 1 (mixed): Hana [%s]; Celestine [%s]"), *Ids(Hana), *Ids(RivalDeck(R))));
	AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 the rival draft on: %d decks checked (3 looks, seeds 1-40, 6 tables), then the suit caps 1, 2, 3 and 5"), Decks));
	TestEqual(TEXT("nothing wrong"), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RivalDraftSim, "Warlok.Core.RunV2.Run.RivalDraftWholeRunsPlayToTheirEnd", WRV2_TEST_FLAGS)
bool FWRV2RivalDraftSim::RunTest(const FString&)
{
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	GRivalDraft = 1;
	// Table by table through the run's own steps (the draft, the duel, the free pick, the cashier, the map): each duel deals its rival the
	// 13 and a card for each table won.
	FRunState Run = StartRun(5u, EStarterDeck::Mixed);
	DraftAll(Run, EDraftWay::Auto);
	for (int32 N = 0; N < NumNodes(); ++N)
	{
		const FString At = FString::Printf(TEXT("table %d (%s)"), N + 1, GetNode(N).RivalName);
		if (!TestTrue(*(At + TEXT(": on the map")), Run.Phase == EPhase::Map && Run.Node == N && Run.DuelsWon == N)) { return false; }
		const FState Duel = MakeDuel(Run);
		TArray<FCard> Dealt = Duel.Players[1].Deck;
		Dealt.Append(Duel.Players[1].Hand);
		TestEqual(*(At + TEXT(": the rival's 13 and a card a table won")), Dealt.Num(), 13 + Run.DuelsWon);
		TestEqual(*(At + TEXT(": its deck by the player's rules")), SortedIds(Dealt), SortedIds(RivalDeck(Run)));
		WinTable(Run);
		if (Run.Phase == EPhase::Reward) { AutoPick(Run); }
		if (Run.Phase == EPhase::Shop) { AutoShop(Run); LeaveShop(Run); }
	}
	TestTrue(TEXT("the boss beaten: the summary"), Run.Phase == EPhase::Summary);
	// AI vs AI as -WarlokRunAutoPlay plays it: every run ends on the summary or a loss, and a seed plays the same run twice.
	for (uint32 Seed = 1; Seed <= 10; ++Seed)
	{
		const FRunSim Sim = SimulateRun(Seed);
		const FString At = FString::Printf(TEXT("seed %u"), Seed);
		TestTrue(*FString::Printf(TEXT("%s: ends on the summary or a loss, not %s"), *At, *PhaseName(Sim.EndPhase)), Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
		TestTrue(*(At + TEXT(": won is the summary")), Sim.bWon == (Sim.EndPhase == EPhase::Summary));
		TestTrue(*FString::Printf(TEXT("%s: the 13 drafted and a free card a win (%d cards, %d tables)"), *At, Sim.DeckSize, Sim.NodesCleared),
			Sim.DeckSize >= 13 + FMath::Min(Sim.NodesCleared, NumNodes() - 1));
	}
	TestTrue(TEXT("seed 7 twice: the same run"), SameSim(SimulateRun(7), SimulateRun(7)));
	{
		// Every other switch today's (the 52, no draft, no free pick): only the rivals' decks change, and the runs still end.
		const FRunSwitches Today;
		GRivalDraft = 1;
		for (uint32 Seed = 1; Seed <= 3; ++Seed)
		{
			const FRunSim Sim = SimulateRun(Seed);
			TestTrue(*FString::Printf(TEXT("today's run, seed %u: ends on the summary or a loss, not %s"), Seed, *PhaseName(Sim.EndPhase)),
				Sim.EndPhase == EPhase::Summary || Sim.EndPhase == EPhase::Defeat);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RivalDraftSeries, "Warlok.Core.RunV2.Run.RivalDraftSimSeriesBesideAllOfV2", WRV2_TEST_FLAGS)
bool FWRV2RivalDraftSeries::RunTest(const FString&)
{
	const FRunSwitches Keep;
	// The run's switches as `warlok.Preset v2` sets them, for a build without the preset; then the preset, the duel's v2 numbers too.
	FRunSwitches::V2Mixed();
	GDraftRandomSuits = 1;
	// The series AWholeV2RunPlaysToItsEnd prints, on its seeds (1-40), so the lines compare.
	auto Series = [this](const FString& What)
	{
		int32 Wins = 0, Tables = 0, Deck = 0, Turns = 0, Duels = 0;
		int32 Cleared[7] = {};
		const int32 Drafted = StartDraftPicks() > 0 ? StartDraftPicks() : 52;
		for (uint32 Seed = 1; Seed <= 40; ++Seed)
		{
			const FRunSim S = SimulateRun(Seed);
			const FString At = FString::Printf(TEXT("%s, seed %u"), *What, Seed);
			TestTrue(*FString::Printf(TEXT("%s: ends on the summary or a loss, not %s"), *At, *PhaseName(S.EndPhase)), S.EndPhase == EPhase::Summary || S.EndPhase == EPhase::Defeat);
			TestTrue(*(At + TEXT(": won is the summary")), S.bWon == (S.EndPhase == EPhase::Summary));
			const int32 FreePicks = GWinPick > 0 ? FMath::Min(S.NodesCleared, NumNodes() - 1) : 0;
			TestTrue(*FString::Printf(TEXT("%s: the %d drafted and a free card a win (%d cards, %d tables)"), *At, Drafted, S.DeckSize, S.NodesCleared),
				S.DeckSize >= Drafted + FreePicks);
			Wins += S.bWon ? 1 : 0;
			Tables += S.NodesCleared;
			Deck += S.DeckSize;
			++Cleared[FMath::Clamp(S.NodesCleared, 0, 6)];
			for (int32 n = 0; n < FMath::Min(S.NodesCleared + 1, NumNodes()); ++n) { Turns += S.DuelTurns[n]; ++Duels; }
		}
		AddInfo(FString::Printf(TEXT("WARLOK_RUNV2 %s, seeds 1-40: runs won %d/40, tables cleared %.2f a run (0..6: %d %d %d %d %d %d %d), %.1f turns a duel, the deck ends on %.1f"),
			*What, Wins, Tables / 40.f, Cleared[0], Cleared[1], Cleared[2], Cleared[3], Cleared[4], Cleared[5], Cleared[6], Turns / FMath::Max(1.f, (float)Duels), Deck / 40.f));
	};
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr;
	if (Cmd) { Cmd->Execute({ TEXT("v2") }, nullptr, *GLog); }
	ON_SCOPE_EXIT { if (Cmd) { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); } };
	const FString Of = Cmd ? FString(TEXT("all of v2 (warlok.Preset v2)")) : FString(TEXT("the run's v2 switches (no warlok.Preset in this build)"));
	// One series each way on the same seeds, whatever the preset says of the rivals' decks.
	GRivalDraft = 0;
	Series(Of + TEXT(", the rivals' themed decks cut by table (GRivalDraft 0)"));
	GRivalDraft = 1;
	Series(Of + TEXT(" + the rivals' decks by the player's rules (GRivalDraft 1)"));
	return true;
}

/** What decides one seat's duels at a table: the chips each side lost and to what, the hits, the fusions, the royals. */
struct FTableTally
{
	int32 Duels = 0, Wins = 0, Turns = 0;
	int32 Reasons[6] = {};                // by WarlokCore::EWinReason
	int32 Lost[2][5] = {};                // chips each side lost: leader hits, battles, spells, traps, other
	int32 Hits[2] = {}, HitAtk[2] = {};   // leader hits each side made, and their ATK
	int32 Fused[2] = {}, DuelsFused[2] = {}, WinsFused[2] = {};
	int32 FirstHit[3] = {}, WinsFirstHit = 0; // who hit a leader first (0, 1, nobody); the seat's wins when it did
	int32 Royals[2] = {}, RoyalRank[2][4] = {}, RivalEarlyRoyals = 0; // A J Q K played; the rival's 3+ in its first 2 rounds
	int32 Summons[2] = {}, SummonAtk[2] = {};
	int32 RivalFirstHitRound = 0, RivalHitDuels = 0;
	int32 LessonMoves = 0;                // with -WarlokTableOneLessons: the lessons' moves the seat played
};

/** Playtest 10: the move the coach's pointer shows when no lesson does (CoachDemo: your strongest monster to its square, a leader
 *  hit, an attack you win, a step toward her leader, END TURN), as a player following it would make it. */
static bool CoachAction(const WarlokCore::FState& S, WarlokCore::FAction& Out)
{
	using namespace WarlokCore;
	const FCoachDemo D = CoachDemo(S, 0, CoachStep(TurnLeft(S, 0)));
	if (!D.IsValid()) { return false; }
	if (D.Step == ECoachStep::EndTurn) { Out = FAction::EndTurn(); return true; }
	if (D.Step == ECoachStep::MoveUnits)
	{
		const FPiece* P = PieceAt(S, D.From.X, D.From.Y);
		if (!P || D.To.X < 0) { return false; }
		Out = FAction::MoveTo(P->Id, D.To.X, D.To.Y);
		return true;
	}
	const FPlayer& Me = S.Players[0];
	if (D.Step == ECoachStep::PlayCard && Me.Hand.IsValidIndex(D.HandIndex) && D.To.X >= 0 && IsNumber(Me.Hand[D.HandIndex]))
	{
		Out = FAction::Summon(Me.Hand[D.HandIndex].Id, D.To.X, D.To.Y);
		return true;
	}
	return false;
}

/** Playtest 10: the move a guided first duel's lesson shows (the full AI's, or the coach's beside a trap), as the action a player
 *  following its pointer makes. False when it shows none, or a stance switch (the seat's AI makes that). */
static bool LessonAction(const WarlokCore::FState& S, WarlokCore::FAction& Out)
{
	using namespace WarlokCore;
	const FCoachLesson L = CoachLesson(S, 0, false);
	if (!L.Demo.IsValid()) { return false; }
	if (L.Demo.Step == ECoachStep::MoveUnits)
	{
		const FPiece* P = PieceAt(S, L.Demo.From.X, L.Demo.From.Y);
		if (!P || L.Demo.From == L.Demo.To) { return false; }
		Out = FAction::MoveTo(P->Id, L.Demo.To.X, L.Demo.To.Y);
		return true;
	}
	const FPlayer& Me = S.Players[0];
	if (L.Demo.Step != ECoachStep::PlayCard || !Me.Hand.IsValidIndex(L.Demo.HandIndex)) { return false; }
	const FCard& C = Me.Hand[L.Demo.HandIndex];
	if (L.Kind == ECoachLesson::Straight)
	{
		FBestFusion F;
		if (!BestFusion(S, 0, F)) { return false; }
		TArray<FString> Ids;
		for (const FCard& Fc : F.Cards) { Ids.Add(Fc.Id); }
		Out = FAction::Fuse(Ids, L.Demo.To.X, L.Demo.To.Y);
		return true;
	}
	if (C.Rank == 13) { Out = FAction::SetTrap(C.Id, L.Demo.To.X, L.Demo.To.Y); return true; }
	if (C.Rank == 11)
	{
		const FPiece* Target = PieceAt(S, L.Demo.To.X, L.Demo.To.Y);
		if (!Target) { return false; }
		Out = FAction::Spell(C.Id, Target->Id);
		return true;
	}
	if (C.Rank == 12 || C.Rank == 14) { Out = FAction::Spell(C.Id); return true; }
	Out = FAction::Summon(C.Id, L.Demo.To.X, L.Demo.To.Y);
	return true;
}

/** Playtest 10 (Justin, 2026-11-26: "the first opponent is a little tough and there should be a tutorial guiding to how to beat her. If
 *  you can't reason a good way to beat her that means we need to really think about how we can balance and improve the game design").
 *  Info only, outside Warlok.Core: a table under all of v2 (the preset, the mixed draft by rank on random suits, the rival draft), your
 *  seat at several skills against the rival at hers, and what decides the duels. A low seat skill stands in for a new player.
 *  Run it alone: Automation RunTests Warlok.Report.TableOne. -WarlokTableOneDuels=N (200), -WarlokTableOneSkills=100,60,30,0 (the
 *  seat), -WarlokTableOneRival=60,40 (the rival; its table's skill when absent), -WarlokTableOneNode=0 (the table). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2TableOneReport, "Warlok.Report.TableOne", WRV2_TEST_FLAGS)
bool FWRV2TableOneReport::RunTest(const FString&)
{
	using namespace WarlokCore;
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr;
	if (Cmd) { Cmd->Execute({ TEXT("v2") }, nullptr, *GLog); }
	ON_SCOPE_EXIT { if (Cmd) { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); } };
	GDraftRandomSuits = 1;
	GRivalDraft = 1;
	int32 Duels = 200, Node = 0;
	FParse::Value(FCommandLine::Get(), TEXT("WarlokTableOneDuels="), Duels);
	FParse::Value(FCommandLine::Get(), TEXT("WarlokTableOneNode="), Node);
	Node = FMath::Clamp(Node, 0, NumNodes() - 1);
	// -WarlokTableOneFirstDraw=1: warlok.Balance.FirstDraw for this report (a sixth card in your first hand).
	const int32 FirstDrawWas = WarlokCore::GFirstDraw;
	FParse::Value(FCommandLine::Get(), TEXT("WarlokTableOneFirstDraw="), WarlokCore::GFirstDraw);
	ON_SCOPE_EXIT { WarlokCore::GFirstDraw = FirstDrawWas; };
	auto Numbers = [](const TCHAR* Key, const TCHAR* Default)
	{
		FString Text = Default;
		FParse::Value(FCommandLine::Get(), Key, Text, false); // a list: commas aren't the end of it
		TArray<FString> Words;
		Text.ParseIntoArray(Words, TEXT(","), true);
		TArray<int32> Out;
		for (const FString& W : Words) { Out.Add(FCString::Atoi(*W)); }
		return Out;
	};
	const TArray<int32> Seats = Numbers(TEXT("WarlokTableOneSkills="), TEXT("100,60,30,0"));
	// -WarlokTableOneLessons=1: the seat plays each lesson's move (the guided first duel, WarlokCore::CoachLesson), its AI the rest;
	// 2: and every move the coach's pointer shows when no lesson does (a player who follows the pointer), its AI only what's left.
	int32 LessonsKnob = 0;
	FParse::Value(FCommandLine::Get(), TEXT("WarlokTableOneLessons="), LessonsKnob);
	const bool bLessons = LessonsKnob != 0;
	TArray<int32> Rivals = Numbers(TEXT("WarlokTableOneRival="), TEXT(""));
	if (Rivals.Num() == 0) { Rivals.Add(-1); }
	// Playtest 10's levers: -WarlokTableOneRoyal=100,50 (warlok.Balance.RoyalScale), -WarlokTableOneAISpells=3,1 (warlok.AI.FreeSpells).
	TArray<int32> Royals = Numbers(TEXT("WarlokTableOneRoyal="), TEXT(""));
	if (Royals.Num() == 0) { Royals.Add(WarlokCore::GRoyalScale); }
	TArray<int32> AISpells = Numbers(TEXT("WarlokTableOneAISpells="), TEXT(""));
	if (AISpells.Num() == 0) { AISpells.Add(WarlokCore::GAIFreeSpells); }
	const int32 RoyalWas = WarlokCore::GRoyalScale, AISpellsWas = WarlokCore::GAIFreeSpells;
	ON_SCOPE_EXIT { WarlokCore::GRoyalScale = RoyalWas; WarlokCore::GAIFreeSpells = AISpellsWas; };
	for (const int32 Royal : Royals)
	for (const int32 Spells : AISpells)
	for (const int32 RivalSkill : Rivals)
	{
		WarlokCore::GRoyalScale = Royal;
		WarlokCore::GAIFreeSpells = Spells;
		for (const int32 Seat : Seats)
		{
			FTableTally T;
			int32 TheirSkill = 0;
			for (int32 i = 1; i <= Duels; ++i)
			{
				FRunState Run = StartRun(static_cast<uint32>(i) * 7919u + 13u, EStarterDeck::Mixed);
				DraftAll(Run, EDraftWay::Auto);
				Run.Node = Node;
				FState Start = MakeDuel(Run);
				Start.Players[0].AISkill = Seat;
				if (RivalSkill >= 0) { Start.Players[1].AISkill = RivalSkill; }
				TheirSkill = Start.Players[1].AISkill;
				int32 First = 2, Rounds[2] = {}, Fused[2] = {}, EarlyRoyals = 0;
				bool bRivalHit = false;
				auto OnAction = [&](const FState& Before, const FAction& A, const FResult& R)
				{
					const int32 Me = Before.Current & 1;
					for (const WarlokCore::FEvent& E : R.Events)
					{
						const int32 K = E.Kind == EEventKind::Direct ? 0 : E.Kind == EEventKind::Battle ? 1 : E.Kind == EEventKind::Spell ? 2
							: E.Kind == EEventKind::Trap ? 3 : 4;
						T.Lost[0][K] += E.Damage[0];
						T.Lost[1][K] += E.Damage[1];
						if (E.Kind == EEventKind::Direct)
						{
							++T.Hits[Me];
							T.HitAtk[Me] += E.AtkValue;
							if (First == 2) { First = Me; }
							if (Me == 1 && !bRivalHit) { bRivalHit = true; T.RivalFirstHitRound += Rounds[1] + 1; ++T.RivalHitDuels; }
						}
						if (E.Kind == EEventKind::Fusion) { ++Fused[Me]; }
						if (E.Kind == EEventKind::Summon && A.Type == EActionType::Summon)
						{
							if (const FPiece* P = FindPiece(R.State, E.PieceId)) { ++T.Summons[Me]; T.SummonAtk[Me] += P->BaseAtk; }
						}
					}
					if (A.Type == EActionType::Spell || A.Type == EActionType::SetTrap || A.Type == EActionType::SetSpell)
					{
						const FCard* C = Before.Players[Me].Hand.FindByPredicate([&A](const FCard& Cd) { return Cd.Id == A.CardId; });
						if (C && C->Rank >= 11)
						{
							++T.Royals[Me];
							++T.RoyalRank[Me][C->Rank == 14 ? 0 : C->Rank - 10];
							if (Me == 1 && Rounds[1] < 2) { ++EarlyRoyals; }
						}
					}
					if (A.Type == EActionType::End) { ++Rounds[Me]; }
				};
				FSimSummary Sum;
				if (bLessons)
				{
					// Playtest 10: the seat plays the guided first duel's moves where a lesson shows one (LessonAction), its AI the rest.
					FState S = Start;
					for (int32 Step = 0; Step < 5000 && !S.IsOver(); ++Step)
					{
						FAction A;
						bool bPlayed = false;
						if (S.Current == 0 && (LessonAction(S, A) || (LessonsKnob >= 2 && CoachAction(S, A))))
						{
							FResult R = ApplyAction(S, A);
							if (R.Ok()) { OnAction(S, A, R); S = MoveTemp(R.State); bPlayed = true; ++T.LessonMoves; }
						}
						if (!bPlayed)
						{
							A = AINextAction(S);
							FResult R = ApplyAction(S, A);
							if (!R.Ok()) { break; }
							OnAction(S, A, R);
							S = MoveTemp(R.State);
						}
					}
					Sum.Winner = S.Winner;
					Sum.Reason = S.WinReason;
					Sum.Turn = S.Turn;
					Sum.LP0 = S.Players[0].LP;
					Sum.LP1 = S.Players[1].LP;
				}
				else { Sum = SimulateAIGameFrom(Start, OnAction); }
				++T.Duels;
				T.Turns += Sum.Turn;
				++T.Reasons[FMath::Clamp(static_cast<int32>(Sum.Reason), 0, 5)];
				const bool bWon = Sum.Winner == 0;
				T.Wins += bWon ? 1 : 0;
				++T.FirstHit[First];
				T.WinsFirstHit += (First == 0 && bWon) ? 1 : 0;
				for (int32 p = 0; p < 2; ++p)
				{
					T.Fused[p] += Fused[p];
					if (Fused[p] > 0) { ++T.DuelsFused[p]; T.WinsFused[p] += bWon ? 1 : 0; }
				}
				T.RivalEarlyRoyals += EarlyRoyals >= 3 ? 1 : 0;
			}
			const float D = FMath::Max(1.f, static_cast<float>(T.Duels));
			auto Pct = [](int32 A, int32 B) { return B > 0 ? 100.f * A / B : 0.f; };
			AddInfo(FString::Printf(TEXT("WARLOK_TABLE1 table %d (%s), royals %d%%, rival spells %d a turn, seat skill %s vs rival skill %d: the seat wins %.0f%% of %d (on chips %d, surrounded %d, turn limit %d), %.1f turns"),
				Node + 1, GetNode(Node).RivalName, Royal, Spells, *(bLessons ? FString::Printf(TEXT("%d + the lessons' moves (%.1f a duel)"), Seat, T.LessonMoves / FMath::Max(1.f, static_cast<float>(T.Duels))) : FString::FromInt(Seat)), TheirSkill, Pct(T.Wins, T.Duels), T.Duels, T.Reasons[static_cast<int32>(EWinReason::LP)],
				T.Reasons[static_cast<int32>(EWinReason::Checkmate)], T.Reasons[static_cast<int32>(EWinReason::TurnLimit)], T.Turns / D));
			for (int32 p = 0; p < 2; ++p)
			{
				AddInfo(FString::Printf(TEXT("WARLOK_TABLE1   %s lost a duel: leader hits %.1f, battles %.1f, spells %.1f, traps %.1f, other %.1f chips; it hit the other leader %.2f times (ATK %.1f); "
					"summoned %.1f (ATK %.1f); fused %.2f (in %.0f%% of duels; the seat won %.0f%% of those); royals played %.1f (A %.1f, J %.1f, Q %.1f, K %.1f)"),
					p == 0 ? TEXT("the seat") : TEXT("the rival"), T.Lost[p][0] / D, T.Lost[p][1] / D, T.Lost[p][2] / D, T.Lost[p][3] / D, T.Lost[p][4] / D,
					T.Hits[p] / D, T.HitAtk[p] / FMath::Max(1.f, static_cast<float>(T.Hits[p])), T.Summons[p] / D,
					T.SummonAtk[p] / FMath::Max(1.f, static_cast<float>(T.Summons[p])), T.Fused[p] / D, Pct(T.DuelsFused[p], T.Duels),
					Pct(T.WinsFused[p], T.DuelsFused[p]), T.Royals[p] / D, T.RoyalRank[p][0] / D, T.RoyalRank[p][1] / D, T.RoyalRank[p][2] / D, T.RoyalRank[p][3] / D));
			}
			AddInfo(FString::Printf(TEXT("WARLOK_TABLE1   first leader hit: the seat %d, the rival %d, nobody %d (the seat won %.0f%% when it hit first); the rival's first hit on its round %.1f; "
				"the rival played 3+ royals in its first 2 rounds in %.0f%% of duels"), T.FirstHit[0], T.FirstHit[1], T.FirstHit[2], Pct(T.WinsFirstHit, T.FirstHit[0]),
				T.RivalFirstHitRound / FMath::Max(1.f, static_cast<float>(T.RivalHitDuels)), Pct(T.RivalEarlyRoyals, T.Duels)));
		}
	}
	return true;
}

// Playtest 12 (Justin, 2026-11-27, on Playtest 10's pointer lessons: "the tutorial is super buggy lacking logic and rules"): run v2's
// first table on rails (WarlokCore::GRailsV2, WarlokRails.h). Walked here on 200 drafted decks, every way of drafting: the stacked
// deal gives the lessons their cards, each step is the only action the rails take and one the rules take, every number in a step's
// words is what the board shows after it, the Jack never lowers a monster of yours, she never attacks, and you lose no chip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRV2RailsWalk, "Warlok.Core.RunV2.Rails.EveryStepIsTrueOnTheBoard", WRV2_TEST_FLAGS)
bool FWRV2RailsWalk::RunTest(const FString&)
{
	using namespace WarlokCore;
	const FRunSwitches Keep;
	FRunSwitches::V2Mixed();
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr;
	if (!TestNotNull(TEXT("warlok.Preset is there"), Cmd)) { return false; }
	Cmd->Execute({ TEXT("v2") }, nullptr, *GLog);
	ON_SCOPE_EXIT { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); };
	GDraftRandomSuits = 1;
	GRivalDraft = 1;
	if (!TestTrue(TEXT("warlok.Preset v2 turns run v2's rails on"), RailsV2())) { return false; }
	int32 Duels = 0, WonOnRails = 0, HerChipsLeft = 0, Fused = 0, Jacks = 0, Hits = 0, Battles = 0, Steps = 0, Homes = 0, WonAfter = 0, LostAfter = 0;
	for (int32 i = 1; i <= 40; ++i)
	{
		for (const EDraftWay Way : GWays)
		{
			FRunState Run = StartRun(static_cast<uint32>(i) * 7919u + 13u, EStarterDeck::Mixed);
			DraftAll(Run, Way);
			Run.Node = 0;
			FState S = MakeDuel(Run);
			RailDeal(S);
			++Duels;
			const FString Who = FString::Printf(TEXT("duel %d (%s)"), i, WayName(Way));
			TArray<int32> Ranks;
			for (const FCard& C : S.Players[0].Hand) { Ranks.Add(C.Rank); }
			Ranks.Sort();
			TestTrue(*(Who + TEXT(": the deal is 2 3 4 5 and the 10")), Ranks == TArray<int32>({ 2, 3, 4, 5, 10 }));
			const int32 StartLP = S.Players[0].LP;
			bool bOk = true, bFusedHere = false;
			int32 HandAtEnd = -1; // your hand as you ended a turn, to hold the END TURN step's "YOU DRAW n CARDS" to the draw
			for (int32 Guard = 0; bOk && Guard < 240 && !S.IsOver() && S.Players[0].TurnsTaken < RailTurns; ++Guard)
			{
				if (S.Current == 1)
				{
					FAction A;
					if (!TestTrue(*(Who + TEXT(": her turn is the rails' script")), RailRivalAction(S, A))) { bOk = false; break; }
					if (A.Type == EActionType::Move) { TestNull(*(Who + TEXT(": she steps onto an empty square, and never attacks")), PieceAt(S, A.X, A.Y)); }
					const FResult R = ApplyAction(S, A);
					if (!TestTrue(*(Who + TEXT(": the rules take her step ") + A.ToString()), R.Ok())) { bOk = false; break; }
					S = R.State;
					continue;
				}
				TestEqual(*(Who + TEXT(": no chip of yours lost on rails")), S.Players[0].LP, StartLP);
				if (HandAtEnd >= 0)
				{
					TestEqual(*(Who + TEXT(": you drew what the END TURN step said you would")), S.Players[0].Hand.Num() - HandAtEnd, GDrawPerTurn);
					HandAtEnd = -1;
				}
				const FRailStep St = RailStep(S);
				const int32 Turn = S.Players[0].TurnsTaken;
				if (!TestTrue(*FString::Printf(TEXT("%s: turn %d has a step"), *Who, Turn + 1), St.IsLesson())) { bOk = false; break; }
				const FRailPrompt Words = RailLivePrompt(S, St, {}, false, false, false, true, TEXT("HANA"));
				TestTrue(*FString::Printf(TEXT("%s: the panel counts the turn (\"%s\")"), *Who, *Words.Title), Words.Title.StartsWith(FString::Printf(TEXT("TUTORIAL %d/%d"), Turn + 1, RailTurns)));
				TestTrue(*(Who + TEXT(": the step says what to do and why")), !Words.Action.IsEmpty() && !Words.Why.IsEmpty());
				// The first duel's script, as a player reads it: the log's record of the tutorial.
				if (i == 1 && Way == GWays[0]) { AddInfo(FString::Printf(TEXT("WARLOK_RAILS_V2 script | %s | %s | %s"), *Words.Title, *Words.Action, *Words.Why)); }
				const TArray<FCard>& Hand = S.Players[0].Hand;
				const FPiece* Mover = PieceAt(S, St.From.X, St.From.Y);
				FAction A = FAction::EndTurn();
				switch (St.Lesson)
				{
				case ERailLesson::Summon: A = FAction::Summon(Hand[St.Cards[0]].Id, St.To.X, St.To.Y); break;
				case ERailLesson::Fusion:
				{
					TArray<FString> Ids;
					for (int32 Ci : St.Cards) { Ids.Add(Hand[Ci].Id); }
					A = FAction::Fuse(Ids, St.To.X, St.To.Y);
					break;
				}
				case ERailLesson::Spell: A = FAction::Spell(Hand[St.Cards[0]].Id, St.TargetId); break;
				case ERailLesson::Move:
				case ERailLesson::Battle: A = FAction::MoveTo(Mover ? Mover->Id : FString(), St.To.X, St.To.Y); break;
				case ERailLesson::EndTurn: break;
				default: AddError(FString::Printf(TEXT("%s: run v2's rails gave a lesson of the first rails (%s)"), *Who, *Words.Title)); bOk = false; break;
				}
				if (!bOk) { break; }
				FString Why;
				if (St.Lesson != ERailLesson::EndTurn) { TestFalse(*(Who + TEXT(": ending the turn is refused while a step waits: ") + Words.Title), RailAllows(S, FAction::EndTurn(), Why)); }
				TestTrue(*(Who + TEXT(": the rails take their own step ") + A.ToString()), RailAllows(S, A, Why));
				const int32 HerLP = S.Players[1].LP;
				const FResult R = ApplyAction(S, A);
				if (!TestTrue(*FString::Printf(TEXT("%s: the rules take the step %s (%s)"), *Who, *A.ToString(), *R.Error), R.Ok())) { bOk = false; break; }
				++Steps;
				TestEqual(*(Who + TEXT(": your own step costs you no chip: ") + Words.Title), R.State.Players[0].LP, StartLP);
				switch (St.Lesson)
				{
				case ERailLesson::Summon:
				case ERailLesson::Fusion:
				{
					const FPiece* P = PieceAt(R.State, St.To.X, St.To.Y);
					if (TestNotNull(*(Who + TEXT(": it stands on the lit square")), P))
					{
						TestEqual(*FString::Printf(TEXT("%s: it fights at the ATK the words give (\"%s\")"), *Who, *Words.Why), EffectiveAtk(R.State, *P), St.N1);
						TestEqual(*(Who + TEXT(": the square's bonus is the one the words give")), TerrainMod(*P, TerrainAt(R.State, St.To.X, St.To.Y)), St.N3);
						// A fusion's words give its card's ATK and the square's part beside it; a monster's, the ATK it fights at.
						const bool bSplit = St.Lesson == ERailLesson::Fusion && St.N3 > 0;
						TestTrue(*(Who + TEXT(": the words hold that ATK: ") + Words.Why), Words.Why.Contains(FString::FromInt(bSplit ? St.N1 - St.N3 : St.N1)));
						if (bSplit) { TestTrue(*(Who + TEXT(": and the square's part of it: ") + Words.Why), Words.Why.Contains(FString::Printf(TEXT("+%d ON THIS SQUARE"), St.N3))); }
					}
					if (St.Lesson == ERailLesson::Summon)
					{
						if (Turn == 0) { TestEqual(*(Who + TEXT(": turn 1 plays the 10")), Hand[St.Cards[0]].Rank, 10); }
						if (St.N3 > 0) { ++Homes; TestTrue(*(Who + TEXT(": a home square is named as one: ") + Words.Why), Words.Why.Contains(TEXT("ON ITS HOME TERRAIN"))); }
						else { TestFalse(*(Who + TEXT(": a plain square isn't called home: ") + Words.Why), Words.Why.Contains(TEXT("ON ITS HOME TERRAIN"))); }
					}
					else
					{
						++Fused;
						bFusedHere = true;
						TestEqual(*(Who + TEXT(": the hand fuses on turn 2")), Turn, 1);
						TestTrue(*(Who + TEXT(": it's a Straight or better: ") + Words.Why), St.N2 >= static_cast<int32>(EHand::Straight));
						TestTrue(*(Who + TEXT(": the words name the hand: ") + Words.Why), Words.Why.Contains(HandName(static_cast<EHand>(St.N2)).ToUpper()));
					}
					break;
				}
				case ERailLesson::Spell:
				{
					++Jacks;
					for (const FPiece* Was : MonstersOf(S, 0))
					{
						const FString Id = Was->Id;
						const FPiece* Now = R.State.Pieces.FindByPredicate([&Id](const FPiece& X) { return X.Id == Id; });
						if (!TestNotNull(*(Who + TEXT(": the Jack destroys nothing of yours")), Now)) { continue; }
						TestTrue(*FString::Printf(TEXT("%s: the Jack lowers none of your monsters (%s %d -> %d)"), *Who, *Was->Name, EffectiveAtk(S, *Was), EffectiveAtk(R.State, *Now)),
							EffectiveAtk(R.State, *Now) >= EffectiveAtk(S, *Was));
						if (Id == St.TargetId)
						{
							TestEqual(*(Who + TEXT(": the ATK before, as the words give it: ") + Words.Why), EffectiveAtk(S, *Was), St.N1);
							TestEqual(*(Who + TEXT(": the ATK after, as the words give it: ") + Words.Why), EffectiveAtk(R.State, *Now), St.N2);
						}
					}
					TestTrue(*(Who + TEXT(": the Jack raises its monster: ") + Words.Why), St.N2 > St.N1);
					break;
				}
				case ERailLesson::Battle:
				{
					++(St.bLeaderHit ? Hits : Battles);
					TestEqual(*FString::Printf(TEXT("%s: she loses the chips the words give (\"%s\")"), *Who, *Words.Why), HerLP - R.State.Players[1].LP, FMath::Min(St.N3, HerLP));
					TestTrue(*(Who + TEXT(": the attack takes chips off her: ") + Words.Why), St.N3 > 0);
					if (!St.bLeaderHit)
					{
						const FPiece* Won = PieceAt(R.State, St.To.X, St.To.Y);
						TestTrue(*(Who + TEXT(": your monster wins the fight and stands on the square")), Won && Won->Owner == 0);
					}
					TestEqual(*(Who + TEXT(": HIT HER LEADER is for her leader")), Words.Title.Contains(TEXT("HIT HER LEADER")), St.bLeaderHit);
					break;
				}
				case ERailLesson::Move:
					TestNull(*(Who + TEXT(": a step is onto an empty square")), PieceAt(S, St.To.X, St.To.Y));
					break;
				case ERailLesson::EndTurn:
					// Playtest 12's screen check: this step said "BACK UP TO 5 CARDS" in a duel that draws 2 a turn.
					TestTrue(*(Who + TEXT(": the END TURN step names the draw the rules make: ") + Words.Why), GDrawPerTurn > 1 && Words.Why.Contains(FString::Printf(TEXT("YOU DRAW %d CARDS"), GDrawPerTurn)));
					HandAtEnd = S.Players[0].Hand.Num();
					break;
				default:
					break;
				}
				S = R.State;
			}
			if (!bOk) { continue; }
			TestTrue(*(Who + TEXT(": the Straight was fused")), bFusedHere);
			if (S.IsOver())
			{
				TestEqual(*(Who + TEXT(": a duel that ends on rails is yours")), S.Winner, 0);
				++WonOnRails;
				continue;
			}
			HerChipsLeft += S.Players[1].LP;
			// After the rails the duel goes on as any other. How it ends for a seat that plays on at a newcomer's skill (info).
			S.Players[0].AISkill = 30;
			for (int32 Guard = 0; Guard < 600 && !S.IsOver(); ++Guard)
			{
				const FResult R = ApplyAction(S, AINextAction(S));
				if (!R.Ok()) { break; }
				S = R.State;
			}
			if (S.IsOver() && S.Winner == 0) { ++WonAfter; } else { ++LostAfter; }
		}
	}
	const int32 Open = FMath::Max(1, Duels - WonOnRails);
	AddInfo(FString::Printf(TEXT("WARLOK_RAILS_V2 %d duels, %d steps: won on rails %d; of the %d still open, her chips %d on average, a skill-30 seat went on to win %d and lose %d; ")
		TEXT("fusions %d, jacks cast %d, hits on her leader %d, fights won %d, monsters played on a home square %d"),
		Duels, Steps, WonOnRails, Duels - WonOnRails, HerChipsLeft / Open, WonAfter, LostAfter, Fused, Jacks, Hits, Battles, Homes));
	TestEqual(TEXT("every duel fuses its Straight"), Fused, Duels);
	TestTrue(*FString::Printf(TEXT("the rails bring her leader under attack in every duel (%d hits in %d duels)"), Hits, Duels), Hits >= Duels);
	return true;
}

} // namespace WarlokRunV2Tests

#endif // WITH_DEV_AUTOMATION_TESTS
