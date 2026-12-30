// Basic greedy duel AI (Obsidian "Warlok Chess - Rules" §8), ported 1:1 from web/src/engine/ai.ts.
// Sorting uses StableSort everywhere because JS Array.prototype.sort is stable; that keeps the
// AI-vs-AI parity check against the TS engine exact.
#include "WarlokRulesCore.h"
#include "WarlokMonsterDecks.h"

namespace WarlokCore
{
	static int32 Dist(int32 AX, int32 AY, int32 BX, int32 BY) { return FMath::Max(FMath::Abs(AX - BX), FMath::Abs(AY - BY)); }

	/** Chips (Oct 31 2026): the move scores below were tuned on LP, so a chip of ATK or damage weighs the 100 LP it was and
	 *  the AI makes the same choices. */
	static constexpr int32 ScorePerChip = 100;

	/** Oct 30 2026: the room the AI keeps round its leader (WarlokRulesCore.h; warlok.AI.KeepFree in the console). */
	int32 GAIKeepFree = 1;

	/** Run v2 (docs/RUN_V2_PLAN.md §2.5 in warlok-chess-web; WarlokRulesCore.h; warlok.AI.* in the console). Each default is
	 *  today's AI, so the golden hash holds. The web duel's twins: RULES.aiTrapOnlyThreatened, aiSummonFirst, aiWalkDistance,
	 *  aiStepWeight, aiDanger, aiCaptainReach (web/src/engine/ai.ts); GAIMisjudgeForward is Unreal's own. */
	int32 GAITrapOnlyThreatened = 0;
	int32 GAISummonFirst = 0;
	int32 GAIWalkDistance = 0;
	int32 GAIStepWeight = 65; // ScoreMove's +65 a step of progress toward the rival leader (a literal until run v2)
	int32 GAIDanger = 65;     // ScoreMove's -65 for a square a visible enemy could beat it on (a literal until run v2)
	int32 GAICaptainReach = 0;
	int32 GAIMisjudgeForward = 0;

	static bool InRing(const FPiece* L, int32 X, int32 Y) { return L && Dist(L->X, L->Y, X, Y) == 1; }

	/** A unit's one step, as the rules walk it (WarlokRulesCore.cpp StepDirs): up, down, left or right, or with Run v2's
	 *  GDiagonalSteps any of the 8 ways, the orthogonal four first. The AI's walking measures follow it. */
	static const int32 AIOrthoSteps[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	static const int32 AIKingSteps[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
	static int32 AIStepDirs(const int32 (*&OutDirs)[2])
	{
		if (GDiagonalSteps != 0) { OutDirs = AIKingSteps; return 8; }
		OutDirs = AIOrthoSteps;
		return 4;
	}

	/** Run v2 (GSpellsFree): the most spells and traps the AI plays in a turn once they're free. The rules allow any number; this
	 *  only keeps a spell that draws (a Q of spades, with a second copy of a card in the deck or the grave) from looping its turn.
	 *  Playtest 10: a knob (warlok.AI.FreeSpells), 3 as it was. */
	int32 GAIFreeSpells = 3;

	// A side's skill (FPlayer::AISkill; Justin, Nov 2 2026: "the first one generally is kind of dumb and doesn't always make the
	// best plays"). At 100 nothing below applies, so the full AI and the golden hash stand. Lower, it overlooks things and
	// misjudges what it sees, and the rolls are the same all its turn, so what it overlooks it overlooks until its next go.
	static constexpr int32 SightAtZero = 40;   // % of its options a side of skill 0 notices; all of them at 100
	static constexpr int32 BlunderAtZero = 40; // % of them it misjudges at skill 0; none at 100

	static int32 SkillOf(const FState& S, int32 P) { return FMath::Clamp(S.Players[P].AISkill, 0, 100); }

	static int32 SkillRoll(const FState& S, const TCHAR* What, const FString& Key)
	{
		return static_cast<int32>(Fnv1a(FString::Printf(TEXT("%u:%d:%s:%s"), S.Seed, S.Turn, What, *WarlokMonsters::ClassicIds(Key))) % 100u);
	}

	static bool Notices(const FState& S, int32 P, const TCHAR* What, const FString& Key = FString())
	{
		const int32 Skill = SkillOf(S, P);
		return Skill >= 100 || SkillRoll(S, What, Key) < SightAtZero + (100 - SightAtZero) * Skill / 100;
	}

	static bool Misjudges(const FState& S, int32 P, const TCHAR* What, const FString& Key = FString())
	{
		const int32 Skill = SkillOf(S, P);
		return Skill < 100 && SkillRoll(S, What, Key + TEXT("!")) < BlunderAtZero * (100 - Skill) / 100;
	}

	/** P's free squares round its leader (where it summons), less the ones the rival could fill on its next turn: one each for
	 *  its monsters and leader off the ring that can step onto one, and one for its card if its own summon squares reach one.
	 *  Taken: a square about to be filled. */
	static int32 SpareSquares(const FState& S, int32 P, const FSquare* Taken = nullptr)
	{
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return 0; }
		TArray<FSquare> Free = SummonSquares(S, P);
		if (Taken) { Free.RemoveAll([Taken](const FSquare& Q) { return Q.X == Taken->X && Q.Y == Taken->Y; }); }
		auto IsFree = [&Free](int32 X, int32 Y) { return Free.ContainsByPredicate([X, Y](const FSquare& Q) { return Q.X == X && Q.Y == Y; }); };
		TSet<int32> Reach;
		int32 Fillers = 0;
		for (const FPiece& E : S.Pieces)
		{
			const bool bMover = E.Kind == EPieceKind::Monster || E.Kind == EPieceKind::Leader;
			if (E.Owner == P || !bMover || E.Bound > 0 || InRing(L, E.X, E.Y)) { continue; } // one already on the ring only swaps squares
			bool bFills = false;
			for (const FSquare& M : LegalMoves(S, E))
			{
				if (!M.bAttack && IsFree(M.X, M.Y)) { Reach.Add(M.Y * Board + M.X); bFills = true; }
			}
			Fillers += bFills ? 1 : 0;
		}
		bool bCard = false;
		for (const FSquare& Q : SummonSquares(S, Other(P))) { if (IsFree(Q.X, Q.Y)) { Reach.Add(Q.Y * Board + Q.X); bCard = true; } }
		Fillers += bCard ? 1 : 0;
		return Free.Num() - FMath::Min(Reach.Num(), Fillers);
	}

	/** The squares round (X,Y) on the board and off Labyrinth: 8 in the open, 5 on an edge, 3 in a corner. */
	static int32 OpenSides(const FState& S, int32 X, int32 Y)
	{
		int32 N = 0;
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				if ((Dx || Dy) && InBounds(X + Dx, Y + Dy) && TerrainAt(S, X + Dx, Y + Dy) != ETerrainKind::Wall) { ++N; }
			}
		}
		return N;
	}

	/** Could a monster on Q, next to P's leader, step off the ring: an empty square up, down, left or right of it (any of the 8 with
	 *  GDiagonalSteps), off the ring. */
	static bool HasRingExit(const FState& S, int32 P, const FSquare& Q)
	{
		const FPiece* L = LeaderOf(S, P);
		const int32 (*StepWays)[2] = nullptr;
		const int32 NumWays = AIStepDirs(StepWays);
		for (int32 d = 0; d < NumWays; ++d)
		{
			const int32 X = Q.X + StepWays[d][0], Y = Q.Y + StepWays[d][1];
			if (InBounds(X, Y) && TerrainAt(S, X, Y) != ETerrainKind::Wall && !PieceAt(S, X, Y) && L && Dist(L->X, L->Y, X, Y) >= 2) { return true; }
		}
		return false;
	}

	bool BestFusion(const FState& S, int32 P, FBestFusion& Out)
	{
		const FPlayer& Pl = S.Players[P];
		bool bFound = false;
		const int32 N = Pl.Hand.Num();
		for (int32 Mask = 1; Mask < (1 << N); ++Mask)
		{
			TArray<FCard> Sub;
			for (int32 i = 0; i < N; ++i) { if (Mask & (1 << i)) { Sub.Add(Pl.Hand[i]); } }
			if (Sub.Num() < 2) { continue; }
			FFusionResult Fr;
			if (!FusionResult(Sub, Fr)) { continue; }
			if (!bFound || Fr.Atk > Out.Atk || (Fr.Atk == Out.Atk && Sub.Num() < Out.Cards.Num()))
			{
				Out.Cards = Sub;
				Out.Atk = Fr.Atk;
				bFound = true;
			}
		}
		return bFound;
	}

	/** Does a side of its skill see this kind of hand this turn? Never at From or below, always at To or above, some turns between. */
	static bool SeesHand(const FState& S, int32 P, const TCHAR* What, int32 From, int32 To)
	{
		const int32 Skill = SkillOf(S, P);
		return Skill >= To || (Skill > From && SkillRoll(S, What, FString()) < 100 * (Skill - From) / (To - From));
	}

	/** The fusion a side of its skill plays, if any. Full skill: the strongest of everything in its hand. Lower, it may not notice
	 *  one this turn; hands of 3, 4 and 5 cards, and J, Q, K and A as fusion cards, come into its sight as skill rises (at 25 and
	 *  below it sees pairs of monsters only); and it may misjudge which is strongest. What it can field is what the sweep moves
	 *  most (Warlok.Core.Run.RivalSkillReport). */
	static bool ChooseFusion(const FState& S, int32 P, FBestFusion& Out)
	{
		const int32 Skill = SkillOf(S, P);
		if (Skill >= 100) { return BestFusion(S, P, Out); }
		if (!Notices(S, P, TEXT("fuse"))) { return false; }
		const FPlayer& Pl = S.Players[P];
		const bool bRoyals = SeesHand(S, P, TEXT("seeroyals"), 20, 80);
		const int32 MaxCards = SeesHand(S, P, TEXT("see5"), 60, 100) ? 5 : (SeesHand(S, P, TEXT("see4"), 40, 80) ? 4 : (SeesHand(S, P, TEXT("see3"), 25, 75) ? 3 : 2));
		const int32 N = Pl.Hand.Num();
		TArray<FBestFusion> Seen;
		for (int32 Mask = 1; Mask < (1 << N); ++Mask)
		{
			TArray<FCard> Sub;
			bool bFits = true;
			for (int32 i = 0; i < N; ++i)
			{
				if (Mask & (1 << i)) { Sub.Add(Pl.Hand[i]); bFits &= bRoyals || IsNumber(Pl.Hand[i]); }
			}
			if (!bFits || Sub.Num() < 2 || Sub.Num() > MaxCards) { continue; }
			FFusionResult Fr;
			if (!FusionResult(Sub, Fr)) { continue; }
			FBestFusion F;
			F.Cards = Sub;
			F.Atk = Fr.Atk;
			Seen.Add(F);
		}
		if (Seen.Num() == 0) { return false; }
		if (Misjudges(S, P, TEXT("fusepick"))) { Out = Seen[SkillRoll(S, TEXT("fusewhich"), FString()) % Seen.Num()]; return true; }
		Out = Seen[0];
		for (const FBestFusion& F : Seen)
		{
			if (F.Atk > Out.Atk || (F.Atk == Out.Atk && F.Cards.Num() < Out.Cards.Num())) { Out = F; }
		}
		return true;
	}

	bool BestSummonSquare(const FState& S, int32 P, FSquare& Out)
	{
		const FPiece* Foe = LeaderOf(S, Other(P));
		TArray<FSquare> Sq = SummonSquares(S, P);
		if (!Foe || Sq.Num() == 0) { return false; }
		Sq.StableSort([Foe](const FSquare& A, const FSquare& B)
		{
			const int32 Da = Dist(A.X, A.Y, Foe->X, Foe->Y), Db = Dist(B.X, B.Y, Foe->X, Foe->Y);
			if (Da != Db) { return Da < Db; }
			return A.X < B.X;
		});
		Out = Sq[0];
		return true;
	}

	static const FCard* FindRank(const FPlayer& Pl, int32 Rank)
	{
		return Pl.Hand.FindByPredicate([Rank](const FCard& C) { return C.Rank == Rank; });
	}

	/** Phase F4: % chance the AI summons face-down (bluff); kept low (15%) to invite open, fast battles. */
	int32 GAIBluffPercent = 15;

	static int32 BluffRoll(const FState& S, const FString& Key)
	{
		// Oct 26 2026: keyed on the classic card id, so a monster deck's cards bluff exactly as the classic ones.
		return static_cast<int32>(Fnv1a(FString::Printf(TEXT("%u:%d:%s"), S.Seed, S.Turn, *WarlokMonsters::ClassicIds(Key))) % 100u);
	}

	/** Face-down weak cards in DEF (only <= 4 ATK), face-down stronger cards in ATK so the board stays aggressive. Run v2
	 *  (GAllowFaceDown 0, face-up only): always face-up in attack, so it never bluffs, whatever GAIBluffPercent says. */
	static void ChooseSummonPosition(const FState& S, const FString& Key, int32 Atk, int32 Chance, bool& bOutFaceDown, EStance& OutStance)
	{
		bOutFaceDown = false;
		OutStance = EStance::Atk;
		if (GAllowFaceDown == 0 || BluffRoll(S, Key) >= Chance) { return; }
		bOutFaceDown = true;
		OutStance = Atk <= 4 ? EStance::Def : EStance::Atk;
	}

	/** Best summon square for a specific element: favors +5 home terrain, avoids -5 rival terrain, then nearest rival leader. */
	static bool BestSummonSquareFor(const FState& S, int32 P, EElement El, FSquare& Out)
	{
		const FPiece* Foe = LeaderOf(S, Other(P));
		TArray<FSquare> Sq = SummonSquares(S, P);
		if (!Foe || Sq.Num() == 0) { return false; }
		FPiece Probe;
		Probe.Owner = P;
		Probe.Kind = EPieceKind::Monster;
		Probe.Element = El;
		Sq.StableSort([&S, Foe, &Probe](const FSquare& A, const FSquare& B)
		{
			const int32 Ma = TerrainMod(Probe, TerrainAt(S, A.X, A.Y));
			const int32 Mb = TerrainMod(Probe, TerrainAt(S, B.X, B.Y));
			if (Ma != Mb) { return Ma > Mb; }
			const int32 Da = Dist(A.X, A.Y, Foe->X, Foe->Y), Db = Dist(B.X, B.Y, Foe->X, Foe->Y);
			if (Da != Db) { return Da < Db; }
			return A.X < B.X;
		});
		Out = Sq[0];
		return true;
	}

	static bool EnemyNearLeader(const FState& S, int32 P, int32 Range)
	{
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return false; }
		for (const FPiece* E : MonstersOf(S, Other(P))) { if (Dist(E->X, E->Y, L->X, L->Y) <= Range) { return true; } }
		return false;
	}

	static TArray<const FPiece*> LeaderThreats(const FState& S, int32 P); // below; run v2's trap rule reads it

	static bool ChooseCardPlay(const FState& S, int32 P, FAction& Out)
	{
		const FPlayer& Pl = S.Players[P];
		// Run v2 (GSpellsFree; Justin, Playtest 4: "as many spells as I want per turn but only one monster"): a spell or a trap no
		// longer spends the turn's play, so the AI may cast several and still summon once (bCardPlayed: its monster is down). Each
		// call plans one play from the board as it now stands, the spells it still sees worth casting first or after its monster,
		// and it stops at GAIFreeSpells a turn so a spell that draws can't loop it. Off, both are today's one card a turn.
		const bool bMonsterLeft = !Pl.bCardPlayed;
		const bool bSpellLeft = GSpellsFree != 0 ? Pl.SpellsPlayed < FMath::Max(1, GAIFreeSpells) : bMonsterLeft;
		if (!bMonsterLeft && !bSpellLeft) { return false; }
		// Below full skill it may sit on its cards this turn -- never while an enemy monster is closing on its leader (playtest 18).
		if (!EnemyNearLeader(S, P, 3) && Misjudges(S, P, TEXT("nocard"))) { return false; }
		const FPlayer& Foe = S.Players[Other(P)];
		const int32 FoeMonsters = MonstersOf(S, Other(P)).Num();
		const TArray<const FPiece*> Mine = MonstersOf(S, P);
		FSquare Sq;
		const bool bHaveSq = BestSummonSquare(S, P, Sq);
		const bool bKeep = GAIKeepFree > 0;
		const bool bWallOk = !bKeep || (bHaveSq && SpareSquares(S, P, &Sq) >= GAIKeepFree);
		const bool bWalkerOk = bWallOk || (bHaveSq && HasRingExit(S, P, Sq) && SpareSquares(S, P) >= GAIKeepFree);
		const bool bRoom = bMonsterLeft && Mine.Num() < FieldLimit && bHaveSq && bWalkerOk; // a fusion or a summon: the monster play

		// 1) Lethal direct burn spells first!
		const FCard* Wind = Pl.Hand.FindByPredicate([](const FCard& C) { return C.Rank == 14 && C.Suit == ESuit::S; });
		const FCard* Rain = Pl.Hand.FindByPredicate([](const FCard& C) { return C.Rank == 14 && C.Suit == ESuit::C; });
		const FCard* QClub = Pl.Hand.FindByPredicate([](const FCard& C) { return C.Rank == 12 && C.Suit == ESuit::C; });
		const bool bSeesFinish = bSpellLeft && Notices(S, P, TEXT("finish"));
		if (Wind && bSeesFinish && Foe.LP <= StrikeChips()) { Out = FAction::Spell(Wind->Id); return true; } // Gale Strike (its chips: the rules', GRoyalScale)
		if (Rain && bSeesFinish && FoeMonsters > 0 && Foe.LP <= RainChips(FoeMonsters)) { Out = FAction::Spell(Rain->Id); return true; } // Inferno Nova
		if (QClub && bSeesFinish && Foe.LP <= VolcanoChips()) { Out = FAction::Spell(QClub->Id); return true; } // Volcanic Surge

		// 2) Rupture (A♦) shatters a big enemy fusion immediately!
		const FCard* Rupture = Pl.Hand.FindByPredicate([](const FCard& C) { return C.Rank == 14 && C.Suit == ESuit::D; });
		if (bSpellLeft && Rupture && FoeMonsters > 0 && Notices(S, P, TEXT("rupture")))
		{
			const FPiece* StrongFoe = StrongestEnemyMonster(S, P);
			if (StrongFoe && PerceivedAtk(S, *StrongFoe, P) >= 18) { Out = FAction::Spell(Rupture->Id); return true; }
		}

		// 3) Strong poker fusions first (always prefer home terrain summon square!).
		if (bRoom)
		{
			int32 BestSummonAtk = 0;
			for (const FCard& C : Pl.Hand) { if (IsNumber(C)) { BestSummonAtk = FMath::Max(BestSummonAtk, MonsterAtk(C)); } }
			FBestFusion F;
			if (ChooseFusion(S, P, F) && F.Atk >= BestSummonAtk)
			{
				FFusionResult Fr;
				FSquare FuseSq = Sq;
				if (FusionResult(F.Cards, Fr))
				{
					FSquare ElemSq;
					if (BestSummonSquareFor(S, P, Fr.Element, ElemSq)
						&& (!bKeep || SpareSquares(S, P, &ElemSq) >= GAIKeepFree || HasRingExit(S, P, ElemSq)))
					{
						FuseSq = ElemSq;
					}
				}
				TArray<FString> Ids;
				for (const FCard& C : F.Cards) { Ids.Add(C.Id); }
				bool bDown = false;
				EStance St = EStance::Atk;
				ChooseSummonPosition(S, FString::Join(Ids, TEXT("+")), F.Atk, GAIBluffPercent / 2, bDown, St);
				if (!bWallOk) { St = EStance::Atk; }
				Out = FAction::Fuse(Ids, FuseSq.X, FuseSq.Y, bDown, St);
				return true;
			}
		}

		// 5) Summon strongest number monster onto its best terrain square! Run v2 (GAISummonFirst): straight after a fusion, before
		//    4's board spells, the heal and the trap; today after the trap (web ai.ts chooseCardPlay, summon()).
		auto SummonStrongest = [&]() -> bool
		{
			if (!bRoom) { return false; }
			TArray<const FCard*> Summonable;
			for (const FCard& C : Pl.Hand) { if (IsNumber(C)) { Summonable.Add(&C); } }
			Summonable.StableSort([](const FCard& A, const FCard& B) { return MonsterAtk(B) < MonsterAtk(A); });
			if (Summonable.Num() == 0) { return false; }
			const FCard* Pick = Misjudges(S, P, TEXT("summon")) ? Summonable[SkillRoll(S, TEXT("summonwhich"), FString()) % Summonable.Num()] : Summonable[0];
			FSquare MonSq = Sq;
			FSquare ElemSq;
			if (BestSummonSquareFor(S, P, CardElement(*Pick), ElemSq) // the element it lands as (Playtest 4: a monster's, GElementFromMonster)
				&& (!bKeep || SpareSquares(S, P, &ElemSq) >= GAIKeepFree || HasRingExit(S, P, ElemSq)))
			{
				MonSq = ElemSq;
			}
			bool bDown = false;
			EStance St = EStance::Atk;
			ChooseSummonPosition(S, Pick->Id, MonsterAtk(*Pick), GAIBluffPercent, bDown, St);
			if (!bWallOk) { St = EStance::Atk; }
			Out = FAction::Summon(Pick->Id, MonSq.X, MonSq.Y, bDown, St);
			return true;
		};
		if (GAISummonFirst != 0 && SummonStrongest()) { return true; }

		// 4) High-impact board spells: matching Jack (+9 + terrain cross!), or Inferno Nova / Gale Strike / Field Cataclysm Queens when we have board presence.
		if (bSpellLeft && Mine.Num() >= 1 && Notices(S, P, TEXT("spell")))
		{
			for (const FCard& C : Pl.Hand)
			{
				if (C.Rank != 11) { continue; }
				const EElement El = SuitElement(C.Suit);
				const FPiece* Match = nullptr;
				for (const FPiece* M : Mine)
				{
					if (M->Element == El && (!Match || EffectiveAtk(S, *M) > EffectiveAtk(S, *Match))) { Match = M; }
				}
				if (Match) { Out = FAction::Spell(C.Id, Match->Id); return true; }
			}
			if (Rain && FoeMonsters >= 2) { Out = FAction::Spell(Rain->Id); return true; }
			if (Wind && Mine.Num() >= 2) { Out = FAction::Spell(Wind->Id); return true; }
		}
		const FCard* Queen = bSpellLeft ? FindRank(Pl, 12) : nullptr;
		if (Queen && (Mine.Num() >= 2 || (Queen->Suit == ESuit::H && Pl.LP <= GStartLP - 15)) && Notices(S, P, TEXT("heal")))
		{
			Out = FAction::Spell(Queen->Id);
			return true;
		}
		// Set a trap when the rival closes in on our leader so traps stay a live threat! Run v2 (GAITrapOnlyThreatened): only when
		// one of the rival's units can reach our leader on its next turn (LeaderThreats; today: one within 3 squares), here and in
		// 6's fallback (web ai.ts trapWanted).
		const FCard* King = FindRank(Pl, 13);
		const bool bCanTrap = bSpellLeft && King && TrapsOf(S, P).Num() < TrapLimit && SummonSquares(S, P).Num() >= 3 && FoeMonsters > 0 && bWallOk
			&& (GAITrapOnlyThreatened == 0 || LeaderThreats(S, P).Num() > 0);
		if (bCanTrap && (GAITrapOnlyThreatened != 0 || EnemyNearLeader(S, P, 3))) { Out = FAction::SetTrap(King->Id, Sq.X, Sq.Y); return true; }

		if (GAISummonFirst == 0 && SummonStrongest()) { return true; }

		// 6) Fallback spells & traps (run v2, GSpellsFree: also after its monster, while it still has free plays left).
		if (!bSpellLeft) { return false; }
		for (const FCard& C : Pl.Hand)
		{
			if (C.Rank != 14) { continue; }
			if (C.Suit == ESuit::S || FoeMonsters > 0) { Out = FAction::Spell(C.Id); return true; }
		}
		if (bCanTrap) { Out = FAction::SetTrap(King->Id, Sq.X, Sq.Y); return true; }
		if (Queen) { Out = FAction::Spell(Queen->Id); return true; }
		const FCard* Jack = FindRank(Pl, 11);
		if (Jack && Mine.Num())
		{
			TArray<const FPiece*> SortedMine = Mine;
			const EElement El = SuitElement(Jack->Suit);
			SortedMine.StableSort([&S, El](const FPiece& A, const FPiece& B)
			{
				const int32 Ma = A.Element == El ? 1 : 0, Mb = B.Element == El ? 1 : 0;
				if (Ma != Mb) { return Mb < Ma; }
				return EffectiveAtk(S, B) < EffectiveAtk(S, A);
			});
			Out = FAction::Spell(Jack->Id, SortedMine[Misjudges(S, P, TEXT("jack")) ? SkillRoll(S, TEXT("jackwhich"), FString()) % SortedMine.Num() : 0]->Id);
			return true;
		}
		return false;
	}

	/** Highest enemy ATK that could reach (x,y) next turn, approximated as adjacency or a sliding line.
	 *  F4: a face-down enemy only threatens adjacent squares, at the guessed ATK. */
	static int32 ThreatAt(const FState& S, int32 P, int32 X, int32 Y)
	{
		int32 Worst = 0;
		for (const FPiece* E : MonstersOf(S, Other(P)))
		{
			bool bReach = Dist(E->X, E->Y, X, Y) <= 1;
			if (!bReach && !IsHiddenFrom(*E, P))
			{
				for (const FSquare& M : LegalMoves(S, *E)) { if (M.X == X && M.Y == Y) { bReach = true; break; } }
			}
			if (bReach) { Worst = FMath::Max(Worst, PerceivedAtk(S, *E, P)); }
		}
		return Worst;
	}

	/** Playtest 18 (Justin: "the enemy ai needs to be better, right now I just throw monsters at them and move them forward and the
	 *  enemy ai barely reacts"): the enemy monsters that can reach P's leader on their next turn. A face-down one counts only next
	 *  to it (as ThreatAt), a spellbound one not at all. */
	static TArray<const FPiece*> LeaderThreats(const FState& S, int32 P)
	{
		TArray<const FPiece*> Out;
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return Out; }
		for (const FPiece* E : MonstersOf(S, Other(P)))
		{
			if (E->Bound > 0) { continue; }
			if (Dist(E->X, E->Y, L->X, L->Y) <= 1) { Out.Add(E); continue; }
			if (IsHiddenFrom(*E, P)) { continue; }
			for (const FSquare& M : LegalMoves(S, *E)) { if (M.X == L->X && M.Y == L->Y) { Out.Add(E); break; } }
		}
		return Out;
	}

	/** Playtest 18: the reflexes every rival has, whatever its skill: take out a monster that threatens its leader (a win, or a
	 *  trade), or step into its way so it can't reach the leader any more (more if the blocker would survive its attack). */
	static int32 ReflexScore(const FState& S, const FPiece& Piece, const FSquare& M, const TArray<const FPiece*>& Threats)
	{
		if (Threats.Num() == 0) { return 0; }
		const int32 P = Piece.Owner;
		if (M.bAttack)
		{
			const FPiece* Def = PieceAt(S, M.X, M.Y);
			if (!Def || !Threats.Contains(Def)) { return 0; }
			const int32 Atk = EffectiveAtkAt(S, Piece, M.X, M.Y);
			const bool bDefending = Def->Stance == EStance::Def;
			const FCombatOutcome O = ResolveCombat(Atk, bDefending ? PerceivedDef(S, *Def, P) : PerceivedAtk(S, *Def, P), bDefending);
			return O.bDefenderDies ? (O.bAttackerDies ? 900 : 1500) : 0;
		}
		FState After = S;
		After.Log.Reset();
		FPiece* Moved = After.Pieces.FindByPredicate([&Piece](const FPiece& Q) { return Q.Id == Piece.Id; });
		if (!Moved) { return 0; }
		Moved->X = M.X;
		Moved->Y = M.Y;
		if (LeaderThreats(After, P).Num() >= Threats.Num()) { return 0; }
		return ThreatAt(After, P, M.X, M.Y) <= EffectiveAtkAt(S, Piece, M.X, M.Y) ? 700 : 350;
	}

	/** Run v2 (GAIWalkDistance; web ai.ts pathField): the walking distance from every square to (TX,TY), in orthogonal steps
	 *  round Labyrinth walls (any of the 8 ways with GDiagonalSteps: king steps round them); 99 where no walk reaches. Pieces
	 *  don't block: they move. Breadth-first from the target, so each square is first reached by a shortest walk. */
	struct FAIWalkField { int32 D[Board][Board]; };

	static void WalkField(const FState& S, int32 TX, int32 TY, FAIWalkField& Out)
	{
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { Out.D[Y][X] = 99; } }
		const int32 (*StepWays)[2] = nullptr;
		const int32 NumWays = AIStepDirs(StepWays);
		TArray<FIntPoint, TInlineAllocator<Board * Board>> Queue;
		Queue.Add(FIntPoint(TX, TY));
		Out.D[TY][TX] = 0;
		for (int32 i = 0; i < Queue.Num(); ++i)
		{
			const FIntPoint Q = Queue[i];
			for (int32 d = 0; d < NumWays; ++d)
			{
				const int32 NX = Q.X + StepWays[d][0], NY = Q.Y + StepWays[d][1];
				if (!InBounds(NX, NY) || S.Terrain[NY][NX] == ETerrainKind::Wall || Out.D[NY][NX] <= Out.D[Q.Y][Q.X] + 1) { continue; }
				Out.D[NY][NX] = Out.D[Q.Y][Q.X] + 1;
				Queue.Add(FIntPoint(NX, NY));
			}
		}
	}

	/** How far (X,Y) is from the rival leader Foe for the AI's sense of progress (web ai.ts toFoe): walking steps with
	 *  GAIWalkDistance on (Walk: WalkField to Foe's square), else king steps (Dist), today's measure. */
	static int32 ToFoe(const FPiece& Foe, const FAIWalkField* Walk, int32 X, int32 Y)
	{
		return Walk ? Walk->D[Y][X] : Dist(X, Y, Foe.X, Foe.Y);
	}

	/** Spare: SpareSquares for the mover's side (only read with GAIKeepFree on). Walk: the walking distances to the rival
	 *  leader with GAIWalkDistance on, else null (king steps). Run v2's terms are the web's scoreMove. */
	static int32 ScoreMove(const FState& S, const FPiece& Piece, const FSquare& M, int32 Spare, const FAIWalkField* Walk)
	{
		const int32 P = Piece.Owner;
		const FPiece* FoeLeader = LeaderOf(S, Other(P));
		const int32 Before = ToFoe(*FoeLeader, Walk, Piece.X, Piece.Y);
		const int32 After = ToFoe(*FoeLeader, Walk, M.X, M.Y);
		if (M.bAttack)
		{
			const FPiece& Def = *PieceAt(S, M.X, M.Y);
			const int32 Atk = EffectiveAtkAt(S, Piece, M.X, M.Y); // playtest 10: it fights with the terrain it moves onto
			if (Def.Kind == EPieceKind::Leader) { return 2400 + Atk * ScorePerChip; }
			if (IsSetCard(Def)) { return (Before - After) * 55 - 30; } // bolder probing of set cards
			const bool bDefending = Def.Stance == EStance::Def;
			const int32 DefAtk = PerceivedAtk(S, Def, P);
			const FCombatOutcome O = ResolveCombat(Atk, bDefending ? PerceivedDef(S, Def, P) : DefAtk, bDefending);
			// Conquest bonus makes winning battles even more attractive!
			if (O.bDefenderDies && !O.bAttackerDies) { return 1200 + (DefAtk + O.DefenderOwnerDamage + 4) * ScorePerChip; }
			if (O.bDefenderDies && O.bAttackerDies) { return DefAtk >= Atk ? 450 : 120; } // invite clashes instead of stalling
			return -450;
		}
		if (Piece.bFaceDown && Piece.Stance == EStance::Def) { return -1; } // F4: a set wall holds its square
		// Avoid stepping heavy units onto Crush tiles.
		if (TerrainAt(S, M.X, M.Y) == ETerrainKind::Crush && EffectiveAtkAt(S, Piece, M.X, M.Y) >= 25) { return -800; }
		int32 Score = (Before - After) * GAIStepWeight + TerrainMod(Piece, S.Terrain[M.Y][M.X]) * 24;
		const int32 Threat = ThreatAt(S, P, M.X, M.Y);
		if (Threat > EffectiveAtkAt(S, Piece, M.X, M.Y)) { Score -= GAIDanger; } // forward pressure no longer freezes into a stalemate
		// Run v2 (GAICaptainReach): a square it can hit the rival leader from on its next turn, by its legal moves from there.
		if (GAICaptainReach != 0)
		{
			FState Moved = S;
			Moved.Log.Reset();
			FPiece* Mover = Moved.Pieces.FindByPredicate([&Piece](const FPiece& Q) { return Q.Id == Piece.Id; });
			if (Mover)
			{
				Mover->X = M.X;
				Mover->Y = M.Y;
				for (const FSquare& Q : LegalMoves(Moved, *Mover))
				{
					if (Q.bAttack && Q.X == FoeLeader->X && Q.Y == FoeLeader->Y) { Score += GAICaptainReach; break; }
				}
			}
		}
		// Oct 30 (GAIKeepFree): a leader short of room has its units walk off the ring, past a threat when it has none to
		// spare, and none step onto it.
		if (GAIKeepFree > 0)
		{
			const FPiece* L = LeaderOf(S, P);
			const bool bFrom = InRing(L, Piece.X, Piece.Y), bTo = InRing(L, M.X, M.Y);
			if (bFrom && !bTo && Spare < GAIKeepFree) { Score += Spare <= 0 ? 200 : 100; }
			if (bTo && !bFrom && Spare - 1 < GAIKeepFree) { Score -= 100; }
		}
		return Score;
	}

	static bool ChooseLeaderMove(const FState& S, int32 P, FAction& Out)
	{
		const FPiece* L = LeaderOf(S, P);
		if (!L || !CanAct(S, *L)) { return false; }
		const TArray<const FPiece*> Enemies = MonstersOf(S, Other(P));
		bool bThreatened = false;
		for (const FPiece* E : Enemies)
		{
			for (const FSquare& M : LegalMoves(S, *E)) { if (M.X == L->X && M.Y == L->Y) { bThreatened = true; break; } }
			if (bThreatened) { break; }
		}
		// Playtest 18: a threatened leader always notices; otherwise, below full skill, it may not think of moving it.
		if (!bThreatened && !Notices(S, P, TEXT("leader"))) { return false; }
		const bool bKeep = GAIKeepFree > 0;
		const int32 SpareNow = bKeep ? SpareSquares(S, P) : 0;
		const bool bCramped = bKeep && SpareNow < GAIKeepFree;
		// DotR pacing: march the leader safely up toward mid-board (row 2 for P0, row 4 for P1) to extend summon reach & invite clashes!
		const int32 GoalY = P == 0 ? 2 : 4;
		const bool bWantAdvance = !bThreatened && !bCramped && ((P == 0 && L->Y < GoalY) || (P == 1 && L->Y > GoalY));
		if (!bThreatened && !bCramped && !bWantAdvance) { return false; }
		const int32 SidesNow = bKeep ? OpenSides(S, L->X, L->Y) : 0;
		struct FOpt { FSquare M; int32 T; int32 Spare; int32 Sides; int32 Fwd; };
		TArray<FOpt> Options;
		for (const FSquare& M : LegalMoves(S, *L))
		{
			if (M.bAttack || PieceAt(S, M.X, M.Y)) { continue; } // Oct 30: it never steps onto its own unit (that destroys it)
			int32 T = 0;
			for (const FPiece* E : Enemies) { if (Dist(E->X, E->Y, M.X, M.Y) <= 1) { ++T; } }
			int32 Spare = 0, Sides = 0;
			if (bKeep)
			{
				FState After = S;
				FPiece* Moved = After.Pieces.FindByPredicate([L](const FPiece& Q) { return Q.Id == L->Id; });
				Moved->X = M.X;
				Moved->Y = M.Y;
				Spare = SpareSquares(After, P);
				Sides = OpenSides(S, M.X, M.Y);
				if (Spare < FMath::Min(SpareNow, GAIKeepFree) || (Sides <= 3 && Sides < SidesNow)) { continue; }
			}
			const int32 Fwd = P == 0 ? (M.Y - L->Y) : (L->Y - M.Y);
			Options.Add({ M, T, Spare, Sides, Fwd });
		}
		if (Options.Num() == 0) { return false; }
		int32 Cur = 0;
		for (const FPiece* E : Enemies) { if (Dist(E->X, E->Y, L->X, L->Y) <= 1) { ++Cur; } }
		if (bThreatened)
		{
			Options.StableSort([bKeep](const FOpt& A, const FOpt& B)
			{
				if (A.T != B.T) { return A.T < B.T; }
				return bKeep && (A.Spare != B.Spare ? A.Spare > B.Spare : A.Sides > B.Sides);
			});
			if (Options[0].T < Cur || Cur > 0)
			{
				Out = FAction::MoveTo(L->Id, Options[0].M.X, Options[0].M.Y);
				return true;
			}
		}
		if (bCramped)
		{
			Options.StableSort([](const FOpt& A, const FOpt& B)
			{
				if (A.Spare != B.Spare) { return A.Spare > B.Spare; }
				return A.Sides != B.Sides ? A.Sides > B.Sides : A.T < B.T;
			});
			if (Options[0].Spare > SpareNow && Options[0].T <= Cur)
			{
				Out = FAction::MoveTo(L->Id, Options[0].M.X, Options[0].M.Y);
				return true;
			}
		}
		if (bWantAdvance)
		{
			for (const FOpt& Opt : Options)
			{
				if (Opt.Fwd > 0 && Opt.T == 0 && ThreatAt(S, P, Opt.M.X, Opt.M.Y) == 0)
				{
					Out = FAction::MoveTo(L->Id, Opt.M.X, Opt.M.Y);
					return true;
				}
			}
		}
		return false;
	}

	FAction AINextAction(const FState& S)
	{
		const int32 P = S.Current;
		if (S.IsOver()) { return FAction::EndTurn(); }
		FAction Card;
		if (ChooseCardPlay(S, P, Card)) { return Card; }
		bool bHaveBest = false;
		FAction Best;
		int32 BestScore = 0;
		TArray<const FPiece*> Mine;
		for (const FPiece* M : MonstersOf(S, P)) { if (CanAct(S, *M)) { Mine.Add(M); } }
		Mine.StableSort([&S](const FPiece& A, const FPiece& B) { return EffectiveAtk(S, B) < EffectiveAtk(S, A); });
		const int32 Spare = GAIKeepFree > 0 ? SpareSquares(S, P) : 0;
		const FPiece* MyLeader = LeaderOf(S, P);
		const bool bFull = SkillOf(S, P) >= 100;
		const TArray<const FPiece*> Threats = LeaderThreats(S, P); // playtest 18: what reaches its leader next turn
		// Run v2 (GAIWalkDistance): the walking distances to the rival leader, walked once for this whole choice. The web caches
		// its pathField per terrain and target square; one call here has one terrain and one target, so it's the same field.
		const FPiece* FoeLeader = LeaderOf(S, Other(P));
		FAIWalkField WalkStore = {};
		const FAIWalkField* Walk = nullptr;
		if (GAIWalkDistance != 0 && FoeLeader)
		{
			WalkField(S, FoeLeader->X, FoeLeader->Y, WalkStore);
			Walk = &WalkStore;
		}
		for (const FPiece* Piece : Mine)
		{
			// Below full skill it forgets this unit this turn -- not while its leader is threatened (playtest 18).
			if (Threats.Num() == 0 && Misjudges(S, P, TEXT("idle"), Piece->Id)) { continue; }
			for (const FSquare& M : LegalMoves(S, *Piece))
			{
				int32 Score = ScoreMove(S, *Piece, M, Spare, Walk);
				const int32 Reflex = ReflexScore(S, *Piece, M, Threats);
				Score += Reflex;
				// Playtest 18: a reflex (saving its leader) or a winning attack is never overlooked or misjudged, at any skill.
				if (!bFull && Reflex <= 0 && Score < 1000)
				{
					// It may miss this move, or take a bad one for a good one: a losing attack, a step into danger.
					const FString Key = FString::Printf(TEXT("%s@%d,%d"), *Piece->Id, M.X, M.Y);
					if (!Notices(S, P, TEXT("move"), Key)) { continue; }
					// Run v2 §2.5 (GAIMisjudgeForward 1: "a misjudged move never steps back"). A misjudged roll is what makes it take
					// a move it scored at 0 or less (a step back, a losing attack, a step into danger) for a good one (300). With the
					// knob on, that happens only for a move to a square no farther from the rival leader than the unit stands now, by
					// ScoreMove's measure (walking steps with GAIWalkDistance, else king steps; for an attack, the square attacked).
					// A step back it misjudges stays the bad move it scored, so it isn't taken; sideways and forward blunders stay.
					// Nothing new is rolled: the same Misjudges hash decides (the AI draws nothing from the duel's RNG), and at 0 the
					// distance is never read, so every game is today's.
					if (Score <= 0 && Misjudges(S, P, TEXT("move"), Key)
						&& (GAIMisjudgeForward == 0 || ToFoe(*FoeLeader, Walk, M.X, M.Y) <= ToFoe(*FoeLeader, Walk, Piece->X, Piece->Y)))
					{
						Score = 300;
					}
				}
				if (Score > 0 && (!bHaveBest || Score > BestScore))
				{
					Best = FAction::MoveTo(Piece->Id, M.X, M.Y);
					BestScore = Score;
					bHaveBest = true;
				}
			}
			if (!Notices(S, P, TEXT("stance"), Piece->Id)) { continue; }
			// Oct 30 (GAIKeepFree): on the ring of a leader short of room, no unit turns into a wall.
			const bool bShortRing = GAIKeepFree > 0 && Spare < GAIKeepFree && InRing(MyLeader, Piece->X, Piece->Y);
			if (Piece->Stance == EStance::Atk && ThreatAt(S, P, Piece->X, Piece->Y) > EffectiveAtk(S, *Piece)
				&& EffectiveDef(S, *Piece) >= EffectiveAtk(S, *Piece) && !bShortRing)
			{
				const int32 Score = 50;
				if (!bHaveBest || Score > BestScore)
				{
					Best = FAction::Toggle(Piece->Id);
					BestScore = Score;
					bHaveBest = true;
				}
			}
			// UX item 4: a defender holds its square until it switches back to attack, and the switch uses its move. A face-up
			// defender switches back once its square is safe again; face-down walls stay walls.
			if (Piece->Stance == EStance::Def && !Piece->bFaceDown && ThreatAt(S, P, Piece->X, Piece->Y) <= EffectiveAtk(S, *Piece))
			{
				const int32 Score = 30;
				if (!bHaveBest || Score > BestScore)
				{
					Best = FAction::Toggle(Piece->Id);
					BestScore = Score;
					bHaveBest = true;
				}
			}
			// Oct 30: and a defender there switches to attack, face-down walls too, so it can walk off next turn.
			if (bShortRing && Piece->Stance == EStance::Def && HasRingExit(S, P, { Piece->X, Piece->Y, false }))
			{
				const int32 Score = 60;
				if (!bHaveBest || Score > BestScore)
				{
					Best = FAction::Toggle(Piece->Id);
					BestScore = Score;
					bHaveBest = true;
				}
			}
		}
		if (bHaveBest) { return Best; }
		FAction LeaderMove;
		if (ChooseLeaderMove(S, P, LeaderMove)) { return LeaderMove; }
		return FAction::EndTurn();
	}
}
