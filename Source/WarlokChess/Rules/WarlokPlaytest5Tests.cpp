// Playtest 5 rules (Justin, 2026-10-23; docs/PLAYTESTS.md), under "Warlok.Core.PT5.*":
// - a face-down monster moves like a king whatever the card is, and stays hidden while it moves (revealed when it battles
//   or is flipped);
// - flipping face-up and switching DEF -> ATK are free (they don't use the piece's move);
// - switching ATK -> DEF is only allowed before the piece moves, and it uses the move.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"

#define PT5_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokPlaytest5Tests
{
using namespace WarlokCore;
using WarlokCore::FEvent;

	/** Playtest 11: in play every unit steps like DotR (no chess sets). These playtest 5 tests pin the face-down rule as it
	 *  works with the chess sets on, for when they come back. */
	struct FChessSetsOn
	{
		bool bWas = GChessMoveSets;
		FChessSetsOn() { GChessMoveSets = true; }
		~FChessSetsOn() { GChessMoveSets = bWas; }
	};

namespace P5
{
	FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, FMoveSet Moves = MoveSets::Rook, int32 Atk = 1000, int32 Def = 800)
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
		P.Moves = Moves;
		return P;
	}

	/** A new game with every square plain (the maps' walls and elements would get in the way of these move tests). */
	FState Open()
	{
		FState S = NewGame(1);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		return S;
	}

	FResult Must(FAutomationTestBase& T, const FState& S, const FAction& A)
	{
		FResult R = ApplyAction(S, A);
		if (!R.Ok()) { T.AddError(FString::Printf(TEXT("%s: %s"), *A.ToString(), *R.Error)); }
		return R;
	}

	const FPiece* Get(const FState& S, const FString& Id) { return S.Pieces.FindByPredicate([&Id](const FPiece& P) { return P.Id == Id; }); }
	bool Has(const TArray<FSquare>& Moves, int32 X, int32 Y) { return Moves.ContainsByPredicate([X, Y](const FSquare& Q) { return Q.X == X && Q.Y == Y; }); }
}
using namespace P5;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT5KingMoves, "Warlok.Core.PT5.FaceDownMovesLikeAKing", PT5_TEST_FLAGS)
bool FPT5KingMoves::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: as with the chess sets on (off in play)
	FState S = Open();
	FPiece M = Mon(TEXT("A"), 0, 3, 3, MoveSets::Rook);
	M.bFaceDown = true;
	S.Pieces.Add(M);
	const TArray<FSquare> Hidden = LegalMoves(S, *Get(S, TEXT("A")));
	TestTrue(TEXT("a diagonal step (king, not rook)"), Has(Hidden, 4, 4));
	TestFalse(TEXT("no two-square slide"), Has(Hidden, 3, 5));
	for (const FSquare& Q : Hidden) { TestTrue(TEXT("one square at most"), FMath::Max(FMath::Abs(Q.X - 3), FMath::Abs(Q.Y - 3)) == 1); }
	FState Up = Must(*this, S, FAction::Flip(TEXT("A"))).State;
	const TArray<FSquare> Real = LegalMoves(Up, *Get(Up, TEXT("A")));
	TestTrue(TEXT("face-up: the rook slide"), Has(Real, 3, 5));
	TestFalse(TEXT("face-up: no diagonal"), Has(Real, 4, 4));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT5Hidden, "Warlok.Core.PT5.MovingKeepsItHiddenBattlingRevealsIt", PT5_TEST_FLAGS)
bool FPT5Hidden::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: as with the chess sets on (off in play)
	FState S = Open();
	FPiece M = Mon(TEXT("A"), 0, 3, 2);
	M.bFaceDown = true; // face-down in ATK (UX item 4: a face-down DEF holds its square)
	S.Pieces.Add(M);
	S = Must(*this, S, FAction::MoveTo(TEXT("A"), 2, 3)).State;
	const FPiece* A = Get(S, TEXT("A"));
	TestTrue(TEXT("still face-down after a move"), A && A->bFaceDown);
	TestTrue(TEXT("still in ATK"), A && A->Stance == EStance::Atk);
	TestTrue(TEXT("the rival still can't see it"), A && IsHiddenFrom(*A, 1));

	FState B = Open();
	FPiece H = Mon(TEXT("H"), 0, 3, 3, MoveSets::Rook, 1500);
	H.bFaceDown = true;
	B.Pieces.Add(H);
	B.Pieces.Add(Mon(TEXT("E"), 1, 4, 4, MoveSets::King, 300, 300));
	const FResult R = Must(*this, B, FAction::MoveTo(TEXT("H"), 4, 4));
	const FPiece* Ht = Get(R.State, TEXT("H"));
	TestTrue(TEXT("attacking reveals it"), Ht && !Ht->bFaceDown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT5FlipFree, "Warlok.Core.PT5.FlipIsFreeBeforeOrAfterTheMove", PT5_TEST_FLAGS)
bool FPT5FlipFree::RunTest(const FString&)
{
	const FChessSetsOn ChessSets; // playtest 11: as with the chess sets on (off in play)
	FState S = Open();
	FPiece M = Mon(TEXT("A"), 0, 3, 3);
	M.bFaceDown = true;
	S.Pieces.Add(M);
	FPiece N = Mon(TEXT("B"), 0, 1, 3);
	N.bFaceDown = true;
	S.Pieces.Add(N);
	// Flip, then move with its real (rook) movement.
	FState T = Must(*this, S, FAction::Flip(TEXT("A"))).State;
	TestFalse(TEXT("flip doesn't use the move"), Get(T, TEXT("A"))->bActed);
	T = Must(*this, T, FAction::MoveTo(TEXT("A"), 3, 5)).State;
	TestTrue(TEXT("moved two squares"), Get(T, TEXT("A"))->Y == 5);
	// Move (hidden, one square), then flip.
	T = Must(*this, T, FAction::MoveTo(TEXT("B"), 1, 4)).State;
	const FResult F = Must(*this, T, FAction::Flip(TEXT("B")));
	TestTrue(TEXT("flipped after moving"), F.Ok() && !Get(F.State, TEXT("B"))->bFaceDown);
	TestFalse(TEXT("can't flip the rival's"), ApplyAction([] { FState R = Open(); FPiece E = Mon(TEXT("E"), 1, 3, 5); E.bFaceDown = true; R.Pieces.Add(E); return R; }(), FAction::Flip(TEXT("E"))).Ok());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPT5Def, "Warlok.Core.PT5.DefOnlyBeforeMovingAndItUsesTheMove", PT5_TEST_FLAGS)
bool FPT5Def::RunTest(const FString&)
{
	FState S = Open();
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 3));
	S.Pieces.Add(Mon(TEXT("B"), 0, 1, 3));
	// ATK -> DEF first: allowed, and then it can't move.
	FState T = Must(*this, S, FAction::Toggle(TEXT("A"))).State;
	TestTrue(TEXT("in DEF"), Get(T, TEXT("A"))->Stance == EStance::Def);
	TestFalse(TEXT("DEF used its move"), ApplyAction(T, FAction::MoveTo(TEXT("A"), 3, 4)).Ok());
	// DEF -> ATK again: allowed (its move already went on the switch), and it still can't move this turn.
	T = Must(*this, T, FAction::Toggle(TEXT("A"))).State;
	TestTrue(TEXT("back in ATK"), Get(T, TEXT("A"))->Stance == EStance::Atk);
	TestFalse(TEXT("still no move"), ApplyAction(T, FAction::MoveTo(TEXT("A"), 3, 4)).Ok());
	T = Must(*this, T, FAction::Toggle(TEXT("A"))).State;
	TestTrue(TEXT("and DEF again (it never moved)"), Get(T, TEXT("A"))->Stance == EStance::Def);
	// Move first, then DEF: refused.
	T = Must(*this, T, FAction::MoveTo(TEXT("B"), 1, 4)).State;
	const FResult R = ApplyAction(T, FAction::Toggle(TEXT("B")));
	TestFalse(TEXT("no DEF after moving"), R.Ok());
	TestTrue(TEXT("says why"), R.Error.Contains(TEXT("before it moves")));
	return true;
}

// Was Warlok.Core.PT5.DefToAtkIsFreeThenItMoves. UX item 4 (Justin, 2026-10-26, "Until switched to ATK"): a defender holds
// its square, and switching back to attack uses its move, so it moves the turn after.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUX4DefHolds, "Warlok.Core.UX4.DefHoldsItsSquareSwitchingToAtkUsesTheMove", PT5_TEST_FLAGS)
bool FUX4DefHolds::RunTest(const FString&)
{
	FState S = Open();
	FPiece M = Mon(TEXT("A"), 0, 3, 3);
	M.bFaceDown = true;
	M.Stance = EStance::Def; // played face-down in DEF (or left there last turn)
	S.Pieces.Add(M);
	TestEqual(TEXT("no squares in DEF"), LegalMoves(S, *Get(S, TEXT("A"))).Num(), 0);
	const FResult Stay = ApplyAction(S, FAction::MoveTo(TEXT("A"), 3, 4));
	TestFalse(TEXT("a defender holds its square"), Stay.Ok());
	TestTrue(TEXT("says why"), Stay.Error.Contains(TEXT("defense")));
	FState T = Must(*this, S, FAction::Toggle(TEXT("A"))).State;
	TestTrue(TEXT("ATK"), Get(T, TEXT("A"))->Stance == EStance::Atk);
	TestTrue(TEXT("the switch used its move"), Get(T, TEXT("A"))->bActed);
	TestFalse(TEXT("so no move this turn"), ApplyAction(T, FAction::MoveTo(TEXT("A"), 3, 4)).Ok());
	T = Must(*this, T, FAction::EndTurn()).State; // the rival's turn
	T = Must(*this, T, FAction::EndTurn()).State; // ours again
	T = Must(*this, T, FAction::MoveTo(TEXT("A"), 3, 4)).State;
	TestTrue(TEXT("it moves the turn after"), Get(T, TEXT("A"))->Y == 4);
	return true;
}

} // namespace WarlokPlaytest5Tests

#endif // WITH_DEV_AUTOMATION_TESTS
