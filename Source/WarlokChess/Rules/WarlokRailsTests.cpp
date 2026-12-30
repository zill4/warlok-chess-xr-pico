// The first match on rails (playtest 26, 2026-11-20; WarlokRails.h), under "Warlok.Core.Rails.*": the stacked deal gives every
// lesson its cards, each step refuses every other action, the scripted rival never attacks, and the rails end after your fourth
// turn. A full hand every turn (DrawPerTurn 0) and the first card kept by a failed fusion are what the lessons teach.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"
#include "WarlokRails.h"
#include "WarlokPlays.h"

#define RAILS_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRailsTests
{
using namespace WarlokCore;

namespace
{
	FAction ActionFor(const FState& S, const FRailStep& St)
	{
		const TArray<FCard>& Hand = S.Players[0].Hand;
		switch (St.Lesson)
		{
		case ERailLesson::Summon:         return FAction::Summon(Hand[St.Cards[0]].Id, St.To.X, St.To.Y);
		case ERailLesson::SummonFaceDown: return FAction::Summon(Hand[St.Cards[0]].Id, St.To.X, St.To.Y, true, EStance::Atk);
		case ERailLesson::Fusion:
		case ERailLesson::Burn:
		{
			TArray<FString> Ids;
			for (int32 i : St.Cards) { Ids.Add(Hand[i].Id); }
			return FAction::Fuse(Ids, St.To.X, St.To.Y);
		}
		case ERailLesson::Spell: return FAction::Spell(Hand[St.Cards[0]].Id, St.TargetId);
		case ERailLesson::MoveCaptain:
		case ERailLesson::Move:
		case ERailLesson::Battle:
		{
			const FPiece* P = PieceAt(S, St.From.X, St.From.Y);
			return FAction::MoveTo(P ? P->Id : FString(), St.To.X, St.To.Y);
		}
		default: return FAction::EndTurn();
		}
	}

	/** The rival's turn, scripted: its actions until the turn comes back. False if one fails or it runs on. */
	bool RivalTurn(FAutomationTestBase& T, FState& S, bool& bAttacked)
	{
		for (int32 Guard = 0; Guard < 12 && S.Current == 1 && !S.IsOver(); ++Guard)
		{
			FAction A;
			const bool bScripted = RailRivalAction(S, A);
			if (!bScripted) { A = AINextAction(S); }
			if (bScripted && A.Type == EActionType::Move && PieceAt(S, A.X, A.Y)) { bAttacked = true; }
			const FResult R = ApplyAction(S, A);
			if (!R.Ok()) { T.AddError(FString::Printf(TEXT("rival %s: %s"), *A.ToString(), *R.Error)); return false; }
			S = R.State;
		}
		return S.Current == 0 || S.IsOver();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailsWalk, "Warlok.Core.Rails.FiveTurnsOneLessonAtATime", RAILS_TEST_FLAGS)
bool FRailsWalk::RunTest(const FString&)
{
	const int32 WasDraw = GDrawPerTurn;
	GDrawPerTurn = 0;
	for (const FString& Map : { FString(TEXT("keep-gate")), FString(TEXT("crossroads")) })
	{
		for (uint32 Seed : { 3u, 11u, 42u })
		{
			FState S = NewGame(Seed, Map);
			RailDeal(S);
			TestEqual(TEXT("the deal: 9 of spades to play first"), S.Players[0].Hand[0].Rank, 9);
			TestEqual(TEXT("the deal: 9 is spades (Mountain +3)"), static_cast<int32>(S.Players[0].Hand[0].Suit), static_cast<int32>(WarlokCore::ESuit::S));
			TArray<ERailLesson> Seen[RailTurns];
			bool bRivalAttacked = false;
			for (int32 Step = 0; Step < 50 && !S.IsOver(); ++Step)
			{
				const FRailStep St = RailStep(S);
				if (St.Lesson == ERailLesson::Done) { break; }
				TestTrue(TEXT("a lesson on your turn"), St.IsLesson());
				if (!St.IsLesson()) { break; }
				Seen[St.Turn].Add(St.Lesson);
				if (Map == TEXT("keep-gate") && St.Turn == 0 && St.Lesson == ERailLesson::Summon)
				{
					TestEqual(TEXT("keep-gate turn 1 lands 9S on Mountain (+3 home terrain)"),
						static_cast<int32>(TerrainAt(S, St.To.X, St.To.Y)), static_cast<int32>(ETerrainKind::Mountain));
				}
				// Anything else is refused: the turn's end before its lessons, or wrong face orientation.
				FString Why;
				if (St.Lesson != ERailLesson::EndTurn) { TestFalse(TEXT("no early end"), RailAllows(S, FAction::EndTurn(), Why)); }
				if (St.Lesson == ERailLesson::SummonFaceDown)
				{
					const FCard& C = S.Players[0].Hand[St.Cards[0]];
					TestFalse(TEXT("face-down lesson refuses face-up"), RailAllows(S, FAction::Summon(C.Id, St.To.X, St.To.Y, false, EStance::Atk), Why));
					TestTrue(TEXT("face-down lesson accepts face-down DEF too"), RailAllows(S, FAction::Summon(C.Id, St.To.X, St.To.Y, true, EStance::Def), Why));
				}
				const FAction A = ActionFor(S, St);
				TestTrue(*FString::Printf(TEXT("the step's own action is allowed (%s)"), *A.ToString()), RailAllows(S, A, Why));
				const FResult R = ApplyAction(S, A);
				if (!R.Ok()) { AddError(FString::Printf(TEXT("%s seed %u: %s: %s"), *Map, Seed, *A.ToString(), *R.Error)); break; }
				S = R.State;
				if (St.Lesson == ERailLesson::Burn)
				{
					const FPiece* Landed = PieceAt(S, St.To.X, St.To.Y);
					TestTrue(TEXT("the burn: the 10 lands alone"), Landed && Landed->bHasCard && !Landed->bFusion && Landed->Card.Rank == 10);
				}
				if (St.Lesson == ERailLesson::SummonFaceDown)
				{
					const FPiece* Landed = PieceAt(S, St.To.X, St.To.Y);
					TestTrue(TEXT("face-down summon lands face-down"), Landed && Landed->bFaceDown);
				}
				if (A.Type == EActionType::End && !RivalTurn(*this, S, bRivalAttacked)) { break; }
			}
			TestTrue(TEXT("turn 1: summon face-up, move captain, end"), Seen[0] == TArray<ERailLesson>({ ERailLesson::Summon, ERailLesson::MoveCaptain, ERailLesson::EndTurn }));
			TestTrue(TEXT("turn 2: summon face-down, move, end"), Seen[1] == TArray<ERailLesson>({ ERailLesson::SummonFaceDown, ERailLesson::Move, ERailLesson::EndTurn }));
			TestTrue(TEXT("turn 3: burn weak cards, move/battle, end"), Seen[2].Num() == 3 && Seen[2][0] == ERailLesson::Burn && Seen[2][2] == ERailLesson::EndTurn);
			TestTrue(TEXT("turn 4: fuse the new pair drawn after burning, battle/move, end"), Seen[3].Num() == 3 && Seen[3][0] == ERailLesson::Fusion && Seen[3][2] == ERailLesson::EndTurn);
			TestTrue(TEXT("turn 5: jack spell, battle/move, end"), Seen[4].Num() == 3 && Seen[4][0] == ERailLesson::Spell && Seen[4][2] == ERailLesson::EndTurn);
			TestFalse(TEXT("the scripted rival never attacks"), bRivalAttacked);
			TestTrue(TEXT("a full hand each turn: 5 in hand after rails"), S.IsOver() || S.Players[0].Hand.Num() == HandSize);
			TestEqual(TEXT("then the rails are done"), static_cast<int32>(RailStep(S).Lesson), static_cast<int32>(S.IsOver() ? ERailLesson::None : ERailLesson::Done));
		}
	}
	GDrawPerTurn = WasDraw;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailsRefuse, "Warlok.Core.Rails.OtherCardsAndSquaresRefused", RAILS_TEST_FLAGS)
bool FRailsRefuse::RunTest(const FString&)
{
	FState S = NewGame(7);
	RailDeal(S);
	const FRailStep St = RailStep(S);
	TestEqual(TEXT("the first step plays a monster"), static_cast<int32>(St.Lesson), static_cast<int32>(ERailLesson::Summon));
	FString Why;
	const FCard& Other = S.Players[0].Hand[1];
	TestFalse(TEXT("another card is refused"), RailAllows(S, FAction::Summon(Other.Id, St.To.X, St.To.Y), Why));
	TestTrue(TEXT("and says what the step wants"), Why.Contains(TEXT("PLAY A MONSTER")));
	const FCard& Nine = S.Players[0].Hand[St.Cards[0]];
	TestFalse(TEXT("face-down is refused"), RailAllows(S, FAction::Summon(Nine.Id, St.To.X, St.To.Y, true, EStance::Def), Why));
	for (const FSquare& Q : SummonSquares(S, 0))
	{
		if (FIntPoint(Q.X, Q.Y) != St.To) { TestFalse(TEXT("another square is refused"), RailAllows(S, FAction::Summon(Nine.Id, Q.X, Q.Y), Why)); break; }
	}
	TestTrue(TEXT("the glowing card on the glowing square"), RailAllows(S, FAction::Summon(Nine.Id, St.To.X, St.To.Y), Why));
	FState Done = S;
	Done.Players[0].TurnsTaken = RailTurns;
	TestTrue(TEXT("after the rails anything goes"), RailAllows(Done, FAction::Summon(Other.Id, St.To.X, St.To.Y), Why));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailsLivePrompts, "Warlok.Core.Rails.LivePromptsGuideEveryMicroStep", RAILS_TEST_FLAGS)
bool FRailsLivePrompts::RunTest(const FString&)
{
	FState S = NewGame(7, TEXT("keep-gate"));
	RailDeal(S);
	// Turn 1 Summon (face-up, playtest 1 on the Mac): the card comes up face-down, so pick -> flip it face-up -> place (both 2D & XR).
	const FRailStep St1 = RailStep(S);
	TestEqual(TEXT("turn 1 starts with Summon"), static_cast<int32>(St1.Lesson), static_cast<int32>(ERailLesson::Summon));
	TestTrue(TEXT("turn 1's monster comes up face-down"), PlayStartsFaceDown(S, true, false, false, false));
	const FRailPrompt P1a = RailLivePrompt(S, St1, {}, false, false, false);
	const FRailPrompt P1b = RailLivePrompt(S, St1, { St1.Cards[0] }, true, false, false);
	const FRailPrompt P1c = RailLivePrompt(S, St1, { St1.Cards[0] }, false, false, false);
	const FRailPrompt P1xr = RailLivePrompt(S, St1, { St1.Cards[0] }, true, false, true);
	TestTrue(TEXT("2D step 1/3"), P1a.SubStep == 1 && P1a.SubTotal == 3 && P1a.Action.Contains(TEXT("STEP 1/3")));
	TestTrue(TEXT("2D step 2/3 asks to flip it face-up"), P1b.SubStep == 2 && P1b.SubTotal == 3 && P1b.Action.Contains(TEXT("FACE-UP")) && P1b.Action.Contains(TEXT("[T]")));
	TestTrue(TEXT("2D step 3/3 asks to place"), P1c.SubStep == 3 && P1c.SubTotal == 3 && P1c.Action.Contains(TEXT("STEP 3/3")));
	TestTrue(TEXT("XR step 2/3 turns the hand over"), P1xr.SubStep == 2 && P1xr.SubTotal == 3 && P1xr.Action.Contains(TEXT("TURN YOUR HAND OVER")));

	// Advance through Turn 1 Summon + MoveCaptain + EndTurn -> Turn 2 SummonFaceDown (3 micro-steps in 2D: pick -> flip -> place).
	S = ApplyAction(S, ActionFor(S, St1)).State;
	const FRailStep StCap = RailStep(S);
	const FRailPrompt PCap1 = RailLivePrompt(S, StCap, {}, false, false, false);
	const FRailPrompt PCap2 = RailLivePrompt(S, StCap, {}, false, true, false);
	TestTrue(TEXT("captain step 1/2"), PCap1.SubStep == 1 && PCap1.SubTotal == 2);
	TestTrue(TEXT("captain step 2/2 when selected"), PCap2.SubStep == 2 && PCap2.SubTotal == 2);
	S = ApplyAction(S, ActionFor(S, StCap)).State;
	S = ApplyAction(S, FAction::EndTurn()).State;
	bool bRivalAttacked = false;
	TestTrue(TEXT("rival turn completes"), RivalTurn(*this, S, bRivalAttacked));

	const FRailStep St2 = RailStep(S);
	TestEqual(TEXT("turn 2 starts with SummonFaceDown"), static_cast<int32>(St2.Lesson), static_cast<int32>(ERailLesson::SummonFaceDown));
	// Turn 2 SummonFaceDown: the card is already face-down, so pick -> place; one flipped face-up on the way is turned back first.
	const FRailPrompt Fd1 = RailLivePrompt(S, St2, {}, false, false, false);
	const FRailPrompt Fd2 = RailLivePrompt(S, St2, { St2.Cards[0] }, true, false, false);
	const FRailPrompt Fd3 = RailLivePrompt(S, St2, { St2.Cards[0] }, false, false, false);
	TestTrue(TEXT("2D face-down step 1/2"), Fd1.SubStep == 1 && Fd1.SubTotal == 2);
	TestTrue(TEXT("2D face-down step 2/2 asks to place"), Fd2.SubStep == 2 && Fd2.SubTotal == 2 && Fd2.Action.Contains(TEXT("GLOWING SQUARE")));
	TestTrue(TEXT("2D face-up on the face-down lesson asks to flip back"), Fd3.SubStep == 2 && Fd3.SubTotal == 2 && Fd3.Action.Contains(TEXT("FACE-DOWN")));
	const FRailPrompt FdXr = RailLivePrompt(S, St2, { St2.Cards[0] }, true, false, true);
	TestTrue(TEXT("XR face-down step 2/2 drops it face-down"), FdXr.SubStep == 2 && FdXr.SubTotal == 2 && FdXr.Action.Contains(TEXT("FACE-DOWN")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRailsPlayStartsFaceDown, "Warlok.Core.Rails.PlayStartsFaceDown", RAILS_TEST_FLAGS)

bool FRailsPlayStartsFaceDown::RunTest(const FString&)
{
	// Playtest 1 on the Mac (Justin, 2026-11-24: "By default we want to play cards face down"): how a play starts, both screens.
	const FState S = NewGame(7, TEXT("keep-gate"));
	const int32 Was = GPlayFaceDown;
	// 2026-11-25 (Justin: "make Unreal start fusions face-down too", as the web duel's playFaceDown 2).
	TestEqual(TEXT("the default: fusions start face-down too"), Was, 2);
	TestTrue(TEXT("the default: a fusion starts face-down"), PlayStartsFaceDown(S, false, false, false, true));
	GPlayFaceDown = 1;
	TestTrue(TEXT("a monster starts face-down"), PlayStartsFaceDown(S, false, false, false, false));
	TestFalse(TEXT("a fusion starts face-up, so its Fusion Burst fires"), PlayStartsFaceDown(S, false, false, false, true));
	TestTrue(TEXT("a trap is always face-down"), PlayStartsFaceDown(S, false, true, false, false));
	TestFalse(TEXT("a J / Q / A starts face-up, a cast"), PlayStartsFaceDown(S, false, false, true, false));
	GPlayFaceDown = 2;
	TestTrue(TEXT("2: fusions face-down too"), PlayStartsFaceDown(S, false, false, false, true));
	GPlayFaceDown = 0;
	TestFalse(TEXT("0: face-up, as before"), PlayStartsFaceDown(S, false, false, false, false));
	TestTrue(TEXT("0: a trap is still face-down"), PlayStartsFaceDown(S, false, true, false, false));
	GPlayFaceDown = Was;
	return true;
}

} // namespace WarlokRailsTests

#endif // WITH_DEV_AUTOMATION_TESTS
