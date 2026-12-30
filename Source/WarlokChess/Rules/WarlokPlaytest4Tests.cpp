// Playtest 4 rules (Justin, 2026-10-23; docs/PLAYTESTS.md), under "Warlok.Core.PT4.*":
// - a monster you just played can move this turn (each piece once per turn, in any order with the one card play);
// - J/Q/A can be set face-down next to the leader (no limit) and flipped on the board to cast them; a J picks its monster
//   when flipped; flipping doesn't use the turn's card play;
// - a spell activated with its condition unmet resolves with no effect (the card is spent);
// - an enemy monster moving onto a set spell destroys it and takes the square.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"

#define PT4_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokPlaytest4Tests
{
using namespace WarlokCore;
using WarlokCore::FEvent;
using WarlokCore::ESuit;

namespace P4
{
	FCard Cd(const FString& Id, int32 Rank, ESuit Suit) { return MakeCard(Id, Rank, Suit); }

	FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk = 10, int32 Def = 8)
	{
		FPiece P;
		P.Id = Id;
		P.Owner = Owner;
		P.Kind = EPieceKind::Monster;
		P.Name = Id;
		P.X = X;
		P.Y = Y;
		P.BaseAtk = Atk;
		P.BaseDef = Def;
		P.Moves = MoveSets::King;
		return P;
	}

	FState Hand(const FState& S, int32 P, const TArray<FCard>& H) { FState T = S; T.Players[P].Hand = H; return T; }

	FResult Must(FAutomationTestBase& T, const FState& S, const FAction& A)
	{
		FResult R = ApplyAction(S, A);
		if (!R.Ok()) { T.AddError(FString::Printf(TEXT("%s: %s"), *A.ToString(), *R.Error)); }
		return R;
	}

	const FPiece* Get(const FState& S, const FString& Id) { return S.Pieces.FindByPredicate([&Id](const FPiece& P) { return P.Id == Id; }); }
	const FPiece* SetAt(const FState& S, int32 X, int32 Y)
	{
		const FPiece* P = PieceAt(S, X, Y);
		return P && P->Kind == EPieceKind::Spell ? P : nullptr;
	}
	const FEvent* EventOf(const FResult& R, EEventKind K) { return R.Events.FindByPredicate([K](const FEvent& E) { return E.Kind == K; }); }
	bool InGrave(const FState& S, int32 P, const FString& CardId) { return S.Players[P].Grave.ContainsByPredicate([&CardId](const FCard& C) { return C.Id == CardId; }); }
}
using namespace P4;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4MoveAfterPlay, "Warlok.Core.PT4.NewMonsterMovesTheSameTurn", PT4_TEST_FLAGS)
bool FPT4MoveAfterPlay::RunTest(const FString&)
{
	FState S = Hand(NewGame(3), 0, { Cd(TEXT("a"), 3, ESuit::C) });
	S = Must(*this, S, FAction::Summon(TEXT("a"), 3, 1)).State;
	const FPiece* M = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bHasCard && P.Card.Id == TEXT("a"); });
	if (!TestNotNull(TEXT("summoned"), M)) { return false; }
	TestTrue(TEXT("can act at once"), CanAct(S, *M));
	const FString Id = M->Id;
	S = Must(*this, S, FAction::MoveTo(Id, 3, 2)).State;
	TestTrue(TEXT("each piece once"), ApplyAction(S, FAction::MoveTo(Id, 3, 1)).Error.Contains(TEXT("Already moved")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4CaptainAndCard, "Warlok.Core.PT4.CaptainMoveAndCardPlayInEitherOrder", PT4_TEST_FLAGS)
bool FPT4CaptainAndCard::RunTest(const FString&)
{
	const FState S0 = Hand(NewGame(3), 0, { Cd(TEXT("a"), 3, ESuit::C) });
	const FString L = LeaderOf(S0, 0)->Id;
	// Captain first, then the card next to where it now stands.
	FState A = Must(*this, S0, FAction::MoveTo(L, 3, 1)).State;
	A = Must(*this, A, FAction::Summon(TEXT("a"), 3, 2)).State;
	// Card first, then the captain.
	FState B = Must(*this, S0, FAction::Summon(TEXT("a"), 2, 1)).State;
	B = Must(*this, B, FAction::MoveTo(L, 4, 0)).State; // playtest 11: DotR, an orthogonal step
	TestEqual(TEXT("captain moved after the card"), LeaderOf(B, 0)->X, 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4SetAndFlipQueen, "Warlok.Core.PT4.SetSpellThenFlipCastsIt", PT4_TEST_FLAGS)
bool FPT4SetAndFlipQueen::RunTest(const FString&)
{
	FState S = Hand(NewGame(1), 0, { Cd(TEXT("q"), 12, ESuit::H), Cd(TEXT("m"), 2, ESuit::S) });
	S.Players[0].LP = 50;
	const FAction Set = FAction::SetSpell(TEXT("q"), 2, 1);
	TestEqual(TEXT("trace text"), Set.ToString(), FString(TEXT("setspell:q@2,1")));
	const FResult Rs = Must(*this, S, Set);
	S = Rs.State;
	const FPiece* Sp = SetAt(S, 2, 1);
	if (!TestNotNull(TEXT("a set spell on the square"), Sp)) { return false; }
	TestTrue(TEXT("face-down"), Sp->bFaceDown);
	TestTrue(TEXT("hidden from the rival"), IsHiddenFrom(*Sp, 1));
	TestTrue(TEXT("set card"), IsSetCard(*Sp));
	TestTrue(TEXT("not a monster"), MonstersOf(S, 0).Num() == 0);
	TestFalse(TEXT("the log hides it"), S.Log.Last().Contains(TEXT("Tonic")));
	TestTrue(TEXT("set uses the card play"), S.Players[0].bCardPlayed);
	TestTrue(TEXT("a set card steps one square (playtest 18)"), ApplyAction(S, FAction::MoveTo(Sp->Id, 2, 2)).Ok());
	// Next turn: flip it, and still play a card.
	const FString SpId = Sp->Id;
	S = Must(*this, S, FAction::EndTurn()).State;
	S = Must(*this, S, FAction::EndTurn()).State;
	S = Hand(S, 0, { Cd(TEXT("m"), 2, ESuit::S) });
	const FAction Flip = FAction::Flip(SpId);
	const FResult Rf = Must(*this, S, Flip);
	TestNotNull(TEXT("spell event"), EventOf(Rf, EEventKind::Spell));
	TestEqual(TEXT("healed: High Tide +12"), Rf.State.Players[0].LP, 62);
	TestNull(TEXT("the set card is gone"), Get(Rf.State, SpId));
	TestTrue(TEXT("the queen is in the grave"), InGrave(Rf.State, 0, TEXT("q")));
	TestFalse(TEXT("flipping doesn't use the card play"), Rf.State.Players[0].bCardPlayed);
	Must(*this, Rf.State, FAction::Summon(TEXT("m"), 2, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4NoLimit, "Warlok.Core.PT4.SetSpellsHaveNoLimit", PT4_TEST_FLAGS)
bool FPT4NoLimit::RunTest(const FString&)
{
	FState S = NewGame(1);
	int32 N = 0;
	for (const FSquare& Q : SummonSquares(S, 0))
	{
		if (N == 3) { break; }
		FPiece P;
		P.Id = FString::Printf(TEXT("S%d"), 90 + N);
		P.Owner = 0;
		P.Kind = EPieceKind::Spell;
		P.X = Q.X;
		P.Y = Q.Y;
		P.Moves = MoveSets::None;
		P.bFaceDown = true;
		P.bHasCard = true;
		P.Card = Cd(P.Id, 12, ESuit::H);
		S.Pieces.Add(P);
		++N;
	}
	S.Pieces.Add([] { FPiece T; T.Id = TEXT("T1"); T.Owner = 0; T.Kind = EPieceKind::Trap; T.X = 6; T.Y = 6; T.bFaceDown = true; T.bHasCard = true; T.Card = MakeCard(TEXT("k1"), 13, ESuit::S); return T; }());
	S.Pieces.Add([] { FPiece T; T.Id = TEXT("T2"); T.Owner = 0; T.Kind = EPieceKind::Trap; T.X = 0; T.Y = 6; T.bFaceDown = true; T.bHasCard = true; T.Card = MakeCard(TEXT("k2"), 13, ESuit::H); return T; }());
	const TArray<FSquare> Free = SummonSquares(S, 0);
	if (!TestTrue(TEXT("a square left"), Free.Num() > 0)) { return false; }
	TestTrue(TEXT("a 4th set spell, with 2 traps set"), ApplyAction(Hand(S, 0, { Cd(TEXT("a"), 14, ESuit::S) }), FAction::SetSpell(TEXT("a"), Free[0].X, Free[0].Y)).Ok());
	TestTrue(TEXT("traps keep their limit"), ApplyAction(Hand(S, 0, { Cd(TEXT("k"), 13, ESuit::D) }), FAction::SetTrap(TEXT("k"), Free[0].X, Free[0].Y)).Error.Contains(TEXT("traps set")));
	TestTrue(TEXT("kings aren't set spells"), ApplyAction(Hand(S, 0, { Cd(TEXT("k"), 13, ESuit::D) }), FAction::SetSpell(TEXT("k"), Free[0].X, Free[0].Y)).Error.Contains(TEXT("traps")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4FlipJack, "Warlok.Core.PT4.FlippedJackPicksItsMonster", PT4_TEST_FLAGS)
bool FPT4FlipJack::RunTest(const FString&)
{
	FState S = Hand(NewGame(1), 0, { Cd(TEXT("j"), 11, ESuit::S) });
	S = Must(*this, S, FAction::SetSpell(TEXT("j"), 2, 1)).State;
	const FString J = SetAt(S, 2, 1)->Id;
	// No monster: the flip spends it with no effect.
	const FResult None = Must(*this, S, FAction::Flip(J));
	const FEvent* E = EventOf(None, EEventKind::Spell);
	TestTrue(TEXT("no monster: no effect"), E && E->bNoEffect);
	// With a monster: a target is needed, and it gets the power-up.
	FState W = S;
	W.Pieces.Add(Mon(TEXT("M"), 0, 4, 1));
	TestTrue(TEXT("pick a monster"), ApplyAction(W, FAction::Flip(J)).Error.Contains(TEXT("Pick one of your monsters")));
	TestFalse(TEXT("not the rival's"), ApplyAction([&W] { FState T = W; T.Pieces.Add(Mon(TEXT("E"), 1, 4, 4)); return T; }(), FAction::Flip(J, TEXT("E"))).Ok());
	const FAction A = FAction::Flip(J, TEXT("M"));
	TestEqual(TEXT("trace text"), A.ToString(), FString(TEXT("flip:") + J + TEXT(">M")));
	const FResult Rj = Must(*this, W, A);
	TestEqual(TEXT("power-up"), Get(Rj.State, TEXT("M"))->PowerUp, 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4NoEffect, "Warlok.Core.PT4.SpellWithItsConditionUnmetDoesNothing", PT4_TEST_FLAGS)
bool FPT4NoEffect::RunTest(const FString&)
{
	const FState S = NewGame(1); // no enemy monsters
	for (const ESuit Su : { ESuit::H, ESuit::D, ESuit::C })
	{
		const FResult R = Must(*this, Hand(S, 0, { Cd(TEXT("a"), 14, Su) }), FAction::Spell(TEXT("a")));
		const FEvent* E = EventOf(R, EEventKind::Spell);
		TestTrue(TEXT("no effect"), E && E->bNoEffect);
		TestTrue(TEXT("the card is spent"), InGrave(R.State, 0, TEXT("a")) && R.State.Players[0].Hand.Num() == 0);
		TestEqual(TEXT("rival LP unchanged"), R.State.Players[1].LP, GStartLP);
	}
	const FResult J = Must(*this, Hand(S, 0, { Cd(TEXT("j"), 11, ESuit::H) }), FAction::Spell(TEXT("j")));
	TestTrue(TEXT("a J with no monster: no effect"), EventOf(J, EEventKind::Spell) && EventOf(J, EEventKind::Spell)->bNoEffect);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4SteppedOn, "Warlok.Core.PT4.MonsterSteppingOnASetSpellDestroysIt", PT4_TEST_FLAGS)
bool FPT4SteppedOn::RunTest(const FString&)
{
	FState S = Hand(NewGame(1), 0, { Cd(TEXT("q"), 12, ESuit::C) });
	S = Must(*this, S, FAction::SetSpell(TEXT("q"), 2, 1)).State;
	S = Must(*this, S, FAction::EndTurn()).State; // the rival's turn
	S.Pieces.Add(Mon(TEXT("E"), 1, 2, 2));
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("E"), 2, 1));
	const FEvent* E = EventOf(R, EEventKind::Trap);
	TestTrue(TEXT("destroyed with no effect"), E && E->bTrapFizzled);
	const FPiece* Mover = Get(R.State, TEXT("E"));
	TestTrue(TEXT("the monster moved there"), Mover && Mover->X == 2 && Mover->Y == 1);
	TestNull(TEXT("no set spell left"), SetAt(R.State, 2, 1));
	TestTrue(TEXT("the spell went to its owner's grave"), InGrave(R.State, 0, TEXT("q")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT4FailedSet, "Warlok.Core.PT4.FailedFaceDownFusionSetsTheSpell", PT4_TEST_FLAGS)
bool FPT4FailedSet::RunTest(const FString&)
{
	FState S = Hand(NewGame(1), 0, { Cd(TEXT("s"), 7, ESuit::C), Cd(TEXT("q"), 12, ESuit::H) });
	const FResult R = Must(*this, S, FAction::Fuse({ TEXT("q"), TEXT("s") }, 2, 1, true, EStance::Def)); // playtest 26: the first card is kept
	TestNotNull(TEXT("the queen is set face-down there"), SetAt(R.State, 2, 1));
	TestTrue(TEXT("the 7 went to the grave"), InGrave(R.State, 0, TEXT("s")));
	const FResult N = Must(*this, S, FAction::Fuse({ TEXT("s"), TEXT("q") }, 2, 1, true, EStance::Def));
	const FPiece* Seven = PieceAt(N.State, 2, 1);
	TestTrue(TEXT("the 7 first: the 7 is set face-down there"), Seven && Seven->bHasCard && Seven->Card.Id == TEXT("s") && Seven->bFaceDown);
	TestTrue(TEXT("and the queen burnt"), InGrave(N.State, 0, TEXT("q")));
	return true;
}

} // namespace WarlokPlaytest4Tests

#endif // WITH_DEV_AUTOMATION_TESTS
