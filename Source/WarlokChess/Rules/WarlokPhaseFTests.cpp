// Phase F rules-core tests (Justin's Oct 18 8:07 PM feedback): F4 face-down set + bluffing,
// F5 original power-up / restoration / trap / direct spells (Obsidian "Warlok Chess - Rules" §6),
// under "Warlok.Core.Face.*", "Warlok.Core.Trap.*", "Warlok.Core.Spell.*" and "Warlok.Core.AI.*".
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"
#include "WarlokRails.h"

#define WF_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokPhaseFTests
{
using namespace WarlokCore;
using WarlokCore::ESuit;
using WarlokCore::FCombatOutcome;
using WarlokCore::FEvent;

namespace PF
{
	FCard Cd(const FString& Id, int32 Rank, ESuit Suit) { return MakeCard(Id, Rank, Suit); }

	FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk = 10, int32 Def = 8, EElement El = EElement::None)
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
		P.Element = El;
		return P;
	}

	FPiece Trap(const FString& Id, int32 Owner, int32 X, int32 Y, ESuit Suit)
	{
		FPiece P;
		P.Id = Id;
		P.Owner = Owner;
		P.Kind = EPieceKind::Trap;
		P.X = X;
		P.Y = Y;
		P.Moves = MoveSets::None;
		P.bFaceDown = true;
		P.bHasCard = true;
		P.Card = MakeCard(Id, 13, Suit);
		P.Name = RoyalCardName(P.Card);
		return P;
	}

	FState Hand(const FState& S, int32 P, const TArray<FCard>& H) { FState T = S; T.Players[P].Hand = H; return T; }

	FResult Must(FAutomationTestBase& T, const FState& S, const FAction& A)
	{
		FResult R = ApplyAction(S, A);
		if (!R.Ok()) { T.AddError(FString::Printf(TEXT("%s: %s"), *A.ToString(), *R.Error)); }
		return R;
	}

	FPiece* Get(FState& S, const FString& Id) { return S.Pieces.FindByPredicate([&Id](const FPiece& P) { return P.Id == Id; }); }

	const FEvent* EventOf(const FResult& R, EEventKind K) { return R.Events.FindByPredicate([K](const FEvent& E) { return E.Kind == K; }); }
}
using namespace PF;

// ===================== F4: face-down set =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFaceSet, "Warlok.Core.Face.SetSummonIsHiddenFromTheRival", WF_TEST_FLAGS)
bool FWFFaceSet::RunTest(const FString&)
{
	FState S = Hand(NewGame(3), 0, { Cd(TEXT("a"), 7, ESuit::C) });
	const FAction A = FAction::Summon(TEXT("a"), 3, 1, true, EStance::Def);
	TestEqual(TEXT("trace text"), A.ToString(), FString(TEXT("summon:a@3,1:set:def")));
	TestEqual(TEXT("default text unchanged"), FAction::Summon(TEXT("a"), 3, 1).ToString(), FString(TEXT("summon:a@3,1")));
	S = Must(*this, S, A).State;
	const FPiece* M = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bHasCard && P.Card.Id == TEXT("a"); });
	if (!TestNotNull(TEXT("set"), M)) { return false; }
	TestTrue(TEXT("face-down"), M->bFaceDown);
	TestTrue(TEXT("def stance"), M->Stance == EStance::Def);
	TestTrue(TEXT("hidden from rival"), IsHiddenFrom(*M, 1));
	TestFalse(TEXT("owner sees it"), IsHiddenFrom(*M, 0));
	TestEqual(TEXT("rival guesses atk"), PerceivedAtk(S, *M, 1), HiddenGuessAtk);
	TestEqual(TEXT("rival guesses def"), PerceivedDef(S, *M, 1), HiddenGuessDef);
	TestEqual(TEXT("owner sees real atk"), PerceivedAtk(S, *M, 0), 7);
	TestFalse(TEXT("log hides the name"), S.Log.Last().Contains(M->Name));
	return true;
}

// UX item 4 (Justin, 2026-10-26): "The card must be played in face up attack and switch to defense which uses a move".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFaceUpDef, "Warlok.Core.UX4.FaceUpCardsComeIntoPlayInAttack", WF_TEST_FLAGS)
bool FWFFaceUpDef::RunTest(const FString&)
{
	FState S = Hand(NewGame(3), 0, { Cd(TEXT("a"), 7, ESuit::C) });
	const FResult Up = ApplyAction(S, FAction::Summon(TEXT("a"), 3, 1, false, EStance::Def));
	TestFalse(TEXT("face-up DEF refused"), Up.Ok());
	TestTrue(TEXT("says why"), Up.Error.Contains(TEXT("attack")));
	TestTrue(TEXT("face-up ATK"), ApplyAction(S, FAction::Summon(TEXT("a"), 3, 1)).Ok());
	TestTrue(TEXT("face-down ATK"), ApplyAction(S, FAction::Summon(TEXT("a"), 3, 1, true, EStance::Atk)).Ok());
	TestTrue(TEXT("face-down DEF"), ApplyAction(S, FAction::Summon(TEXT("a"), 3, 1, true, EStance::Def)).Ok());
	return true;
}

// Warlok.Core.Face.MovingRevealsTheCard was retired in playtest 5: a face-down monster now stays hidden while it moves
// (Warlok.Core.PT5.MovingKeepsItHiddenBattlingRevealsIt).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFaceAttacked, "Warlok.Core.Face.AttackedCardFlipsAndFightsWithRealStats", WF_TEST_FLAGS)
bool FWFFaceAttacked::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 10));
	FPiece B = Mon(TEXT("B"), 1, 3, 5, 3, 12);
	B.bFaceDown = true;
	B.Stance = EStance::Def;
	S.Pieces.Add(B);
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5));
	const FEvent* E = EventOf(R, EEventKind::Battle);
	if (!TestNotNull(TEXT("battle"), E)) { return false; }
	TestTrue(TEXT("was hidden"), E->bDefenderWasHidden);
	TestEqual(TEXT("real def used"), E->DefValue, 12);
	TestTrue(TEXT("defending"), E->bDefending);
	FState T = R.State;
	const FPiece* Bt = Get(T, TEXT("B"));
	TestTrue(TEXT("B survives, now face-up"), Bt && !Bt->bFaceDown);
	TestEqual(TEXT("bluff wall costs the attacker 2"), T.Players[0].LP, GStartLP - 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFaceFlip, "Warlok.Core.Face.FlipRevealsTheCard", WF_TEST_FLAGS)
bool FWFFaceFlip::RunTest(const FString&)
{
	FState S = NewGame(1);
	FPiece M = Mon(TEXT("A"), 0, 3, 2);
	M.bFaceDown = true;
	S.Pieces.Add(M);
	FPiece E = Mon(TEXT("E"), 1, 3, 5);
	E.bFaceDown = true;
	S.Pieces.Add(E);
	TestFalse(TEXT("can't flip the rival's"), ApplyAction(S, FAction::Flip(TEXT("E"))).Ok());
	const FResult R = Must(*this, S, FAction::Flip(TEXT("A")));
	TestNotNull(TEXT("reveal event"), EventOf(R, EEventKind::Reveal));
	FState T = R.State;
	TestTrue(TEXT("face-up"), !Get(T, TEXT("A"))->bFaceDown);
	TestFalse(TEXT("free since playtest 5: the move is still there"), Get(T, TEXT("A"))->bActed);
	TestFalse(TEXT("already face-up"), ApplyAction(T, FAction::Flip(TEXT("A"))).Ok());
	TestEqual(TEXT("flip text"), FAction::Flip(TEXT("A")).ToString(), FString(TEXT("flip:A")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFaceFusion, "Warlok.Core.Face.FusionCanBeSet", WF_TEST_FLAGS)
bool FWFFaceFusion::RunTest(const FString&)
{
	FState S = Hand(NewGame(5), 0, { Cd(TEXT("a"), 9, ESuit::H), Cd(TEXT("b"), 9, ESuit::S) });
	S = Must(*this, S, FAction::Fuse({ TEXT("a"), TEXT("b") }, 3, 1, true, EStance::Atk)).State;
	const FPiece* F = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bFusion; });
	TestTrue(TEXT("face-down fusion"), F && F->bFaceDown && F->Stance == EStance::Atk);
	return true;
}

// ===================== F5: traps =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapSet, "Warlok.Core.Trap.SetRules", WF_TEST_FLAGS)
bool FWFTrapSet::RunTest(const FString&)
{
	const FState S0 = Hand(NewGame(3), 0, { Cd(TEXT("k"), 13, ESuit::S), Cd(TEXT("q"), 12, ESuit::H), Cd(TEXT("7"), 7, ESuit::C) });
	TestFalse(TEXT("king can't be summoned"), ApplyAction(S0, FAction::Summon(TEXT("k"), 3, 1)).Ok());
	TestTrue(TEXT("king can't be cast"), ApplyAction(S0, FAction::Spell(TEXT("k"))).Error.Contains(TEXT("trap")));
	TestTrue(TEXT("only kings"), ApplyAction(S0, FAction::SetTrap(TEXT("q"), 3, 1)).Error.Contains(TEXT("Kings")));
	TestTrue(TEXT("next to leader"), ApplyAction(S0, FAction::SetTrap(TEXT("k"), 3, 3)).Error.Contains(TEXT("next to your leader")));
	const FResult R = Must(*this, S0, FAction::SetTrap(TEXT("k"), 3, 1));
	FState S = R.State;
	const FPiece* T = PieceAt(S, 3, 1);
	if (!TestNotNull(TEXT("trap piece"), T)) { return false; }
	TestTrue(TEXT("trap kind"), T->Kind == EPieceKind::Trap);
	TestTrue(TEXT("face-down"), T->bFaceDown);
	TestEqual(TEXT("name"), T->Name, FString(TEXT("Tripwire")));
	TestEqual(TEXT("not a monster"), MonstersOf(S, 0).Num(), 0);
	TestEqual(TEXT("one trap"), TrapsOf(S, 0).Num(), 1);
	TestTrue(TEXT("one card per turn"), ApplyAction(S, FAction::Summon(TEXT("7"), 2, 1)).Error.Contains(TEXT("already played")));
	TestTrue(TEXT("a set trap steps one square (playtest 18)"), ApplyAction(S, FAction::MoveTo(T->Id, 3, 2)).Ok());
	TestEqual(TEXT("trace"), FAction::SetTrap(TEXT("k"), 3, 1).ToString(), FString(TEXT("trap:k@3,1")));
	// Limit 2.
	FState L = Hand(NewGame(3), 0, { Cd(TEXT("k"), 13, ESuit::D) });
	L.Pieces.Add(Trap(TEXT("t1"), 0, 2, 1, ESuit::S));
	L.Pieces.Add(Trap(TEXT("t2"), 0, 4, 1, ESuit::H));
	TestTrue(TEXT("limit"), ApplyAction(L, FAction::SetTrap(TEXT("k"), 3, 1)).Error.Contains(TEXT("traps set")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapLegal, "Warlok.Core.Trap.OwnTrapBlocksEnemyTrapIsAttackable", WF_TEST_FLAGS)
bool FWFTrapLegal::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Trap(TEXT("mine"), 0, 3, 2, ESuit::S));
	S.Pieces.Add(Trap(TEXT("theirs"), 1, 2, 1, ESuit::S)); // playtest 11: an orthogonal neighbour (DotR steps)
	const FPiece A = Mon(TEXT("A"), 0, 3, 1);
	S.Pieces.Add(A);
	bool bMine = false, bTheirsAttack = false;
	for (const FSquare& M : LegalMoves(S, A))
	{
		if (M.X == 3 && M.Y == 2) { bMine = true; }
		if (M.X == 2 && M.Y == 1) { bTheirsAttack = M.bAttack; }
	}
	TestFalse(TEXT("own trap blocks"), bMine);
	TestTrue(TEXT("enemy trap is an attack square"), bTheirsAttack);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapTripWeak, "Warlok.Core.Trap.TripwireDestroysAWeakIntruder", WF_TEST_FLAGS)
bool FWFTrapTripWeak::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 8));
	S.Pieces.Add(Trap(TEXT("T"), 1, 3, 5, ESuit::S));
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5));
	const FEvent* E = EventOf(R, EEventKind::Trap);
	if (!TestNotNull(TEXT("trap event"), E)) { return false; }
	TestTrue(TEXT("intruder destroyed"), E->bAttackerDied);
	FState T = R.State;
	TestNull(TEXT("A gone"), Get(T, TEXT("A")));
	TestNull(TEXT("trap used up"), Get(T, TEXT("T")));
	TestTrue(TEXT("trap to the grave"), T.Players[1].Grave.Num() == 1 && T.Players[1].Grave[0].Rank == 13);
	TestNull(TEXT("square empty"), PieceAt(T, 3, 5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapTripStrong, "Warlok.Core.Trap.TripwireBindsAStrongIntruderForOneTurn", WF_TEST_FLAGS)
bool FWFTrapTripStrong::RunTest(const FString&)
{
	auto MoveErr = [](const FState& S) { return ApplyAction(S, FAction::MoveTo(TEXT("A"), 2, 5)).Error; };
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 20)); // Tripwire destroys ATK <= 18; ATK 20 survives with -6 and bound 1
	S.Pieces.Add(Trap(TEXT("T"), 1, 3, 5, WarlokCore::ESuit::S));
	S = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5)).State;
	const FPiece* A = Get(S, TEXT("A"));
	TestTrue(TEXT("A completes its move"), A && A->X == 3 && A->Y == 5);
	TestEqual(TEXT("A drained by 6"), A ? EffectiveAtk(S, *A) : -1, 14);
	S = Must(*this, S, FAction::EndTurn()).State;
	S = Must(*this, S, FAction::EndTurn()).State;
	TestTrue(TEXT("bound on its next turn"), MoveErr(S).Contains(TEXT("Spellbound")));
	S = Must(*this, S, FAction::EndTurn()).State;
	S = Must(*this, S, FAction::EndTurn()).State;
	TestTrue(TEXT("free the turn after"), MoveErr(S).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapGravity, "Warlok.Core.Trap.GravityWellDrainsAndBindsTwoTurns", WF_TEST_FLAGS)
bool FWFTrapGravity::RunTest(const FString&)
{
	auto MoveErr = [](const FState& S) { return ApplyAction(S, FAction::MoveTo(TEXT("A"), 2, 5)).Error; };
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 10, 8));
	S.Pieces.Add(Trap(TEXT("T"), 1, 3, 5, WarlokCore::ESuit::D));
	S = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5)).State;
	const FPiece* A = Get(S, TEXT("A"));
	if (!TestNotNull(TEXT("A alive"), A)) { return false; }
	TestEqual(TEXT("atk -8"), EffectiveAtk(S, *A), 2);
	TestEqual(TEXT("def -8"), EffectiveDef(S, *A), 0);
	for (int32 i = 0; i < 2; ++i)
	{
		S = Must(*this, S, FAction::EndTurn()).State;
		S = Must(*this, S, FAction::EndTurn()).State;
		TestTrue(TEXT("bound"), MoveErr(S).Contains(TEXT("Spellbound")));
	}
	S = Must(*this, S, FAction::EndTurn()).State;
	S = Must(*this, S, FAction::EndTurn()).State;
	TestTrue(TEXT("free after 2 turns"), MoveErr(S).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapRope, "Warlok.Core.Trap.VelvetRopeCancelsAnAdjacentAttack", WF_TEST_FLAGS)
bool FWFTrapRope::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 20));
	S.Pieces.Add(Mon(TEXT("B"), 1, 3, 5, 5, 4));
	S.Pieces.Add(Trap(TEXT("T"), 1, 4, 5, ESuit::H));
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5));
	const FEvent* E = EventOf(R, EEventKind::Trap);
	if (!TestNotNull(TEXT("trap event"), E)) { return false; }
	TestEqual(TEXT("aimed at B"), E->TargetId, FString(TEXT("B")));
	TestNull(TEXT("no battle"), EventOf(R, EEventKind::Battle));
	FState T = R.State;
	TestNotNull(TEXT("B survives"), Get(T, TEXT("B")));
	const FPiece* A = Get(T, TEXT("A"));
	TestTrue(TEXT("A stays put"), A && A->X == 3 && A->Y == 4);
	TestEqual(TEXT("A bound 2 of its turns"), A ? A->Bound : -1, 3);
	TestEqual(TEXT("no LP change"), T.Players[1].LP, GStartLP);
	TestNull(TEXT("trap used up"), Get(T, TEXT("T")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapMirror, "Warlok.Core.Trap.MirrorAnteDestroysTheAttackerAndGuardsTheLeader", WF_TEST_FLAGS)
bool FWFTrapMirror::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 2, 6, 2500)); // playtest 11: beside the rival leader (DotR steps)
	S.Pieces.Add(Trap(TEXT("T"), 1, 4, 5, ESuit::C)); // next to the rival leader at (3,6)
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 6));
	const FEvent* E = EventOf(R, EEventKind::Trap);
	if (!TestNotNull(TEXT("trap event"), E)) { return false; }
	TestTrue(TEXT("attacker destroyed"), E->bAttackerDied);
	TestNull(TEXT("no direct hit"), EventOf(R, EEventKind::Direct));
	FState T = R.State;
	TestNull(TEXT("A gone"), Get(T, TEXT("A")));
	TestEqual(TEXT("leader LP intact"), T.Players[1].LP, GStartLP);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFTrapFizzle, "Warlok.Core.Trap.GuardTrapSteppedOnDoesNothing", WF_TEST_FLAGS)
bool FWFTrapFizzle::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 7));
	S.Pieces.Add(Trap(TEXT("T"), 1, 3, 5, ESuit::C));
	const FResult R = Must(*this, S, FAction::MoveTo(TEXT("A"), 3, 5));
	const FEvent* E = EventOf(R, EEventKind::Trap);
	TestTrue(TEXT("fizzled"), E && E->bTrapFizzled && !E->bAttackerDied);
	FState T = R.State;
	const FPiece* A = Get(T, TEXT("A"));
	TestTrue(TEXT("A moved in, unbound"), A && A->X == 3 && A->Y == 5 && A->Bound == 0);
	TestNull(TEXT("trap destroyed"), Get(T, TEXT("T")));
	return true;
}

// ===================== F5: spells =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFSpellJack, "Warlok.Core.Spell.PowerUpMatchesElement", WF_TEST_FLAGS)
bool FWFSpellJack::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("W"), 0, 3, 1, 6, 5, SuitElement(WarlokCore::ESuit::H)));
	S.Pieces.Add(Mon(TEXT("N"), 0, 2, 1, 6, 5));
	FState A = Must(*this, Hand(S, 0, { Cd(TEXT("j"), 11, WarlokCore::ESuit::H) }), FAction::Spell(TEXT("j"), TEXT("W"))).State;
	TestEqual(TEXT("match +9"), Get(A, TEXT("W"))->PowerUp, 9);
	TestEqual(TEXT("Tide Surge shifts target tile to Sea"), static_cast<int32>(TerrainAt(A, 3, 1)), static_cast<int32>(ETerrainKind::Sea));
	TestEqual(TEXT("Tide Surge shifts cross north to Sea"), static_cast<int32>(TerrainAt(A, 3, 2)), static_cast<int32>(ETerrainKind::Sea));
	FState B = Must(*this, Hand(S, 0, { Cd(TEXT("j"), 11, WarlokCore::ESuit::H) }), FAction::Spell(TEXT("j"), TEXT("N"))).State;
	TestEqual(TEXT("no match +6"), Get(B, TEXT("N"))->PowerUp, 6);
	TestEqual(TEXT("names"), RoyalCardName(Cd(TEXT("j"), 11, WarlokCore::ESuit::H)), FString(TEXT("Tide Surge")));
	TestFalse(TEXT("needs own monster"), ApplyAction(Hand(S, 0, { Cd(TEXT("j"), 11, WarlokCore::ESuit::H) }), FAction::Spell(TEXT("j"))).Ok());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFSpellQueens, "Warlok.Core.Spell.QueensRestore", WF_TEST_FLAGS)
bool FWFSpellQueens::RunTest(const FString&)
{
	FState S = NewGame(1);
	S.Players[0].LP = 50;
	FPiece Mine = Mon(TEXT("M"), 0, 3, 1);
	Mine.Bound = 2;
	Mine.bActed = true;
	S.Pieces.Add(Mine);
	FPiece Hid = Mon(TEXT("H"), 1, 3, 5);
	Hid.bFaceDown = true;
	S.Pieces.Add(Hid);
	S.Pieces.Add(Trap(TEXT("T"), 1, 2, 5, WarlokCore::ESuit::S));
	S.Pieces.Add(Trap(TEXT("CT"), 1, 3, 2, WarlokCore::ESuit::S)); // inside center 3x3: Tectonic Wall clears it
	auto Cast = [&](WarlokCore::ESuit Suit) { return Must(*this, Hand(S, 0, { Cd(TEXT("q"), 12, Suit) }), FAction::Spell(TEXT("q"))).State; };
	FState H = Cast(WarlokCore::ESuit::H);
	TestEqual(TEXT("High Tide +12"), H.Players[0].LP, 62);
	TestEqual(TEXT("High Tide allies +4"), Get(H, TEXT("M"))->PowerUp, 4);
	TestEqual(TEXT("High Tide shifts center to Sea"), static_cast<int32>(TerrainAt(H, 3, 2)), static_cast<int32>(ETerrainKind::Sea));
	FState D = Cast(WarlokCore::ESuit::D);
	TestEqual(TEXT("Tectonic Wall +5 DEF"), EffectiveDef(D, *Get(D, TEXT("M"))), 13);
	TestEqual(TEXT("Tectonic Wall shifts center to Wasteland"), static_cast<int32>(TerrainAt(D, 3, 2)), static_cast<int32>(ETerrainKind::Wasteland));
	TestNull(TEXT("Tectonic Wall clears center enemy traps"), Get(D, TEXT("CT")));
	FState Sp = Cast(WarlokCore::ESuit::S);
	TestFalse(TEXT("Tempest Shift reveals monsters"), Get(Sp, TEXT("H"))->bFaceDown);
	TestTrue(TEXT("traps stay hidden"), Get(Sp, TEXT("T"))->bFaceDown);
	TestEqual(TEXT("Tempest Shift draws 1 card"), Sp.Players[0].Hand.Num(), 1);
	TestEqual(TEXT("Tempest Shift shifts center to Mountain"), static_cast<int32>(TerrainAt(Sp, 3, 2)), static_cast<int32>(ETerrainKind::Mountain));
	FState C = Cast(WarlokCore::ESuit::C);
	TestEqual(TEXT("Volcanic Surge frees"), Get(C, TEXT("M"))->Bound, 0);
	TestFalse(TEXT("Volcanic Surge readies strongest acted ally"), Get(C, TEXT("M"))->bActed);
	TestEqual(TEXT("Volcanic Surge burns rival 6"), C.Players[1].LP, GStartLP - 6);
	TestEqual(TEXT("Volcanic Surge shifts center to Volcano"), static_cast<int32>(TerrainAt(C, 3, 2)), static_cast<int32>(ETerrainKind::Volcano));
	FState Cap = S;
	Cap.Players[0].LP = 95;
	Cap = Must(*this, Hand(Cap, 0, { Cd(TEXT("q"), 12, WarlokCore::ESuit::H) }), FAction::Spell(TEXT("q"))).State;
	TestEqual(TEXT("capped at the 100 you started on"), Cap.Players[0].LP, GStartLP);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFSpellAces, "Warlok.Core.Spell.AcesStrike", WF_TEST_FLAGS)
bool FWFSpellAces::RunTest(const FString&)
{
	FState Empty = NewGame(1);
	// Playtest 4 (Justin, 2026-10-23): with no target they still resolve, with no effect (Warlok.Core.PT4.*).
	for (const WarlokCore::ESuit Su : { WarlokCore::ESuit::H, WarlokCore::ESuit::D, WarlokCore::ESuit::C })
	{
		const FResult R = ApplyAction(Hand(Empty, 0, { Cd(TEXT("a"), 14, Su) }), FAction::Spell(TEXT("a")));
		TestTrue(TEXT("no target: no effect"), R.Ok() && EventOf(R, EEventKind::Spell) && EventOf(R, EEventKind::Spell)->bNoEffect);
	}
	FState S = NewGame(1);
	S.Pieces.Add(Mon(TEXT("Ally"), 0, 3, 1, 8));
	S.Pieces.Add(Mon(TEXT("Big"), 1, 3, 5, 15));
	S.Pieces.Add(Mon(TEXT("Small"), 1, 2, 5, 4));
	FPiece Hid = Mon(TEXT("Hid"), 1, 4, 5, 20);
	Hid.bFaceDown = true;
	S.Pieces.Add(Hid);
	auto Cast = [&](WarlokCore::ESuit Suit) { return Must(*this, Hand(S, 0, { Cd(TEXT("a"), 14, Suit) }), FAction::Spell(TEXT("a"))); };
	FResult Gale = Cast(WarlokCore::ESuit::S);
	TestEqual(TEXT("Gale Strike 12"), Gale.State.Players[1].LP, GStartLP - 12);
	TestEqual(TEXT("Gale Strike allies +4 ATK"), Get(Gale.State, TEXT("Ally"))->PowerUp, 4);
	FResult Nova = Cast(WarlokCore::ESuit::C);
	TestEqual(TEXT("Inferno Nova 5 x 3"), Nova.State.Players[1].LP, GStartLP - 15);
	TestEqual(TEXT("event damage"), Nova.Events[0].Damage[1], 15);
	TestEqual(TEXT("Inferno Nova shifts foe tile to Volcano"), static_cast<int32>(TerrainAt(Nova.State, 3, 5)), static_cast<int32>(ETerrainKind::Volcano));
	FState Rupture = Cast(WarlokCore::ESuit::D).State;
	TestNull(TEXT("Rupture destroys the strongest foe (20)"), Get(Rupture, TEXT("Hid")));
	TestNotNull(TEXT("weak foe remains"), Get(Rupture, TEXT("Small")));
	TestEqual(TEXT("Rupture turns tile to Wasteland"), static_cast<int32>(TerrainAt(Rupture, 4, 5)), static_cast<int32>(ETerrainKind::Wasteland));
	TestEqual(TEXT("one destroyed"), MonstersOf(Rupture, 1).Num(), 2);
	FState Maelstrom = Cast(WarlokCore::ESuit::H).State;
	TestEqual(TEXT("Maelstrom binds strongest known (not hidden 20) for 1 turn"), Get(Maelstrom, TEXT("Big"))->Bound, 1);
	TestEqual(TEXT("Maelstrom drains -6"), Get(Maelstrom, TEXT("Big"))->PowerUp, -6);
	TestEqual(TEXT("Maelstrom shifts Sea cross"), static_cast<int32>(TerrainAt(Maelstrom, 3, 5)), static_cast<int32>(ETerrainKind::Sea));
	TestEqual(TEXT("hidden untouched"), Get(Maelstrom, TEXT("Hid"))->Bound, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFRoyalNames, "Warlok.Core.Spell.SixteenOriginalRoyals", WF_TEST_FLAGS)
bool FWFRoyalNames::RunTest(const FString&)
{
	TSet<FString> Names;
	for (int32 Rank = 11; Rank <= 14; ++Rank)
	{
		for (ESuit Suit : { ESuit::S, ESuit::H, ESuit::D, ESuit::C })
		{
			const FCard C = MakeCard(TEXT("r"), Rank, Suit);
			TestFalse(TEXT("name"), RoyalCardName(C).IsEmpty());
			TestFalse(TEXT("text"), RoyalCardText(C).IsEmpty());
			Names.Add(RoyalCardName(C));
			TestEqual(TEXT("kings are traps"), IsTrapCard(C), Rank == 13);
		}
	}
	TestEqual(TEXT("16 distinct"), Names.Num(), 16);
	TestTrue(TEXT("entry"), TrapKindOf(MakeCard(TEXT("k"), 13, ESuit::D)) == ETrapKind::Entry);
	TestTrue(TEXT("guard"), TrapKindOf(MakeCard(TEXT("k"), 13, ESuit::H)) == ETrapKind::Guard);
	return true;
}

// ===================== AI =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFAIHidden, "Warlok.Core.AI.AttacksAHiddenCardOnItsGuess", WF_TEST_FLAGS)
bool FWFAIHidden::RunTest(const FString&)
{
	FState S = Hand(NewGame(1), 0, {});
	S.Pieces.Add(Mon(TEXT("A"), 0, 3, 4, 7));
	FPiece B = Mon(TEXT("B"), 1, 3, 5, 1, 20);
	B.bFaceDown = true;
	B.Stance = EStance::Def;
	S.Pieces.Add(B);
	const FAction A = AINextAction(S);
	TestEqual(TEXT("AI attacks the face-down wall (guess DEF 5)"), A.ToString(), FString(TEXT("move:A@3,5")));
	FState Seen = S;
	Get(Seen, TEXT("B"))->bFaceDown = false;
	TestTrue(TEXT("face-up 20 DEF is left alone"), AINextAction(Seen).ToString() != FString(TEXT("move:A@3,5")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFAIBluff, "Warlok.Core.AI.SetsFaceDownAndTraps", WF_TEST_FLAGS)
bool FWFAIBluff::RunTest(const FString&)
{
	int32 Sets = 0, Summons = 0, Traps = 0, Triggers = 0, Flips = 0;
	for (uint32 Seed = 1; Seed <= 20; ++Seed)
	{
		FState S = NewGame(Seed);
		for (int32 Step = 0; Step < 4000 && !S.IsOver(); ++Step)
		{
			const FAction A = AINextAction(S);
			FResult R = ApplyAction(S, A);
			if (!R.Ok()) { R = ApplyAction(S, FAction::EndTurn()); }
			else
			{
				if (A.Type == EActionType::Summon || A.Type == EActionType::Fuse) { ++Summons; Sets += A.bFaceDown ? 1 : 0; }
				if (A.Type == EActionType::SetTrap) { ++Traps; }
				for (const FEvent& E : R.Events) { Triggers += E.Kind == EEventKind::Trap ? 1 : 0; Flips += E.Kind == EEventKind::Reveal ? 1 : 0; }
			}
			S = MoveTemp(R.State);
		}
	}
	AddInfo(FString::Printf(TEXT("WARLOK_BLUFF summons=%d set=%d traps=%d triggered=%d"), Summons, Sets, Traps, Triggers));
	TestTrue(TEXT("some face-down"), Sets > 0);
	TestTrue(TEXT("mostly face-up"), Sets * 2 < Summons);
	TestTrue(TEXT("sets traps"), Traps > 0);
	TestTrue(TEXT("traps trigger"), Triggers > 0);
	const int32 Old = GAIBluffPercent;
	GAIBluffPercent = 0;
	int32 SetsOff = 0;
	FState S = NewGame(3);
	for (int32 Step = 0; Step < 4000 && !S.IsOver(); ++Step)
	{
		const FAction A = AINextAction(S);
		SetsOff += A.bFaceDown ? 1 : 0;
		FResult R = ApplyAction(S, A);
		S = R.Ok() ? MoveTemp(R.State) : ApplyAction(S, FAction::EndTurn()).State;
	}
	GAIBluffPercent = Old;
	TestEqual(TEXT("0% = never"), SetsOff, 0);
	return true;
}

namespace PF
{
	/** What stands round P's leader: its own units by kind, the rival's, Labyrinth and the board's edge. */
	FString RingOf(const FState& S, int32 P)
	{
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return TEXT("no leader"); }
		int32 Atk = 0, Def = 0, Set = 0, Card = 0, Rival = 0, Wall = 0, Edge = 0;
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				const int32 X = L->X + Dx, Y = L->Y + Dy;
				if (!Dx && !Dy) { continue; }
				if (!InBounds(X, Y)) { ++Edge; continue; }
				if (TerrainAt(S, X, Y) == ETerrainKind::Wall) { ++Wall; continue; }
				const FPiece* Q = PieceAt(S, X, Y);
				if (!Q) { continue; }
				if (Q->Owner != P) { ++Rival; }
				else if (Q->Kind != EPieceKind::Monster) { ++Card; }
				else if (Q->Stance == EStance::Def) { ++(Q->bFaceDown ? Set : Def); }
				else { ++Atk; }
			}
		}
		return FString::Printf(TEXT("leader %d,%d: own atk %d def %d set %d card %d, rival %d, wall %d, edge %d"), L->X, L->Y, Atk, Def, Set, Card, Rival, Wall, Edge);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFAIRoom, "Warlok.Core.AI.KeepsItsLeaderRoom", WF_TEST_FLAGS)
bool FWFAIRoom::RunTest(const FString&)
{
	// Oct 30 2026: the AI keeps room round its leader (GAIKeepFree). Every map, seeds 1-20, AI vs AI, keeping room and not: how
	// the duels end, and what stood round each leader that was surrounded (only the rival's units, Labyrinth and the edge count).
	struct FTally
	{
		int32 Games = 0, P0 = 0, P1 = 0, Draws = 0, Lp = 0, Mates = 0, TurnLimit = 0, DeckOut = 0, Turns = 0;
		int32 Plays = 0, Traps = 0, LeaderMoves = 0, LpLost = 0;
		TArray<FString> Notes;
	};
	auto Run = [](int32 Keep, bool bNotes)
	{
		FTally T;
		const int32 Was = GAIKeepFree;
		GAIKeepFree = Keep;
		for (int32 m = 0; m < NumMaps(); ++m)
		{
			for (uint32 Seed = 1; Seed <= 20; ++Seed)
			{
				FState Last;
				TArray<FString> Trace;
				const FSimSummary Sum = SimulateAIGame(Seed, GetMapByIndex(m).Id, &Trace, [&Last](const FState& St) { Last = St; });
				++T.Games;
				T.Turns += Sum.Turn;
				Sum.Winner == 0 ? ++T.P0 : Sum.Winner == 1 ? ++T.P1 : ++T.Draws;
				T.Lp += Sum.Reason == EWinReason::LP ? 1 : 0;
				T.TurnLimit += Sum.Reason == EWinReason::TurnLimit ? 1 : 0;
				T.DeckOut += Sum.Reason == EWinReason::DeckOut ? 1 : 0;
				T.LpLost += 2 * GStartLP - Sum.LP0 - Sum.LP1;
				for (const FString& A : Trace)
				{
					T.Plays += A.StartsWith(TEXT("summon:")) || A.StartsWith(TEXT("fuse:")) ? 1 : 0;
					T.Traps += A.StartsWith(TEXT("trap:")) ? 1 : 0;
					T.LeaderMoves += A.StartsWith(TEXT("move:L")) ? 1 : 0;
				}
				if (Sum.Reason != EWinReason::Checkmate || (Sum.Winner != 0 && Sum.Winner != 1)) { continue; }
				++T.Mates;
				const int32 Loser = 1 - Sum.Winner;
				if (bNotes && T.Notes.Num() < 12)
				{
					const int32 From = FMath::Max(0, Trace.Num() - 10);
					T.Notes.Add(FString::Printf(TEXT("%s seed %u turn %d, p%d: %s; last: %s"), GetMapByIndex(m).Id, Seed, Sum.Turn,
						Loser, *PF::RingOf(Last, Loser), *FString::Join(TArrayView<const FString>(Trace.GetData() + From, Trace.Num() - From), TEXT(" "))));
				}
			}
		}
		GAIKeepFree = Was;
		return T;
	};
	const FTally Off = Run(0, false);
	const FTally On = Run(GAIKeepFree, true);
	for (const FTally* T : { &Off, &On })
	{
		const double G = FMath::Max(1.0, double(T->Games));
		AddInfo(FString::Printf(TEXT("WARLOK_AI_ROOM keep=%d games=%d p0=%d p1=%d draw=%d ends: lp %d surrounded %d turn limit %d deck out %d; ")
			TEXT("avgTurn=%.1f, a game: %.1f summons, %.1f traps, %.1f leader moves, %.0f LP lost"),
			T == &Off ? 0 : GAIKeepFree, T->Games, T->P0, T->P1, T->Draws, T->Lp, T->Mates, T->TurnLimit, T->DeckOut,
			T->Turns / G, T->Plays / G, T->Traps / G, T->LeaderMoves / G, T->LpLost / G));
	}
	for (const FString& N : On.Notes) { AddInfo(TEXT("WARLOK_AI_ROOM surrounded: ") + N); }
	// Oct 30 (own units never wall a leader in): keep 1, none of 200; keep 0, 3. (Under the morning's rule, where they did, the
	// old AI lost 99 of the 200, 96 of them to its own units.)
	TestTrue(TEXT("keeping room, the AI is surrounded at most once in 50 games"), On.Mates * 50 <= On.Games);
	return true;
}

// ===================== Field fusion (Justin 2026-10-21) =====================
namespace PF
{
	FPiece Num(const FString& Id, int32 Owner, int32 X, int32 Y, const FCard& C)
	{
		FPiece P = Mon(Id, Owner, X, Y);
		P.bHasCard = true;
		P.Card = C;
		return P;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFieldFusion, "Warlok.Core.Fusion.PlayOntoYourMonsterFuses", WF_TEST_FLAGS)
bool FWFFieldFusion::RunTest(const FString&)
{
	FState S = NewGame(7);
	S.Pieces.Add(Num(TEXT("H"), 0, 3, 1, Cd(TEXT("h"), 7, ESuit::H)));
	S = Hand(S, 0, { Cd(TEXT("a"), 7, ESuit::S), Cd(TEXT("b"), 7, ESuit::D), Cd(TEXT("c"), 7, ESuit::C), Cd(TEXT("n"), 9, ESuit::C) });
	const int32 Field = MonstersOf(S, 0).Num();
	FResult R = Must(*this, S, FAction::Summon(TEXT("a"), 3, 1));
	const FPiece* F = PieceAt(R.State, 3, 1);
	TestTrue(TEXT("host replaced by a pair fusion"), F && F->bFusion && F->FusionHand == EHand::Pair && F->FusionCards.Num() == 2 && F->Id != TEXT("H"));
	TestEqual(TEXT("field count unchanged"), MonstersOf(R.State, 0).Num(), Field);
	TestEqual(TEXT("host card + new card in grave"), R.State.Players[0].Grave.Num(), 2);
	const FEvent* E = EventOf(R, EEventKind::Fusion);
	TestTrue(TEXT("fusion event names the host"), E && E->OtherId == TEXT("H"));
	TestTrue(TEXT("one card per turn"), R.State.Players[0].bCardPlayed);
	// Chain: next turn, two more 7s onto the pair -> four of a kind.
	FState T = R.State;
	T.Players[0].bCardPlayed = false;
	FResult R2 = Must(*this, T, FAction::Fuse({ TEXT("b"), TEXT("c") }, 3, 1));
	const FPiece* F2 = PieceAt(R2.State, 3, 1);
	TestTrue(TEXT("chained to Four"), F2 && F2->FusionHand == EHand::Four && F2->FusionCards.Num() == 4);
	// DotR: a card that breaks the hand fails the fusion and is played instead (the 9 replaces the pair).
	FResult Bad = ApplyAction(T, FAction::Summon(TEXT("n"), 3, 1));
	const FPiece* N = Bad.Ok() ? PieceAt(Bad.State, 3, 1) : nullptr;
	TestTrue(TEXT("7+7+9 fails: the 9 is summoned there"), N && !N->bFusion && N->Card.Id == TEXT("n"));
	TestTrue(TEXT("marked failed"), Bad.Events.ContainsByPredicate([](const FEvent& E) { return E.bFusionFailed; }));
	// A bundle onto a host that makes no hand: the bundle's first card replaces the host, the rest is lost (playtest 26).
	FState U = R.State;
	U.Players[0].bCardPlayed = false;
	U = Hand(U, 0, { Cd(TEXT("x"), 2, ESuit::D), Cd(TEXT("y"), 9, ESuit::S) });
	FResult Bun = ApplyAction(U, FAction::Fuse({ TEXT("y"), TEXT("x") }, 3, 1));
	const FPiece* Y = Bun.Ok() ? PieceAt(Bun.State, 3, 1) : nullptr;
	TestTrue(TEXT("7 7 + 9 2 fails: the 9 (first) is played"), Y && Y->Card.Id == TEXT("y"));
	TestTrue(TEXT("the 2 is lost"), Bun.State.Players[0].Grave.ContainsByPredicate([](const FCard& C) { return C.Id == TEXT("x"); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFFieldFusionWhere, "Warlok.Core.Fusion.OnlyYourMonstersNextToYourLeader", WF_TEST_FLAGS)
bool FWFFieldFusionWhere::RunTest(const FString&)
{
	FState S = NewGame(7);
	S.Pieces.Add(Num(TEXT("Far"), 0, 3, 3, Cd(TEXT("f"), 7, ESuit::H)));
	S.Pieces.Add(Num(TEXT("Foe"), 1, 2, 1, Cd(TEXT("e"), 7, ESuit::D)));
	S = Hand(S, 0, { Cd(TEXT("a"), 7, ESuit::S), Cd(TEXT("j"), 11, ESuit::S) });
	TestFalse(TEXT("not next to the leader"), ApplyAction(S, FAction::Summon(TEXT("a"), 3, 3)).Ok());
	TestFalse(TEXT("not onto the rival's monster"), ApplyAction(S, FAction::Summon(TEXT("a"), 2, 1)).Ok());
	// A lone J on a 7 makes no hand: the J is played -- a power-up for that monster (DotR equips succeed).
	S.Pieces.Add(Num(TEXT("H"), 0, 4, 1, Cd(TEXT("h"), 7, ESuit::C)));
	FResult Jr = ApplyAction(S, FAction::Summon(TEXT("j"), 4, 1));
	FPiece* Hp = Jr.Ok() ? Get(Jr.State, TEXT("H")) : nullptr;
	TestTrue(TEXT("J on a 7: the 7 stays and is powered up"), Hp && Hp->PowerUp > 0 && !Hp->bFusion);
	TestTrue(TEXT("J power-up targets it"), ApplyAction(S, FAction::Spell(TEXT("j"), TEXT("H"))).Ok());
	// Playtest 26: a failed stack plays its first card, so the J goes first here.
	TestFalse(TEXT("a J with no monster under it cannot be played"), ApplyAction(S, FAction::Fuse({ TEXT("j"), TEXT("a") }, 2, 0)).Ok());
	return true;
}

// ===================== Overnight Overhaul: Fusion Bursts, Conquest, Crush, Balatro Synergy & Grave Reshuffle =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulBursts, "Warlok.Core.Overhaul.FusionBurstsShiftTerrainAndMomentum", WF_TEST_FLAGS)
bool FWFOverhaulBursts::RunTest(const FString&)
{
	// Pair awakens a plain tile to Mountain.
	FState S = NewGame(1, TEXT("crossroads"));
	S.Terrain[1][3] = ETerrainKind::Normal;
	S = Hand(S, 0, { Cd(TEXT("a"), 7, WarlokCore::ESuit::H), Cd(TEXT("b"), 7, WarlokCore::ESuit::D) });
	FResult RPair = Must(*this, S, FAction::Fuse({ TEXT("a"), TEXT("b") }, 3, 1));
	TestEqual(TEXT("Pair awakens plain tile to Mountain"), static_cast<int32>(TerrainAt(RPair.State, 3, 1)), static_cast<int32>(ETerrainKind::Mountain));

	// Straight shifts Mountain cross + burns 8 rival chips.
	FState SS = NewGame(2, TEXT("crossroads"));
	SS = Hand(SS, 0, {
		Cd(TEXT("s1"), 4, WarlokCore::ESuit::S), Cd(TEXT("s2"), 5, WarlokCore::ESuit::H),
		Cd(TEXT("s3"), 6, WarlokCore::ESuit::D), Cd(TEXT("s4"), 7, WarlokCore::ESuit::C), Cd(TEXT("s5"), 8, WarlokCore::ESuit::S) });
	FResult RStr = Must(*this, SS, FAction::Fuse({ TEXT("s1"), TEXT("s2"), TEXT("s3"), TEXT("s4"), TEXT("s5") }, 3, 1));
	TestEqual(TEXT("Straight burns 8 rival chips"), RStr.State.Players[1].LP, GStartLP - 8);
	TestEqual(TEXT("Straight shifts center tile to Mountain"), static_cast<int32>(TerrainAt(RStr.State, 3, 1)), static_cast<int32>(ETerrainKind::Mountain));
	TestEqual(TEXT("Straight shifts north tile to Mountain"), static_cast<int32>(TerrainAt(RStr.State, 3, 2)), static_cast<int32>(ETerrainKind::Mountain));

	// Flush shifts 3x3 Sea + draws 1 card.
	FState SF = NewGame(3, TEXT("crossroads"));
	SF = Hand(SF, 0, {
		Cd(TEXT("f1"), 2, WarlokCore::ESuit::H), Cd(TEXT("f2"), 4, WarlokCore::ESuit::H),
		Cd(TEXT("f3"), 7, WarlokCore::ESuit::H), Cd(TEXT("f4"), 9, WarlokCore::ESuit::H), Cd(TEXT("f5"), 11, WarlokCore::ESuit::H) });
	FResult RFl = Must(*this, SF, FAction::Fuse({ TEXT("f1"), TEXT("f2"), TEXT("f3"), TEXT("f4"), TEXT("f5") }, 3, 1));
	TestEqual(TEXT("Flush shifts 3x3 zone to Sea"), static_cast<int32>(TerrainAt(RFl.State, 2, 2)), static_cast<int32>(ETerrainKind::Sea));
	TestEqual(TEXT("Flush draws 1 replacement card"), RFl.State.Players[0].Hand.Num(), 1);

	// Full House shifts 3x3 Volcano + grants other allies +5 ATK/DEF.
	FState SFH = NewGame(4, TEXT("crossroads"));
	SFH.Pieces.Add(Mon(TEXT("Wing"), 0, 2, 0, 8));
	SFH = Hand(SFH, 0, {
		Cd(TEXT("h1"), 9, WarlokCore::ESuit::S), Cd(TEXT("h2"), 9, WarlokCore::ESuit::H), Cd(TEXT("h3"), 9, WarlokCore::ESuit::D),
		Cd(TEXT("h4"), 5, WarlokCore::ESuit::C), Cd(TEXT("h5"), 5, WarlokCore::ESuit::S) });
	FResult RFH = Must(*this, SFH, FAction::Fuse({ TEXT("h1"), TEXT("h2"), TEXT("h3"), TEXT("h4"), TEXT("h5") }, 3, 1));
	TestEqual(TEXT("Full House shifts 3x3 zone to Volcano"), static_cast<int32>(TerrainAt(RFH.State, 4, 2)), static_cast<int32>(ETerrainKind::Volcano));
	TestEqual(TEXT("Full House buffs other ally +5"), Get(RFH.State, TEXT("Wing"))->PowerUp, 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulConquestCrush, "Warlok.Core.Overhaul.BattleConquestAndCrushHazard", WF_TEST_FLAGS)
bool FWFOverhaulConquestCrush::RunTest(const FString&)
{
	// Battle Conquest: victorious elemental monster claims the tile to its home terrain & earns +2 PowerUp.
	FState S = NewGame(5, TEXT("crossroads"));
	S.Terrain[3][2] = ETerrainKind::Normal;
	S.Pieces.Add(Mon(TEXT("FireA"), 0, 2, 2, 16, 12, EElement::Fire));
	S.Pieces.Add(Mon(TEXT("Foe"), 1, 2, 3, 10, 8, EElement::None));
	FState After = Must(*this, S, FAction::MoveTo(TEXT("FireA"), 2, 3)).State;
	const FPiece* Victor = Get(After, TEXT("FireA"));
	TestTrue(TEXT("victor moved in"), Victor && Victor->X == 2 && Victor->Y == 3);
	TestEqual(TEXT("Battle Conquest turns tile to Volcano"), static_cast<int32>(TerrainAt(After, 2, 3)), static_cast<int32>(ETerrainKind::Volcano));
	TestEqual(TEXT("Battle Trophy grants +2 PowerUp"), Victor ? Victor->PowerUp : 0, 2);

	// Crush hazard: monsters with EffectiveAtk >= 25 shatter on entry; smaller monsters pass safely.
	FState C = NewGame(6, TEXT("terrain-trial"));
	C.Terrain[2][3] = ETerrainKind::Crush;
	C.Pieces.Add(Mon(TEXT("Giant"), 0, 3, 1, 28, 22));
	C.Pieces.Add(Mon(TEXT("Scout"), 0, 2, 2, 10, 8));
	FState C1 = Must(*this, C, FAction::MoveTo(TEXT("Giant"), 3, 2)).State;
	TestNull(TEXT("ATK >= 25 shattered by Crush"), Get(C1, TEXT("Giant")));
	FState C2 = Must(*this, C, FAction::MoveTo(TEXT("Scout"), 3, 2)).State;
	TestNotNull(TEXT("ATK < 25 survives Crush"), Get(C2, TEXT("Scout")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulBalatroDraw, "Warlok.Core.Overhaul.BalatroSynergyHandAndGraveReshuffle", WF_TEST_FLAGS)
bool FWFOverhaulBalatroDraw::RunTest(const FString&)
{
	// Across 200 seeded starts, Player 0's 7-card hand + synergy draw produces a real poker fusion >= 90% of the time,
	// while conserving all 52 deck cards.
	int32 WithFusion = 0;
	for (uint32 Seed = 1; Seed <= 200; ++Seed)
	{
		const FState S = NewGame(Seed);
		TestEqual(TEXT("52 cards conserved"), S.Players[0].Hand.Num() + S.Players[0].Deck.Num(), 52);
		TestEqual(TEXT("7-card opening hand"), S.Players[0].Hand.Num(), GHandSize);
		bool bHasFusion = false;
		const TArray<FCard>& H = S.Players[0].Hand;
		const int32 N = FMath::Min(H.Num(), 10);
		TArray<FCard> Sub;
		for (uint32 Mask = 1; Mask < (1u << N) && !bHasFusion; ++Mask)
		{
			const int32 Bits = static_cast<int32>(FPlatformMath::CountBits(Mask));
			if (Bits < 2 || Bits > 5) { continue; }
			Sub.Reset();
			for (int32 i = 0; i < N; ++i) { if (Mask & (1u << i)) { Sub.Add(H[i]); } }
			EHand Cat = EHand::High;
			if (FusionCategory(Sub, Cat)) { bHasFusion = true; }
		}
		if (bHasFusion) { ++WithFusion; }
	}
	TestTrue(*FString::Printf(TEXT("Balatro synergy hand has fusion >= 90%% (%d/200)"), WithFusion), WithFusion >= 180);

	// Grave auto-reshuffle when deck runs empty on turn start.
	FState G = NewGame(11);
	G.Players[0].Grave = G.Players[0].Deck;
	G.Players[0].Deck.Reset();
	G.Players[0].Hand.SetNum(2);
	G = Must(*this, G, FAction::EndTurn()).State;
	G = Must(*this, G, FAction::EndTurn()).State;
	TestFalse(TEXT("grave reshuffle prevents deck-out"), G.IsOver());
	TestEqual(TEXT("hand refilled back to 7 from reshuffled grave"), G.Players[0].Hand.Num(), GHandSize);
	TestTrue(TEXT("remaining reshuffled cards sit in deck"), G.Players[0].Deck.Num() > 0 && G.Players[0].Grave.Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulCombatPreview, "Warlok.Core.Overhaul.CombatMovePreviewCoversAllOutcomes", WF_TEST_FLAGS)
bool FWFOverhaulCombatPreview::RunTest(const FString&)
{
	FState S = NewGame(1, TEXT("crossroads"));
	// Place Fire monster on plain (2,2), rival weak monster on plain (2,3), strong monster on (1,2), hidden on (3,2).
	S.Terrain[2][2] = ETerrainKind::Normal;
	S.Terrain[3][2] = ETerrainKind::Normal;
	S.Terrain[2][1] = ETerrainKind::Normal;
	S.Terrain[2][3] = ETerrainKind::Normal;
	S.Pieces.Add(Mon(TEXT("A"), 0, 2, 2, 16, 12, EElement::Fire));
	S.Pieces.Add(Mon(TEXT("Weak"), 1, 2, 3, 10, 8));
	S.Pieces.Add(Mon(TEXT("Strong"), 1, 1, 2, 20, 16));
	FPiece Hid = Mon(TEXT("Hid"), 1, 3, 2, 12, 10);
	Hid.bFaceDown = true;
	S.Pieces.Add(Hid);

	// Win + Battle Conquest onto Normal tile.
	const FMovePreview Win = PreviewMove(S, TEXT("A"), 2, 3, TEXT("Hana"));
	TestEqual(TEXT("win outcome"), static_cast<int32>(Win.Outcome), static_cast<int32>(EMoveOutcome::Win));
	TestEqual(TEXT("win chip delta"), Win.ChipDelta, 6);
	TestTrue(TEXT("conquers Volcano"), Win.bConquers && Win.Bottom.Contains(TEXT("CONQUER VOLCANO")));

	// Lose vs Strong.
	const FMovePreview Lose = PreviewMove(S, TEXT("A"), 1, 2, TEXT("Hana"));
	TestEqual(TEXT("lose outcome"), static_cast<int32>(Lose.Outcome), static_cast<int32>(EMoveOutcome::Lose));
	TestEqual(TEXT("lose chip delta"), Lose.ChipDelta, -4);

	// Hidden foe.
	const FMovePreview H = PreviewMove(S, TEXT("A"), 3, 2, TEXT("Hana"));
	TestEqual(TEXT("hidden outcome"), static_cast<int32>(H.Outcome), static_cast<int32>(EMoveOutcome::Hidden));

	// Lethal direct hit on rival leader.
	S.Players[1].LP = 15;
	S.Pieces.Add(Mon(TEXT("Finisher"), 0, 3, 5, 18, 12));
	const FMovePreview Lethal = PreviewMove(S, TEXT("Finisher"), 3, 6, TEXT("Hana"));
	TestEqual(TEXT("lethal outcome"), static_cast<int32>(Lethal.Outcome), static_cast<int32>(EMoveOutcome::Lethal));
	TestTrue(TEXT("lethal headline"), Lethal.Top.Contains(TEXT("LETHAL HIT!")));

	// Crush danger for giant monster (ATK >= 25).
	S.Terrain[4][4] = ETerrainKind::Crush;
	S.Pieces.Add(Mon(TEXT("Giant"), 0, 4, 3, 28, 22));
	const FMovePreview Crush = PreviewMove(S, TEXT("Giant"), 4, 4, TEXT("Hana"));
	TestEqual(TEXT("crush danger outcome"), static_cast<int32>(Crush.Outcome), static_cast<int32>(EMoveOutcome::CrushDanger));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulShiftPreview, "Warlok.Core.Overhaul.TerrainShiftPreviewMatchesSpellsAndFusions", WF_TEST_FLAGS)
bool FWFOverhaulShiftPreview::RunTest(const FString&)
{
	FState S = NewGame(2, TEXT("crossroads"));
	S.Pieces.Add(Mon(TEXT("Ally"), 0, 3, 1, 10, 8, EElement::Wind));
	S.Pieces.Add(Mon(TEXT("Foe1"), 1, 2, 5, 14, 10));
	S.Pieces.Add(Mon(TEXT("Foe2"), 1, 4, 5, 9, 8));
	S = Hand(S, 0, {
		Cd(TEXT("js"), 11, WarlokCore::ESuit::S),
		Cd(TEXT("qc"), 12, WarlokCore::ESuit::C),
		Cd(TEXT("ah"), 14, WarlokCore::ESuit::H),
		Cd(TEXT("ac"), 14, WarlokCore::ESuit::C),
		Cd(TEXT("f1"), 2, WarlokCore::ESuit::H), Cd(TEXT("f2"), 4, WarlokCore::ESuit::H),
		Cd(TEXT("f3"), 7, WarlokCore::ESuit::H), Cd(TEXT("f4"), 9, WarlokCore::ESuit::H), Cd(TEXT("f5"), 10, WarlokCore::ESuit::H)
	});

	// J-spade on Ally -> Mountain cross (5 squares around 3,1).
	const FTerrainShiftPreview Pj = PreviewTerrainShift(S, { TEXT("js") }, 3, 1, false);
	TestEqual(TEXT("Jack shifts to Mountain"), static_cast<int32>(Pj.Terrain), static_cast<int32>(ETerrainKind::Mountain));
	TestEqual(TEXT("Jack cross has 5 tiles"), Pj.Squares.Num(), 5);

	// Face-down Jack shifts nothing.
	const FTerrainShiftPreview PjDown = PreviewTerrainShift(S, { TEXT("js") }, 3, 1, true);
	TestEqual(TEXT("face-down shifts nothing"), PjDown.Squares.Num(), 0);

	// Q-club -> Volcano 3x3 center (8 tiles on crossroads since center 3,3 is Labyrinth).
	const FTerrainShiftPreview Pq = PreviewTerrainShift(S, { TEXT("qc") }, -1, -1, false);
	TestEqual(TEXT("Queen shifts to Volcano"), static_cast<int32>(Pq.Terrain), static_cast<int32>(ETerrainKind::Volcano));
	TestEqual(TEXT("Queen 3x3 skips Labyrinth at 3,3"), Pq.Squares.Num(), 8);

	// A-heart Maelstrom -> Sea cross around strongest foe Foe1 (2,5).
	const FTerrainShiftPreview Pah = PreviewTerrainShift(S, { TEXT("ah") }, -1, -1, false);
	TestEqual(TEXT("Maelstrom shifts to Sea"), static_cast<int32>(Pah.Terrain), static_cast<int32>(ETerrainKind::Sea));
	TestTrue(TEXT("Maelstrom centers on strongest foe"), Pah.Squares.Contains(FIntPoint(2, 5)) && Pah.Squares.Num() == 5);

	// A-club Inferno Nova -> Volcano on both enemy tiles.
	const FTerrainShiftPreview Pac = PreviewTerrainShift(S, { TEXT("ac") }, -1, -1, false);
	TestEqual(TEXT("Inferno Nova shifts to Volcano"), static_cast<int32>(Pac.Terrain), static_cast<int32>(ETerrainKind::Volcano));
	TestEqual(TEXT("Inferno Nova hits both enemy tiles"), Pac.Squares.Num(), 2);

	// Flush fusion on (2,1) -> 3x3 Sea zone (9 tiles).
	const FTerrainShiftPreview Pfl = PreviewTerrainShift(S, { TEXT("f1"), TEXT("f2"), TEXT("f3"), TEXT("f4"), TEXT("f5") }, 2, 1, false);
	TestEqual(TEXT("Flush fusion shifts to Sea"), static_cast<int32>(Pfl.Terrain), static_cast<int32>(ETerrainKind::Sea));
	TestEqual(TEXT("Flush 3x3 zone has 9 tiles"), Pfl.Squares.Num(), 9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulBurstAndStatus, "Warlok.Core.Overhaul.ShortBurstTagsAndPieceStatusWork", WF_TEST_FLAGS)
bool FWFOverhaulBurstAndStatus::RunTest(const FString&)
{
	TestTrue(TEXT("Pair keeps short burst tag empty"), ShortBurstTag(EHand::Pair).IsEmpty());
	TestFalse(TEXT("TwoPair has burst tag"), ShortBurstTag(EHand::TwoPair).IsEmpty());
	TestFalse(TEXT("Flush has burst tag"), ShortBurstTag(EHand::Flush).IsEmpty());
	TestTrue(TEXT("FullHouse mentions allies"), ShortBurstTag(EHand::FullHouse).Contains(TEXT("ALLIES")));
	TestTrue(TEXT("RoyalFlush mentions Volcano"), ShortBurstTag(EHand::RoyalFlush).Contains(TEXT("VOLCANO")));

	FState S = NewGame(2, TEXT("keep-gate"));
	// Place a Wind monster on Mountain with a Battle Trophy boost and a Crush tile on the map.
	S.Terrain[2][2] = ETerrainKind::Mountain;
	S.Terrain[3][3] = ETerrainKind::Crush;
	FPiece Drake = Mon(TEXT("Drake"), 0, 2, 2, 20, 14, EElement::Wind);
	Drake.PowerUp = 2;
	Drake.Bound = 1;
	const FString HomeStatus = DescribePieceStatus(S, Drake);
	TestTrue(TEXT("shows Mountain +5"), HomeStatus.Contains(TEXT("MOUNTAIN +5")));
	TestTrue(TEXT("shows 3-step speed"), HomeStatus.Contains(TEXT("3-STEP SPEED")));
	TestTrue(TEXT("shows +2 trophy/powerup boost"), HomeStatus.Contains(TEXT("BOOST +2")));
	TestTrue(TEXT("shows bound turns"), HomeStatus.Contains(TEXT("BOUND 1T")));
	TestTrue(TEXT("shows Crush risk when effective ATK >= 25 and Crush exists"), HomeStatus.Contains(TEXT("CRUSH RISK 25+")));

	// Rival terrain shows penalty without speed or Crush risk when below 25 ATK.
	S.Terrain[2][3] = ETerrainKind::Wasteland;
	FPiece Weak = Mon(TEXT("Weak"), 0, 3, 2, 10, 8, EElement::Wind);
	const FString RivalStatus = DescribePieceStatus(S, Weak);
	TestTrue(TEXT("shows Wasteland -5"), RivalStatus.Contains(TEXT("WASTELAND -5")));
	TestFalse(TEXT("no speed on rival terrain"), RivalStatus.Contains(TEXT("SPEED")));
	TestFalse(TEXT("no Crush risk below 25 ATK"), RivalStatus.Contains(TEXT("CRUSH RISK")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulFieldFusion, "Warlok.Core.Overhaul.BestFieldFusionFindsUpgradesAndChains", WF_TEST_FLAGS)
bool FWFOverhaulFieldFusion::RunTest(const FString&)
{
	FState S = NewGame(2, TEXT("keep-gate"));
	// Leader 0 sits at (3,0). Put an 8-spade monster adjacent at (3,1) and a far monster at (3,4).
	FPiece Adj = Mon(TEXT("Adj8S"), 0, 3, 1, 8, 6, EElement::Wind);
	Adj.bHasCard = true;
	Adj.Card = Cd(TEXT("h8s"), 8, WarlokCore::ESuit::S);
	FPiece Far = Mon(TEXT("Far9H"), 0, 3, 4, 9, 7, EElement::Water);
	Far.bHasCard = true;
	Far.Card = Cd(TEXT("h9h"), 9, WarlokCore::ESuit::H);
	S.Pieces.Add(Adj);
	S.Pieces.Add(Far);

	// Hand has 8H (pairs adjacent Adj8S) and 9S (would only pair non-adjacent Far9H -> ignored).
	S = Hand(S, 0, { Cd(TEXT("c8h"), 8, WarlokCore::ESuit::H), Cd(TEXT("c9s"), 9, WarlokCore::ESuit::S), Cd(TEXT("c3c"), 3, WarlokCore::ESuit::C) });
	const FFieldFusionOffer PairOffer = BestFieldFusion(S, 0);
	TestTrue(TEXT("finds single-card field fusion onto adjacent host"), PairOffer.IsValid());
	TestEqual(TEXT("targets adjacent host (3,1)"), PairOffer.HostSquare, FIntPoint(3, 1));
	TestEqual(TEXT("uses 1 card (8H)"), PairOffer.HandIndices.Num(), 1);
	TestEqual(TEXT("index 0 is 8H"), PairOffer.HandIndices[0], 0);
	TestEqual(TEXT("produces Pair Squire"), static_cast<int32>(PairOffer.Result.Hand), static_cast<int32>(EHand::Pair));

	// Chain fusion: existing 2-card Pair (8S+8H) on (3,1) + 5D+5C+8D in hand -> Full House (48+ ATK)!
	S.Pieces[2].bFusion = true;
	S.Pieces[2].bHasCard = false;
	S.Pieces[2].BaseAtk = 18;
	S.Pieces[2].FusionHand = EHand::Pair;
	S.Pieces[2].FusionCards = { Cd(TEXT("f8s"), 8, WarlokCore::ESuit::S), Cd(TEXT("f8h"), 8, WarlokCore::ESuit::H) };
	S = Hand(S, 0, { Cd(TEXT("c5d"), 5, WarlokCore::ESuit::D), Cd(TEXT("c5c"), 5, WarlokCore::ESuit::C), Cd(TEXT("c8d"), 8, WarlokCore::ESuit::D) });
	const FFieldFusionOffer ChainOffer = BestFieldFusion(S, 0);
	TestTrue(TEXT("chains existing Pair into Full House"), ChainOffer.IsValid());
	TestEqual(TEXT("Full House result"), static_cast<int32>(ChainOffer.Result.Hand), static_cast<int32>(EHand::FullHouse));
	TestEqual(TEXT("uses 3 hand cards"), ChainOffer.HandIndices.Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWFOverhaulRailDrawerPhases, "Warlok.Core.Overhaul.RailLivePromptTracksXRDrawerPhases", WF_TEST_FLAGS)
bool FWFOverhaulRailDrawerPhases::RunTest(const FString&)
{
	FState S = NewGame(2, TEXT("keep-gate"));
	RailDeal(S);
	// Simulate Turn 4 (Fusion) step directly to verify all 4 XR drawer phases without touching 2D.
	FRailStep St;
	St.Turn = 3;
	St.Lesson = ERailLesson::Fusion;
	St.Cards = { 0, 1 };
	St.To = FIntPoint(2, 1);

	const FRailPrompt ClosedEmpty = RailLivePrompt(S, St, {}, false, false, true, false);
	TestTrue(TEXT("XR closed empty asks to pull drawer open"), ClosedEmpty.Action.Contains(TEXT("PULL THE FUSION DRAWER OPEN")));

	const FRailPrompt OpenEmpty = RailLivePrompt(S, St, {}, false, false, true, true);
	TestEqual(TEXT("XR open empty is step 1/4"), OpenEmpty.SubStep, 1);
	TestEqual(TEXT("XR total is 4"), OpenEmpty.SubTotal, 4);

	const FRailPrompt OpenHalf = RailLivePrompt(S, St, { 0 }, false, false, true, true);
	TestEqual(TEXT("XR open with 1 card is step 2/4"), OpenHalf.SubStep, 2);

	const FRailPrompt OpenReady = RailLivePrompt(S, St, { 0, 1 }, false, false, true, true);
	TestEqual(TEXT("XR open with pair ready is step 3/4"), OpenReady.SubStep, 3);
	TestTrue(TEXT("asks to slide drawer shut"), OpenReady.Action.Contains(TEXT("SLIDE THE DRAWER SHUT")));

	const FRailPrompt ShutReady = RailLivePrompt(S, St, { 0, 1 }, false, false, true, false);
	TestEqual(TEXT("XR shut with pair ready is step 4/4"), ShutReady.SubStep, 4);
	TestTrue(TEXT("asks to drop fused stack"), ShutReady.Action.Contains(TEXT("DROP THE FUSED STACK")));

	// 2D stays 3 clean steps unaffected by bDrawerOpen.
	const FRailPrompt FlatReady = RailLivePrompt(S, St, { 0, 1 }, false, false, false, true);
	TestEqual(TEXT("2D stays 3 steps"), FlatReady.SubTotal, 3);
	TestEqual(TEXT("2D ready is step 3/3"), FlatReady.SubStep, 3);
	return true;
}

} // namespace WarlokPhaseFTests

#endif // WITH_DEV_AUTOMATION_TESTS
