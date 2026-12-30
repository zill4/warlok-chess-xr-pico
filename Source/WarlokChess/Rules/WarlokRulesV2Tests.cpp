// Run v2's Playtest 4 rules (Justin, 2026-11-26: "You should be able to move diagnol"; "I should be able to play as many spells
// as I want per turn but only one monster"), under "Warlok.Core.RunV2.Rules.*": WarlokCore::GDiagonalSteps and GSpellsFree.
// Each switch defaults to today's rules (the golden hash pins those); `warlok.Preset v2` turns them on. Every test sets the
// switches it needs and puts them back when it ends, however it ends.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"
#include "WarlokRails.h"
#include "WarlokTips.h"

#define RV2R_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRulesV2Tests
{
using namespace WarlokCore;
// The game module has a global ::ESuit (WarlokTypes.h) and the engine a global FEvent; prefer the core's in unity builds.
using WarlokCore::ESuit;
using WarlokCore::FEvent;

namespace RV2R
{
	FCard C(const FString& Code) // "7S", "10D", "KS"
	{
		const TCHAR SuitCh = Code[Code.Len() - 1];
		const FString R = Code.Left(Code.Len() - 1);
		const int32 Rank = R == TEXT("J") ? 11 : R == TEXT("Q") ? 12 : R == TEXT("K") ? 13 : R == TEXT("A") ? 14 : FCString::Atoi(*R);
		const ESuit Suit = SuitCh == TEXT('S') ? ESuit::S : SuitCh == TEXT('H') ? ESuit::H : SuitCh == TEXT('D') ? ESuit::D : ESuit::C;
		return MakeCard(Code, Rank, Suit);
	}

	/** Only the two leaders (player 0's at 3,0, player 1's at 3,6) on an all-plain board, player 0 to move holding these cards. */
	FState Open(const TArray<FString>& Hand)
	{
		FState S = NewGame(9);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		S.Current = 0;
		S.Players[0].Hand.Reset();
		for (const FString& Code : Hand) { S.Players[0].Hand.Add(C(Code)); }
		return S;
	}

	/** A face-up monster in attack, ATK = DEF; no element unless one is given (none: no terrain bonus anywhere). */
	FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk, EElement Element = EElement::None)
	{
		FPiece M;
		M.Id = Id;
		M.Owner = Owner;
		M.Kind = EPieceKind::Monster;
		M.Name = Id;
		M.X = X;
		M.Y = Y;
		M.BaseAtk = Atk;
		M.BaseDef = Atk;
		M.Moves = MoveSets::King;
		M.Element = Element;
		return M;
	}

	/** Sets the two Playtest 4 switches for one test and puts the ones before it back after it. */
	struct FSwitches
	{
		int32 WasDiagonal = GDiagonalSteps, WasFree = GSpellsFree;
		FSwitches(int32 Diagonal, int32 Free) { GDiagonalSteps = Diagonal; GSpellsFree = Free; }
		~FSwitches() { GDiagonalSteps = WasDiagonal; GSpellsFree = WasFree; }
	};

	/** Saves every knob a test here may change, the two switches too, and puts it back when the test ends, however it ends. */
	struct FKnobs
	{
		int32 WasDiagonal = GDiagonalSteps, WasFree = GSpellsFree, WasSteps = GFavorableSteps, WasBonus = GTerrainBonus;
		int32 WasAllowFaceDown = GAllowFaceDown, WasBurstFromHand = GBurstFromHand, WasBurstChips = GBurstChips;
		int32 WasHandSize = GHandSize, WasDrawPerTurn = GDrawPerTurn, WasHandMax = GHandMax, WasDrawAssist = GPlayerDrawAssist;
		int32 WasBluff = GAIBluffPercent, WasTrapOnly = GAITrapOnlyThreatened, WasSummonFirst = GAISummonFirst;
		int32 WasWalk = GAIWalkDistance, WasStep = GAIStepWeight, WasDanger = GAIDanger, WasReach = GAICaptainReach;
		int32 WasForward = GAIMisjudgeForward;
		~FKnobs()
		{
			GDiagonalSteps = WasDiagonal; GSpellsFree = WasFree; GFavorableSteps = WasSteps; GTerrainBonus = WasBonus;
			GAllowFaceDown = WasAllowFaceDown; GBurstFromHand = WasBurstFromHand; GBurstChips = WasBurstChips;
			GHandSize = WasHandSize; GDrawPerTurn = WasDrawPerTurn; GHandMax = WasHandMax; GPlayerDrawAssist = WasDrawAssist;
			GAIBluffPercent = WasBluff; GAITrapOnlyThreatened = WasTrapOnly; GAISummonFirst = WasSummonFirst;
			GAIWalkDistance = WasWalk; GAIStepWeight = WasStep; GAIDanger = WasDanger; GAICaptainReach = WasReach;
			GAIMisjudgeForward = WasForward;
		}
	};

	/** The duel half of `warlok.Preset v2` (WarlokDuelGameMode.cpp's rows; the run's own rows don't touch a duel from NewGame). */
	void SetDuelV2()
	{
		GAllowFaceDown = 0;
		GBurstFromHand = static_cast<int32>(EHand::Straight);
		GBurstChips = 0;
		GHandSize = 5;
		GDrawPerTurn = 2;
		GHandMax = 7;
		GPlayerDrawAssist = 0;
		GAIBluffPercent = 0;
		GAITrapOnlyThreatened = 1;
		GAISummonFirst = 1;
		GAIWalkDistance = 1;
		GAIStepWeight = 100;
		GAIDanger = 30;
		GAICaptainReach = 150;
		GAIMisjudgeForward = 1;
	}

	/** Sorted "x,y" of a move list, an attack suffixed "x": an order-independent fingerprint. */
	FString Key(const TArray<FSquare>& Moves)
	{
		TArray<FString> Got;
		for (const FSquare& M : Moves) { Got.Add(FString::Printf(TEXT("%d,%d%s"), M.X, M.Y, M.bAttack ? TEXT("x") : TEXT(""))); }
		Got.Sort();
		return FString::Join(Got, TEXT(" "));
	}

	bool Has(const TArray<FSquare>& Moves, int32 X, int32 Y, bool bAttack)
	{
		return Moves.ContainsByPredicate([X, Y, bAttack](const FSquare& M) { return M.X == X && M.Y == Y && M.bAttack == bAttack; });
	}

	const FEvent* EventOf(const FResult& R, EEventKind Kind) { return R.Events.FindByPredicate([Kind](const FEvent& E) { return E.Kind == Kind; }); }

	bool IsMonsterPlay(const FAction& A) { return A.Type == EActionType::Summon || A.Type == EActionType::Fuse; }
	bool IsSpellPlay(const FAction& A) { return A.Type == EActionType::Spell || A.Type == EActionType::SetTrap || A.Type == EActionType::SetSpell; }

	/** Plays the AI for the side to move until its turn passes (or Guard actions); counts its card plays. False if one was illegal. */
	bool PlayAITurn(FAutomationTestBase& T, FState& S, int32& OutSpells, int32& OutMonsters, int32 Guard = 50)
	{
		const int32 Me = S.Current;
		OutSpells = OutMonsters = 0;
		for (int32 i = 0; i < Guard && S.Current == Me && !S.IsOver(); ++i)
		{
			const FAction A = AINextAction(S);
			const FResult R = ApplyAction(S, A);
			if (!R.Ok())
			{
				T.AddError(FString::Printf(TEXT("the AI's %s is illegal: %s"), *A.ToString(), *R.Error));
				return false;
			}
			OutSpells += IsSpellPlay(A) ? 1 : 0;
			OutMonsters += IsMonsterPlay(A) ? 1 : 0;
			S = R.State;
		}
		return S.Current != Me || S.IsOver();
	}
}

// ===================== both off: today's rules =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RToday, "Warlok.Core.RunV2.Rules.BothSwitchesOffAreTodaysRules", RV2R_TEST_FLAGS)
bool FRV2RToday::RunTest(const FString&)
{
	using namespace RV2R;
	const FSwitches Off(0, 0);
	// Playtest 11 (strict DotR): a monster in the open steps up, down, left or right; a rival on the diagonal is out of its reach.
	FState S = Open({ TEXT("KS") });
	S.Pieces.Add(Mon(TEXT("M"), 0, 3, 3, 10));
	S.Pieces.Add(Mon(TEXT("E"), 1, 4, 4, 4));
	const FPiece* M = FindPiece(S, TEXT("M"));
	if (!TestNotNull(TEXT("the monster"), M)) { return false; }
	TestEqual(TEXT("four steps, no diagonals"), Key(LegalMoves(S, *M)), FString(TEXT("2,3 3,2 3,4 4,3")));
	TestFalse(TEXT("no diagonal attack"), ApplyAction(S, FAction::MoveTo(TEXT("M"), 4, 4)).Ok());
	TestEqual(TEXT("the leader steps the same way"), Key(LegalMoves(S, *LeaderOf(S, 0))), FString(TEXT("2,0 3,1 4,0")));
	const FResult Trap = ApplyAction(S, FAction::SetTrap(TEXT("KS"), 3, 1));
	const FPiece* K = Trap.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Trap; });
	if (TestTrue(TEXT("a K sets"), Trap.Ok() && K != nullptr)) { TestEqual(TEXT("and steps the same way"), Key(LegalMoves(Trap.State, *K)), FString(TEXT("2,1 3,2 4,1"))); }

	// One card a turn: a summon, a fusion, a spell or a trap.
	const FState H = Open({ TEXT("7S"), TEXT("8H"), TEXT("8D"), TEXT("QS"), TEXT("AS") });
	const FResult One = ApplyAction(H, FAction::Summon(TEXT("7S"), 3, 1));
	TestTrue(TEXT("the first card plays"), One.Ok() && One.State.Players[0].bCardPlayed);
	TestEqual(TEXT("a second monster is refused, in today's words"), ApplyAction(One.State, FAction::Summon(TEXT("8H"), 2, 1)).Error,
		FString(TEXT("You already played a card this turn.")));
	TestFalse(TEXT("a fusion after it too"), ApplyAction(One.State, FAction::Fuse({ TEXT("8H"), TEXT("8D") }, 2, 1)).Ok());
	TestFalse(TEXT("and a spell after it"), ApplyAction(One.State, FAction::Spell(TEXT("QS"))).Ok());
	const FResult Spelled = ApplyAction(H, FAction::Spell(TEXT("QS")));
	TestTrue(TEXT("a spell first is the turn's card"), Spelled.Ok() && Spelled.State.Players[0].bCardPlayed);
	TestFalse(TEXT("so no monster after it"), ApplyAction(Spelled.State, FAction::Summon(TEXT("7S"), 3, 1)).Ok());
	TestFalse(TEXT("nor a second spell"), ApplyAction(Spelled.State, FAction::Spell(TEXT("AS"))).Ok());
	TestFalse(TEXT("no card is a free play"), IsFreePlay(C(TEXT("QS"))));

	// The AI plays its one card: a lone Q of spades, cast once.
	FState Q = Open({});
	Q.Players[0].Hand = { MakeCard(TEXT("qa"), 12, ESuit::S) };
	int32 Spells = 0, Monsters = 0;
	TestTrue(TEXT("the AI's turn passes"), PlayAITurn(*this, Q, Spells, Monsters));
	TestEqual(TEXT("one cast"), Spells, 1);
	return true;
}

// ===================== GDiagonalSteps =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RDiagonal, "Warlok.Core.RunV2.Rules.DiagonalStepsGoAllEightWaysAndAttackDiagonally", RV2R_TEST_FLAGS)
bool FRV2RDiagonal::RunTest(const FString&)
{
	using namespace RV2R;
	FKnobs Restore;
	GDiagonalSteps = 1;
	GSpellsFree = 0;
	GFavorableSteps = 3; // the ruleset's (playtest 18); the walks below are drawn for it
	GTerrainBonus = 5;
	FState S = Open({ TEXT("KS") });
	S.Pieces.Add(Mon(TEXT("M"), 0, 3, 3, 10));
	S.Pieces.Add(Mon(TEXT("E"), 1, 4, 4, 4));
	const FPiece* M = FindPiece(S, TEXT("M"));
	if (!TestNotNull(TEXT("the monster"), M)) { return false; }
	TestEqual(TEXT("a monster steps to any of the 8 squares round it; the diagonal rival is an attack"), Key(LegalMoves(S, *M)),
		FString(TEXT("2,2 2,3 2,4 3,2 3,4 4,2 4,3 4,4x")));
	TestEqual(TEXT("the leader too (the board's edge stops it)"), Key(LegalMoves(S, *LeaderOf(S, 0))), FString(TEXT("2,0 2,1 3,1 4,0 4,1")));
	const FResult Trap = ApplyAction(S, FAction::SetTrap(TEXT("KS"), 3, 1));
	const FPiece* K = Trap.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Kind == EPieceKind::Trap; });
	if (TestTrue(TEXT("a K sets"), Trap.Ok() && K != nullptr))
	{
		TestEqual(TEXT("and a set card steps 8 ways onto empty squares"), Key(LegalMoves(Trap.State, *K)), FString(TEXT("2,0 2,1 2,2 3,2 4,0 4,1 4,2")));
	}

	// A diagonal attack fights exactly as an orthogonal one does today.
	const FResult Diagonal = ApplyAction(S, FAction::MoveTo(TEXT("M"), 4, 4));
	const FEvent* Battle = EventOf(Diagonal, EEventKind::Battle);
	TestTrue(TEXT("a diagonal attack is legal"), Diagonal.Ok() && Battle != nullptr);
	FState Straight = S;
	Straight.Pieces.FindByPredicate([](const FPiece& P) { return P.Id == TEXT("E"); })->Y = 3; // the rival at (4,3), beside it
	FResult Orthogonal;
	{
		const FSwitches Today(0, 0);
		Orthogonal = ApplyAction(Straight, FAction::MoveTo(TEXT("M"), 4, 3));
	}
	const FEvent* Was = EventOf(Orthogonal, EEventKind::Battle);
	if (TestTrue(TEXT("today's orthogonal attack"), Was != nullptr && Battle != nullptr))
	{
		TestTrue(TEXT("same fight: 10 beats 4"), Battle->bDefenderDied == Was->bDefenderDied && Battle->bAttackerDied == Was->bAttackerDied
			&& Battle->AtkValue == Was->AtkValue && Battle->DefValue == Was->DefValue && Battle->bDefenderDied);
		TestEqual(TEXT("the rival loses the same chips"), Diagonal.State.Players[1].LP, Orthogonal.State.Players[1].LP);
	}
	const FPiece* Winner = FindPiece(Diagonal.State, TEXT("M"));
	TestTrue(TEXT("the winner moves in on the diagonal"), Winner && Winner->X == 4 && Winner->Y == 4);

	// A rival leader on the diagonal is struck from where the monster stands.
	FState L = Open({});
	L.Pieces.Add(Mon(TEXT("X"), 0, 2, 5, 9));
	const FPiece* X = FindPiece(L, TEXT("X"));
	if (TestNotNull(TEXT("X"), X)) { TestTrue(TEXT("the leader on its diagonal is in reach"), Has(LegalMoves(L, *X), 3, 6, true)); }
	const FResult Strike = ApplyAction(L, FAction::MoveTo(TEXT("X"), 3, 6));
	TestTrue(TEXT("a diagonal strike on the leader"), Strike.Ok() && EventOf(Strike, EEventKind::Direct) != nullptr);
	TestEqual(TEXT("for its ATK"), Strike.State.Players[1].LP, L.Players[1].LP - 9);
	const FPiece* XAfter = FindPiece(Strike.State, TEXT("X"));
	TestTrue(TEXT("it stays on its square"), XAfter && XAfter->X == 2 && XAfter->Y == 5);
	const FPiece* RivalLeader = LeaderOf(Strike.State, 1);
	TestTrue(TEXT("and the leader keeps its own"), RivalLeader && RivalLeader->X == 3 && RivalLeader->Y == 6);

	// On its home terrain the walk goes any way: three diagonal steps from (1,1) to (4,4), not four.
	FState W = Open({});
	W.Terrain[1][1] = ETerrainKind::Volcano;
	const FPiece Fire = Mon(TEXT("F"), 0, 1, 1, 10, EElement::Fire);
	W.Pieces.Add(Fire);
	TestTrue(TEXT("three diagonal steps on its home terrain"), Has(LegalMoves(W, Fire), 4, 4, false));
	TestFalse(TEXT("not four"), Has(LegalMoves(W, Fire), 5, 5, false));
	{
		const FSwitches Today(0, 0);
		TestFalse(TEXT("today: (4,4) is six steps away"), Has(LegalMoves(W, Fire), 4, 4, false));
	}

	// Its walk reaches a rival leader three squares off: it strikes from the nearest square beside the leader, the one it hits
	// hardest from of those ((2,5), Volcano, +5; (3,5) is as near on plain ground), and the move preview says the same.
	FState R = Open({});
	R.Terrain[3][1] = ETerrainKind::Volcano;
	R.Terrain[5][2] = ETerrainKind::Volcano;
	const FPiece Walker = Mon(TEXT("F"), 0, 1, 3, 10, EElement::Fire);
	R.Pieces.Add(Walker);
	TestTrue(TEXT("the rival leader is in its walk's reach"), Has(LegalMoves(R, Walker), 3, 6, true));
	FIntPoint From(-1, -1);
	TestTrue(TEXT("the strike square"), LeaderStrikeSquare(R, Walker, 3, 6, From) && From == FIntPoint(2, 5));
	const FResult Far = ApplyAction(R, FAction::MoveTo(TEXT("F"), 3, 6));
	const FPiece* FAfter = FindPiece(Far.State, TEXT("F"));
	TestTrue(TEXT("it lands there"), Far.Ok() && FAfter && FAfter->X == 2 && FAfter->Y == 5);
	TestEqual(TEXT("and hits with that square's terrain (10 + 5)"), Far.State.Players[1].LP, R.Players[1].LP - 15);
	const FMovePreview Pv = PreviewMove(R, TEXT("F"), 3, 6);
	TestTrue(TEXT("the preview shows the same hit"), Pv.Outcome == EMoveOutcome::Direct && Pv.MyAtk == 15);
	{
		const FSwitches Today(0, 0);
		TestFalse(TEXT("today: out of reach"), Has(LegalMoves(R, Walker), 3, 6, true));
	}

	// The AI sees the diagonals: it takes the diagonal attack it wins (today it can't), and strikes the leader on its diagonal.
	FState A = Open({});
	A.Pieces.Add(Mon(TEXT("X"), 0, 3, 3, 10));
	A.Pieces.Add(Mon(TEXT("E"), 1, 4, 4, 4));
	TestEqual(TEXT("the AI attacks on the diagonal"), AINextAction(A).ToString(), FString(TEXT("move:X@4,4")));
	{
		const FSwitches Today(0, 0);
		TestNotEqual(TEXT("today it can't"), AINextAction(A).ToString(), FString(TEXT("move:X@4,4")));
	}
	TestEqual(TEXT("the AI strikes the leader on its diagonal"), AINextAction(L).ToString(), FString(TEXT("move:X@3,6")));
	return true;
}

// ===================== GSpellsFree =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RSpellsFree, "Warlok.Core.RunV2.Rules.SpellsAreFreeButOneMonsterATurn", RV2R_TEST_FLAGS)
bool FRV2RSpellsFree::RunTest(const FString&)
{
	using namespace RV2R;
	FKnobs Restore;
	GDiagonalSteps = 0;
	GSpellsFree = 1;
	GAllowFaceDown = 1; // the ruleset's, so a J can be set face-down too
	FState S = Open({ TEXT("AS"), TEXT("KS"), TEXT("JD"), TEXT("QH"), TEXT("JS"), TEXT("7S"), TEXT("8H"), TEXT("8D") });
	auto Play = [this, &S](const FAction& A, const TCHAR* What)
	{
		const FResult R = ApplyAction(S, A);
		if (!TestTrue(*FString::Printf(TEXT("%s (%s)"), What, *A.ToString()), R.Ok())) { AddError(R.Error); return false; }
		S = R.State;
		return true;
	};
	// Four spells and traps first: cast, set as a trap, set face-down, cast. None spends the turn's play.
	Play(FAction::Spell(TEXT("AS")), TEXT("a spell is cast"));
	Play(FAction::SetTrap(TEXT("KS"), 2, 1), TEXT("a trap is set"));
	Play(FAction::SetSpell(TEXT("JD"), 4, 1), TEXT("a spell is set face-down"));
	Play(FAction::Spell(TEXT("QH")), TEXT("another spell is cast"));
	TestEqual(TEXT("four free plays"), S.Players[0].SpellsPlayed, 4);
	TestFalse(TEXT("the turn's monster is still to play"), S.Players[0].bCardPlayed);
	TestTrue(TEXT("CanPlayCard: so the turn's play is unspent"), CanPlayCard(S));
	// Then the monster, and a spell after it: a power-up on that monster.
	Play(FAction::Summon(TEXT("7S"), 3, 1), TEXT("then the turn's monster"));
	TestTrue(TEXT("the monster spends the turn's play"), S.Players[0].bCardPlayed);
	const FPiece* Seven = S.Pieces.FindByPredicate([](const FPiece& P) { return P.bHasCard && P.Card.Id == TEXT("7S"); });
	if (TestNotNull(TEXT("the 7"), Seven)) { Play(FAction::Spell(TEXT("JS"), Seven->Id), TEXT("a spell after the monster")); }
	TestEqual(TEXT("five free plays"), S.Players[0].SpellsPlayed, 5);
	// A second monster is refused, however it comes: a summon, a fusion, or a card played into your monster (a field fusion).
	const FResult Second = ApplyAction(S, FAction::Summon(TEXT("8H"), 2, 0));
	TestFalse(TEXT("a second monster is refused"), Second.Ok());
	TestTrue(TEXT("in words that say why (still \"already played\")"), Second.Error.Contains(TEXT("One monster a turn")) && Second.Error.Contains(TEXT("already played")));
	TestFalse(TEXT("a fusion is a monster: refused"), ApplyAction(S, FAction::Fuse({ TEXT("8H"), TEXT("8D") }, 2, 0)).Ok());
	TestFalse(TEXT("a card played into your monster fuses: refused"), ApplyAction(S, FAction::Summon(TEXT("8H"), 3, 1)).Ok());
	TestTrue(TEXT("a J, Q, K or A is a free play"), IsFreePlay(C(TEXT("QS"))) && IsFreePlay(C(TEXT("KS"))));
	TestFalse(TEXT("a number card isn't"), IsFreePlay(C(TEXT("8H"))));
	// The next turn starts the count again.
	FResult Ended = ApplyAction(S, FAction::EndTurn());
	TestTrue(TEXT("the turn ends"), Ended.Ok() && Ended.State.Current == 1);
	if (Ended.Ok()) { Ended = ApplyAction(Ended.State, FAction::EndTurn()); }
	TestTrue(TEXT("back to you: no plays counted"), Ended.Ok() && Ended.State.Current == 0 && Ended.State.Players[0].SpellsPlayed == 0 && !Ended.State.Players[0].bCardPlayed);

	// A stack that makes no hand is still a fusion: its first card, a Q, is cast, and that spends the turn's monster (else a failed
	// stack would burn cards for free).
	const FState F = Open({ TEXT("QS"), TEXT("2C"), TEXT("9H") });
	const FResult Failed = ApplyAction(F, FAction::Fuse({ TEXT("QS"), TEXT("2C") }, 3, 1));
	const FEvent* CastEvent = EventOf(Failed, EEventKind::Spell);
	TestTrue(TEXT("no hand: the Q is cast"), Failed.Ok() && CastEvent && CastEvent->bFusionFailed);
	TestTrue(TEXT("and the monster play is spent"), Failed.Ok() && Failed.State.Players[0].bCardPlayed);
	TestFalse(TEXT("so no monster after it"), ApplyAction(Failed.State, FAction::Summon(TEXT("9H"), 3, 1)).Ok());

	// The AI: with a monster on the board and A, Q, J and a 7 and 9 in hand, it plays its strongest monster and then three spells
	// (its cap, AIFreeSpellsPerTurn in WarlokRulesAI.cpp), each one legal, and ends its turn.
	FState AI = Open({ TEXT("AS"), TEXT("QH"), TEXT("JS"), TEXT("7S"), TEXT("9D") });
	AI.Pieces.Add(Mon(TEXT("M"), 0, 3, 2, 6));
	int32 Spells = 0, Monsters = 0;
	TestTrue(TEXT("the AI's turn passes"), PlayAITurn(*this, AI, Spells, Monsters));
	TestEqual(TEXT("one monster"), Monsters, 1);
	TestEqual(TEXT("and three spells"), Spells, 3);
	TestTrue(TEXT("its hand is down to the 7"), AI.Players[0].Hand.Num() == 1 && AI.Players[0].Hand[0].Id == TEXT("7S"));

	// It never loops: a Q of spades draws a card, and with the deck empty and a second Q of spades in the grave it draws that one
	// back each cast. The AI stops after three free spells and ends its turn (with the switch off it casts once, its turn's card).
	FState Q = Open({});
	Q.Players[0].Hand = { MakeCard(TEXT("qa"), 12, ESuit::S) };
	Q.Players[0].Deck.Reset();
	Q.Players[0].Grave = { MakeCard(TEXT("qb"), 12, ESuit::S) };
	TestTrue(TEXT("the AI's turn passes"), PlayAITurn(*this, Q, Spells, Monsters));
	TestEqual(TEXT("after three casts"), Spells, 3);
	TestEqual(TEXT("with a Q of spades back in hand each time"), Q.Players[0].Hand.Num(), 1);
	return true;
}

// ===================== both on: AI-vs-AI duels =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RAIDuel, "Warlok.Core.RunV2.Rules.AnAIDuelWithBothOnPlaysToItsEnd", RV2R_TEST_FLAGS)
bool FRV2RAIDuel::RunTest(const FString&)
{
	using namespace RV2R;
	FKnobs Restore;
	// Every map, seeds 1-3, both sides the full AI: first on today's other rules, then with the rest of the v2 duel too. Returns
	// the diagonal steps it took, counted over both (a unit takes a diagonal only when it scores better than the straight step).
	auto Duels = [this](const TCHAR* Label) -> int32
	{
		int32 Games = 0, Ended = 0, Illegal = 0, SecondMonsters = 0, FreeTurns = 0, DiagonalSteps = 0, MaxSpells = 0, MaxActions = 0, Broken = 0;
		for (int32 m = 0; m < NumMaps(); ++m)
		{
			for (uint32 Seed = 1; Seed <= 3; ++Seed)
			{
				int32 TurnKey = -1, TurnSpells = 0, TurnMonsters = 0, TurnActions = 0;
				bool bFreeTurn = false;
				const FSimSummary Sum = SimulateAIGameFrom(NewGame(Seed, GetMapByIndex(m).Id), [&](const FState& Before, const FAction& A, const FResult& R)
				{
					if (Before.Turn != TurnKey) { TurnKey = Before.Turn; TurnSpells = TurnMonsters = TurnActions = 0; bFreeTurn = false; }
					++TurnActions;
					const FResult Own = ApplyAction(Before, A); // the AI's own action, before the harness swaps an illegal one for End
					if (!Own.Ok())
					{
						if (Illegal++ < 3) { AddInfo(FString::Printf(TEXT("%s: %s seed %u turn %d: %s illegal (%s)"), Label, GetMapByIndex(m).Id, Seed, Before.Turn, *A.ToString(), *Own.Error)); }
					}
					else
					{
						TurnSpells += IsSpellPlay(A) ? 1 : 0;
						TurnMonsters += IsMonsterPlay(A) ? 1 : 0;
					}
					SecondMonsters += IsMonsterPlay(A) && Before.Players[Before.Current].bCardPlayed ? 1 : 0;
					if (!bFreeTurn && TurnSpells + TurnMonsters >= 2) { bFreeTurn = true; ++FreeTurns; } // more than one card play this turn
					if (A.Type == EActionType::Move && Own.Ok())
					{
						// A diagonal step by a unit that walks one square (a two-step home walk can end on a diagonal today too).
						const FPiece* P = FindPiece(Before, A.PieceId);
						const bool bWalks = P && P->Kind == EPieceKind::Monster && !P->bFaceDown && TerrainMod(*P, TerrainAt(Before, P->X, P->Y)) > 0;
						DiagonalSteps += P && !bWalks && FMath::Abs(A.X - P->X) == 1 && FMath::Abs(A.Y - P->Y) == 1 ? 1 : 0;
					}
					MaxSpells = FMath::Max(MaxSpells, TurnSpells);
					MaxActions = FMath::Max(MaxActions, TurnActions);
					// The full-games invariants (Warlok.Core.TS.Game.AI.FullGamesInvariants): five monsters a side at most, one piece a square.
					TSet<int32> Cells;
					for (const FPiece& Q : R.State.Pieces) { Cells.Add(Q.Y * Board + Q.X); }
					const bool bOk = MonstersOf(R.State, 0).Num() <= FieldLimit && MonstersOf(R.State, 1).Num() <= FieldLimit && Cells.Num() == R.State.Pieces.Num();
					Broken += bOk ? 0 : 1;
				});
				++Games;
				if (Sum.Winner != NoWinner) { ++Ended; }
				else { AddError(FString::Printf(TEXT("%s: %s seed %u has no result after %d steps"), Label, GetMapByIndex(m).Id, Seed, Sum.Steps)); }
			}
		}
		AddInfo(FString::Printf(TEXT("WARLOK_V2_RULES %s: games=%d ended=%d illegal=%d freeTurns=%d diagonalSteps=%d maxSpellsATurn=%d maxActionsATurn=%d"),
			Label, Games, Ended, Illegal, FreeTurns, DiagonalSteps, MaxSpells, MaxActions));
		TestEqual(*FString::Printf(TEXT("%s: every duel plays to its end"), Label), Ended, Games);
		TestEqual(*FString::Printf(TEXT("%s: the AI never tries a second monster in a turn"), Label), SecondMonsters, 0);
		TestEqual(*FString::Printf(TEXT("%s: every action the AI tries is legal"), Label), Illegal, 0);
		TestEqual(*FString::Printf(TEXT("%s: five monsters a side, one piece a square"), Label), Broken, 0);
		TestTrue(*FString::Printf(TEXT("%s: it plays several cards in a turn (%d turns)"), Label, FreeTurns), FreeTurns > 0);
		TestTrue(*FString::Printf(TEXT("%s: at most three spells a turn (%d)"), Label, MaxSpells), MaxSpells <= 3);
		TestTrue(*FString::Printf(TEXT("%s: a turn stays under the duel's 40-step valve (%d)"), Label, MaxActions), MaxActions < 40);
		return DiagonalSteps;
	};
	GDiagonalSteps = 1;
	GSpellsFree = 1;
	int32 Diagonals = Duels(TEXT("both on"));
	SetDuelV2();
	Diagonals += Duels(TEXT("both on, the v2 duel"));
	TestTrue(*FString::Printf(TEXT("the AI steps diagonally (%d steps)"), Diagonals), Diagonals > 0);
	return true;
}

// ===================== the words and the preset =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RWords, "Warlok.Core.RunV2.Rules.TheTipsAndTrackerSayOneMonsterATurnAndDiagonals", RV2R_TEST_FLAGS)
bool FRV2RWords::RunTest(const FString&)
{
	using namespace RV2R;
	using WarlokTips::ETip;
	FTurnLeft Played;
	Played.bMine = Played.bCardPlayed = true;
	{
		const FSwitches Off(0, 0);
		TestEqual(TEXT("today: ONE CARD A TURN"), WarlokTips::Get(ETip::OneCard).Title, FString(TEXT("ONE CARD A TURN")));
		TestFalse(TEXT("today: the move tip names no diagonals"), WarlokTips::Get(ETip::Move).Body.Contains(TEXT("DIAGONAL")));
		TestEqual(TEXT("today: CARD PLAYED"), Played.CardWord(), FString(TEXT("CARD PLAYED")));
	}
	const FSwitches On(1, 1);
	const WarlokTips::FTip One = WarlokTips::Get(ETip::OneCard);
	TestEqual(TEXT("ONE MONSTER A TURN"), One.Title, FString(TEXT("ONE MONSTER A TURN")));
	TestTrue(TEXT("spells and traps are free"), One.Body.Contains(TEXT("SPELLS AND TRAPS ARE FREE")));
	TestTrue(TEXT("the move tip names the diagonals"), WarlokTips::Get(ETip::Move).Body.Contains(TEXT("DIAGONALS TOO")));
	TestTrue(TEXT("the spells tip: as many as you like"), WarlokTips::Get(ETip::Spells).Body.Contains(TEXT("AS MANY A TURN AS YOU LIKE")));
	// Warlok.Core.Tips.EveryTipSaysWhatItIs, with both switches on: three lines on XR's label, four in the 2D panel.
	for (int32 i = 0; i < static_cast<int32>(ETip::Count); ++i)
	{
		const WarlokTips::FTip Tip = WarlokTips::Get(static_cast<ETip>(i));
		TestTrue(*FString::Printf(TEXT("%s is brief (%d letters)"), WarlokTips::Name(static_cast<ETip>(i)), Tip.Body.Len()), Tip.Body.Len() <= 180);
	}
	TestEqual(TEXT("the tracker: MONSTER PLAYED"), Played.CardWord(), FString(TEXT("MONSTER PLAYED")));
	// A spell card or a king picked up after the monster still opens its tip: it can still be played.
	WarlokTips::FPace Pace;
	Pace.bCardPlayed = true;
	Pace.bTurnTaught = true;
	Pace.Picked = ETip::Spells;
	TestTrue(TEXT("SPELLS opens after the monster"), WarlokTips::NextTip(Pace, [](ETip T) { return T == ETip::Spells; }) == ETip::Spells);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RPreset, "Warlok.Core.RunV2.Rules.ThePresetTurnsBothOnAndTodayPutsThemBack", RV2R_TEST_FLAGS)
bool FRV2RPreset::RunTest(const FString&)
{
	// The two rows WarlokDuelGameMode.cpp's warlok.Preset carries for these switches (warlok.Balance.DiagonalSteps, SpellsFree).
	IConsoleObject* Obj = IConsoleManager::Get().FindConsoleObject(TEXT("warlok.Preset"));
	IConsoleCommand* Cmd = Obj ? Obj->AsCommand() : nullptr;
	if (!TestNotNull(TEXT("warlok.Preset"), Cmd)) { return false; }
	TestNotNull(TEXT("warlok.Balance.DiagonalSteps"), IConsoleManager::Get().FindConsoleVariable(TEXT("warlok.Balance.DiagonalSteps")));
	TestNotNull(TEXT("warlok.Balance.SpellsFree"), IConsoleManager::Get().FindConsoleVariable(TEXT("warlok.Balance.SpellsFree")));
	ON_SCOPE_EXIT { Cmd->Execute({ TEXT("today") }, nullptr, *GLog); };
	Cmd->Execute({ TEXT("v2") }, nullptr, *GLog);
	TestEqual(TEXT("v2: diagonal steps"), GDiagonalSteps, 1);
	TestEqual(TEXT("v2: spells free"), GSpellsFree, 1);
	Cmd->Execute({ TEXT("today") }, nullptr, *GLog);
	TestEqual(TEXT("today: four steps"), GDiagonalSteps, 0);
	TestEqual(TEXT("today: one card a turn"), GSpellsFree, 0);
	return true;
}

// ===================== Playtest 10: the guided first duel =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RLessons, "Warlok.Core.RunV2.Rules.TheGuidedDuelTeachesThePlanThatBeatsHana", RV2R_TEST_FLAGS)
bool FRV2RLessons::RunTest(const FString&)
{
	// Playtest 10 (Justin, 2026-11-27: "there should be a tutorial guiding to how to beat her"): each lesson shows the full AI's move
	// from your seat, one the rules accept, with words built from the rules' numbers; beside her face-down card, the coach's own move.
	// Your leader at 3,0, Hana's at 3,6, a plain board. An empty hand where the AI would play its card first.
	using namespace RV2R;
	FKnobs Restore;
	const int32 RoyalWas = GRoyalScale;
	ON_SCOPE_EXIT { GRoyalScale = RoyalWas; };
	GDiagonalSteps = 1;
	GSpellsFree = 1;
	GAllowFaceDown = 0;
	auto Kind = [](const FCoachLesson& L) { return static_cast<int32>(L.Kind); };
	// Guard: her 9 beside your leader. The leader steps to a square nothing of hers reaches.
	{
		FState S = Open({});
		S.Pieces.Add(Mon(TEXT("Hers"), 1, 4, 1, 9));
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("guard: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Guard));
		TestTrue(TEXT("guard: her monster reaches your leader"), LeaderReachedBy(S, 0).Num() == 1);
		if (TestTrue(TEXT("guard: the leader steps"), L.Demo.Step == ECoachStep::MoveUnits && L.Demo.From == FIntPoint(3, 0)))
		{
			const FPiece* Leader = LeaderOf(S, 0);
			const FResult R = ApplyAction(S, FAction::MoveTo(Leader->Id, L.Demo.To.X, L.Demo.To.Y));
			if (TestTrue(TEXT("guard: the rules take the step"), R.Ok())) { TestEqual(TEXT("guard: out of her reach"), LeaderReachedBy(R.State, 0).Num(), 0); }
		}
		TestTrue(TEXT("guard: the words name her monster and its ATK"), L.Why.Contains(TEXT("HERS (9 ATK)")));
	}
	// Hit: one of yours beside her leader.
	{
		FState S = Open({});
		S.Pieces.Add(Mon(TEXT("Mine"), 0, 3, 5, 7));
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("hit: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Hit));
		TestTrue(TEXT("hit: onto her leader"), L.Demo.From == FIntPoint(3, 5) && L.Demo.To == FIntPoint(3, 6));
		TestTrue(TEXT("hit: the chips it takes"), L.Why.EndsWith(TEXT("HANA -7")));
	}
	// Trap: your 9 would attack her 4, which stands beside her face-down K: the coach's own move instead, never that attack.
	{
		FState S = Open({});
		S.Pieces.Add(Mon(TEXT("Mine"), 0, 3, 3, 9));
		S.Pieces.Add(Mon(TEXT("Hers"), 1, 3, 4, 4));
		FPiece Trap;
		Trap.Id = TEXT("T9");
		Trap.Owner = 1;
		Trap.Kind = EPieceKind::Trap;
		Trap.bFaceDown = true;
		Trap.X = 2;
		Trap.Y = 4;
		Trap.Card = C(TEXT("KC"));
		Trap.bHasCard = true;
		S.Pieces.Add(Trap);
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("trap: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Trap));
		TestFalse(TEXT("trap: its move isn't that attack"), L.Demo.To == FIntPoint(3, 4));
		const FCoachDemo D = CoachDemo(S, 0, ECoachStep::MoveUnits);
		TestFalse(TEXT("trap: the coach doesn't attack beside it"), D.To == FIntPoint(3, 4));
	}
	// The same beside her leader (Playtest 11, a first-timer's walk, turn 4: the words said "don't attack beside it" while the pointer
	// showed the hit). Your 9 could hit her leader, who stands beside her face-down K: the pointer isn't that hit, nor the coach's move.
	{
		FState S = Open({});
		S.Pieces.Add(Mon(TEXT("Mine"), 0, 3, 5, 9));
		FPiece Trap;
		Trap.Id = TEXT("T8");
		Trap.Owner = 1;
		Trap.Kind = EPieceKind::Trap;
		Trap.bFaceDown = true;
		Trap.X = 2;
		Trap.Y = 6;
		Trap.Card = C(TEXT("KH"));
		Trap.bHasCard = true;
		S.Pieces.Add(Trap);
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("trap by her leader: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Trap));
		TestFalse(TEXT("trap by her leader: its move isn't the hit"), L.Demo.To == FIntPoint(3, 6));
		const FCoachDemo D = CoachDemo(S, 0, ECoachStep::MoveUnits);
		TestFalse(TEXT("trap by her leader: the coach doesn't hit beside it"), D.To == FIntPoint(3, 6));
	}
	// Straight: five in a row in your hand.
	{
		const FState S = Open({ TEXT("5S"), TEXT("6H"), TEXT("7D"), TEXT("8C"), TEXT("9S") });
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("straight: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Straight));
		TestEqual(TEXT("straight: its title"), L.Title, FString(TEXT("FUSE YOUR STRAIGHT")));
		TestTrue(TEXT("straight: the five, in order"), L.Why.StartsWith(TEXT("5 6 7 8 9 MAKE A ")));
		TestTrue(TEXT("straight: a card to a square"), L.Demo.Step == ECoachStep::PlayCard && S.Players[0].Hand.IsValidIndex(L.Demo.HandIndex) && L.Demo.To.X >= 0);
	}
	// Answer: her 20 beats everything you have, and you hold the A of diamonds.
	{
		FState S = Open({ TEXT("3S"), TEXT("AD") });
		S.Pieces.Add(Mon(TEXT("Big"), 1, 3, 4, 20));
		const FCoachLesson L = CoachLesson(S, 0, false);
		TestEqual(TEXT("answer: the lesson"), Kind(L), static_cast<int32>(ECoachLesson::Answer));
		TestEqual(TEXT("answer: the A to cast"), L.Demo.HandIndex, 1);
		TestEqual(TEXT("answer: no square, it's cast"), L.Demo.To.X, -1);
		const FResult R = ApplyAction(S, FAction::Spell(TEXT("AD")));
		if (TestTrue(TEXT("answer: the rules cast it"), R.Ok())) { TestTrue(TEXT("answer: her 20 is gone"), MonstersOf(R.State, 1).Num() == 0); }
	}
	// PowerUp, at today's numbers and halved: the J's words are the rules' numbers, and it goes on your monster of its element.
	for (const int32 Scale : { 100, 50 })
	{
		GRoyalScale = Scale;
		FState S = Open({ TEXT("JS") });
		S.Pieces.Add(Mon(TEXT("Other"), 0, 2, 1, 8, EElement::Fire));
		S.Pieces.Add(Mon(TEXT("Gale"), 0, 3, 1, 5, EElement::Wind));
		const FCoachLesson L = CoachLesson(S, 0, false);
		const FString At = FString::Printf(TEXT("power-up at %d%%"), Scale);
		TestEqual(*(At + TEXT(": the lesson")), Kind(L), static_cast<int32>(ECoachLesson::PowerUp));
		TestTrue(*(At + TEXT(": onto the monster of its element")), L.Demo.To == FIntPoint(3, 1));
		TestEqual(*(At + TEXT(": its words")), L.Why, FString::Printf(TEXT("A J GIVES +%d ATK/DEF, +%d ON A GALE MONSTER"), PowerUpBonus(false), PowerUpBonus(true)));
		const FResult R = ApplyAction(S, FAction::Spell(TEXT("JS"), TEXT("Gale")));
		if (TestTrue(*(At + TEXT(": the rules cast it")), R.Ok()))
		{
			const FPiece* Gale = R.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Id == TEXT("Gale"); });
			TestEqual(*(At + TEXT(": it gains what the words say")), Gale ? Gale->PowerUp : -1, PowerUpBonus(true));
		}
	}
	// Off your turn, nothing.
	{
		FState S = Open({ TEXT("2S") });
		S.Current = 1;
		TestFalse(TEXT("off your turn: no lesson"), CoachLesson(S, 0, false).IsValid());
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2RRailJack, "Warlok.Core.RunV2.Rails.TheJackGoesOnlyWhereItHelps", RV2R_TEST_FLAGS)
bool FRV2RRailJack::RunTest(const FString&)
{
	// Playtest 12 (Justin's duel, his last screen): the pointer said "CLICK YOUR J, THEN YOUR SEA WITCH QUEEN" for a J of Ember and a
	// Tide monster: +3 from the Jack, then -5 on the Volcano the Jack makes under it. Run v2's rails cast a Jack on a copy first, and
	// teach it only where it raises its monster and lowers none.
	using namespace RV2R;
	FKnobs Restore;
	const int32 RoyalWas = GRoyalScale, RailsWas = GRailsV2;
	ON_SCOPE_EXIT { GRoyalScale = RoyalWas; GRailsV2 = RailsWas; };
	GDiagonalSteps = 1;
	GSpellsFree = 1;
	GAllowFaceDown = 0;
	GRoyalScale = 50;
	GRailsV2 = 1;
	auto Table = [](const TCHAR* Id, EElement El)
	{
		FState S = Open({ TEXT("JC") });
		S.Players[0].TurnsTaken = 2;     // your third turn: the Jack's
		S.Players[0].bCardPlayed = true; // its monster is down
		S.Pieces.Add(Mon(Id, 0, 3, 2, 9, El));
		return S;
	};
	{
		const FState S = Table(TEXT("Tide"), EElement::Water);
		const FPiece* Was = S.Pieces.FindByPredicate([](const FPiece& P) { return P.Id == TEXT("Tide"); });
		const FResult R = ApplyAction(S, FAction::Spell(TEXT("JC"), TEXT("Tide")));
		if (TestTrue(TEXT("the trap: the rules do cast a J of Ember on a Tide monster"), R.Ok()) && TestNotNull(TEXT("the trap: the monster"), Was))
		{
			const FPiece* Now = R.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Id == TEXT("Tide"); });
			TestTrue(TEXT("the trap: and it comes out weaker"), Now && EffectiveAtk(R.State, *Now) < EffectiveAtk(S, *Was));
		}
		TestTrue(TEXT("the rails don't teach that cast"), RailStep(S).Lesson != ERailLesson::Spell);
	}
	{
		const FState S = Table(TEXT("Ember"), EElement::Fire);
		const FRailStep St = RailStep(S);
		TestEqual(TEXT("on a monster it helps: the lesson"), static_cast<int32>(St.Lesson), static_cast<int32>(ERailLesson::Spell));
		TestEqual(TEXT("on a monster it helps: that monster"), St.TargetId, FString(TEXT("Ember")));
		const FResult R = ApplyAction(S, FAction::Spell(TEXT("JC"), St.TargetId));
		if (TestTrue(TEXT("on a monster it helps: the rules cast it"), R.Ok()))
		{
			const FPiece* Now = R.State.Pieces.FindByPredicate([](const FPiece& P) { return P.Id == TEXT("Ember"); });
			TestTrue(TEXT("on a monster it helps: it comes out at the ATK the step gives"), Now && EffectiveAtk(R.State, *Now) == St.N2 && St.N2 > St.N1);
			const FRailPrompt Words = RailLivePrompt(S, St, {}, false, false, false, true, TEXT("HANA"));
			TestEqual(TEXT("on a monster it helps: the words"), Words.Why, FString::Printf(TEXT("SPELLS ARE FREE: THIS JACK TAKES YOUR EMBER FROM %d TO %d ATK"), St.N1, St.N2));
		}
	}
	return true;
}

} // namespace WarlokRulesV2Tests

#endif // WITH_DEV_AUTOMATION_TESTS
