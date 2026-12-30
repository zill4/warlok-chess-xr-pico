// Run v2's duel rules (docs/RUN_V2_PLAN.md in warlok-chess-web; Justin, 2026-11-25: "Use your picks"; 2026-11-26: play "All of
// v2" in the Mac game), under "Warlok.Core.RunV2.Duel.*". Each switch defaults to today's rules (the golden hash pins those);
// `warlok.Preset v2` turns them all on. Ported from the web duel's tests/runV2.test.ts, where v2 was tried first.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "WarlokRulesCore.h"
#include "WarlokRails.h"
#include "WarlokRun.h"

#define RV2_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRunV2CoreTests
{
using namespace WarlokCore;
using WarlokCore::ESuit;
using WarlokCore::FEvent;

namespace RV2
{
	FCard C(const FString& Code) // "7S", "10D", "KS"
	{
		const TCHAR SuitCh = Code[Code.Len() - 1];
		const FString R = Code.Left(Code.Len() - 1);
		const int32 Rank = R == TEXT("J") ? 11 : R == TEXT("Q") ? 12 : R == TEXT("K") ? 13 : R == TEXT("A") ? 14 : FCString::Atoi(*R);
		const ESuit Suit = SuitCh == TEXT('S') ? ESuit::S : SuitCh == TEXT('H') ? ESuit::H : SuitCh == TEXT('D') ? ESuit::D : ESuit::C;
		return MakeCard(Code, Rank, Suit);
	}

	/** Only the two leaders on an all-plain board, player 0 to move, holding exactly these cards. */
	FState Open(const TArray<FString>& Hand)
	{
		FState S = NewGame(9);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		S.Current = 0;
		S.Players[0].Hand.Reset();
		for (const FString& Code : Hand) { S.Players[0].Hand.Add(C(Code)); }
		return S;
	}

	/** Sets the duel's v2 switches for one test and puts today's back after it. */
	struct FDuelV2
	{
		int32 Allow = GAllowFaceDown, From = GBurstFromHand, Chips = GBurstChips, PlayDown = GPlayFaceDown;
		FDuelV2(bool bFaceUpOnly, bool bBursts) { if (bFaceUpOnly) { GAllowFaceDown = 0; GPlayFaceDown = 0; } if (bBursts) { GBurstFromHand = static_cast<int32>(EHand::Straight); GBurstChips = 0; } }
		~FDuelV2() { GAllowFaceDown = Allow; GBurstFromHand = From; GBurstChips = Chips; GPlayFaceDown = PlayDown; }
	};

	const FEvent* FusionEvent(const FResult& R) { return R.Events.FindByPredicate([](const FEvent& E) { return E.Kind == EEventKind::Fusion; }); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2FaceUpOnly, "Warlok.Core.RunV2.Duel.FaceUpOnlyButAKingStillSets", RV2_TEST_FLAGS)
bool FRV2FaceUpOnly::RunTest(const FString&)
{
	using namespace RV2;
	const FDuelV2 V2(true, false);
	const FState S = Open({ TEXT("7H"), TEXT("7S"), TEXT("KS"), TEXT("JS") });
	TestFalse(TEXT("a monster face-down is refused"), ApplyAction(S, FAction::Summon(TEXT("7H"), 3, 1, true)).Ok());
	TestFalse(TEXT("a fusion face-down is refused"), ApplyAction(S, FAction::Fuse({ TEXT("7H"), TEXT("7S") }, 3, 1, true)).Ok());
	TestFalse(TEXT("a J set face-down is refused"), ApplyAction(S, FAction::SetSpell(TEXT("JS"), 3, 1)).Ok());
	TestTrue(TEXT("a monster face-up lands"), ApplyAction(S, FAction::Summon(TEXT("7H"), 3, 1)).Ok());
	const FResult Trap = ApplyAction(S, FAction::SetTrap(TEXT("KS"), 3, 1));
	TestTrue(TEXT("a K still sets"), Trap.Ok());
	const FPiece* K = Trap.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Trap; });
	TestTrue(TEXT("the K is face-down"), K && K->bFaceDown);
	TestFalse(TEXT("a monster starts face-up while placed"), PlayStartsFaceDown(S, false, false, false, false));
	TestFalse(TEXT("a fusion starts face-up while placed"), PlayStartsFaceDown(S, false, false, false, true));
	TestTrue(TEXT("a K starts face-down while placed"), PlayStartsFaceDown(S, false, true, false, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2KingSteps, "Warlok.Core.RunV2.Duel.TheSetKingStepsOneSquare", RV2_TEST_FLAGS)
bool FRV2KingSteps::RunTest(const FString&)
{
	using namespace RV2;
	const FDuelV2 V2(true, false);
	const FResult Set = ApplyAction(Open({ TEXT("KS") }), FAction::SetTrap(TEXT("KS"), 3, 1));
	const FPiece* K = Set.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Trap; });
	if (!TestTrue(TEXT("set"), Set.Ok() && K != nullptr)) { return false; }
	TArray<FString> Squares;
	for (const FSquare& Q : LegalMoves(Set.State, *K)) { Squares.Add(FString::Printf(TEXT("%d,%d"), Q.X, Q.Y)); }
	Squares.Sort();
	TestEqual(TEXT("up, down, left or right onto an empty square (3,0 is the leader)"), FString::Join(Squares, TEXT(" ")), FString(TEXT("2,1 3,2 4,1")));
	const FResult Moved = ApplyAction(Set.State, FAction::MoveTo(K->Id, 3, 2));
	TestTrue(TEXT("it steps"), Moved.Ok());
	const FPiece* After = FindPiece(Moved.State, K->Id);
	TestTrue(TEXT("and stays face-down"), After && After->X == 3 && After->Y == 2 && After->bFaceDown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2PairNoBurst, "Warlok.Core.RunV2.Duel.APairFiresNoBurst", RV2_TEST_FLAGS)
bool FRV2PairNoBurst::RunTest(const FString&)
{
	using namespace RV2;
	const FState S = Open({ TEXT("7S"), TEXT("7H") });
	const FAction Fuse = FAction::Fuse({ TEXT("7S"), TEXT("7H") }, 3, 1);
	const FResult Today = ApplyAction(S, Fuse);
	TestTrue(TEXT("today a face-up Pair awakens its plain tile to Mountain"), Today.Ok() && TerrainAt(Today.State, 3, 1) == ETerrainKind::Mountain);
	const FDuelV2 V2(true, true);
	const FResult R = ApplyAction(S, Fuse);
	TestTrue(TEXT("the Pair still fuses"), R.Ok() && FusionEvent(R) != nullptr);
	TestTrue(TEXT("its tile stays plain"), TerrainAt(R.State, 3, 1) == ETerrainKind::Normal);
	TestTrue(TEXT("and it shows no burst"), FusionEvent(R) && FusionEvent(R)->Text.IsEmpty());
	TestTrue(TEXT("no burst text for a Pair"), FusionBurstText(EHand::Pair).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2StraightNoChips, "Warlok.Core.RunV2.Duel.AStraightBurstsWithoutChips", RV2_TEST_FLAGS)
bool FRV2StraightNoChips::RunTest(const FString&)
{
	using namespace RV2;
	const FState S = Open({ TEXT("3S"), TEXT("4H"), TEXT("5D"), TEXT("6C"), TEXT("7S") });
	const FAction Fuse = FAction::Fuse({ TEXT("3S"), TEXT("4H"), TEXT("5D"), TEXT("6C"), TEXT("7S") }, 3, 1);
	const FResult Today = ApplyAction(S, Fuse);
	TestEqual(TEXT("today a Straight takes 8 of the rival's chips"), Today.State.Players[1].LP, GStartLP - 8);
	const FDuelV2 V2(true, true);
	const FResult R = ApplyAction(S, Fuse);
	TestTrue(TEXT("fused"), R.Ok());
	TestEqual(TEXT("the rival keeps its chips"), R.State.Players[1].LP, GStartLP);
	TestTrue(TEXT("its Mountain cross still lands"), TerrainAt(R.State, 3, 1) == ETerrainKind::Mountain && TerrainAt(R.State, 3, 2) == ETerrainKind::Mountain
		&& TerrainAt(R.State, 2, 1) == ETerrainKind::Mountain && TerrainAt(R.State, 4, 1) == ETerrainKind::Mountain);
	TestEqual(TEXT("the burst's words leave out the chips"), FusionEvent(R) ? FusionEvent(R)->Text : FString(), FString(TEXT("Mountain cross")));
	TestEqual(TEXT("a Four of a Kind's too"), FusionBurstText(EHand::Four), FString(TEXT("3x3 Volcano surge")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2Preset, "Warlok.Core.RunV2.Duel.ThePresetSetsEveryKnobAndPutsThemBack", RV2_TEST_FLAGS)
bool FRV2Preset::RunTest(const FString&)
{
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr;
	if (!TestNotNull(TEXT("warlok.Preset"), Cmd)) { return false; }
	ON_SCOPE_EXIT { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); };
	const auto Int = [](const TCHAR* Name) { IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetInt() : -12345; };
	Cmd->Execute({ TEXT("v2") }, nullptr, *GLog);
	TestEqual(TEXT("hand"), GHandSize, 5);
	TestEqual(TEXT("draw"), GDrawPerTurn, 2);
	TestEqual(TEXT("hold"), GHandMax, 7);
	TestEqual(TEXT("synergy draw"), GPlayerDrawAssist, 0);
	TestEqual(TEXT("face-down"), GAllowFaceDown, 0);
	TestEqual(TEXT("placing"), GPlayFaceDown, 0);
	TestEqual(TEXT("burst from"), GBurstFromHand, 4);
	TestEqual(TEXT("burst chips"), GBurstChips, 0);
	TestEqual(TEXT("bluff"), GAIBluffPercent, 0);
	TestEqual(TEXT("trap when threatened"), GAITrapOnlyThreatened, 1);
	TestEqual(TEXT("summon first"), GAISummonFirst, 1);
	TestEqual(TEXT("walking distance"), GAIWalkDistance, 1);
	TestEqual(TEXT("step"), GAIStepWeight, 100);
	TestEqual(TEXT("danger"), GAIDanger, 30);
	TestEqual(TEXT("captain reach"), GAICaptainReach, 150);
	TestEqual(TEXT("misjudged moves go forward"), GAIMisjudgeForward, 1);
	TestEqual(TEXT("start deck"), WarlokRun::GStartDeck, 13);
	TestEqual(TEXT("draft by rank"), WarlokRun::GDraftByRank, 1);  // Playtest 4: one of each A-K
	TestEqual(TEXT("suit cap"), WarlokRun::GDraftSuitCap, 4);
	TestEqual(TEXT("offer"), WarlokRun::GDraftOffer, 4);
	TestEqual(TEXT("win pick"), WarlokRun::GWinPick, 1);
	TestEqual(TEXT("burn above"), WarlokRun::GBurnAbove, 12);
	TestEqual(TEXT("rival decks"), WarlokRun::GRivalDeckSizes, FString(TEXT("20 24 28 32 36 52")));
	TestEqual(TEXT("rival skill"), WarlokRun::GRivalSkills, FString(TEXT("60 70 80 88 95 100")));
	TestEqual(TEXT("battle blows"), Int(TEXT("warlok.BattleBlows")), 1);
	TestEqual(TEXT("lean HUD"), Int(TEXT("warlok.HUD.Lean")), 1);
	TestEqual(TEXT("element from the monster"), GElementFromMonster, 1);  // Playtest 4
	TestEqual(TEXT("the new card face"), Int(TEXT("warlok.UI.CardFace")), 1);
	TestEqual(TEXT("mixed decks"), WarlokRun::GMixedDecks, 1);  // Playtest 5
	TestEqual(TEXT("random suits in the draft"), WarlokRun::GDraftRandomSuits, 1);  // Playtest 7
	TestEqual(TEXT("the rivals' decks by your rules"), WarlokRun::GRivalDraft, 1);  // Playtest 8
	TestEqual(TEXT("diagonal steps"), WarlokCore::GDiagonalSteps, 1);  // Playtest 8
	TestEqual(TEXT("spells free, one monster a turn"), WarlokCore::GSpellsFree, 1);  // Playtest 8
	TestEqual(TEXT("royals halved for lone monsters"), WarlokCore::GRoyalScale, 50);  // Playtest 10
	TestEqual(TEXT("the first table on rails, by run v2's rules"), WarlokCore::GRailsV2, 1); // Playtest 12
	TestTrue(TEXT("and they run: the duel is face-up only"), WarlokCore::RailsV2());
	// Playtest 13 (Justin, 2026-11-28): the result slip, the whole-deck page and the one match track are run v2's.
	for (const TCHAR* Knob : { TEXT("warlok.UI.ResultV2"), TEXT("warlok.UI.DeckGrid"), TEXT("warlok.Music.OneMatchTrack"), TEXT("warlok.Balance.ShopGoods"), TEXT("warlok.UI.Shop3D") })
	{
		const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Knob);
		TestTrue(FString::Printf(TEXT("%s is a switch"), Knob), V != nullptr);
		if (V) { TestEqual(FString::Printf(TEXT("run v2 turns %s on"), Knob), V->GetInt(), 1); }
	}
	{
		IConsoleVariable* Intro = IConsoleManager::Get().FindConsoleVariable(TEXT("warlok.BattleIntro"));
		TestTrue(TEXT("a shorter VS card before a fight"), Intro && FMath::IsNearlyEqual(Intro->GetFloat(), 0.9f)); // Playtest 10
	}
	Cmd->Execute({ TEXT("today") }, nullptr, *GLog);
	TestEqual(TEXT("today: hand"), GHandSize, BalanceDefaults::HandSize);
	TestEqual(TEXT("today: draw"), GDrawPerTurn, BalanceDefaults::DrawPerTurn);
	TestEqual(TEXT("today: hold"), GHandMax, BalanceDefaults::HandMax);
	TestEqual(TEXT("today: synergy draw"), GPlayerDrawAssist, BalanceDefaults::PlayerDrawAssist);
	TestEqual(TEXT("today: face-down"), GAllowFaceDown, 1);
	TestEqual(TEXT("today: placing"), GPlayFaceDown, 2);
	TestEqual(TEXT("today: burst from"), GBurstFromHand, 1);
	TestEqual(TEXT("today: burst chips"), GBurstChips, 1);
	TestEqual(TEXT("today: bluff"), GAIBluffPercent, 15);
	TestEqual(TEXT("today: step"), GAIStepWeight, 65);
	TestEqual(TEXT("today: danger"), GAIDanger, 65);
	TestEqual(TEXT("today: start deck"), WarlokRun::GStartDeck, 52);
	TestEqual(TEXT("today: draft by rank"), WarlokRun::GDraftByRank, 0);
	TestEqual(TEXT("today: rival decks"), WarlokRun::GRivalDeckSizes, FString());
	TestEqual(TEXT("today: rival skill"), WarlokRun::GRivalSkills, FString(WarlokRun::RivalDefaults::Skills));
	TestEqual(TEXT("today: battle blows"), Int(TEXT("warlok.BattleBlows")), 0);
	TestEqual(TEXT("today: element from the suit"), GElementFromMonster, 0);
	TestEqual(TEXT("today: card face"), Int(TEXT("warlok.UI.CardFace")), 0);
	TestEqual(TEXT("today: you pick a deck"), WarlokRun::GMixedDecks, 0);
	TestEqual(TEXT("today: a deck a suit in the draft"), WarlokRun::GDraftRandomSuits, 0);
	TestEqual(TEXT("today: the rivals' themed decks"), WarlokRun::GRivalDraft, 0);
	TestEqual(TEXT("today: no diagonal steps"), WarlokCore::GDiagonalSteps, 0);
	TestEqual(TEXT("today: one card a turn"), WarlokCore::GSpellsFree, 0);
	TestEqual(TEXT("today: the royals' numbers"), WarlokCore::GRoyalScale, 100);
	TestEqual(TEXT("today: no rails of run v2's"), WarlokCore::GRailsV2, 0);
	TestFalse(TEXT("today: the first rails, as they were"), WarlokCore::RailsV2());
	for (const TCHAR* Knob : { TEXT("warlok.UI.ResultV2"), TEXT("warlok.UI.DeckGrid"), TEXT("warlok.Music.OneMatchTrack"), TEXT("warlok.Balance.ShopGoods"), TEXT("warlok.UI.Shop3D") })
	{
		const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Knob);
		if (V) { TestEqual(FString::Printf(TEXT("today: %s is off"), Knob), V->GetInt(), 0); }
	}
	{
		IConsoleVariable* Intro = IConsoleManager::Get().FindConsoleVariable(TEXT("warlok.BattleIntro"));
		TestTrue(TEXT("today: the VS card's 1.5 s"), Intro && FMath::IsNearlyEqual(Intro->GetFloat(), 1.5f));
	}
	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
