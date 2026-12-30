// Monster FLIP effects (Oct 24 2026; Justin on monster effects: "one line fine for now"), under "Warlok.Core.Flip.*".
// A number monster's effect resolves when its owner flips it face-up, or after the battle that turned it face-up.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"

#define FLIP_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokFlipEffectsTests
{
using namespace WarlokCore;
using WarlokCore::FEvent;
using WarlokCore::ESuit; // not the game module's global ::ESuit (unity builds)

namespace FX
{
	FPiece Card(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Rank, ESuit Suit, bool bDown)
	{
		FPiece P;
		P.Id = Id;
		P.Owner = Owner;
		P.Kind = EPieceKind::Monster;
		P.Card = MakeCard(Id, Rank, Suit);
		P.bHasCard = true;
		P.Name = MonsterName(P.Card);
		P.X = X;
		P.Y = Y;
		P.BaseAtk = MonsterAtk(P.Card);
		P.BaseDef = MonsterDef(P.Card);
		P.bFaceDown = bDown;
		return P;
	}
	FPiece Plain(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk, int32 Def = 5)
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
		return P;
	}
	FState Open()
	{
		FState S = NewGame(1);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		S.Pieces.RemoveAll([](const FPiece& P) { return P.Kind == EPieceKind::Monster; });
		return S;
	}
	FResult Must(FAutomationTestBase& T, const FState& S, const FAction& A)
	{
		FResult R = ApplyAction(S, A);
		if (!R.Ok()) { T.AddError(FString::Printf(TEXT("%s: %s"), *A.ToString(), *R.Error)); }
		return R;
	}
	const FPiece* Get(const FState& S, const FString& Id) { return S.Pieces.FindByPredicate([&Id](const FPiece& P) { return P.Id == Id; }); }
	const FEvent* EffectOf(const FResult& R) { return R.Events.FindByPredicate([](const FEvent& E) { return E.Kind == EEventKind::Effect; }); }
}
using namespace FX;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlipText, "Warlok.Core.Flip.CardText", FLIP_TEST_FLAGS)
bool FFlipText::RunTest(const FString&)
{
	TestTrue(TEXT("8H Tide Witch heals"), MonsterEffectText(MakeCard(TEXT("t"), 8, ESuit::H)).StartsWith(TEXT("FLIP: You gain")));
	TestTrue(TEXT("3S Gale Gargoyle is vanilla"), MonsterEffectText(MakeCard(TEXT("t"), 3, ESuit::S)).IsEmpty());
	TestTrue(TEXT("royals have no monster effect"), MonsterEffectText(MakeCard(TEXT("t"), 12, ESuit::H)).IsEmpty());
	int32 N = 0;
	for (int32 s = 0; s < 4; ++s)
	{
		for (int32 r = 2; r <= 10; ++r)
		{
			const FString T = MonsterEffectText(MakeCard(TEXT("t"), r, static_cast<ESuit>(s)));
			if (!T.IsEmpty()) { ++N; TestTrue(TEXT("one line on the card (<= 44 characters)"), T.Len() <= 44); }
		}
	}
	TestTrue(TEXT("a dozen or so effects"), N >= 10 && N <= 18);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlipHeal, "Warlok.Core.Flip.OwnerFlipResolvesAtOnce", FLIP_TEST_FLAGS)
bool FFlipHeal::RunTest(const FString&)
{
	FState S = Open();
	S.Pieces.Add(Card(TEXT("W"), 0, 2, 1, 8, WarlokCore::ESuit::H, true)); // Tide Witch: +8 chips
	const int32 Lp = S.Players[0].LP;
	const FResult R = Must(*this, S, FAction::Flip(TEXT("W")));
	TestEqual(TEXT("+8 chips"), R.State.Players[0].LP, Lp + 8);
	TestNotNull(TEXT("an effect event"), EffectOf(R));
	// Flipping a vanilla monster: no effect event.
	FState V = Open();
	V.Pieces.Add(Card(TEXT("G"), 0, 2, 1, 3, ESuit::S, true));
	TestNull(TEXT("vanilla: no effect"), EffectOf(Must(*this, V, FAction::Flip(TEXT("G")))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlipBattle, "Warlok.Core.Flip.AttackedFaceDownResolvesAfterTheBattle", FLIP_TEST_FLAGS)
bool FFlipBattle::RunTest(const FString&)
{
	FState S = Open();
	S.Pieces.Add(Plain(TEXT("A"), 0, 3, 2, 10));
	FPiece Imp = Card(TEXT("I"), 1, 3, 3, 2, WarlokCore::ESuit::C, true); // Cauldron Imp: the rival (player 0) loses 6 chips
	Imp.Stance = EStance::Def;
	S.Pieces.Add(Imp);
	const int32 Lp = S.Players[0].LP;
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 3));
	TestNull(TEXT("the imp died in the battle"), Get(R.State, TEXT("I")));
	TestEqual(TEXT("its FLIP still burns the attacker's owner"), R.State.Players[0].LP, Lp - 6);
	const int32 Bi = R.Events.IndexOfByPredicate([](const FEvent& E) { return E.Kind == EEventKind::Battle; });
	const int32 Ei = R.Events.IndexOfByPredicate([](const FEvent& E) { return E.Kind == EEventKind::Effect; });
	TestTrue(TEXT("after the battle"), Bi >= 0 && Ei > Bi);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlipStun, "Warlok.Core.Flip.StunTheStrongestForOneTurn", FLIP_TEST_FLAGS)
bool FFlipStun::RunTest(const FString&)
{
	FState S = Open();
	S.Pieces.Add(Card(TEXT("P"), 0, 1, 1, 6, ESuit::H, true)); // Bog Phantom
	S.Pieces.Add(Plain(TEXT("Big"), 1, 5, 5, 15));
	S.Pieces.Add(Plain(TEXT("Small"), 1, 4, 5, 9));
	FState T = Must(*this, S, FAction::Flip(TEXT("P"))).State;
	TestTrue(TEXT("the strongest is stunned"), Get(T, TEXT("Big"))->Bound > 0);
	TestEqual(TEXT("the other is not"), Get(T, TEXT("Small"))->Bound, 0);
	T = Must(*this, T, FAction::EndTurn()).State;
	TestFalse(TEXT("it can't act on its owner's next turn"), CanAct(T, *Get(T, TEXT("Big"))));
	TestTrue(TEXT("the other can"), CanAct(T, *Get(T, TEXT("Small"))));
	T = Must(*this, T, FAction::EndTurn()).State;
	T = Must(*this, T, FAction::EndTurn()).State;
	TestTrue(TEXT("free again the turn after"), CanAct(T, *Get(T, TEXT("Big"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlipSting, "Warlok.Core.Flip.StingAndRallyAndDraw", FLIP_TEST_FLAGS)
bool FFlipSting::RunTest(const FString&)
{
	FState S = Open();
	S.Pieces.Add(Card(TEXT("H"), 0, 3, 3, 4, WarlokCore::ESuit::S, true)); // Storm Hornet: adjacent enemies -5
	S.Pieces.Add(Plain(TEXT("Near"), 1, 4, 4, 10));
	S.Pieces.Add(Plain(TEXT("Far"), 1, 6, 6, 10));
	const FState T = Must(*this, S, FAction::Flip(TEXT("H"))).State;
	TestEqual(TEXT("next to it: -5"), EffectiveAtk(T, *Get(T, TEXT("Near"))), 5);
	TestEqual(TEXT("two squares away: untouched"), EffectiveAtk(T, *Get(T, TEXT("Far"))), 10);

	FState R = Open();
	R.Pieces.Add(Card(TEXT("Pr"), 0, 2, 1, 4, WarlokCore::ESuit::C, true)); // Flame Priestess: others +4
	R.Pieces.Add(Plain(TEXT("Ally"), 0, 4, 1, 6));
	const FState R2 = Must(*this, R, FAction::Flip(TEXT("Pr"))).State;
	TestEqual(TEXT("ally +4"), EffectiveAtk(R2, *Get(R2, TEXT("Ally"))), 10);
	TestEqual(TEXT("not itself"), Get(R2, TEXT("Pr"))->PowerUp, 0);

	FState D = Open();
	D.Pieces.Add(Card(TEXT("Du"), 0, 2, 1, 9, ESuit::C, true)); // Inferno Duchess: draw 1
	const int32 Hand = D.Players[0].Hand.Num(), Deck = D.Players[0].Deck.Num();
	const FState D2 = Must(*this, D, FAction::Flip(TEXT("Du"))).State;
	TestEqual(TEXT("one more card in hand"), D2.Players[0].Hand.Num(), Hand + 1);
	TestEqual(TEXT("one fewer in the deck"), D2.Players[0].Deck.Num(), Deck - 1);
	return true;
}

// Round 47 (2026-11-19, the player journey walk: the coach pointed a new player's ATK 3 scout at a SQUIRE of ATK 20): the coach's MOVE OR
// ATTACK never shows an attack it would lose; with a weaker rival in front it shows the attack it wins.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCoachSafeMove, "Warlok.Core.Coach.MoveDemoNeverShowsALosingAttack", FLIP_TEST_FLAGS)
bool FCoachSafeMove::RunTest(const FString&)
{
	using namespace FX;
	FState S = Open();
	S.Current = 0;
	S.Pieces.Add(Plain(TEXT("Scout"), 0, 3, 2, 3, 2));
	S.Pieces.Add(Plain(TEXT("Squire"), 1, 3, 3, 20, 17)); // right in front, on the way to the rival's leader
	const FCoachDemo D = CoachDemo(S, 0, ECoachStep::MoveUnits);
	TestTrue(TEXT("a move is shown"), D.To.X >= 0);
	TestFalse(TEXT("not into the stronger monster"), D.To == FIntPoint(3, 3));
	FState W = Open();
	W.Current = 0;
	W.Pieces.Add(Plain(TEXT("Scout"), 0, 3, 2, 9, 2));
	W.Pieces.Add(Plain(TEXT("Imp"), 1, 3, 3, 3, 2));
	const FCoachDemo DW = CoachDemo(W, 0, ECoachStep::MoveUnits);
	TestTrue(TEXT("the attack it wins"), DW.To == FIntPoint(3, 3));
	FState F = Open();
	F.Current = 0;
	F.Pieces.Add(Plain(TEXT("Scout"), 0, 2, 1, 5, 2));
	const FCoachDemo DF = CoachDemo(F, 0, ECoachStep::MoveUnits);
	TestTrue(TEXT("of two squares as near the rival's leader, the one forward"), DF.To == FIntPoint(2, 2));
	return true;
}

// Round 50 (2026-11-19, the player journey walk: the coach set a MOUNTAIN SHOGUN down at -3): the coach's first summon goes where the monster
// stands strongest, never onto its rival terrain while another square is free.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCoachSummonTerrain, "Warlok.Core.Coach.SummonDemoAvoidsItsRivalTerrain", FLIP_TEST_FLAGS)
bool FCoachSummonTerrain::RunTest(const FString&)
{
	using namespace FX;
	FState S = Open();
	S.Current = 0;
	S.Players[0].Hand = { MakeCard(TEXT("c9"), 9, ESuit::C) }; // clubs: fire, home VOLCANO, rival SEA
	const FCoachDemo Before = CoachDemo(S, 0, ECoachStep::PlayCard);
	if (!TestTrue(TEXT("a square is shown"), Before.To.X >= 0)) { return false; }
	S.Terrain[Before.To.Y][Before.To.X] = ETerrainKind::Sea; // its rival terrain on the square it would have chosen
	const FCoachDemo Moved = CoachDemo(S, 0, ECoachStep::PlayCard);
	TestFalse(TEXT("not onto its rival terrain"), Moved.To == Before.To);
	const FIntPoint Home = Before.To == FIntPoint(2, 1) ? FIntPoint(4, 1) : FIntPoint(2, 1);
	S.Terrain[Home.Y][Home.X] = ETerrainKind::Volcano;
	const FCoachDemo Strong = CoachDemo(S, 0, ECoachStep::PlayCard);
	TestTrue(TEXT("onto its home terrain"), Strong.To == Home);
	return true;
}

} // namespace WarlokFlipEffectsTests

#endif // WITH_DEV_AUTOMATION_TESTS
