// Run v2's AI switches (docs/RUN_V2_PLAN.md §2.5 and §2.7 in warlok-chess-web; Justin, Playtest 3, 2026-11-25: the rival should
// "Attack more"; "ban placing cards face down for now"), under "Warlok.Core.RunV2.AI.*". Each switch defaults to today's AI (the
// golden hash pins that); `warlok.Preset v2` turns them on. TheRivalNeverBluffs and TrapOnlyWhenOneCanReachItsLeader are ports
// of the web duel's tests/runV2.test.ts. The two Parity tests pin the web AI's own AI-vs-AI games under the same rules (the web
// AI is a 1:1 port of this one with the same switches), so both sides play the same v2 duel: ParityWithTheWebAIOnTodaysRules
// checks the AI switches alone, ParityWithTheWebDuelV2 the AI with the duel's v2 rules (GAllowFaceDown, GBurstFromHand, ...).
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"

#define RV2AI_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRunV2AITests
{
using namespace WarlokCore;
// The game module has a global ::ESuit (WarlokTypes.h); prefer the core's in unity builds.
using WarlokCore::ESuit;

namespace RV2AI
{
	/** Saves every knob a test here may change and puts it back when the test ends, however it ends. */
	struct FKnobs
	{
		int32 WasAllowFaceDown = GAllowFaceDown, WasBurstFromHand = GBurstFromHand, WasBurstChips = GBurstChips;
		int32 WasHandSize = GHandSize, WasDrawPerTurn = GDrawPerTurn, WasHandMax = GHandMax, WasDrawAssist = GPlayerDrawAssist;
		int32 WasBluff = GAIBluffPercent, WasTrapOnly = GAITrapOnlyThreatened, WasSummonFirst = GAISummonFirst;
		int32 WasWalk = GAIWalkDistance, WasStep = GAIStepWeight, WasDanger = GAIDanger, WasReach = GAICaptainReach;
		int32 WasForward = GAIMisjudgeForward;
		~FKnobs()
		{
			GAllowFaceDown = WasAllowFaceDown; GBurstFromHand = WasBurstFromHand; GBurstChips = WasBurstChips;
			GHandSize = WasHandSize; GDrawPerTurn = WasDrawPerTurn; GHandMax = WasHandMax; GPlayerDrawAssist = WasDrawAssist;
			GAIBluffPercent = WasBluff; GAITrapOnlyThreatened = WasTrapOnly; GAISummonFirst = WasSummonFirst;
			GAIWalkDistance = WasWalk; GAIStepWeight = WasStep; GAIDanger = WasDanger; GAICaptainReach = WasReach;
			GAIMisjudgeForward = WasForward;
		}
	};

	/** Run v2's AI as the web plays it (`?preset=v2`; warlok.Preset v2 here), misjudged moves as today: the web has no
	 *  GAIMisjudgeForward. */
	void SetAIV2()
	{
		GAITrapOnlyThreatened = 1;
		GAISummonFirst = 1;
		GAIWalkDistance = 1;
		GAIStepWeight = 100;
		GAIDanger = 30;
		GAICaptainReach = 150;
		GAIMisjudgeForward = 0;
	}

	/** An all-plain board with only the two leaders (player 0's at 3,0, player 1's at 3,6), P to move holding these cards, the
	 *  other side none (the web test's open()). */
	FState Open(int32 P, const TArray<FCard>& Hand)
	{
		FState S = NewGame(9);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		S.Current = P;
		S.Players[P].Hand = Hand;
		S.Players[Other(P)].Hand.Reset();
		return S;
	}

	/** A face-up monster in attack with no element, ATK = DEF (the web test's monster()). */
	FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk)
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
		return M;
	}

	bool Is(const FAction& A, EActionType Type, const TCHAR* Card) { return A.Type == Type && A.CardId.Equals(Card, ESearchCase::CaseSensitive); }
	bool MovesX(const FAction& A) { return A.Type == EActionType::Move && A.PieceId == TEXT("X"); }

	/** One of the web AI's AI-vs-AI games (web/tests/golden.test.ts goldenRun under the same rules): C++ Winner (-1, 0, 1, 2),
	 *  EWinReason, turn, chips, steps and the action trace's FNV-1a hash. */
	struct FWebGame { int32 Map; uint32 Seed; int32 Winner; int32 Reason; int32 Turn; int32 LP0; int32 LP1; int32 Steps; uint32 Trace; };

	uint32 FoldU32(uint32 H, uint32 V) { for (int32 i = 0; i < 4; ++i) { H ^= (V >> (8 * i)) & 0xffu; H *= 16777619u; } return H; }

	/** The golden test's 30 AI-vs-AI duels (WarlokRulesCoreTests.cpp, Warlok.Core.Golden.AIvsAI_CurrentRules: maps 0-2 x seeds
	 *  1..10, each game's summary folded into one FNV-1a hash; the web's goldenRun folds the same), under the knobs set now,
	 *  against the web AI's 30 under the same rules. The first games that differ go to the log, to show where the two part. */
	void ExpectWebParity(FAutomationTestBase& T, const TCHAR* Label, uint32 WebHash, const FWebGame (&Web)[30])
	{
		uint32 H = 2166136261u;
		int32 Wins0 = 0, Wins1 = 0, Draws = 0, Turns = 0, Shown = 0, Index = 0;
		for (int32 m = 0; m < 3; ++m)
		{
			for (uint32 Seed = 1; Seed <= 10; ++Seed, ++Index)
			{
				const FSimSummary Sum = SimulateAIGame(Seed, GetMapByIndex(m).Id);
				H = FoldU32(H, static_cast<uint32>(Sum.Winner + 1));
				H = FoldU32(H, static_cast<uint32>(Sum.Reason));
				H = FoldU32(H, static_cast<uint32>(Sum.Turn));
				H = FoldU32(H, static_cast<uint32>(Sum.LP0));
				H = FoldU32(H, static_cast<uint32>(Sum.LP1));
				H = FoldU32(H, static_cast<uint32>(Sum.Steps));
				H = FoldU32(H, Sum.TraceHash);
				Sum.Winner == 0 ? ++Wins0 : Sum.Winner == 1 ? ++Wins1 : ++Draws;
				Turns += Sum.Turn;
				const FWebGame& W = Web[Index];
				const bool bSame = W.Map == m && W.Seed == Seed && Sum.Winner == W.Winner && static_cast<int32>(Sum.Reason) == W.Reason
					&& Sum.Turn == W.Turn && Sum.LP0 == W.LP0 && Sum.LP1 == W.LP1 && Sum.Steps == W.Steps && Sum.TraceHash == W.Trace;
				if (!bSame && Shown++ < 3)
				{
					T.AddInfo(FString::Printf(TEXT("%s: %s seed %u differs | UE winner %d reason %d turn %d chips %d/%d steps %d trace %08x | web winner %d reason %d turn %d chips %d/%d steps %d trace %08x"),
						Label, GetMapByIndex(m).Id, Seed, Sum.Winner, static_cast<int32>(Sum.Reason), Sum.Turn, Sum.LP0, Sum.LP1, Sum.Steps, Sum.TraceHash,
						W.Winner, W.Reason, W.Turn, W.LP0, W.LP1, W.Steps, W.Trace));
				}
			}
		}
		T.AddInfo(FString::Printf(TEXT("%s hash=0x%08x games=30 p0=%d p1=%d draw=%d avgTurn=%.1f (web hash=0x%08x)"), Label, H, Wins0, Wins1, Draws, Turns / 30.0, WebHash));
		T.TestEqual(*FString::Printf(TEXT("%s: the web AI's hash under the same rules"), Label), static_cast<int64>(H), static_cast<int64>(WebHash));
	}

	// Recorded 2026-11-26 from the web duel (warlok-chess-web web-rules-lab, uncommitted; its tests/golden.test.ts reproduces
	// 0xb37ea882 at its defaults): the golden's 30 duels under withRules({...}), both sides the full 52 at skill 100.
	// Today's rules with run v2's AI: aiTrapOnlyThreatened, aiSummonFirst, aiWalkDistance, aiStepWeight 100, aiDanger 30,
	// aiCaptainReach 150. p0 26, p1 4, 0 draws, avgTurn 10.6.
	static const uint32 GWebAIV2Hash = 0xcfc41188u;
	static const FWebGame GWebAIV2[30] = {
		{ 0, 1, 0, 1, 9, 94, 0, 33, 0x933e8b92u }, { 0, 2, 0, 1, 9, 85, 0, 36, 0x597e9595u }, { 0, 3, 0, 1, 9, 100, 0, 40, 0xb5c0d7c8u },
		{ 0, 4, 0, 1, 7, 93, 0, 26, 0x04119dfcu }, { 0, 5, 0, 1, 7, 100, 0, 28, 0xcc17a814u }, { 0, 6, 0, 1, 13, 86, 0, 49, 0x19030950u },
		{ 0, 7, 0, 1, 5, 100, 0, 17, 0x94b74a3au }, { 0, 8, 0, 1, 9, 89, 0, 37, 0xd78e8decu }, { 0, 9, 0, 1, 17, 59, 0, 81, 0x1348e782u },
		{ 0, 10, 1, 1, 8, 0, 22, 30, 0x62c14c3cu },
		{ 1, 1, 0, 1, 9, 85, 0, 36, 0x79046a6du }, { 1, 2, 1, 1, 12, 0, 47, 47, 0x9e652930u }, { 1, 3, 0, 1, 11, 88, 0, 43, 0x7142ee6cu },
		{ 1, 4, 1, 1, 12, 0, 24, 47, 0x5f758677u }, { 1, 5, 0, 1, 7, 100, 0, 28, 0xe1e54e45u }, { 1, 6, 0, 1, 13, 80, 0, 49, 0x528ef6d0u },
		{ 1, 7, 0, 1, 11, 78, 0, 48, 0x79bfe1b9u }, { 1, 8, 0, 1, 11, 100, 0, 48, 0xfbbdad5eu }, { 1, 9, 0, 1, 13, 58, 0, 57, 0x669396f2u },
		{ 1, 10, 0, 1, 11, 45, 0, 46, 0xb3e01b9bu },
		{ 2, 1, 0, 1, 9, 85, 0, 36, 0x79046a6du }, { 2, 2, 1, 1, 12, 0, 47, 47, 0x9e652930u }, { 2, 3, 0, 1, 11, 88, 0, 42, 0xf6377cc6u },
		{ 2, 4, 0, 1, 11, 55, 0, 40, 0xf7a518bfu }, { 2, 5, 0, 1, 11, 100, 0, 43, 0xf660a109u }, { 2, 6, 0, 1, 17, 74, 0, 71, 0x3c755412u },
		{ 2, 7, 0, 1, 9, 55, 0, 39, 0xb69126f6u }, { 2, 8, 0, 1, 11, 100, 0, 48, 0x55acf091u }, { 2, 9, 0, 1, 13, 97, 0, 53, 0x3d4989dfu },
		{ 2, 10, 0, 1, 11, 45, 0, 46, 0x7031dabdu },
	};
	// The duel v2 set: allowFaceDown false, burstFromHand 4, burstChips 0, handSize 5, drawPerTurn 2, handMax 7,
	// playerDrawAssist 0, aiBluffPercent 0 and the AI above. p0 10, p1 20, 0 draws, avgTurn 13.5.
	static const uint32 GWebDuelV2Hash = 0xa8817a69u;
	static const FWebGame GWebDuelV2[30] = {
		{ 0, 1, 0, 1, 13, 48, 0, 54, 0x3fc3c3c9u }, { 0, 2, 1, 1, 12, 0, 91, 53, 0x9c73c262u }, { 0, 3, 0, 1, 13, 62, 0, 53, 0x82811b2eu },
		{ 0, 4, 1, 1, 8, 0, 96, 31, 0x16253975u }, { 0, 5, 1, 1, 10, 0, 49, 45, 0x4726ad53u }, { 0, 6, 0, 1, 11, 77, 0, 43, 0x1550d207u },
		{ 0, 7, 1, 1, 10, 0, 90, 40, 0x4c77bae5u }, { 0, 8, 0, 1, 11, 29, 0, 51, 0x5250cc37u }, { 0, 9, 1, 1, 16, 0, 39, 70, 0x0962f019u },
		{ 0, 10, 1, 1, 6, 0, 91, 24, 0x962a67a2u },
		{ 1, 1, 1, 1, 20, 0, 55, 91, 0x8c9bae8bu }, { 1, 2, 1, 1, 10, 0, 100, 42, 0xadf429fau }, { 1, 3, 0, 1, 17, 93, 0, 69, 0x45328c1fu },
		{ 1, 4, 1, 1, 10, 0, 100, 37, 0xdcfa1fe2u }, { 1, 5, 1, 1, 14, 0, 39, 62, 0x0e3c003au }, { 1, 6, 0, 1, 15, 99, 0, 56, 0xcd04fb49u },
		{ 1, 7, 1, 1, 14, 0, 99, 61, 0x992b19aeu }, { 1, 8, 0, 1, 15, 37, 0, 70, 0x2e0e4daeu }, { 1, 9, 1, 1, 22, 0, 14, 107, 0xdbea31d1u },
		{ 1, 10, 1, 1, 8, 0, 39, 30, 0x772eef47u },
		{ 2, 1, 1, 1, 14, 0, 17, 60, 0xdc840222u }, { 2, 2, 1, 1, 10, 0, 100, 41, 0x9fa07e50u }, { 2, 3, 1, 1, 20, 0, 51, 88, 0x79e59cecu },
		{ 2, 4, 1, 1, 18, 0, 38, 78, 0x712bf1ccu }, { 2, 5, 1, 1, 14, 0, 39, 63, 0x53bde82bu }, { 2, 6, 0, 1, 13, 92, 0, 52, 0xcf0489b7u },
		{ 2, 7, 1, 1, 16, 0, 100, 81, 0xb844f838u }, { 2, 8, 0, 1, 15, 28, 0, 65, 0xe3b4bb8cu }, { 2, 9, 1, 1, 22, 0, 40, 102, 0x73d3d6dau },
		{ 2, 10, 0, 1, 9, 62, 0, 33, 0x94466ab3u },
	};
}

// ===================== §2.7: face-up only =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AINeverBluffs, "Warlok.Core.RunV2.AI.TheRivalNeverBluffsEvenAtAHundredPercent", RV2AI_TEST_FLAGS)
bool FRV2AINeverBluffs::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// runV2.test.ts "the rival never bluffs, even at a 100% bluff chance" (seed 4), on seeds 1-4, with a control: while face-down
	// is allowed, a 100% chance sets every summon and about half the fusions face-down.
	GAIBluffPercent = 100;
	auto IsPlay = [](const FString& A) { return A.StartsWith(TEXT("summon:")) || A.StartsWith(TEXT("fuse:")); };
	auto IsSet = [&IsPlay](const FString& A) { return (IsPlay(A) && A.Contains(TEXT(":set"))) || A.StartsWith(TEXT("setspell:")); };
	int32 SetsAllowed = 0, Plays = 0, Sets = 0;
	for (uint32 Seed = 1; Seed <= 4; ++Seed)
	{
		TArray<FString> Allowed, FaceUp;
		GAllowFaceDown = 1;
		SimulateAIGame(Seed, TEXT("crossroads"), &Allowed);
		GAllowFaceDown = 0;
		SimulateAIGame(Seed, TEXT("crossroads"), &FaceUp);
		for (const FString& A : Allowed) { SetsAllowed += IsSet(A) ? 1 : 0; }
		for (const FString& A : FaceUp) { Plays += IsPlay(A) ? 1 : 0; Sets += IsSet(A) ? 1 : 0; }
	}
	TestTrue(TEXT("control: with face-down allowed, it bluffs"), SetsAllowed > 0);
	TestTrue(TEXT("face-up only: it still summons and fuses"), Plays > 0);
	TestEqual(TEXT("face-up only: never a monster or fusion face-down, never a set spell"), Sets, 0);
	return true;
}

// ===================== §2.5: a rival that attacks =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AITrapOnlyThreatened, "Warlok.Core.RunV2.AI.TrapOnlyWhenOneCanReachItsLeader", RV2AI_TEST_FLAGS)
bool FRV2AITrapOnlyThreatened::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// runV2.test.ts "aiTrapOnlyThreatened": the rival to move holding a K and a 5; your X three squares from its leader at (3,6),
	// one step a turn, so it can't reach the leader next turn.
	FState S = Open(1, { MakeCard(TEXT("k"), 13, ESuit::S), MakeCard(TEXT("m"), 5, ESuit::S) });
	S.Pieces.Add(Mon(TEXT("X"), 0, 3, 3, 4));
	FState Near = S;
	Near.Pieces.Last().Y = 5; // beside the leader: X hits it next turn
	TestTrue(TEXT("today: within 3 squares is enough for a trap"), Is(AINextAction(S), EActionType::SetTrap, TEXT("k")));
	GAITrapOnlyThreatened = 1;
	TestTrue(TEXT("v2: X can't reach its leader next turn, so it summons instead"), Is(AINextAction(S), EActionType::Summon, TEXT("m")));
	TestTrue(TEXT("v2: X beside its leader, so the K is set"), Is(AINextAction(Near), EActionType::SetTrap, TEXT("k")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AISummonFirst, "Warlok.Core.RunV2.AI.SummonFirstPutsAMonsterBeforeATrap", RV2AI_TEST_FLAGS)
bool FRV2AISummonFirst::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// The rival to move holding a K and a 5, your X beside its leader at (3,6): today it sets the K before it summons.
	FState S = Open(1, { MakeCard(TEXT("k"), 13, ESuit::S), MakeCard(TEXT("m"), 5, ESuit::S) });
	S.Pieces.Add(Mon(TEXT("X"), 0, 3, 5, 4));
	TestTrue(TEXT("today: the trap first"), Is(AINextAction(S), EActionType::SetTrap, TEXT("k")));
	GAISummonFirst = 1;
	TestTrue(TEXT("v2: its strongest monster first"), Is(AINextAction(S), EActionType::Summon, TEXT("m")));
	GAITrapOnlyThreatened = 1;
	TestTrue(TEXT("v2 with the trap rule too: still the monster first"), Is(AINextAction(S), EActionType::Summon, TEXT("m")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AIWalkDistance, "Warlok.Core.RunV2.AI.WalkingDistanceGoesRoundWalls", RV2AI_TEST_FLAGS)
bool FRV2AIWalkDistance::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// A diagonal: X at (1,3), the rival leader at (3,6). In king steps only (1,4) gets closer; walking, (2,3) does too, and it
	// comes first among X's steps (right, left, up, down).
	FState S = Open(0, TArray<FCard>());
	S.Pieces.Add(Mon(TEXT("X"), 0, 1, 3, 5));
	TestEqual(TEXT("today: king steps"), AINextAction(S).ToString(), FString(TEXT("move:X@1,4")));
	GAIWalkDistance = 1;
	TestEqual(TEXT("v2: walking steps"), AINextAction(S).ToString(), FString(TEXT("move:X@2,3")));
	// A Labyrinth wall in front of X at (3,3): in king steps no step gets closer, so X stays (its leader advances); walking,
	// the way round the wall is 4 steps from (4,3), 5 from (3,3).
	FState W = Open(0, TArray<FCard>());
	W.Terrain[4][3] = ETerrainKind::Wall;
	W.Pieces.Add(Mon(TEXT("X"), 0, 3, 3, 5));
	GAIWalkDistance = 0;
	TestFalse(TEXT("today: X doesn't move"), MovesX(AINextAction(W)));
	GAIWalkDistance = 1;
	TestEqual(TEXT("v2: X goes round the wall"), AINextAction(W).ToString(), FString(TEXT("move:X@4,3")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AICaptainReach, "Warlok.Core.RunV2.AI.CaptainReachSeeksASquareToHitTheLeaderFrom", RV2AI_TEST_FLAGS)
bool FRV2AICaptainReach::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// X at (2,5), diagonal to the rival leader at (3,6), which it can't hit from there (units step up, down, left or right).
	// No step gets closer in king steps, so today X stays; with GAICaptainReach, (3,5) is a square it hits the leader from.
	FState S = Open(0, TArray<FCard>());
	S.Pieces.Add(Mon(TEXT("X"), 0, 2, 5, 5));
	TestFalse(TEXT("today: X doesn't move"), MovesX(AINextAction(S)));
	GAICaptainReach = 150;
	TestEqual(TEXT("v2: onto a square beside the leader"), AINextAction(S).ToString(), FString(TEXT("move:X@3,5")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AIMisjudgeForward, "Warlok.Core.RunV2.AI.AMisjudgedMoveNeverStepsBack", RV2AI_TEST_FLAGS)
bool FRV2AIMisjudgeForward::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// Plan §2.5's skill row, "a misjudged move never steps back" (GAIMisjudgeForward; Unreal's own, the web has no twin). Player 0
	// at skill 0 with one unit, X at (3,3), on an open board, the rival leader at (3,6): its steps are up (3,4), right (4,3), left
	// (2,3) and down (3,2). It holds no cards and nothing threatens it, so its skill rolls alone pick (it notices 40% of its moves
	// and takes 40% of the bad ones for good); 400 seeds are 400 sets of rolls. On the web AI (today's), X steps farther from the
	// leader on 29 of the 400 in king steps and 110 in walking steps, where a sideways step is one farther too.
	FState Base = Open(0, TArray<FCard>());
	Base.Players[0].AISkill = 0;
	Base.Pieces.Add(Mon(TEXT("X"), 0, 3, 3, 5));
	for (int32 Walking = 0; Walking <= 1; ++Walking)
	{
		GAIWalkDistance = Walking;
		// The AI's measure of how far a square is from the rival leader: on an open board, walking is across plus up.
		auto Far = [Walking](int32 X, int32 Y) { return Walking ? FMath::Abs(X - 3) + FMath::Abs(Y - 6) : FMath::Max(FMath::Abs(X - 3), FMath::Abs(Y - 6)); };
		auto StepsBack = [&Far](const FAction& A) { return MovesX(A) && Far(A.X, A.Y) > Far(3, 3); };
		int32 BackToday = 0, BackForward = 0, Changed = 0;
		for (uint32 Seed = 1; Seed <= 400; ++Seed)
		{
			FState S = Base;
			S.Seed = Seed;
			GAIMisjudgeForward = 0;
			const FAction Today = AINextAction(S);
			GAIMisjudgeForward = 1;
			const FAction WithKnob = AINextAction(S);
			BackToday += StepsBack(Today) ? 1 : 0;
			BackForward += StepsBack(WithKnob) ? 1 : 0;
			Changed += (!StepsBack(Today) && Today.ToString() != WithKnob.ToString()) ? 1 : 0;
		}
		const TCHAR* Measure = Walking ? TEXT("walking steps") : TEXT("king steps");
		AddInfo(FString::Printf(TEXT("WARLOK_MISJUDGE_FORWARD %s: X steps farther on %d of 400 seeds today, %d with the knob"), Measure, BackToday, BackForward));
		TestTrue(*FString::Printf(TEXT("%s: today a misjudged step away from the leader is taken on some seeds"), Measure), BackToday > 0);
		TestEqual(*FString::Printf(TEXT("%s: with GAIMisjudgeForward 1, never"), Measure), BackForward, 0);
		TestEqual(*FString::Printf(TEXT("%s: and every other choice stays today's"), Measure), Changed, 0);
	}
	return true;
}

// ===================== parity with the web AI =====================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AIParityAI, "Warlok.Core.RunV2.AI.ParityWithTheWebAIOnTodaysRules", RV2AI_TEST_FLAGS)
bool FRV2AIParityAI::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// Run v2's AI switches alone, on today's duel rules: only WarlokRulesAI.cpp decides this one.
	SetAIV2();
	ExpectWebParity(*this, TEXT("WARLOK_V2_PARITY ai"), GWebAIV2Hash, GWebAIV2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRV2AIParityDuel, "Warlok.Core.RunV2.AI.ParityWithTheWebDuelV2", RV2AI_TEST_FLAGS)
bool FRV2AIParityDuel::RunTest(const FString&)
{
	using namespace RV2AI;
	FKnobs Restore;
	// The duel v2 set: the AI switches with the duel's v2 rules, so this passes only when both the rules core and the AI play
	// the web's v2 duel.
	GAllowFaceDown = 0;
	GBurstFromHand = 4; // EHand::Straight: a Straight and up
	GBurstChips = 0;
	GHandSize = 5;
	GDrawPerTurn = 2;
	GHandMax = 7;
	GPlayerDrawAssist = 0;
	GAIBluffPercent = 0;
	SetAIV2();
	ExpectWebParity(*this, TEXT("WARLOK_V2_PARITY duel"), GWebDuelV2Hash, GWebDuelV2);
	return true;
}

} // namespace WarlokRunV2AITests

#endif // WITH_DEV_AUTOMATION_TESTS
