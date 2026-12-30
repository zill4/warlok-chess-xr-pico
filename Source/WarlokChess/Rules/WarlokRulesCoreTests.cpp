// Automation tests for the Warlok duel rules core (WarlokRulesCore.h), under "Warlok.Core.*".
// Warlok.Core.TS.* are 1:1 ports of the 40 vitest cases in web/tests (combat, poker, game) of the
// frozen TS engine; Warlok.Core.Parity replays 60 AI-vs-AI games (3 maps x seeds 1..20) and compares
// each result + a hash of the full action trace with the TS engine's output. Since Oct 18 2026 Unreal is
// the source of truth: parity is a HISTORICAL BASELINE of the legacy rules, not a gate for new work.
// Warlok.Core.Move.* cover per-card movement sets (Backlog A1); Warlok.Core.Fusion.Ladder.* the poker-rank ladder (A2);
// Warlok.Core.Golden.* pins the current rules (A3); Warlok.Core.Baseline.LegacyTS_Parity is informational only.
//
// Headless: UnrealEditor-Cmd.exe WarlokChess.uproject -ExecCmds="Automation RunTests Warlok.Core; Quit"
//           -unattended -nullrhi -nosplash -log
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"

// Same flags as the legacy Warlok.Rules tests: editor/commandlet context, engine filter.
#define WC_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

// Everything lives in one named namespace so unity builds don't leak the using-directives.
namespace WarlokCoreTests
{
using namespace WarlokCore;
// The game module has global ::ESuit / ::FCombatOutcome (WarlokTypes.h); prefer the core's in unity builds.
using WarlokCore::ESuit;
using WarlokCore::FCombatOutcome;

namespace WarlokCoreTestUtil
{

	FCard C(const FString& Code) // "7S", "10D", "QH"
	{
		const TCHAR SuitCh = Code[Code.Len() - 1];
		const FString R = Code.Left(Code.Len() - 1);
		const int32 Rank = R == TEXT("J") ? 11 : R == TEXT("Q") ? 12 : R == TEXT("K") ? 13 : R == TEXT("A") ? 14 : FCString::Atoi(*R);
		const ESuit Suit = SuitCh == TEXT('S') ? ESuit::S : SuitCh == TEXT('H') ? ESuit::H : SuitCh == TEXT('D') ? ESuit::D : ESuit::C;
		return MakeCard(Code, Rank, Suit);
	}

	TArray<FCard> H(std::initializer_list<const TCHAR*> Codes)
	{
		TArray<FCard> Out;
		for (const TCHAR* Code : Codes) { Out.Add(C(Code)); }
		return Out;
	}

	FCard Card(const FString& Id, int32 Rank, ESuit Suit) { return MakeCard(Id, Rank, Suit); }

	FState WithHand(const FState& S, int32 P, const TArray<FCard>& Hand)
	{
		FState T = S;
		T.Players[P].Hand = Hand;
		return T;
	}

	FPiece Monster(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk = 10, int32 Def = 8, FMoveSet Moves = MoveSets::King, EElement Element = EElement::None)
	{
		FPiece P;
		P.Id = Id;
		P.Owner = Owner;
		P.Kind = EPieceKind::Monster;
		P.Name = TEXT("Test");
		P.X = X;
		P.Y = Y;
		P.BaseAtk = Atk;
		P.BaseDef = Def;
		P.Moves = Moves;
		P.Element = Element;
		return P;
	}

	/** Playtest 11: the chess move sets are off in play (every monster moves like a king). The tests that check them turn
	 *  them on for their own run, as data for when they come back. */
	struct FChessSetsOn
	{
		bool bWas = GChessMoveSets;
		FChessSetsOn() { GChessMoveSets = true; }
		~FChessSetsOn() { GChessMoveSets = bWas; }
	};

	/** act(): applies an action that must succeed. */
	FState Act(FAutomationTestBase& T, const FState& S, const FAction& A)
	{
		FResult R = ApplyAction(S, A);
		if (!R.Ok()) { T.AddError(FString::Printf(TEXT("%s: %s"), *A.ToString(), *R.Error)); }
		return R.State;
	}

	bool OutcomeIs(const FCombatOutcome& O, bool bAtkDies, bool bDefDies, int32 AtkDmg, int32 DefDmg)
	{
		FCombatOutcome E;
		E.bAttackerDies = bAtkDies;
		E.bDefenderDies = bDefDies;
		E.AttackerOwnerDamage = AtkDmg;
		E.DefenderOwnerDamage = DefDmg;
		return O == E;
	}

	bool HasSquare(const TArray<FSquare>& Moves, int32 X, int32 Y)
	{
		return Moves.FindByPredicate([X, Y](const FSquare& M) { return M.X == X && M.Y == Y; }) != nullptr;
	}

	/** Sorted "x,y" list; attacks are suffixed "x". Order-independent fingerprint of a move list. */
	FString SquaresKey(const TArray<FSquare>& Moves)
	{
		TArray<FString> Got;
		for (const FSquare& M : Moves) { Got.Add(FString::Printf(TEXT("%d,%d%s"), M.X, M.Y, M.bAttack ? TEXT("x") : TEXT(""))); }
		Got.Sort();
		return FString::Join(Got, TEXT(" "));
	}

	bool HasDuplicateSquares(const TArray<FSquare>& Moves)
	{
		for (int32 i = 0; i < Moves.Num(); ++i)
		{
			for (int32 j = i + 1; j < Moves.Num(); ++j) { if (Moves[i].X == Moves[j].X && Moves[i].Y == Moves[j].Y) { return true; } }
		}
		return false;
	}

	FPiece* Find(FState& S, const FString& Id)
	{
		return S.Pieces.FindByPredicate([&Id](const FPiece& P) { return P.Id == Id; });
	}
}

using namespace WarlokCoreTestUtil;

// ===================== combat.test.ts (6) =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatAtkBeatsAtk, "Warlok.Core.TS.Combat.AtkBeatsAtk", WC_TEST_FLAGS)
bool FWCCombatAtkBeatsAtk::RunTest(const FString&)
{
	TestTrue(TEXT("ATK beats ATK: defender dies, owner pays difference"), OutcomeIs(ResolveCombat(1500, 1200, false), false, true, 0, 300));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatAtkLosesAtk, "Warlok.Core.TS.Combat.AtkLosesToAtk", WC_TEST_FLAGS)
bool FWCCombatAtkLosesAtk::RunTest(const FString&)
{
	TestTrue(TEXT("ATK loses to ATK: attacker dies and its owner pays"), OutcomeIs(ResolveCombat(900, 1200, false), true, false, 300, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatEqualAtk, "Warlok.Core.TS.Combat.EqualAtk", WC_TEST_FLAGS)
bool FWCCombatEqualAtk::RunTest(const FString&)
{
	TestTrue(TEXT("equal ATK: both die, no damage"), OutcomeIs(ResolveCombat(1000, 1000, false), true, true, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatBeatsDef, "Warlok.Core.TS.Combat.BeatsDef", WC_TEST_FLAGS)
bool FWCCombatBeatsDef::RunTest(const FString&)
{
	TestTrue(TEXT("beats DEF: defender dies quietly"), OutcomeIs(ResolveCombat(1500, 1000, true), false, true, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatLosesDef, "Warlok.Core.TS.Combat.LosesToDef", WC_TEST_FLAGS)
bool FWCCombatLosesDef::RunTest(const FString&)
{
	TestTrue(TEXT("loses to DEF: attacker bounces, owner pays"), OutcomeIs(ResolveCombat(800, 1000, true), false, false, 200, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCombatEqualDef, "Warlok.Core.TS.Combat.EqualVsDef", WC_TEST_FLAGS)
bool FWCCombatEqualDef::RunTest(const FString&)
{
	TestTrue(TEXT("equal vs DEF: nothing happens"), OutcomeIs(ResolveCombat(1000, 1000, true), false, false, 0, 0));
	return true;
}

// ===================== poker.test.ts: evaluateHand (12) =====================

#define WC_HAND_TEST(Class, Name, Expected, ...) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Warlok.Core.TS.Poker.Evaluate." Name, WC_TEST_FLAGS) \
	bool Class::RunTest(const FString&) \
	{ \
		const EHand Got = EvaluateHand(H({ __VA_ARGS__ })); \
		TestEqual(TEXT(Name), HandName(Got), HandName(Expected)); \
		return true; \
	}

WC_HAND_TEST(FWCHand01, "High1", EHand::High, TEXT("7S"))
WC_HAND_TEST(FWCHand02, "Pair", EHand::Pair, TEXT("7S"), TEXT("7H"))
WC_HAND_TEST(FWCHand03, "TwoPair", EHand::TwoPair, TEXT("7S"), TEXT("7H"), TEXT("9D"), TEXT("9C"))
WC_HAND_TEST(FWCHand04, "Three", EHand::Three, TEXT("7S"), TEXT("7H"), TEXT("7D"))
WC_HAND_TEST(FWCHand05, "Straight", EHand::Straight, TEXT("5S"), TEXT("6H"), TEXT("7D"), TEXT("8C"), TEXT("9S"))
WC_HAND_TEST(FWCHand06, "Wheel", EHand::Straight, TEXT("AS"), TEXT("2H"), TEXT("3D"), TEXT("4C"), TEXT("5S"))
WC_HAND_TEST(FWCHand07, "Flush", EHand::Flush, TEXT("2H"), TEXT("7H"), TEXT("9H"), TEXT("JH"), TEXT("KH"))
WC_HAND_TEST(FWCHand08, "FullHouse", EHand::FullHouse, TEXT("KS"), TEXT("KH"), TEXT("KD"), TEXT("QC"), TEXT("QS"))
WC_HAND_TEST(FWCHand09, "Four", EHand::Four, TEXT("4S"), TEXT("4H"), TEXT("4D"), TEXT("4C"))
WC_HAND_TEST(FWCHand10, "StraightFlush", EHand::StraightFlush, TEXT("5D"), TEXT("6D"), TEXT("7D"), TEXT("8D"), TEXT("9D"))
WC_HAND_TEST(FWCHand11, "RoyalFlush", EHand::RoyalFlush, TEXT("10D"), TEXT("JD"), TEXT("QD"), TEXT("KD"), TEXT("AD"))
WC_HAND_TEST(FWCHand12, "High5", EHand::High, TEXT("QS"), TEXT("KH"), TEXT("AD"), TEXT("2C"), TEXT("3S"))

// ===================== poker.test.ts: fusion (5) =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusionNoKickers, "Warlok.Core.TS.Poker.Fusion.RequiresPairNoKickers", WC_TEST_FLAGS)
bool FWCFusionNoKickers::RunTest(const FString&)
{
	EHand Cat = EHand::High;
	TestTrue(TEXT("7S 7H is a pair"), FusionCategory(H({ TEXT("7S"), TEXT("7H") }), Cat) && Cat == EHand::Pair);
	TestFalse(TEXT("kicker"), FusionCategory(H({ TEXT("7S"), TEXT("7H"), TEXT("9D") }), Cat));
	TestFalse(TEXT("high card"), FusionCategory(H({ TEXT("7S"), TEXT("8H") }), Cat));
	TestFalse(TEXT("single card"), FusionCategory(H({ TEXT("7S") }), Cat));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusionPairOf2s, "Warlok.Core.TS.Poker.Fusion.PairPowerFollowsItsCards", WC_TEST_FLAGS)
bool FWCFusionPairOf2s::RunTest(const FString&)
{
	// Oct 30 2026 (Justin): "a multiplier to the average power of the cards you combine starting with pair and going up, that
	// way a weak pair isn't as strong as a big pair". Nov 1: "an Ace would lose to a 2 pair of 2s just like in poker".
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FFusionResult Low, High;
	TestTrue(TEXT("fuses"), FusionResult(H({ TEXT("2S"), TEXT("2H") }), Low));
	TestTrue(TEXT("fuses 10s"), FusionResult(H({ TEXT("10S"), TEXT("10H") }), High));
	TestEqual(TEXT("pair of 2s: 14 + 0.5x2"), Low.Atk, 15);
	TestEqual(TEXT("pair of 10s: 14 + 0.5x10"), High.Atk, 19);
	TestTrue(TEXT("the weakest pair beats a plain 10"), Low.Atk > MonsterAtk(C(TEXT("10S"))));
	TestTrue(TEXT("and a lone Ace's power"), Low.Atk > FusionCardPower(C(TEXT("AS")), false));
	TestTrue(TEXT("a big pair beats a weak one"), High.Atk > Low.Atk);
	TestTrue(TEXT("knight"), Low.Moves == MoveSets::Knight);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusionFullHouse, "Warlok.Core.TS.Poker.Fusion.FullHouse", WC_TEST_FLAGS)
bool FWCFusionFullHouse::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FFusionResult R;
	TestTrue(TEXT("fuses"), FusionResult(H({ TEXT("KS"), TEXT("KH"), TEXT("KD"), TEXT("QC"), TEXT("QS") }), R));
	TestTrue(TEXT("category"), R.Hand == EHand::FullHouse);
	TestEqual(TEXT("atk"), R.Atk, 49); // Nov 22: 43 + 0.5 x the average of K K K Q Q (12.6), rounded down
	TestTrue(TEXT("queen"), R.Moves == MoveSets::Queen);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusionRoyal, "Warlok.Core.TS.Poker.Fusion.RoyalFlushMakesWarlok", WC_TEST_FLAGS)
bool FWCFusionRoyal::RunTest(const FString&)
{
	FFusionResult R;
	TestTrue(TEXT("fuses"), FusionResult(H({ TEXT("10C"), TEXT("JC"), TEXT("QC"), TEXT("KC"), TEXT("AC") }), R));
	TestEqual(TEXT("name"), R.Name, FString(TEXT("Warlok")));
	TestTrue(TEXT("no element, whatever the suit (Oct 29)"), R.Element == EElement::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusionStandard, "Warlok.Core.TS.Poker.Fusion.StandardCards", WC_TEST_FLAGS)
bool FWCFusionStandard::RunTest(const FString&)
{
	// Oct 29 2026 (Justin): one unified table of fusion cards, each with its own name and element, whatever the suits. Oct 30:
	// its stats follow the cards fused (Nov 1: the hand's floor plus their average power); with warlok.Balance.FusionStats 0 the
	// table's fixed stats come back.
	FFusionResult Low, High, Flush;
	TestTrue(TEXT("pair of 2s"), FusionResult(H({ TEXT("2S"), TEXT("2C") }), Low));
	TestTrue(TEXT("pair of 10s"), FusionResult(H({ TEXT("10H"), TEXT("10D") }), High));
	TestEqual(TEXT("same name"), High.Name, Low.Name);
	TestTrue(TEXT("same element"), High.Element == Low.Element);
	TestEqual(TEXT("low atk 14 + 0.5x2"), Low.Atk, 15);
	TestEqual(TEXT("low def 14 + 0.5x1"), Low.Def, 14);
	TestEqual(TEXT("high atk 14 + 0.5x10"), High.Atk, 19);
	TestEqual(TEXT("high def 14 + 0.5x8"), High.Def, 18);
	TestEqual(TEXT("the table's name"), Low.Name, FString(FusionRow(EHand::Pair).Title));
	TestTrue(TEXT("the table's element, not the suits'"), Low.Element == FusionRow(EHand::Pair).Element);
	TestTrue(TEXT("heart flush"), FusionResult(H({ TEXT("2H"), TEXT("7H"), TEXT("9H"), TEXT("JH"), TEXT("KH") }), Flush));
	TestTrue(TEXT("a flush keeps the Archmage's element"), Flush.Element == FusionRow(EHand::Flush).Element);
	for (int32 Hd = static_cast<int32>(EHand::Pair); Hd <= static_cast<int32>(EHand::StraightFlush); ++Hd)
	{
		TestTrue(TEXT("every card from Pair to Straight Flush has an element"), FusionRow(static_cast<EHand>(Hd)).Element != EElement::None);
	}
	// The fixed table, still there behind the knob.
	const int32 Was = GFusionStats;
	GFusionStats = 0;
	FFusionResult Fixed;
	TestTrue(TEXT("fixed: fuses"), FusionResult(H({ TEXT("2S"), TEXT("2C") }), Fixed));
	TestEqual(TEXT("fixed: the table's ATK"), Fixed.Atk, FusionRow(EHand::Pair).Atk);
	GFusionStats = Was;
	return true;
}

// ===================== game.test.ts (17) =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSetupDeal, "Warlok.Core.TS.Game.Setup.Deal", WC_TEST_FLAGS)
bool FWCSetupDeal::RunTest(const FString&)
{
	const FState S = NewGame(1);
	for (const FPlayer& P : S.Players)
	{
		TestEqual(TEXT("52 cards"), P.Hand.Num() + P.Deck.Num(), 52);
		TestEqual(TEXT("hand 7"), P.Hand.Num(), GHandSize);
		TestEqual(TEXT("chips"), P.LP, 100);
	}
	const FPiece* L0 = LeaderOf(S, 0);
	const FPiece* L1 = LeaderOf(S, 1);
	TestTrue(TEXT("leaders on home rows"), L0 && L1 && L0->X == 3 && L0->Y == 0 && L1->X == 3 && L1->Y == 6);
	TestEqual(TEXT("two leaders"), S.Pieces.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSetupDeterministic, "Warlok.Core.TS.Game.Setup.Deterministic", WC_TEST_FLAGS)
bool FWCSetupDeterministic::RunTest(const FString&)
{
	TestTrue(TEXT("same seed, same hand"), NewGame(42).Players[0].Hand == NewGame(42).Players[0].Hand);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSetupMaps, "Warlok.Core.TS.Game.Setup.MapsSymmetric", WC_TEST_FLAGS)
bool FWCSetupMaps::RunTest(const FString&)
{
	for (int32 i = 0; i < NumMaps(); ++i)
	{
		ETerrainKind T[Board][Board];
		TestTrue(TEXT("parses"), ParseMap(GetMapByIndex(i), T));
		for (int32 Y = 0; Y < 7; ++Y)
		{
			for (int32 X = 0; X < 7; ++X)
			{
				if (T[Y][X] != T[6 - Y][6 - X]) { AddError(FString::Printf(TEXT("%s not symmetric at %d,%d"), GetMapByIndex(i).Id, X, Y)); }
			}
		}
		TestTrue(TEXT("leader square open"), T[0][3] == ETerrainKind::Normal);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSummonBasics, "Warlok.Core.TS.Game.Summon.SickOnePerTurn", WC_TEST_FLAGS)
bool FWCSummonBasics::RunTest(const FString&)
{
	FState S = WithHand(NewGame(3), 0, { Card(TEXT("a"), 7, ESuit::C), Card(TEXT("b"), 2, ESuit::S) });
	S = Act(*this, S, FAction::Summon(TEXT("a"), 3, 1));
	const FPiece* M = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bHasCard && P.Card.Id == TEXT("a"); });
	if (!TestNotNull(TEXT("summoned"), M)) { return false; }
	TestEqual(TEXT("atk"), M->BaseAtk, 7); // Phase F1: 100 x rank (V1 1050); chips (Oct 31): the rank
	TestEqual(TEXT("def"), M->BaseDef, 5); // Phase F1: 80 x rank (V1 700); chips: 0.8 x rank, rounded down
	// Playtest 4 (Justin, 2026-10-23): no summoning wait -- a new monster can move the turn it's played.
	TestFalse(TEXT("not sick"), M->bSick);
	TestTrue(TEXT("acts this turn"), ApplyAction(S, FAction::MoveTo(M->Id, 3, 2)).Ok());
	TestTrue(TEXT("one card per turn"), ApplyAction(S, FAction::Summon(TEXT("b"), 2, 1)).Error.Contains(TEXT("already played")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSummonRejects, "Warlok.Core.TS.Game.Summon.Rejects", WC_TEST_FLAGS)
bool FWCSummonRejects::RunTest(const FString&)
{
	const FState S = WithHand(NewGame(3), 0, { Card(TEXT("k"), 13, ESuit::S), Card(TEXT("t"), 10, ESuit::S), Card(TEXT("3"), 3, ESuit::S) });
	TestFalse(TEXT("royal"), ApplyAction(S, FAction::Summon(TEXT("k"), 3, 1)).Ok());
	TestTrue(TEXT("a 10 on your first turn: no SP (Nov 1)"), ApplyAction(S, FAction::Summon(TEXT("t"), 3, 1)).Ok());
	TestTrue(TEXT("next to leader"), ApplyAction(S, FAction::Summon(TEXT("3"), 3, 3)).Error.Contains(TEXT("next to your leader")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFusePair, "Warlok.Core.TS.Game.Fusion.PairKnight", WC_TEST_FLAGS)
bool FWCFusePair::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FState S = WithHand(NewGame(5), 0, { Card(TEXT("a"), 9, ESuit::H), Card(TEXT("b"), 9, ESuit::S), Card(TEXT("c"), 4, ESuit::D) });
	S = Act(*this, S, FAction::Fuse({ TEXT("a"), TEXT("b") }, 3, 1));
	const FPiece* F = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bFusion; });
	if (!TestNotNull(TEXT("fused"), F)) { return false; }
	TestTrue(TEXT("knight"), F->Moves == MoveSets::Knight);
	TestEqual(TEXT("atk"), F->BaseAtk, 18); // Nov 22: 14 + 0.5 x the average of 9 and 9
	TestTrue(TEXT("hand c"), S.Players[0].Hand.Num() == 1 && S.Players[0].Hand[0].Id == TEXT("c"));
	TestTrue(TEXT("grave a,b"), S.Players[0].Grave.Num() == 2 && S.Players[0].Grave.Contains(Card(TEXT("a"), 9, ESuit::H)) && S.Players[0].Grave.Contains(Card(TEXT("b"), 9, ESuit::S)));
	return true;
}

// Playtest 26 (Justin, 2026-11-20): a fusion that makes no hand fails and the FIRST card in the order is played, the rest burnt
// (DotR's last card until then).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFuseFails, "Warlok.Core.TS.Game.Fusion.FailedFusionPlaysTheFirstCard", WC_TEST_FLAGS)
bool FWCFuseFails::RunTest(const FString&)
{
	FState S = WithHand(NewGame(5), 0, { Card(TEXT("a"), 9, ESuit::H), Card(TEXT("b"), 9, ESuit::S), Card(TEXT("c"), 4, ESuit::D) });
	const FResult Hi = ApplyAction(S, FAction::Fuse({ TEXT("a"), TEXT("c") }, 3, 1));
	const FPiece* P = Hi.Ok() ? PieceAt(Hi.State, 3, 1) : nullptr;
	TestTrue(TEXT("high card: the 9 (first) is summoned, no fusion"), P && !P->bFusion && P->bHasCard && P->Card.Id == TEXT("a"));
	TestTrue(TEXT("the 4 is burnt"), Hi.State.Players[0].Grave.ContainsByPredicate([](const FCard& C) { return C.Id == TEXT("c"); }));
	TestTrue(TEXT("marked failed"), Hi.Events.ContainsByPredicate([](const WarlokCore::FEvent& E) { return E.Kind == EEventKind::Summon && E.bFusionFailed; }));
	const FResult Ki = ApplyAction(S, FAction::Fuse({ TEXT("a"), TEXT("b"), TEXT("c") }, 3, 1));
	TestTrue(TEXT("kicker: fails, the first 9 is played, the other 9 and the 4 burnt"), Ki.Ok() && PieceAt(Ki.State, 3, 1) && PieceAt(Ki.State, 3, 1)->Card.Id == TEXT("a") && Ki.State.Players[0].Grave.Num() == 2);
	const FResult Ord = ApplyAction(S, FAction::Fuse({ TEXT("c"), TEXT("a") }, 3, 1));
	TestTrue(TEXT("order matters: 4 then 9 plays the 4"), Ord.Ok() && PieceAt(Ord.State, 3, 1) && PieceAt(Ord.State, 3, 1)->Card.Id == TEXT("c"));
	return true;
}

// Nov 3 2026 (the Lift): what a stack makes, as both screens say it before you commit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCStackPreview, "Warlok.Core.TS.Game.Fusion.StackPreview", WC_TEST_FLAGS)
bool FWCStackPreview::RunTest(const FString&)
{
	const FCard A = Card(TEXT("a"), 9, ESuit::H), B = Card(TEXT("b"), 9, ESuit::S), C = Card(TEXT("c"), 4, ESuit::D), K = Card(TEXT("k"), 13, ESuit::S);
	TestTrue(TEXT("nothing"), PreviewStack({}).Kind == EStackKind::None);
	TestTrue(TEXT("a number alone"), PreviewStack({ C }).Kind == EStackKind::Monster);
	TestTrue(TEXT("a king alone"), PreviewStack({ K }).Kind == EStackKind::Trap);
	const FStackPreview Pair = PreviewStack({ A, B });
	FFusionResult Fr;
	TestTrue(TEXT("the rules' fusion"), FusionResult({ A, B }, Fr));
	TestTrue(TEXT("a pair fuses"), Pair.Kind == EStackKind::Fusion);
	TestEqual(TEXT("its head"), Pair.Head, FString::Printf(TEXT("PAIR -> %s"), *Fr.Name.ToUpper()));
	TestEqual(TEXT("its numbers"), Pair.Result, FString::Printf(TEXT("ATK %d \u00B7 DEF %d \u00B7 %s"), Fr.Atk, Fr.Def, *FusionBurstText(Fr.Hand)));
	const FStackPreview Kick = PreviewStack({ A, B, C });
	TestTrue(TEXT("a kicker fails"), Kick.Kind == EStackKind::Failed);
	TestEqual(TEXT("the first card is played"), Kick.Result, FString::Printf(TEXT("%s IS PLAYED, %s %s GO TO THE GRAVE"), *CardLabel(A), *CardLabel(B), *CardLabel(C)));
	TestEqual(TEXT("and dropping it makes the pair"), Kick.Fix, FString::Printf(TEXT("DROP %s AND IT'S A PAIR"), *CardLabel(C)));
	const FStackPreview Two = PreviewStack({ A, C });
	TestTrue(TEXT("two cards with no hand"), Two.Kind == EStackKind::Failed && Two.Result.Contains(TEXT("GOES TO THE GRAVE")) && Two.Fix.IsEmpty());
	// A failed stack's squares: a number lands next to your leader; a Q or A is cast wherever, so no square is special.
	const FState S = WithHand(NewGame(5), 0, { A, B, C, Card(TEXT("q"), 14, ESuit::C) });
	const FPlaysResult OnNumber = PlanPlays(S, { TEXT("a"), TEXT("b"), TEXT("c") }, false, false, true);
	bool bNumberAnywhere = false;
	for (const TPair<FIntPoint, FPlay>& KV : OnNumber.Plays) { bNumberAnywhere |= KV.Value.bAnywhere; }
	TestTrue(TEXT("a number lands on its few squares"), OnNumber.Plays.Num() > 0 && OnNumber.Plays.Num() < 16 && !bNumberAnywhere);
	const FPlaysResult OnAce = PlanPlays(S, { TEXT("q"), TEXT("a"), TEXT("b") }, false, false, true); // the ace first: it's the card played
	bool bAllAnywhere = OnAce.Plays.Num() > 16;
	for (const TPair<FIntPoint, FPlay>& KV : OnAce.Plays) { bAllAnywhere &= KV.Value.bFailed && KV.Value.bAnywhere; }
	TestTrue(TEXT("an ace casts wherever"), bAllAnywhere);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveSliders, "Warlok.Core.TS.Game.Move.SlidersAndKnights", WC_TEST_FLAGS)
bool FWCMoveSliders::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Rook = Monster(TEXT("R"), 0, 3, 1, 1000, 800, MoveSets::Rook);
	S.Pieces.Add(Rook);
	const TArray<FSquare> Moves = LegalMoves(S, Rook);
	TestTrue(TEXT("3,2"), HasSquare(Moves, 3, 2));
	TestFalse(TEXT("wall at centre"), HasSquare(Moves, 3, 3));
	TestFalse(TEXT("own leader blocks"), HasSquare(Moves, 3, 0));
	const FPiece Knight = Monster(TEXT("N"), 0, 1, 1, 1000, 800, MoveSets::Knight);
	S.Pieces.Add(Knight);
	TArray<FString> Got;
	for (const FSquare& M : LegalMoves(S, Knight)) { Got.Add(FString::Printf(TEXT("%d,%d"), M.X, M.Y)); }
	Got.Sort();
	TestEqual(TEXT("knight squares"), FString::Join(Got, TEXT(" ")), FString(TEXT("0,3 2,3 3,2")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveTerrain, "Warlok.Core.TS.Game.Move.Terrain", WC_TEST_FLAGS)
bool FWCMoveTerrain::RunTest(const FString&)
{
	const FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Fire = Monster(TEXT("X"), 1, 3, 3, 10, 8, MoveSets::King, EElement::Fire);
	TestEqual(TEXT("volcano"), EffectiveAtkAt(S, Fire, 1, 5), 10 + GTerrainBonus); // +-5 chips since Nov 22 overhaul
	TestEqual(TEXT("sea"), EffectiveAtkAt(S, Fire, 5, 5), 10 - GTerrainBonus);
	TestEqual(TEXT("terrain bonus is 5"), GTerrainBonus, 5);
	TestEqual(TEXT("field"), EffectiveAtkAt(S, Fire, 0, 0), 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveAttackTerrain, "Warlok.Core.TS.Game.Move.AttackFightsOnTheTargetSquare", WC_TEST_FLAGS)
bool FWCMoveAttackTerrain::RunTest(const FString&)
{
	// Playtest 10 (Justin): a square's bonus belongs to whoever stands on it. The attacker fights with the terrain of the square
	// it moves onto, not with the bonus of the square it leaves. Crossroads: a volcano at (1,5), plain ground at (1,6).
	{
		FState S = NewGame(1, TEXT("crossroads"));
		S.Pieces.Add(Monster(TEXT("A"), 0, 1, 5, 10, 8, MoveSets::King, EElement::Fire)); // 13 while on its volcano
		S.Pieces.Add(Monster(TEXT("B"), 1, 1, 6, 12));
		S = Act(*this, S, FAction::MoveTo(TEXT("A"), 1, 6));
		TestNull(TEXT("off its volcano, A (10) loses to B (12)"), Find(S, TEXT("A")));
		TestNotNull(TEXT("B stands"), Find(S, TEXT("B")));
		TestEqual(TEXT("you take 2"), S.Players[0].LP, 98);
	}
	{
		FState S = NewGame(1, TEXT("crossroads"));
		S.Pieces.Add(Monster(TEXT("A"), 0, 1, 6, 10, 8, MoveSets::King, EElement::Fire)); // 10 on plain ground
		S.Pieces.Add(Monster(TEXT("B"), 1, 1, 5, 12));
		S = Act(*this, S, FAction::MoveTo(TEXT("A"), 1, 5));
		TestNull(TEXT("onto its volcano, A (15) beats B (12)"), Find(S, TEXT("B")));
		const FPiece* A = Find(S, TEXT("A"));
		TestTrue(TEXT("A moved in"), A && A->X == 1 && A->Y == 5);
		TestEqual(TEXT("rival takes 3"), S.Players[1].LP, 97);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCDotRSteps, "Warlok.Core.TS.Game.Move.EveryUnitStepsOrthogonally", WC_TEST_FLAGS)
bool FWCDotRSteps::RunTest(const FString&)
{
	// Playtest 11 (Justin): no chess move sets, and strict Duelists of the Roses movement: one square up, down, left or right,
	// never diagonally (manual p.31), for every monster whatever its card says, and for the leader.
	TestFalse(TEXT("the chess sets are off in play"), GChessMoveSets);
	TestTrue(TEXT("a number card carries no chess set"), CardMoveSet(MakeCard(TEXT("t"), 3, ESuit::C)) == MoveSets::King);
	FFusionResult R;
	TestTrue(TEXT("a pair fuses"), FusionResult(H({ TEXT("2S"), TEXT("2H") }), R));
	TestTrue(TEXT("a fusion carries no chess set"), R.Moves == MoveSets::King);
	const FState S = NewGame(1, TEXT("crossroads"));
	auto Squares = [&S](const FPiece& P)
	{
		TArray<FString> Got;
		for (const FSquare& Q : LegalMoves(S, P)) { Got.Add(FString::Printf(TEXT("%d,%d"), Q.X, Q.Y)); }
		Got.Sort();
		return FString::Join(Got, TEXT(" "));
	};
	TestEqual(TEXT("a monster: four steps, no diagonals"), Squares(Monster(TEXT("M"), 0, 1, 2, 1000, 800, MoveSets::Queen)), FString(TEXT("0,2 1,1 1,3 2,2")));
	const FPiece* L = LeaderOf(S, 0);
	if (TestNotNull(TEXT("your leader"), L)) { TestEqual(TEXT("the leader steps the same way"), Squares(*L), FString(TEXT("2,0 3,1 4,0"))); }
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCFavorableSteps, "Warlok.Core.TS.Game.Move.FavorableTerrainTwoSteps", WC_TEST_FLAGS)
bool FWCFavorableSteps::RunTest(const FString&)
{
	// DotR (manual p.33): face-up on favourable terrain, up to two orthogonal steps (the 12 squares round it), each through an
	// empty square. A fire monster on crossroads' volcano at (5,1). Since playtest 18 the default is three (Justin: "2 extra
	// spaces"); the geometry below is DotR's two, so the test sets it and puts the default back.
	TestEqual(TEXT("three steps by default (playtest 18)"), GFavorableSteps, 3);
	const int32 WasSteps = GFavorableSteps;
	GFavorableSteps = 2;
	ON_SCOPE_EXIT { GFavorableSteps = WasSteps; };
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Fire = Monster(TEXT("F"), 0, 5, 1, 1000, 800, MoveSets::King, EElement::Fire);
	S.Pieces.Add(Fire);
	TArray<FSquare> Moves = LegalMoves(S, Fire);
	TestTrue(TEXT("two straight"), HasSquare(Moves, 5, 3));
	TestTrue(TEXT("two left"), HasSquare(Moves, 3, 1));
	TestTrue(TEXT("round a corner"), HasSquare(Moves, 4, 2));
	TestFalse(TEXT("not three"), HasSquare(Moves, 5, 4));
	TestFalse(TEXT("not three round a corner"), HasSquare(Moves, 3, 2));
	// Off its home terrain (plain ground at (5,3)): one step.
	const FPiece Plain = Monster(TEXT("P"), 0, 5, 3, 1000, 800, MoveSets::King, EElement::Fire);
	TestTrue(TEXT("plain ground: one step"), HasSquare(LegalMoves(S, Plain), 5, 4));
	TestFalse(TEXT("plain ground: not two"), HasSquare(LegalMoves(S, Plain), 5, 5));
	TestFalse(TEXT("plain ground: no diagonal"), HasSquare(LegalMoves(S, Plain), 4, 4));
	// Face-down it takes one step (two would give its element away).
	FPiece Hidden = Fire;
	Hidden.bFaceDown = true;
	TestFalse(TEXT("face-down: one step"), HasSquare(LegalMoves(S, Hidden), 5, 3));
	// A piece in the way ends that path: an enemy there is the attack; the way round stays open.
	S.Pieces.Add(Monster(TEXT("E"), 1, 5, 2, 500));
	Moves = LegalMoves(S, Fire);
	const FSquare* Hit = Moves.FindByPredicate([](const FSquare& Q) { return Q.X == 5 && Q.Y == 2; });
	TestTrue(TEXT("the enemy in the way is the attack"), Hit && Hit->bAttack);
	TestFalse(TEXT("nothing past it"), HasSquare(Moves, 5, 3));
	TestTrue(TEXT("the way round is open"), HasSquare(Moves, 4, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCaptainNeverTaken, "Warlok.Core.TS.Game.Move.CaptainHitFromTheNearestSquare", WC_TEST_FLAGS)
bool FWCCaptainNeverTaken::RunTest(const FString&)
{
	// Playtest 11 (Justin): "No sitting on top of the enemy or your own captain ever ... landing on the captain you go to the
	// nearest square, if a monster is in the way you can't attack the captain you must attack that monster." DotR (manual
	// p.32): the attacker "is moved into one of the squares adjacent".
	auto Setup = [](FState& S, int32 CaptainX, int32 CaptainY)
	{
		S = NewGame(1, TEXT("crossroads"));
		for (FPiece& Q : S.Pieces) { if (Q.Kind == EPieceKind::Leader && Q.Owner == 1) { Q.X = CaptainX; Q.Y = CaptainY; } }
		S.Pieces.Add(Monster(TEXT("A"), 0, 1, 5, 10, 8, MoveSets::King, EElement::Fire)); // on its volcano: two steps
	};
	{
		FState S;
		Setup(S, 3, 5);
		S = Act(*this, S, FAction::MoveTo(TEXT("A"), 3, 5));
		const FPiece* A = Find(S, TEXT("A"));
		TestTrue(TEXT("two steps straight: it stops beside the captain"), A && A->X == 2 && A->Y == 5);
		TestEqual(TEXT("it strikes with that square's ATK (plain: 10)"), S.Players[1].LP, 90);
		const FPiece* L = LeaderOf(S, 1);
		TestTrue(TEXT("the captain keeps its square"), L && L->X == 3 && L->Y == 5);
	}
	{
		FState S;
		Setup(S, 2, 6);
		S = Act(*this, S, FAction::MoveTo(TEXT("A"), 2, 6));
		const FPiece* A = Find(S, TEXT("A"));
		TestTrue(TEXT("round a corner: it stops on the square of its path beside the captain"), A && A->X == 2 && A->Y == 5);
	}
	{
		FState S;
		Setup(S, 3, 5);
		S.Pieces.Add(Monster(TEXT("B"), 1, 2, 5, 5)); // a rival monster in the way
		TestFalse(TEXT("no hitting the captain past a monster"), ApplyAction(S, FAction::MoveTo(TEXT("A"), 3, 5)).Ok());
		TestTrue(TEXT("that monster is the attack"), ApplyAction(S, FAction::MoveTo(TEXT("A"), 2, 5)).Ok());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveAttack, "Warlok.Core.TS.Game.Move.AttackWinnerMovesIn", WC_TEST_FLAGS)
bool FWCMoveAttack::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Monster(TEXT("A"), 0, 2, 2, 15));
	S.Pieces.Add(Monster(TEXT("B"), 1, 2, 3, 12));
	S = Act(*this, S, FAction::MoveTo(TEXT("A"), 2, 3));
	TestNull(TEXT("B destroyed"), Find(S, TEXT("B")));
	const FPiece* A = Find(S, TEXT("A"));
	TestTrue(TEXT("A moved in"), A && A->X == 2 && A->Y == 3);
	TestEqual(TEXT("rival's chips"), S.Players[1].LP, 97);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveDirect, "Warlok.Core.TS.Game.Move.DirectAttack", WC_TEST_FLAGS)
bool FWCMoveDirect::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Monster(TEXT("A"), 0, 3, 5, 13));
	S = Act(*this, S, FAction::MoveTo(TEXT("A"), 3, 6));
	TestEqual(TEXT("rival's chips"), S.Players[1].LP, 87);
	const FPiece* A = Find(S, TEXT("A"));
	TestTrue(TEXT("attacker stays"), A && A->X == 3 && A->Y == 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveLeader, "Warlok.Core.TS.Game.Move.LeadersCannotAttack", WC_TEST_FLAGS)
bool FWCMoveLeader::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Monster(TEXT("B"), 1, 3, 1));
	bool bAnyAttack = false;
	for (const FSquare& M : LegalMoves(S, *LeaderOf(S, 0))) { bAnyAttack |= M.bAttack; }
	TestFalse(TEXT("no attack squares"), bAnyAttack);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSpells, "Warlok.Core.TS.Game.Turn.RoyalSpells", WC_TEST_FLAGS)
bool FWCSpells::RunTest(const FString&)
{
	auto MoveErr = [](const FState& S) { return ApplyAction(S, FAction::MoveTo(TEXT("E"), 0, 5)).Error; };
	FState S = NewGame(9);
	S.Pieces.Add(Monster(TEXT("E"), 1, 0, 6, 20));
	S.Pieces.Add(Monster(TEXT("Mine"), 0, 0, 0));
	S = Act(*this, WithHand(S, 0, { Card(TEXT("j"), 11, WarlokCore::ESuit::S) }), FAction::Spell(TEXT("j"), TEXT("Mine")));
	TestEqual(TEXT("power-up"), Find(S, TEXT("Mine"))->PowerUp, 6); // Nov 22: +6 (no element match) + Mountain cross
	S = Act(*this, S, FAction::EndTurn());
	S = Act(*this, S, FAction::EndTurn());
	// Phase F5: Kings are traps now; the spellbind moved to A-heart Maelstrom (1 turn + -6 ATK/DEF + Sea cross).
	TestTrue(TEXT("king is not a spell"), ApplyAction(WithHand(S, 0, { Card(TEXT("k"), 13, WarlokCore::ESuit::S) }), FAction::Spell(TEXT("k"))).Error.Contains(TEXT("trap")));
	S = Act(*this, WithHand(S, 0, { Card(TEXT("k"), 14, WarlokCore::ESuit::H) }), FAction::Spell(TEXT("k")));
	TestEqual(TEXT("bound 1"), Find(S, TEXT("E"))->Bound, 1);
	S = Act(*this, S, FAction::EndTurn());
	TestTrue(TEXT("spellbound 1"), MoveErr(S).Contains(TEXT("Spellbound")));
	S = Act(*this, S, FAction::EndTurn());
	S = Act(*this, WithHand(S, 0, { Card(TEXT("a"), 14, WarlokCore::ESuit::S) }), FAction::Spell(TEXT("a")));
	TestEqual(TEXT("gale strike 12"), S.Players[1].LP, 88); // Nov 22: A-spade 12 chips + allies +4 ATK
	S = Act(*this, S, FAction::EndTurn());
	TestTrue(TEXT("free again after 1 turn bound"), MoveErr(S).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCTurnStart, "Warlok.Core.TS.Game.Turn.StartOfTurn", WC_TEST_FLAGS)
bool FWCTurnStart::RunTest(const FString&)
{
	FState S = NewGame(2);
	S = Act(*this, WithHand(S, 0, S.Players[0].Hand), FAction::EndTurn());
	S = Act(*this, S, FAction::EndTurn());
	// Balatro 7-card hand refills each turn: 7 dealt, nothing played, still 7.
	TestEqual(TEXT("a full hand stays 7"), S.Players[0].Hand.Num(), GHandSize);
	FState D = NewGame(2);
	D.Players[0].Hand.RemoveAt(0, 3);
	D = Act(*this, D, FAction::EndTurn());
	D = Act(*this, D, FAction::EndTurn());
	TestEqual(TEXT("back up to 7"), D.Players[0].Hand.Num(), GHandSize);
	// warlok.Balance.DrawPerTurn 1: one card a turn.
	const int32 Was = GDrawPerTurn;
	GDrawPerTurn = 1;
	FState One = NewGame(2);
	One = Act(*this, WithHand(One, 0, One.Players[0].Hand), FAction::EndTurn());
	One = Act(*this, One, FAction::EndTurn());
	TestEqual(TEXT("one card drawn"), One.Players[0].Hand.Num(), GHandSize + 1);
	GDrawPerTurn = Was;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCCheckmate, "Warlok.Core.TS.Game.Turn.Checkmate", WC_TEST_FLAGS)
bool FWCCheckmate::RunTest(const FString&)
{
	FState S = NewGame(4);
	const int32 Boxes[5][2] = { { 2, 6 }, { 4, 6 }, { 2, 5 }, { 3, 5 }, { 4, 5 } };
	for (const auto& B : Boxes) { S.Pieces.Add(Monster(FString::Printf(TEXT("B%d%d"), B[0], B[1]), 0, B[0], B[1])); }
	S = Act(*this, S, FAction::EndTurn());
	TestEqual(TEXT("winner"), S.Winner, 0);
	TestEqual(TEXT("reason"), WinReasonName(S.WinReason), FString(TEXT("checkmate")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCOwnWall, "Warlok.Core.TS.Game.Turn.OwnUnitsNeverWallALeaderIn", WC_TEST_FLAGS)
bool FWCOwnWall::RunTest(const FString&)
{
	// Oct 30 2026 (Justin): "if a player or enemy surrounds themselves with their own units they don't lose". Only the rival's
	// pieces, Labyrinth and the board's edge wall a leader in.
	const int32 Ring[5][2] = { { 2, 6 }, { 4, 6 }, { 2, 5 }, { 3, 5 }, { 4, 5 } };
	FState Own = NewGame(4);
	for (const auto& B : Ring) { Own.Pieces.Add(Monster(FString::Printf(TEXT("O%d%d"), B[0], B[1]), 1, B[0], B[1])); }
	TestFalse(TEXT("its own units: not surrounded"), IsCheckmated(Own, 1));
	Own = Act(*this, Own, FAction::EndTurn());
	TestFalse(TEXT("its turn starts, the duel goes on"), Own.IsOver());
	FState Mixed = NewGame(4);
	for (int32 i = 0; i < 5; ++i) { Mixed.Pieces.Add(Monster(FString::Printf(TEXT("M%d"), i), i == 2 ? 1 : 0, Ring[i][0], Ring[i][1])); }
	TestFalse(TEXT("one of its own among the rival's: not surrounded"), IsCheckmated(Mixed, 1));
	// The Gauntlet: a leader on 1,5 has Labyrinth on 0,4, so the rival needs the other seven squares.
	FState Lab = NewGame(4, TEXT("gauntlet"));
	FPiece* L1 = Lab.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Leader && P.Owner == 1; });
	L1->X = 1;
	L1->Y = 5;
	const int32 Rest[7][2] = { { 1, 4 }, { 2, 4 }, { 0, 5 }, { 2, 5 }, { 0, 6 }, { 1, 6 }, { 2, 6 } };
	for (const auto& B : Rest) { Lab.Pieces.Add(Monster(FString::Printf(TEXT("R%d%d"), B[0], B[1]), 0, B[0], B[1])); }
	TestTrue(TEXT("the rival's units and Labyrinth: surrounded"), IsCheckmated(Lab, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCLeaderStep, "Warlok.Core.TS.Game.Move.LeaderStepsOntoItsOwnUnit", WC_TEST_FLAGS)
bool FWCLeaderStep::RunTest(const FString&)
{
	// Oct 30 2026 (Justin): "the captain can always move over and delete their own unit ... Moving over your own unit deletes it."
	FState S = NewGame(4);
	S.Pieces.Add(Monster(TEXT("A"), 0, 3, 1)); // in front of the leader on 3,0
	S.Pieces.Add(Monster(TEXT("B"), 0, 2, 1)); // diagonal: not a step (DotR)
	S.Pieces.Add(Monster(TEXT("E"), 1, 4, 0)); // a rival beside it: a leader never attacks
	const FPiece L = *LeaderOf(S, 0);
	const TArray<FSquare> Moves = LegalMoves(S, L);
	TestTrue(TEXT("onto its own unit"), HasSquare(Moves, 3, 1));
	TestFalse(TEXT("not diagonally"), HasSquare(Moves, 2, 1));
	TestFalse(TEXT("not onto a rival"), HasSquare(Moves, 4, 0));
	const FResult R = ApplyAction(S, FAction::MoveTo(L.Id, 3, 1));
	TestTrue(TEXT("legal"), R.Ok());
	TestNull(TEXT("the unit is destroyed"), FindPiece(R.State, TEXT("A")));
	TestTrue(TEXT("the leader stands on its square"), LeaderOf(R.State, 0)->X == 3 && LeaderOf(R.State, 0)->Y == 1);
	TestNotNull(TEXT("the other unit stays"), FindPiece(R.State, TEXT("B")));
	const WarlokCore::FEvent* E = R.Events.FindByPredicate([](const WarlokCore::FEvent& X) { return X.Kind == EEventKind::Move; });
	TestTrue(TEXT("the move names the unit"), E && E->OtherId == TEXT("A"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCSummonSquares, "Warlok.Core.TS.Game.Turn.SummonSquares", WC_TEST_FLAGS)
bool FWCSummonSquares::RunTest(const FString&)
{
	TestEqual(TEXT("gauntlet has 5"), SummonSquares(NewGame(1, TEXT("gauntlet")), 0).Num(), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCAIFullGames, "Warlok.Core.TS.Game.AI.FullGamesInvariants", WC_TEST_FLAGS)
bool FWCAIFullGames::RunTest(const FString&)
{
	TMap<FString, int32> Reasons;
	int32 Total = 0;
	for (int32 m = 0; m < NumMaps(); ++m)
	{
		for (uint32 Seed = 1; Seed <= 20; ++Seed)
		{
			bool bInvariantsOk = true;
			const FSimSummary Sum = SimulateAIGame(Seed, GetMapByIndex(m).Id, nullptr, [&bInvariantsOk](const FState& S)
			{
				for (int32 P = 0; P < 2; ++P)
				{
					bInvariantsOk &= MonstersOf(S, P).Num() <= 5;
				}
				TSet<int32> Cells;
				for (const FPiece& Q : S.Pieces) { Cells.Add(Q.Y * 7 + Q.X); }
				bInvariantsOk &= Cells.Num() == S.Pieces.Num();
			});
			if (Sum.Winner == NoWinner) { AddError(FString::Printf(TEXT("no result: map %s seed %u"), GetMapByIndex(m).Id, Seed)); }
			if (!bInvariantsOk) { AddError(FString::Printf(TEXT("invariant broken: map %s seed %u"), GetMapByIndex(m).Id, Seed)); }
			Reasons.FindOrAdd(WinReasonName(Sum.Reason)) += 1;
			++Total;
		}
	}
	TestEqual(TEXT("20 games per map"), Total, 20 * NumMaps()); // B6 added the terrain-trial map (4 maps = 80 games)
	return true;
}

// ===================== parity with the TS engine (60 AI-vs-AI games) =====================

namespace WarlokCoreTestUtil
{
	struct FParityRow { const TCHAR* Map; uint32 Seed; int32 Winner; const TCHAR* Reason; int32 Turn; int32 LP0; int32 LP1; int32 Steps; uint32 Hash; };
	// Generated from web/src/engine (branch web-duel) by the TS parity harness: same seeds, same maps.
	static const FParityRow GParity[] = {
		{ TEXT("crossroads"), 1, 0, TEXT("lp"), 23, 3220, 0, 68, 0x636d42f6u },
		{ TEXT("crossroads"), 2, 1, TEXT("lp"), 12, 0, 4000, 38, 0xd987698au },
		{ TEXT("crossroads"), 3, 1, TEXT("lp"), 26, 0, 3150, 82, 0x51fbbf93u },
		{ TEXT("crossroads"), 4, 0, TEXT("lp"), 19, 4000, 0, 64, 0xfb74fe91u },
		{ TEXT("crossroads"), 5, 1, TEXT("lp"), 32, 0, 2780, 95, 0x30f74aaeu },
		{ TEXT("crossroads"), 6, 1, TEXT("lp"), 12, 0, 4000, 43, 0x79142422u },
		{ TEXT("crossroads"), 7, 1, TEXT("lp"), 20, 0, 3120, 71, 0x83e88879u },
		{ TEXT("crossroads"), 8, 0, TEXT("lp"), 23, 2800, 0, 83, 0x6b961ad7u },
		{ TEXT("crossroads"), 9, 0, TEXT("lp"), 15, 4000, 0, 49, 0xe9a8a551u },
		{ TEXT("crossroads"), 10, 1, TEXT("lp"), 16, 0, 3430, 49, 0x10b1243au },
		{ TEXT("crossroads"), 11, 0, TEXT("lp"), 13, 2640, 0, 40, 0xdf968e3fu },
		{ TEXT("crossroads"), 12, 0, TEXT("lp"), 19, 3400, 0, 63, 0x1f648008u },
		{ TEXT("crossroads"), 13, 1, TEXT("lp"), 18, 0, 2620, 69, 0xe7702ba5u },
		{ TEXT("crossroads"), 14, 0, TEXT("lp"), 7, 4000, 0, 19, 0xa07d5d1bu },
		{ TEXT("crossroads"), 15, 1, TEXT("lp"), 14, 0, 2580, 40, 0xbcc20926u },
		{ TEXT("crossroads"), 16, 0, TEXT("lp"), 11, 3800, 0, 31, 0xc109fb94u },
		{ TEXT("crossroads"), 17, 1, TEXT("lp"), 12, 0, 4000, 41, 0x91af5cbeu },
		{ TEXT("crossroads"), 18, 0, TEXT("lp"), 15, 2390, 0, 49, 0x4e35f12du },
		{ TEXT("crossroads"), 19, 1, TEXT("lp"), 14, 0, 3700, 50, 0xcbc104d3u },
		{ TEXT("crossroads"), 20, 1, TEXT("lp"), 8, 0, 3180, 24, 0x88125bfeu },
		{ TEXT("twin-peaks"), 1, 0, TEXT("lp"), 19, 2210, 0, 69, 0xc3f7fbf3u },
		{ TEXT("twin-peaks"), 2, 1, TEXT("lp"), 12, 0, 4000, 43, 0xdda7d16eu },
		{ TEXT("twin-peaks"), 3, 1, TEXT("lp"), 22, 0, 3100, 96, 0x4f7dccc6u },
		{ TEXT("twin-peaks"), 4, 0, TEXT("lp"), 17, 1250, 0, 59, 0x18ad477au },
		{ TEXT("twin-peaks"), 5, 1, TEXT("lp"), 30, 0, 1560, 98, 0xcf24a520u },
		{ TEXT("twin-peaks"), 6, 0, TEXT("lp"), 15, 2950, 0, 54, 0xbfb5a7e0u },
		{ TEXT("twin-peaks"), 7, 1, TEXT("lp"), 14, 0, 4000, 44, 0x0ee2b64du },
		{ TEXT("twin-peaks"), 8, 0, TEXT("lp"), 11, 4000, 0, 31, 0xa09858feu },
		{ TEXT("twin-peaks"), 9, 1, TEXT("lp"), 24, 0, 2440, 98, 0x15332770u },
		{ TEXT("twin-peaks"), 10, 1, TEXT("lp"), 18, 0, 1980, 67, 0x312fb52au },
		{ TEXT("twin-peaks"), 11, 1, TEXT("lp"), 12, 0, 4000, 36, 0xdf06397au },
		{ TEXT("twin-peaks"), 12, 0, TEXT("lp"), 15, 4000, 0, 44, 0x8b769a66u },
		{ TEXT("twin-peaks"), 13, 0, TEXT("lp"), 17, 2710, 0, 65, 0xb377945au },
		{ TEXT("twin-peaks"), 14, 0, TEXT("lp"), 9, 4000, 0, 28, 0x931370c6u },
		{ TEXT("twin-peaks"), 15, 0, TEXT("lp"), 17, 2750, 0, 62, 0x8f0b2352u },
		{ TEXT("twin-peaks"), 16, 1, TEXT("lp"), 12, 0, 190, 38, 0x69853917u },
		{ TEXT("twin-peaks"), 17, 1, TEXT("lp"), 12, 0, 4000, 41, 0x32238e2cu },
		{ TEXT("twin-peaks"), 18, 1, TEXT("lp"), 22, 0, 70, 81, 0xba30362cu },
		{ TEXT("twin-peaks"), 19, 1, TEXT("lp"), 14, 0, 4000, 44, 0x9a5c9f3au },
		{ TEXT("twin-peaks"), 20, 0, TEXT("checkmate"), 14, 3200, 590, 43, 0x40fe458eu },
		{ TEXT("gauntlet"), 1, 0, TEXT("checkmate"), 16, 4000, 2940, 41, 0xae3bed68u },
		{ TEXT("gauntlet"), 2, 1, TEXT("lp"), 12, 0, 4000, 35, 0x3edf9ed6u },
		{ TEXT("gauntlet"), 3, 0, TEXT("lp"), 29, 2800, 0, 110, 0xfe036128u },
		{ TEXT("gauntlet"), 4, 1, TEXT("lp"), 20, 0, 1970, 64, 0x043dc54cu },
		{ TEXT("gauntlet"), 5, 0, TEXT("checkmate"), 20, 4000, 600, 53, 0x033dcaecu },
		{ TEXT("gauntlet"), 6, 1, TEXT("lp"), 14, 0, 2960, 39, 0x0d4d436eu },
		{ TEXT("gauntlet"), 7, 1, TEXT("checkmate"), 17, 2130, 2450, 53, 0x172e7a08u },
		{ TEXT("gauntlet"), 8, 0, TEXT("lp"), 13, 4000, 0, 39, 0xed99aeb2u },
		{ TEXT("gauntlet"), 9, 0, TEXT("checkmate"), 12, 4000, 2180, 31, 0xb2a24664u },
		{ TEXT("gauntlet"), 10, 1, TEXT("lp"), 18, 0, 3430, 60, 0x22cb6dc3u },
		{ TEXT("gauntlet"), 11, 0, TEXT("lp"), 13, 2640, 0, 44, 0x1d47273eu },
		{ TEXT("gauntlet"), 12, 1, TEXT("lp"), 16, 0, 1470, 49, 0xbbce2238u },
		{ TEXT("gauntlet"), 13, 0, TEXT("lp"), 17, 3850, 0, 59, 0x4c4e719fu },
		{ TEXT("gauntlet"), 14, 0, TEXT("lp"), 9, 4000, 0, 28, 0x13c39011u },
		{ TEXT("gauntlet"), 15, 0, TEXT("checkmate"), 16, 3460, 950, 46, 0x385fc19bu },
		{ TEXT("gauntlet"), 16, 0, TEXT("lp"), 11, 4000, 0, 33, 0x5d9281a7u },
		{ TEXT("gauntlet"), 17, 1, TEXT("lp"), 14, 0, 4000, 41, 0xfac210e8u },
		{ TEXT("gauntlet"), 18, 0, TEXT("lp"), 15, 2550, 0, 50, 0x2638c9b7u },
		{ TEXT("gauntlet"), 19, 1, TEXT("lp"), 14, 0, 4000, 40, 0x761a8013u },
		{ TEXT("gauntlet"), 20, 1, TEXT("lp"), 14, 0, 1280, 50, 0x5c0e39d1u },
	};
}

// ===================== Backlog A1: per-card movement sets (Warlok.Core.Move.*) =====================
// Board reference (crossroads, row = y):  y0 ". . . L . . ."  y3 "W . . # . . W" (# = wall at 3,3), rival leader at 3,6.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveSetBits, "Warlok.Core.Move.Sets.BitsAndLabels", WC_TEST_FLAGS)
bool FWCMoveSetBits::RunTest(const FString&)
{
	const FMoveSet RN = MoveSets::Rook | MoveSets::Knight;
	TestTrue(TEXT("has rook"), HasMove(RN, EMove::Rook));
	TestTrue(TEXT("has knight"), HasMove(RN, EMove::Knight));
	TestFalse(TEXT("no king"), HasMove(RN, EMove::King));
	TestEqual(TEXT("label"), MoveSetLabel(RN), FString(TEXT("Rook+Knight")));
	TestEqual(TEXT("label none"), MoveSetLabel(MoveSets::None), FString(TEXT("None")));
	TestTrue(TEXT("primary rook"), PrimaryMove(RN) == EMove::Rook);
	TestTrue(TEXT("primary queen"), PrimaryMove(MoveSets::All) == EMove::Queen);
	TestTrue(TEXT("primary pawn"), PrimaryMove(MoveSets::Pawn | MoveSets::King) == EMove::Pawn);
	TestTrue(TEXT("king bit stable"), MoveSets::King == 1 && MoveSets::Queen == 16 && MoveSets::Pawn == 32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveRook, "Warlok.Core.Move.Sets.RookSlidesStraightOnly", WC_TEST_FLAGS)
bool FWCMoveRook::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Rook = Monster(TEXT("R"), 0, 1, 3, 1000, 800, MoveSets::Rook);
	S.Pieces.Add(Rook);
	S.Pieces.Add(Monster(TEXT("own"), 0, 1, 1));   // own piece blocks the slide down
	S.Pieces.Add(Monster(TEXT("foe"), 1, 1, 5));   // enemy: capturable, blocks beyond
	const TArray<FSquare> Moves = LegalMoves(S, Rook);
	// left 0,3 | right 2,3 then the wall at 3,3 | down 1,2 then own piece | up 1,4, enemy 1,5 (attack), not 1,6
	TestEqual(TEXT("rook squares"), SquaresKey(Moves), FString(TEXT("0,3 1,2 1,4 1,5x 2,3")));
	for (const FSquare& M : Moves) { TestTrue(TEXT("straight line"), M.X == 1 || M.Y == 3); }
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveKnight, "Warlok.Core.Move.Sets.KnightJumpsOverPieces", WC_TEST_FLAGS)
bool FWCMoveKnight::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Knight = Monster(TEXT("N"), 0, 1, 1, 1000, 800, MoveSets::Knight);
	S.Pieces.Add(Knight);
	int32 N = 0;
	for (int32 DX = -1; DX <= 1; ++DX) { for (int32 DY = -1; DY <= 1; ++DY) { if (DX || DY) { S.Pieces.Add(Monster(FString::Printf(TEXT("b%d"), N++), 0, 1 + DX, 1 + DY)); } } }
	S.Pieces.Add(Monster(TEXT("foe"), 1, 2, 3));
	// fully boxed in, still jumps: 0,3 / 2,3 (enemy -> attack) / 3,2 ; 3,0 is the own leader
	TestEqual(TEXT("knight squares"), SquaresKey(LegalMoves(S, Knight)), FString(TEXT("0,3 2,3x 3,2")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveUnion, "Warlok.Core.Move.Sets.UnionOfPatterns", WC_TEST_FLAGS)
bool FWCMoveUnion::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FState S = NewGame(1, TEXT("crossroads"));
	S.Pieces.Add(Monster(TEXT("own"), 0, 2, 4));
	S.Pieces.Add(Monster(TEXT("foe"), 1, 4, 2));
	S.Pieces.Add(Monster(TEXT("foe2"), 1, 1, 4));
	const int32 PX = 2, PY = 2;
	// Every non-empty combination of the 6 patterns: legal moves == union of the single-pattern moves, no duplicates.
	for (int32 Owner = 0; Owner < 2; ++Owner)
	{
		for (FMoveSet Set = 1; Set <= MoveSets::All; ++Set)
		{
			const FPiece P = Monster(TEXT("U"), Owner, PX, PY, 1000, 800, Set);
			const TArray<FSquare> Got = LegalMoves(S, P);
			TArray<FSquare> Want;
			for (int32 Bit = 0; Bit < NumMoves; ++Bit)
			{
				if (!HasMove(Set, static_cast<EMove>(Bit))) { continue; }
				for (const FSquare& Q : LegalMoves(S, Monster(TEXT("U"), Owner, PX, PY, 1000, 800, MoveBit(static_cast<EMove>(Bit)))))
				{
					if (!HasSquare(Want, Q.X, Q.Y)) { Want.Add(Q); }
				}
			}
			if (SquaresKey(Got) != SquaresKey(Want) || HasDuplicateSquares(Got))
			{
				AddError(FString::Printf(TEXT("owner %d set %s: got [%s] want [%s]"), Owner, *MoveSetLabel(Set), *SquaresKey(Got), *SquaresKey(Want)));
				return false;
			}
		}
	}
	// Queen is exactly rook + bishop.
	const FString Q = SquaresKey(LegalMoves(S, Monster(TEXT("Q"), 0, PX, PY, 1000, 800, MoveSets::Queen)));
	TestEqual(TEXT("queen == rook|bishop"), Q, SquaresKey(LegalMoves(S, Monster(TEXT("Q"), 0, PX, PY, 1000, 800, MoveSets::Rook | MoveSets::Bishop))));
	// King + Knight at 2,2 = 8 neighbours (minus own 2,4? no: not adjacent) + knight squares, as one de-duplicated list.
	const TArray<FSquare> KN = LegalMoves(S, Monster(TEXT("KN"), 0, PX, PY, 1000, 800, MoveSets::King | MoveSets::Knight));
	TestEqual(TEXT("king+knight count"), KN.Num(), LegalMoves(S, Monster(TEXT("K"), 0, PX, PY)).Num() + LegalMoves(S, Monster(TEXT("N"), 0, PX, PY, 1000, 800, MoveSets::Knight)).Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMovePawn, "Warlok.Core.Move.Sets.PawnProvisional", WC_TEST_FLAGS)
bool FWCMovePawn::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	const bool bWas = GPawnProvisionalChessRules;
	GPawnProvisionalChessRules = true; // PROVISIONAL chess pawn (default)
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece P0 = Monster(TEXT("P0"), 0, 1, 1, 1000, 800, MoveSets::Pawn);   // player 0 moves +Y
	const FPiece P1 = Monster(TEXT("P1"), 1, 5, 5, 1000, 800, MoveSets::Pawn);   // player 1 moves -Y
	S.Pieces.Add(P0);
	S.Pieces.Add(P1);
	TestEqual(TEXT("p0 open: forward step only"), SquaresKey(LegalMoves(S, P0)), FString(TEXT("1,2")));
	TestEqual(TEXT("p1 open: forward step only"), SquaresKey(LegalMoves(S, P1)), FString(TEXT("5,4")));
	FState T = S;
	T.Pieces.Add(Monster(TEXT("e1"), 1, 1, 2));   // enemy straight ahead: blocks, can't be captured
	T.Pieces.Add(Monster(TEXT("e2"), 1, 2, 2));   // enemy diagonal-forward: capture
	T.Pieces.Add(Monster(TEXT("o1"), 0, 0, 2));   // own diagonal: nothing
	T.Pieces.Add(Monster(TEXT("e3"), 1, 1, 0));   // enemy behind: never
	TestEqual(TEXT("p0 blocked + capture"), SquaresKey(LegalMoves(T, P0)), FString(TEXT("2,2x")));
	T.Pieces.Add(Monster(TEXT("f1"), 0, 4, 4));   // player 0 piece diagonal-forward of P1
	TestEqual(TEXT("p1 step + capture"), SquaresKey(LegalMoves(T, P1)), FString(TEXT("4,4x 5,4")));
	// Flag off: simple forward pawn (3 forward squares, move or capture).
	GPawnProvisionalChessRules = false;
	TestEqual(TEXT("flag off p0"), SquaresKey(LegalMoves(T, P0)), FString(TEXT("1,2x 2,2x")));
	TestEqual(TEXT("flag off p1 open"), SquaresKey(LegalMoves(S, P1)), FString(TEXT("4,4 5,4 6,4")));
	GPawnProvisionalChessRules = bWas;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveTable, "Warlok.Core.Move.Table.PlaceholderCoverage", WC_TEST_FLAGS)
bool FWCMoveTable::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	FString Err;
	const bool bValid = ValidateCardTable(Err);
	if (!bValid) { AddError(Err); }
	TestTrue(TEXT("table valid"), bValid);
	TestEqual(TEXT("36 number cards"), NumNumberCardRows(), 36);
	// Placeholder data (number cards: King, Phase F1 stats; fusion outputs: their V1 tier piece). Card design is TBD.
	for (int32 i = 0; i < NumNumberCardRows(); ++i)
	{
		const FNumberCardRow& R = NumberCardRowByIndex(i);
		const FCard Cd = MakeCard(TEXT("t"), R.Rank, R.Suit);
		TestTrue(TEXT("king placeholder"), CardMoveSet(Cd) == MoveSets::King);
		TestEqual(TEXT("level = rank"), MonsterLevel(Cd), R.Rank);
		TestEqual(TEXT("atk"), MonsterAtk(Cd), R.Rank); // Phase F1 100 x rank (V1 150 x); chips (Oct 31): the rank
		TestEqual(TEXT("def"), MonsterDef(Cd), 8 * R.Rank / 10); // Phase F1 80 x rank (V1 100 x); chips: 0.8 x rank, rounded down
	}
	const FMoveSet V1[] = { MoveSets::King, MoveSets::Knight, MoveSets::Bishop, MoveSets::Rook, MoveSets::Rook, MoveSets::Bishop, MoveSets::Queen, MoveSets::Queen, MoveSets::Queen, MoveSets::Queen };
	for (int32 H = static_cast<int32>(EHand::Pair); H <= static_cast<int32>(EHand::RoyalFlush); ++H)
	{
		TestTrue(TEXT("fusion set"), FusionMoveSet(static_cast<EHand>(H)) == V1[H]);
	}
	TestTrue(TEXT("royals/aces fall back to king"), CardMoveSet(MakeCard(TEXT("a"), 14, ESuit::S)) == MoveSets::King);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveApplied, "Warlok.Core.Move.Table.SummonFuseApplySetAndRulesEnforceIt", WC_TEST_FLAGS)
bool FWCMoveApplied::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	// Summon a number card: the piece carries the table's set for that card.
	FState S = WithHand(NewGame(5, TEXT("crossroads")), 0, { Card(TEXT("s"), 3, ESuit::C), Card(TEXT("a"), 9, ESuit::H), Card(TEXT("b"), 9, ESuit::S), Card(TEXT("c"), 9, ESuit::D) });
	FState T = Act(*this, S, FAction::Summon(TEXT("s"), 3, 1));
	const FPiece* M = T.Pieces.FindByPredicate([](const FPiece& P) { return P.bHasCard; });
	if (TestNotNull(TEXT("summoned"), M)) { TestTrue(TEXT("summon set"), M->Moves == CardMoveSet(Card(TEXT("s"), 3, ESuit::C))); }
	// Fuse three of a kind: the output carries the fusion row's set (placeholder Rook).
	FState F = Act(*this, S, FAction::Fuse({ TEXT("a"), TEXT("b"), TEXT("c") }, 3, 1));
	FPiece* Fu = F.Pieces.FindByPredicate([](const FPiece& P) { return P.bFusion; });
	if (!TestNotNull(TEXT("fused"), Fu)) { return false; }
	TestTrue(TEXT("three -> rook set"), Fu->Moves == FusionMoveSet(EHand::Three) && Fu->Moves == MoveSets::Rook);
	// The rules accept only the piece's own pattern: rook straight yes, diagonal/knight no.
	Fu->bSick = false;
	TestFalse(TEXT("rook diagonal illegal"), ApplyAction(F, FAction::MoveTo(Fu->Id, 4, 2)).Ok());
	TestFalse(TEXT("rook knight-jump illegal"), ApplyAction(F, FAction::MoveTo(Fu->Id, 4, 3)).Ok());
	TestTrue(TEXT("rook slide 2 legal"), ApplyAction(F, FAction::MoveTo(Fu->Id, 3, 2)).Ok());
	// Leaders keep King movement.
	const FPiece* L = F.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Leader; });
	TestTrue(TEXT("leader king"), L && L->Moves == MoveSets::King);
	return true;
}

// ===================== A1 follow-ups (DECIDED Oct 18 4:19 PM CT) =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveSliderCap, "Warlok.Core.Move.Sets.SliderCapDefault2", WC_TEST_FLAGS)
bool FWCMoveSliderCap::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	const int32 Was = GSliderMaxSquares;
	TestEqual(TEXT("default cap is 2 (Phase F2; was 3)"), GSliderMaxSquares, 2);
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece Rook = Monster(TEXT("R"), 0, 0, 1, 1000, 800, MoveSets::Rook);      // open file x=0 up to y=6
	const FPiece Bishop = Monster(TEXT("B"), 0, 0, 1, 1000, 800, MoveSets::Bishop);  // open diagonal 1,2 2,3 3,4 4,5 5,6
	const FPiece Queen = Monster(TEXT("Q"), 0, 0, 1, 1000, 800, MoveSets::Queen);
	TestEqual(TEXT("rook capped"), SquaresKey(LegalMoves(S, Rook)), FString(TEXT("0,0 0,2 0,3 1,1 2,1")));
	TestEqual(TEXT("bishop capped"), SquaresKey(LegalMoves(S, Bishop)), FString(TEXT("1,0 1,2 2,3")));
	for (const FSquare& Q : LegalMoves(S, Queen)) { TestTrue(TEXT("queen within 2"), FMath::Max(FMath::Abs(Q.X - 0), FMath::Abs(Q.Y - 1)) <= 2); }
	GSliderMaxSquares = 0; // unlimited (legacy)
	TestTrue(TEXT("unlimited reaches 0,6"), HasSquare(LegalMoves(S, Rook), 0, 6));
	TestTrue(TEXT("unlimited reaches 5,6"), HasSquare(LegalMoves(S, Bishop), 5, 6));
	GSliderMaxSquares = 1;
	TestEqual(TEXT("cap 1 = one step"), SquaresKey(LegalMoves(S, Rook)), FString(TEXT("0,0 0,2 1,1")));
	GSliderMaxSquares = Was;
	// Through the reducer: a 3-square rook slide is illegal, 2 is legal.
	FState T = S;
	FPiece R2 = Rook; T.Pieces.Add(R2);
	TestFalse(TEXT("3 squares illegal"), ApplyAction(T, FAction::MoveTo(TEXT("R"), 0, 4)).Ok());
	TestTrue(TEXT("2 squares legal"), ApplyAction(T, FAction::MoveTo(TEXT("R"), 0, 3)).Ok());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMovePawnChess, "Warlok.Core.Move.Sets.PawnChessDefaultNoDoubleNoPromotion", WC_TEST_FLAGS)
bool FWCMovePawnChess::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	TestTrue(TEXT("chess pawn is the default (DECIDED)"), GPawnProvisionalChessRules);
	FState S = NewGame(1, TEXT("crossroads"));
	const FPiece P = Monster(TEXT("P"), 0, 1, 1, 1000, 800, MoveSets::Pawn);
	S.Pieces.Add(P);
	TestEqual(TEXT("single step only (no double step)"), SquaresKey(LegalMoves(S, P)), FString(TEXT("1,2")));
	// March to the far rank: stays a pawn (no promotion) and has nowhere to go.
	S.Pieces.Add(Monster(TEXT("P2"), 0, 0, 5, 1000, 800, MoveSets::Pawn));
	FState T = Act(*this, S, FAction::MoveTo(TEXT("P2"), 0, 6));
	const FPiece* P2 = Find(T, TEXT("P2"));
	if (TestNotNull(TEXT("p2"), P2))
	{
		TestTrue(TEXT("at far rank"), P2->X == 0 && P2->Y == 6);
		TestTrue(TEXT("no promotion"), P2->Moves == MoveSets::Pawn);
		TestEqual(TEXT("no moves off the board"), LegalMoves(T, *P2).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCMoveLabel, "Warlok.Core.Move.Sets.PlateLabelShowsFullSet", WC_TEST_FLAGS)
bool FWCMoveLabel::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: the chess sets, as data (off in play)
	TestEqual(TEXT("mixed"), PlateMoveLabel(MoveSets::Rook | MoveSets::Knight), FString(TEXT("Rook+Knight")));
	TestEqual(TEXT("mixed 3"), PlateMoveLabel(MoveSets::Bishop | MoveSets::Knight | MoveSets::King), FString(TEXT("Bishop+Knight+King")));
	TestEqual(TEXT("all"), PlateMoveLabel(MoveSets::All), FString(TEXT("Queen+Rook+Bishop+Knight+Pawn+King")));
	TestEqual(TEXT("single"), PlateMoveLabel(MoveSets::Queen), FString(TEXT("Queen")));
	TestEqual(TEXT("plain king default hidden"), PlateMoveLabel(MoveSets::King), FString());
	// Every fusion output gets a label from its table set.
	for (int32 H = static_cast<int32>(EHand::Pair); H <= static_cast<int32>(EHand::RoyalFlush); ++H)
	{
		TestEqual(TEXT("fusion label"), PlateMoveLabel(FusionMoveSet(static_cast<EHand>(H))), MoveSetLabel(FusionMoveSet(static_cast<EHand>(H))));
	}
	return true;
}

// ===================== Backlog A2: poker-rank fusion ladder (Warlok.Core.Fusion.Ladder.*) =====================
namespace WarlokCoreTestUtil
{
	struct FLadderBand { int32 Count = 0; int32 MinAtk = INT32_MAX; int32 MaxAtk = INT32_MIN; int32 MinDef = INT32_MAX; int32 MaxDef = INT32_MIN; };

	/** Every distinct 2..5-card fusion candidate up to suit symmetry: each rank multiset (<= 4 of a rank, suits by
	 *  occurrence), and for all-distinct ranks both a one-suit (flush) and a mixed-suit version. */
	void ForEachCandidate(const TFunction<void(const TArray<FCard>&)>& Fn)
	{
		TArray<int32> Ranks;
		TFunction<void(int32, int32)> Rec = [&](int32 MinRank, int32 Left)
		{
			if (Ranks.Num() >= 2)
			{
				TArray<FCard> Cards;
				int32 Seen[15] = { 0 };
				bool bDistinct = true;
				for (int32 i = 0; i < Ranks.Num(); ++i)
				{
					const int32 Occ = Seen[Ranks[i]]++;
					if (Occ > 0) { bDistinct = false; }
					Cards.Add(MakeCard(FString::Printf(TEXT("c%d"), i), Ranks[i], static_cast<ESuit>(Occ)));
				}
				Fn(Cards);
				if (bDistinct) { Cards[0].Suit = ESuit::H; Fn(Cards); }
			}
			if (Left == 0) { return; }
			for (int32 R = MinRank; R <= 14; ++R)
			{
				int32 Have = 0;
				for (int32 X : Ranks) { if (X == R) { ++Have; } }
				if (Have >= 4) { continue; }
				Ranks.Add(R);
				Rec(R, Left - 1);
				Ranks.RemoveAt(Ranks.Num() - 1);
			}
		};
		Rec(2, 5);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCLadderMonotonic, "Warlok.Core.Fusion.Ladder.EachRankStrictlyBeatsTheRankBelow", WC_TEST_FLAGS)
bool FWCLadderMonotonic::RunTest(const FString&)
{
	// Nov 1 2026 (Justin): "an Ace would lose to a 2 pair of 2s just like in poker": with the hands' floors, every hand strictly
	// beats all of the hand below it, the weakest pair a lone Ace, and the rules page's ranges are the real ones.
	FFusionResult P8, T8, F8;
	TestTrue(TEXT("pair of 8s"), FusionResult(H({ TEXT("8S"), TEXT("8H") }), P8));
	TestTrue(TEXT("three 8s"), FusionResult(H({ TEXT("8S"), TEXT("8H"), TEXT("8D") }), T8));
	TestTrue(TEXT("four 8s"), FusionResult(H({ TEXT("8S"), TEXT("8H"), TEXT("8D"), TEXT("8C") }), F8));
	TestTrue(TEXT("the same cards climb the ladder"), P8.Atk < T8.Atk && T8.Atk < F8.Atk && P8.Def < T8.Def && T8.Def < F8.Def);
	// Both ladders: the cards' (the default) and the fixed table's (warlok.Balance.FusionStats 0).
	const int32 WasStats = GFusionStats;
	ON_SCOPE_EXIT { GFusionStats = WasStats; };
	FLadderBand Bands[10];
	for (const int32 Stats : { 1, 0 }) // the fixed table last: the shape checks below read its Bands
	{
		GFusionStats = Stats;
		for (FLadderBand& B : Bands) { B = FLadderBand(); }
		int32 Candidates = 0, HighRejected = 0, HighFused = 0;
		ForEachCandidate([&](const TArray<FCard>& Cards)
		{
			++Candidates;
			FFusionResult R;
			const bool bFuses = FusionResult(Cards, R);
			if (EvaluateHand(Cards) == EHand::High) { bFuses ? ++HighFused : ++HighRejected; }
			if (!bFuses) { return; }
			FLadderBand& B = Bands[static_cast<int32>(R.Hand)];
			++B.Count;
			B.MinAtk = FMath::Min(B.MinAtk, R.Atk); B.MaxAtk = FMath::Max(B.MaxAtk, R.Atk);
			B.MinDef = FMath::Min(B.MinDef, R.Def); B.MaxDef = FMath::Max(B.MaxDef, R.Def);
		});
		TestEqual(TEXT("High Card never fuses"), HighFused, 0);
		TestTrue(TEXT("High Card candidates were tried"), HighRejected > 1000);
		TestEqual(TEXT("no High Card output"), Bands[0].Count, 0);
		for (int32 Hd = static_cast<int32>(EHand::Pair); Hd <= static_cast<int32>(EHand::RoyalFlush); ++Hd)
		{
			const FLadderBand& B = Bands[Hd];
			const FString Name = HandName(static_cast<EHand>(Hd));
			AddInfo(FString::Printf(TEXT("WARLOK_LADDER stats=%d %-15s n=%5d ATK %4d..%4d DEF %4d..%4d"), Stats, *Name, B.Count, B.MinAtk, B.MaxAtk, B.MinDef, B.MaxDef));
			if (B.Count == 0) { AddError(FString::Printf(TEXT("%s is unreachable"), *Name)); continue; }
			int32 Lo = 0, Hi = 0;
			FusionAtkRange(static_cast<EHand>(Hd), Lo, Hi);
			if (Lo != B.MinAtk || Hi != B.MaxAtk) { AddError(FString::Printf(TEXT("%s: FusionAtkRange says %d..%d, the hands make %d..%d"), *Name, Lo, Hi, B.MinAtk, B.MaxAtk)); }
			if (Hd == static_cast<int32>(EHand::Pair)) { continue; }
			const FLadderBand& L = Bands[Hd - 1];
			const FString Below = HandName(static_cast<EHand>(Hd - 1));
			if (B.MinAtk <= L.MaxAtk) { AddError(FString::Printf(TEXT("%s weakest ATK %d does not beat %s strongest %d"), *Name, B.MinAtk, *Below, L.MaxAtk)); }
			if (B.MinDef <= L.MaxDef) { AddError(FString::Printf(TEXT("%s DEF %d does not beat %s DEF %d"), *Name, B.MinDef, *Below, L.MaxDef)); }
		}
		AddInfo(FString::Printf(TEXT("WARLOK_LADDER stats=%d candidates=%d highRejected=%d"), Stats, Candidates, HighRejected));
		if (Stats == 1)
		{
			const FCard Ace = MakeCard(TEXT("a"), 14, ESuit::S);
			TestTrue(TEXT("the weakest pair beats a lone Ace"), Bands[static_cast<int32>(EHand::Pair)].MinAtk > FusionCardPower(Ace, false));
			TestTrue(TEXT("and has more DEF than a lone Ace"), Bands[static_cast<int32>(EHand::Pair)].MinDef > FusionCardPower(Ace, true));
		}
	}
	// Shape (DECIDED): Two Pair is moderate-to-weak, Royal Flush very strong.
	TestTrue(TEXT("two pair below the ladder midpoint"), Bands[static_cast<int32>(EHand::TwoPair)].MaxAtk < (Bands[1].MinAtk + Bands[9].MinAtk) / 2);
	TestTrue(TEXT("royal flush >= 2x the strongest pair"), Bands[9].MinAtk >= 2 * Bands[1].MaxAtk);
	for (int32 H = static_cast<int32>(EHand::TwoPair); H < static_cast<int32>(EHand::RoyalFlush); ++H)
	{
		// Oct 29: without the rank bonus the Royal Flush step (250) ties the Straight Flush step.
		TestTrue(TEXT("royal flush is the biggest step up"), Bands[9].MinAtk - Bands[8].MaxAtk >= Bands[H].MinAtk - Bands[H - 1].MaxAtk);
	}
	FString Err;
	const bool bValid = ValidateCardTable(Err);
	if (!bValid) { AddError(Err); }
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCLadderDuel, "Warlok.Core.Fusion.Ladder.DuelPairThenFlushIsStronger", WC_TEST_FLAGS)
bool FWCLadderDuel::RunTest(const FString&)
{
	// Oct 30 2026: cards of the same average power make a much stronger flush than pair (7 and 7 vs 3-5-7-9-J of diamonds).
	{
		FState E = WithHand(NewGame(5, TEXT("crossroads")), 0, { Card(TEXT("p1"), 7, ESuit::S), Card(TEXT("p2"), 7, ESuit::H) });
		FState Ep = Act(*this, E, FAction::Fuse({ TEXT("p1"), TEXT("p2") }, 3, 1));
		FState Ef = WithHand(E, 0, { Card(TEXT("q1"), 3, ESuit::D), Card(TEXT("q2"), 5, ESuit::D), Card(TEXT("q3"), 7, ESuit::D), Card(TEXT("q4"), 9, ESuit::D), Card(TEXT("q5"), 11, ESuit::D) });
		Ef = Act(*this, Ef, FAction::Fuse({ TEXT("q1"), TEXT("q2"), TEXT("q3"), TEXT("q4"), TEXT("q5") }, 3, 1));
		const FPiece* Pa = Ep.Pieces.FindByPredicate([](const FPiece& X) { return X.bFusion; });
		const FPiece* Fa = Ef.Pieces.FindByPredicate([](const FPiece& X) { return X.bFusion; });
		if (TestNotNull(TEXT("pair 77"), Pa) && TestNotNull(TEXT("flush averaging 7"), Fa))
		{
			AddInfo(FString::Printf(TEXT("WARLOK_LADDER duel (cards): %s %d/%d (pair 77) vs %s %d/%d (flush 3579J)"), *Pa->Name, Pa->BaseAtk, Pa->BaseDef, *Fa->Name, Fa->BaseAtk, Fa->BaseDef));
			TestTrue(TEXT("same average: the flush clearly stronger"), Fa->BaseAtk >= Pa->BaseAtk + 3 && Fa->BaseDef > Pa->BaseDef);
		}
	}
	// The fixed table (warlok.Balance.FusionStats 0): the strongest possible pair (aces) vs the weakest possible flush
	// (2-3-4-5-7), fused in the duel reducer.
	const int32 WasStats = GFusionStats;
	GFusionStats = 0;
	ON_SCOPE_EXIT { GFusionStats = WasStats; };
	FState S = WithHand(NewGame(5, TEXT("crossroads")), 0, { Card(TEXT("a1"), 14, ESuit::S), Card(TEXT("a2"), 14, ESuit::H) });
	FState P = Act(*this, S, FAction::Fuse({ TEXT("a1"), TEXT("a2") }, 3, 1));
	FState F = WithHand(S, 0, { Card(TEXT("f1"), 2, ESuit::D), Card(TEXT("f2"), 3, ESuit::D), Card(TEXT("f3"), 4, ESuit::D), Card(TEXT("f4"), 5, ESuit::D), Card(TEXT("f5"), 7, ESuit::D) });
	F = Act(*this, F, FAction::Fuse({ TEXT("f1"), TEXT("f2"), TEXT("f3"), TEXT("f4"), TEXT("f5") }, 3, 1));
	const FPiece* Pp = P.Pieces.FindByPredicate([](const FPiece& X) { return X.bFusion; });
	const FPiece* Fp = F.Pieces.FindByPredicate([](const FPiece& X) { return X.bFusion; });
	if (!TestNotNull(TEXT("pair"), Pp) || !TestNotNull(TEXT("flush"), Fp)) { return false; }
	TestTrue(TEXT("hands"), Pp->FusionHand == EHand::Pair && Fp->FusionHand == EHand::Flush);
	AddInfo(FString::Printf(TEXT("WARLOK_LADDER duel: %s %d/%d (pair AA) vs %s %d/%d (flush 23457)"), *Pp->Name, Pp->BaseAtk, Pp->BaseDef, *Fp->Name, Fp->BaseAtk, Fp->BaseDef));
	TestTrue(TEXT("flush ATK clearly stronger"), Fp->BaseAtk >= Pp->BaseAtk + 5);
	TestTrue(TEXT("flush DEF stronger"), Fp->BaseDef > Pp->BaseDef);
	// High Card fails: the first card plays alone (playtest 26; the last before) -- here the K sets as a trap.
	FState Hc = WithHand(S, 0, { Card(TEXT("h1"), 14, ESuit::S), Card(TEXT("h2"), 13, ESuit::H) });
	const FResult Hr = ApplyAction(Hc, FAction::Fuse({ TEXT("h2"), TEXT("h1") }, 3, 1));
	TestTrue(TEXT("high card fails: the K sets as a trap"), Hr.Ok() && PieceAt(Hr.State, 3, 1) && PieceAt(Hr.State, 3, 1)->Kind == EPieceKind::Trap);
	return true;
}

// ===================== Backlog A3: golden AI-vs-AI test for the CURRENT (Unreal-led) rules =====================
// 30 deterministic AI-vs-AI games (3 maps x seeds 1..10). Each game's summary folds into one FNV-1a hash.
// If a rules change is INTENDED, re-record: run the test, copy the printed WARLOK_GOLDEN hash into GGoldenHash,
// and note the change in PROGRESS.md / the Backlog. An unintended change fails here.
namespace WarlokCoreTestUtil
{
	// Re-recorded Oct 23 2026 for playtest 5 (face-down monsters move like a king and stay hidden; free flips and DEF -> ATK;
	// DEF only before moving).
	// History: 0x06f3481e (A3, after A1 follow-ups + A2); 0xfafb3b59 (Oct 18, Phase F: F1 ATK rescale, F2 slider cap 2,
	// F4 face-down + AI bluff, F5 royals/traps); 0xb602d7f9 (Oct 23, playtest 4: no summoning wait, set/flip spells,
	// unmet spells fizzle, stepping on a set spell).
	// Oct 27 2026, UX item 4: a monster in DEF holds its square, DEF -> ATK uses the move, no face-up DEF play; the AI switches a
	// safe face-up defender back (30 games: p0 19, p1 10, 1 draw, 25.2 turns on average).
	// Playtest 11 (2026-10-28): strict DotR movement (no chess sets: one orthogonal step, two on favourable terrain) and a
	// leader hit from a square beside it (30 games: p0 21, p1 9, no draws, average turn 26.3).
	// 2026-10-29 (Justin): one table of standard fusion cards, each with its own element, and no rank bonus (30 games: p0 19,
	// p1 11, no draws, average turn 28.4).
	// 2026-10-30 (Justin): one card drawn a turn (not back up to 5), a fusion's ATK/DEF its hand's multiplier on the average
	// power of the cards fused, and the AI fusing only what beats its best summon (30 games: p0 15, p1 15, no draws,
	// average turn 27.4).
	// 2026-10-30 (Justin, "Teach the AI instead"): the AI keeps room round its leader (GAIKeepFree 1): it sets no wall that
	// leaves it short, walks its units off the ring and steps its leader to room, never into a dead end or a corner (30 games:
	// p0 14, p1 15, 1 draw, average turn 38.2; 27 end on LP, 3 at the turn limit, none in checkmate, where 16 did).
	static const uint32 GGoldenHash = 0xb37ea882u; // Nov 22 (overnight DotR x Balatro overhaul: 7-card hand + synergy draw, tighter fusion ladder + Fusion Bursts, +-5 terrain + Battle Conquest + Crush, overhauled terrain-shifting spells, aggressive AI): 30 AI games, p0 23, p1 7, 0 draws, avgTurn 11.7, 30/30 end on chips. Was 0x5a775f62u (Nov 20, playtest 26: avgTurn 41.0). Was 0x8723aab1u (Nov 11, playtest 18). Was 0xcd497c5bu (Nov 1, playtest 15). Was 0xbd1d01db (Oct 31, chips).
	uint32 Fnv(uint32 H, uint32 V) { for (int32 i = 0; i < 4; ++i) { H ^= (V >> (8 * i)) & 0xffu; H *= 16777619u; } return H; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCGolden, "Warlok.Core.Golden.AIvsAI_CurrentRules", WC_TEST_FLAGS)
bool FWCGolden::RunTest(const FString&)
{
	uint32 H = 2166136261u;
	int32 Wins0 = 0, Wins1 = 0, Draws = 0, TotalTurns = 0;
	int32 ByLp = 0, ByCheckmate = 0, ByOther = 0; // Oct 30: how the games end (the info line only)
	for (int32 m = 0; m < 3; ++m)
	{
		for (uint32 Seed = 1; Seed <= 10; ++Seed)
		{
			const FSimSummary Sum = SimulateAIGame(Seed, GetMapByIndex(m).Id);
			H = Fnv(H, static_cast<uint32>(Sum.Winner + 1));
			H = Fnv(H, static_cast<uint32>(Sum.Reason));
			H = Fnv(H, static_cast<uint32>(Sum.Turn));
			H = Fnv(H, static_cast<uint32>(Sum.LP0));
			H = Fnv(H, static_cast<uint32>(Sum.LP1));
			H = Fnv(H, static_cast<uint32>(Sum.Steps));
			H = Fnv(H, Sum.TraceHash);
			Sum.Winner == 0 ? ++Wins0 : Sum.Winner == 1 ? ++Wins1 : ++Draws;
			TotalTurns += Sum.Turn;
			Sum.Reason == EWinReason::LP ? ++ByLp : Sum.Reason == EWinReason::Checkmate ? ++ByCheckmate : ++ByOther;
		}
	}
	AddInfo(FString::Printf(TEXT("WARLOK_GOLDEN hash=0x%08x games=30 p0=%d p1=%d draw=%d avgTurn=%.1f"), H, Wins0, Wins1, Draws, TotalTurns / 30.0));
	AddInfo(FString::Printf(TEXT("WARLOK_GOLDEN_ENDS lp=%d checkmate=%d other=%d"), ByLp, ByCheckmate, ByOther));
	TestEqual(TEXT("golden hash (re-record only for an intended rules change)"), static_cast<int64>(H), static_cast<int64>(GGoldenHash));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCTerrainTrial, "Warlok.Core.Map.TerrainTrialHasAllTen", WC_TEST_FLAGS)
bool FWCTerrainTrial::RunTest(const FString&)
{
	// Backlog B6: the ten DotR terrain kinds (Normal, Forest, Wasteland, Mountain, Sea, Meadow, Dark, Toon,
	// Labyrinth, Crush) plus Volcano all appear on the terrain-trial map, each with its own display name.
	const FMapDef* Map = FindMap(TEXT("terrain-trial"));
	if (!Map) { AddError(TEXT("terrain-trial map missing")); return false; }
	ETerrainKind T[Board][Board];
	if (!ParseMap(*Map, T)) { AddError(TEXT("terrain-trial does not parse")); return false; }
	bool Seen[NumTerrainKinds] = {};
	for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { Seen[static_cast<int32>(T[Y][X])] = true; } }
	TSet<FString> Names;
	for (int32 K = 0; K < NumTerrainKinds; ++K)
	{
		const FString Name = TerrainName(static_cast<ETerrainKind>(K));
		if (!Seen[K]) { AddError(FString::Printf(TEXT("terrain-trial lacks %s"), *Name)); }
		if (Name == TEXT("?") || Names.Contains(Name)) { AddError(FString::Printf(TEXT("bad or duplicate terrain name %s"), *Name)); }
		Names.Add(Name);
	}
	if (FString(TerrainName(Labyrinth)) != TEXT("Labyrinth")) { AddError(TEXT("Wall should display as Labyrinth")); }
	// PLACEHOLDER (B6): the five new kinds are neutral for every element until their rules are designed.
	const ETerrainKind NewKinds[] = { ETerrainKind::Forest, ETerrainKind::Meadow, ETerrainKind::Dark, ETerrainKind::Toon, ETerrainKind::Crush };
	const EElement Elements[] = { EElement::Wind, EElement::Water, EElement::Earth, EElement::Fire, EElement::None };
	for (ETerrainKind K : NewKinds)
	{
		for (EElement E : Elements)
		{
			FPiece P; P.Kind = EPieceKind::Monster; P.Element = E;
			if (TerrainMod(P, K) != 0) { AddError(FString::Printf(TEXT("%s should be neutral (placeholder)"), TerrainName(K))); }
		}
	}
	// A full AI game on the trial map still completes.
	const FSimSummary Sum = SimulateAIGame(1, TEXT("terrain-trial"));
	if (Sum.Winner == NoWinner) { AddError(TEXT("terrain-trial AI game did not finish")); }
	AddInfo(FString::Printf(TEXT("WARLOK_TERRAIN_TRIAL kinds=%d winner=%d turn=%d"), Names.Num(), Sum.Winner, Sum.Turn));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWCParity, "Warlok.Core.Baseline.LegacyTS_Parity", WC_TEST_FLAGS)
bool FWCParity::RunTest(const FString&)
{
	// HISTORICAL BASELINE ONLY (DECIDED Oct 18 3:19 PM CT: "web freezes, Unreal leads"). The rules have diverged on
	// purpose (A1 slider cap, A2 fusion ladder), so mismatches are reported as info and never fail the run.
	int32 Matches = 0;
	int32 Shown = 0;
	for (const FParityRow& Row : GParity)
	{
		const FSimSummary Sum = SimulateAIGame(Row.Seed, Row.Map);
		const bool bSame = Sum.Winner == Row.Winner && WinReasonName(Sum.Reason) == Row.Reason && Sum.Turn == Row.Turn
			&& Sum.LP0 == Row.LP0 && Sum.LP1 == Row.LP1 && Sum.Steps == Row.Steps && Sum.TraceHash == Row.Hash;
		if (bSame) { ++Matches; }
		else if (Shown++ < 3)
		{
			AddInfo(FString::Printf(TEXT("baseline diff %s seed %u: UE winner %d %s turn %d LP %d/%d steps %d hash %08x | TS winner %d %s turn %d LP %d/%d steps %d hash %08x"),
				Row.Map, Row.Seed, Sum.Winner, *WinReasonName(Sum.Reason), Sum.Turn, Sum.LP0, Sum.LP1, Sum.Steps, Sum.TraceHash,
				Row.Winner, Row.Reason, Row.Turn, Row.LP0, Row.LP1, Row.Steps, Row.Hash));
		}
	}
	AddInfo(FString::Printf(TEXT("WARLOK_PARITY_BASELINE %d/%d games identical to the frozen TS engine (historical baseline, not a gate)"), Matches, static_cast<int32>(UE_ARRAY_COUNT(GParity))));
	return true;
}

} // namespace WarlokCoreTests

#endif // WITH_DEV_AUTOMATION_TESTS
