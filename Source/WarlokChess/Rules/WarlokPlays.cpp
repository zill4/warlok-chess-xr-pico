#include "WarlokPlays.h"

// Moved from AWarlokXRCardHand (Describe, RunPlays) on 2026-10-28 so the flat 2D game plays cards by the same rules.

namespace WarlokCore
{
	FString DescribePlay(const FResult& R, const FAction& A)
	{
		const bool bFailed = R.Events.ContainsByPredicate([](const FEvent& E) { return E.bFusionFailed; });
		const FString Pre = bFailed ? FString(TEXT("NO HAND -> ")) : FString();
		// Nov 7 2026 (the UX audit: "9/7 ATK" was hard to read): the numbers named, and how the card lands in words.
		// Playtest 1 on the Mac (Justin, 2026-11-24: "show which way you are playing it"): a set card says it's in defense too.
		auto Tag = [](const FPiece& P)
		{
			return P.bFaceDown ? (P.Stance == EStance::Def ? TEXT("FACE-DOWN · DEFENSE") : TEXT("FACE-DOWN"))
				: (P.Stance == EStance::Def ? TEXT("DEFENSE") : TEXT("ATTACK"));
		};
		// Nov 3 2026: the numbers count the square, so the label says why they differ from the card's ("+3 ON MOUNTAIN").
		auto Ground = [&R](const FPiece& P)
		{
			const ETerrainKind T = TerrainAt(R.State, P.X, P.Y);
			const int32 Mod = TerrainMod(P, T);
			return Mod == 0 ? FString() : FString::Printf(TEXT("  %+d ON %s"), Mod, TerrainName(T));
		};
		for (const FEvent& E : R.Events)
		{
			if (E.Kind == EEventKind::Fusion)
			{
				if (const FPiece* P = FindPiece(R.State, E.PieceId))
				{
					// 2026-11-25 (fusions start face-down too): a Fusion Burst only fires face-up, so a face-down fusion says it gives it up.
					// Run v2 (docs/RUN_V2_PLAN.md §2.8): only when it had one to give (BurstFires), and never with face-down play off.
					const bool bGivesUpBurst = P->bFaceDown && GAllowFaceDown && BurstFires(E.Hand);
					return FString::Printf(TEXT("%s  %s -> %s\nATK %d · DEF %d · %s%s%s"), E.OtherId.IsEmpty() ? TEXT("FUSE") : TEXT("FUSE INTO"),
						*HandName(E.Hand), *P->Name, EffectiveAtk(R.State, *P), EffectiveDef(R.State, *P), Tag(*P),
						bGivesUpBurst ? TEXT(" · NO BURST") : TEXT(""), *Ground(*P)).ToUpper();
				}
			}
			if (E.Kind == EEventKind::Summon)
			{
				if (const FPiece* P = FindPiece(R.State, E.PieceId))
				{
					if (P->Kind == EPieceKind::Trap) { return (Pre + FString::Printf(TEXT("SET TRAP  %s"), *P->Name)).ToUpper(); }
					if (P->Kind == EPieceKind::Spell) { return (Pre + FString::Printf(TEXT("SET FACE-DOWN  %s\nFLIP IT ON THE BOARD TO CAST IT"), *P->Name)).ToUpper(); }
					return Pre + FString::Printf(TEXT("SUMMON  %s\nATK %d · DEF %d · %s%s"), *P->Name, EffectiveAtk(R.State, *P), EffectiveDef(R.State, *P), Tag(*P), *Ground(*P)).ToUpper();
				}
			}
			if (E.Kind == EEventKind::Spell)
			{
				return (Pre + FString::Printf(TEXT("%s\n%s"), *RoyalCardName(E.Card), E.bNoEffect ? TEXT("NO EFFECT NOW") : *E.Text)).ToUpper();
			}
		}
		return A.ToString().ToUpper();
	}

	FPlaysResult PlanPlays(const FState& St, const TArray<FString>& Ids, bool bDef, bool bSet, bool bCanPlay)
	{
		const double T0 = FPlatformTime::Seconds();
		FPlaysResult Out;
		FPlaysResult& R0 = Out;
		if (!bCanPlay)
		{
			R0.AnyError = St.Current != 0 ? TEXT("RIVAL'S TURN") : TEXT("WAIT A MOMENT");
			return Out;
		}
		const FCard* One = Ids.Num() == 1 ? St.Players[0].Hand.FindByPredicate([&Ids](const FCard& C) { return C.Id == Ids[0]; }) : nullptr;
		const EStance Stance = bDef ? EStance::Def : EStance::Atk;
		const bool bRoyalSpell = One && IsSpellCard(*One);
		const bool bSetSpell = bRoyalSpell && bSet;   // playtest 4: a J/Q/A set face-down on a square
		const bool bCastCard = One && (One->Rank == 12 || One->Rank == 14) && !bSet;
		const bool bSkipFailed = bCastCard || bSetSpell; // no "failed fusion" squares that would cast it by accident
		// A stack that fails on a face-up Q or A first (or a J with no monster of yours) casts that card, whichever square it's dropped on.
		const FCard* Kept = Ids.Num() >= 2 ? St.Players[0].Hand.FindByPredicate([&Ids](const FCard& C) { return C.Id == Ids[0]; }) : nullptr;
		const bool bKeptCasts = Kept && !bSet && (Kept->Rank == 12 || Kept->Rank == 14 || (Kept->Rank == 11 && MonstersOf(St, 0).Num() == 0));
		for (int32 Y = 0; Y < Board; ++Y)
		{
			for (int32 X = 0; X < Board; ++X)
			{
				TArray<FAction> Cand;
				if (One)
				{
					if (IsTrapCard(*One)) { Cand.Add(FAction::SetTrap(One->Id, X, Y)); }
					if (bSetSpell) { Cand.Add(FAction::SetSpell(One->Id, X, Y)); }
					// Run v2 (GAllowFaceDown 0, plan §4 Q1): a K is held face-down for its trap, but fused into your monster it is a fusion,
					// and fusions land face-up (face-down, the rules refuse it and the square stayed dark).
					const bool bSummonDown = bSet && (GAllowFaceDown || !IsTrapCard(*One));
					Cand.Add(FAction::Summon(One->Id, X, Y, bSummonDown, Stance)); // a number, or any card fusing into your monster
					if (One->Rank == 11 && !bSet)
					{
						if (const FPiece* P = PieceAt(St, X, Y)) { Cand.Add(FAction::Spell(One->Id, P->Id)); }
					}
				}
				else
				{
					Cand.Add(FAction::Fuse(Ids, X, Y, bSet, Stance));
				}
				FString FirstErr;
				bool bOk = false;
				FPlay Fallback;
				bool bHasFallback = false;
				for (const FAction& A : Cand)
				{
					const FResult R = ApplyAction(St, A);
					if (R.Ok())
					{
						FPlay Pl;
						Pl.Action = A;
						Pl.Label = DescribePlay(R, A);
						Pl.bFusion = R.Events.ContainsByPredicate([](const FEvent& E) { return E.Kind == EEventKind::Fusion; });
						Pl.bFailed = R.Events.ContainsByPredicate([](const FEvent& E) { return E.bFusionFailed; });
						Pl.bAnywhere = Pl.bFailed && bKeptCasts;
						if (Pl.bFailed && bSkipFailed) { continue; } // a lone Q / A casts anywhere, a set spell goes on a square
						if (Pl.bFailed && !bHasFallback) { Fallback = Pl; bHasFallback = true; continue; } // prefer a clean play (J: power-up)
						if (!Pl.bFailed)
						{
							R0.Plays.Add(FIntPoint(X, Y), Pl);
							bOk = true;
							break;
						}
						continue;
					}
					if (FirstErr.IsEmpty()) { FirstErr = R.Error; }
				}
				if (!bOk && bHasFallback)
				{
					R0.Plays.Add(FIntPoint(X, Y), Fallback);
					bOk = true;
				}
				if (!bOk && One && One->Rank == 11 && !bSet && !PieceAt(St, X, Y)) { FirstErr = TEXT("A power-up goes on one of your monsters."); }
				if (!bOk) { R0.Errors.Add(FIntPoint(X, Y), FirstErr.ToUpper()); }
			}
		}
		// Face-up Q / A cast over the board; a face-up J with no monster of yours casts too (playtest 4: no effect).
		const bool bJackNoMonster = One && One->Rank == 11 && !bSet && MonstersOf(St, 0).Num() == 0;
		if (bCastCard || bJackNoMonster)
		{
			const FAction A = FAction::Spell(One->Id);
			const FResult R = ApplyAction(St, A);
			if (R.Ok())
			{
				R0.bAnyPlay = true;
				R0.AnyPlay.Action = A;
				R0.AnyPlay.Label = TEXT("CAST  ") + DescribePlay(R, A);
			}
			else
			{
				R0.AnyError = R.Error.ToUpper();
			}
		}
		R0.Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		return Out;
	}

	EElement StagedMonsterElement(const TArray<FCard>& Cards)
	{
		if (Cards.Num() == 0) { return EElement::None; }
		// Playtest 4: a number card's element is CardElement's (a monster deck's card is its monster's, GElementFromMonster).
		if (Cards.Num() == 1) { return IsNumber(Cards[0]) ? CardElement(Cards[0]) : EElement::None; }
		FFusionResult FR;
		if (FusionResult(Cards, FR)) { return FR.Element; }
		return IsNumber(Cards[0]) ? CardElement(Cards[0]) : EElement::None;
	}

	FString SpellNowNote(const FState& St, int32 Me, const FCard& Card)
	{
		if (!IsSpellCard(Card) || Me < 0 || Me > 1) { return FString(); }
		if (Card.Rank == 11 && MonstersOf(St, Me).Num() == 0) { return TEXT("No monster of yours to power up yet"); }
		if (Card.Rank == 14 && Card.Suit != ESuit::S && MonstersOf(St, Other(Me)).Num() == 0) { return TEXT("No enemy monster on the board yet"); }
		return FString();
	}

	FStackPreview PreviewStack(const TArray<FCard>& Cards)
	{
		FStackPreview Out;
		if (Cards.Num() == 0)
		{
			return Out;
		}
		if (Cards.Num() == 1)
		{
			const FCard& C = Cards[0];
			if (IsNumber(C))
			{
				Out.Kind = EStackKind::Monster;
				Out.Head = TEXT("ONE CARD, A HIGH CARD");
				Out.Result = FString::Printf(TEXT("ATK %d · DEF %d"), MonsterAtk(C), MonsterDef(C));
				return Out;
			}
			Out.Kind = IsTrapCard(C) ? EStackKind::Trap : EStackKind::Spell;
			Out.Head = (CardLabel(C) + TEXT(" ") + RoyalCardName(C)).ToUpper();
			Out.Result = IsTrapCard(C) ? FString(TEXT("A TRAP, SET FACE-DOWN")) : RoyalCardText(C).ToUpper();
			return Out;
		}
		FFusionResult Fr;
		if (FusionResult(Cards, Fr))
		{
			Out.Kind = EStackKind::Fusion;
			Out.Head = FString::Printf(TEXT("%s -> %s"), *HandName(Fr.Hand), *Fr.Name).ToUpper();
			const FString Burst = FusionBurstText(Fr.Hand);
			Out.Result = Burst.IsEmpty()
				? FString::Printf(TEXT("ATK %d · DEF %d"), Fr.Atk, Fr.Def)
				: FString::Printf(TEXT("ATK %d · DEF %d · %s"), Fr.Atk, Fr.Def, *Burst.ToUpper());
			return Out;
		}
		// No hand, so the first card is played and the others go to the grave (playtest 26: the tray burns). Said before you commit.
		Out.Kind = EStackKind::Failed;
		Out.Head = TEXT("NO HAND");
		TArray<FString> Grave;
		for (int32 i = 1; i < Cards.Num(); ++i) { Grave.Add(CardLabel(Cards[i])); }
		Out.Result = FString::Printf(TEXT("%s IS PLAYED, %s %s TO THE GRAVE"), *CardLabel(Cards[0]), *FString::Join(Grave, TEXT(" ")), Grave.Num() == 1 ? TEXT("GOES") : TEXT("GO"));
		for (int32 i = Cards.Num() - 1; i >= 0 && Cards.Num() > 2; --i)
		{
			TArray<FCard> Rest = Cards;
			Rest.RemoveAt(i);
			FFusionResult Dropped;
			if (FusionResult(Rest, Dropped))
			{
				const EHand H = Dropped.Hand;
				const bool bBare = H == EHand::TwoPair || H == EHand::Three || H == EHand::Four; // "IT'S TWO PAIR", not "A TWO PAIR"
				Out.Fix = FString::Printf(TEXT("DROP %s AND IT'S %s%s"), *CardLabel(Cards[i]), bBare ? TEXT("") : TEXT("A "), *HandName(H)).ToUpper();
				break;
			}
		}
		return Out;
	}
	FTurnLeft TurnLeft(const FState& S, int32 Player)
	{
		FTurnLeft T;
		if (Player < 0 || Player > 1 || S.IsOver()) { return T; }
		T.bMine = S.Current == Player;
		const FPlayer& Me = S.Players[Player];
		T.bCardPlayed = Me.bCardPlayed;
		T.bCardLeft = !Me.bCardPlayed && Me.Hand.Num() > 0;
		for (const FPiece& P : S.Pieces)
		{
			if (P.Owner != Player || P.Kind != EPieceKind::Monster) { continue; }
			++T.Monsters;
			if (P.bActed || P.Bound > 0) { continue; }
			if (LegalMoves(S, P).Num() > 0) { T.Ready.Add(FIntPoint(P.X, P.Y)); }
		}
		return T;
	}

	/** Playtest 10: a face-down card of the rival's beside (X,Y), the 8 squares round it: in run v2 a trap (only Ks set). */
	static bool BesideHiddenCard(const FState& S, int32 Player, int32 X, int32 Y)
	{
		for (const FPiece& P : S.Pieces)
		{
			if (P.Owner == 1 - Player && (P.Kind == EPieceKind::Trap || P.Kind == EPieceKind::Spell) && IsHiddenFrom(P, Player)
				&& FMath::Max(FMath::Abs(P.X - X), FMath::Abs(P.Y - Y)) <= 1) { return true; }
		}
		return false;
	}

	FCoachDemo CoachDemo(const FState& S, int32 Player, ECoachStep Step)
	{
		FCoachDemo D;
		if (Player < 0 || Player > 1 || S.IsOver() || Step == ECoachStep::None) { return D; }
		D.Step = Step;
		const FPiece* Foe = LeaderOf(S, 1 - Player); // toward the rival's leader: the move a new player would make first
		if (Step == ECoachStep::PlayCard)
		{
			const FPlayer& Me = S.Players[Player];
			// a monster first: the strongest (Nov 19 2026, the player journey goal: the first summon should land with weight)
			for (int32 i = 0; i < Me.Hand.Num(); ++i) { if (!IsRoyal(Me.Hand[i]) && (D.HandIndex < 0 || Me.Hand[i].Rank > Me.Hand[D.HandIndex].Rank)) { D.HandIndex = i; } }
			if (D.HandIndex < 0 && Me.Hand.Num() > 0) { D.HandIndex = 0; }
			for (const FSquare& Q : SummonSquares(S, Player)) { D.Lit.Add(FIntPoint(Q.X, Q.Y)); }
			FSquare Best;
			if (BestSummonSquare(S, Player, Best)) { D.To = FIntPoint(Best.X, Best.Y); }
			else if (D.Lit.Num() > 0) { D.To = D.Lit[0]; }
			// Nov 19 2026 (round 50, the player journey walk: the coach set a MOUNTAIN SHOGUN down at -3 on its rival terrain): onto the square
			// where the monster stands strongest, its home terrain, else plain ground, its rival terrain only when nothing else is free; of
			// squares as good, the one nearest the rival's leader (the square it chose before, when that one is as good).
			if (D.To.X >= 0 && Me.Hand.IsValidIndex(D.HandIndex) && IsNumber(Me.Hand[D.HandIndex]))
			{
				FPiece Probe;
				Probe.Kind = EPieceKind::Monster;
				Probe.Element = CardElement(Me.Hand[D.HandIndex]); // the element it will be summoned as (Playtest 4)
				const int32 ChosenMod = TerrainMod(Probe, TerrainAt(S, D.To.X, D.To.Y));
				int32 BestMod = ChosenMod, BestNear = MAX_int32;
				FIntPoint Better(-1, -1);
				for (const FSquare& Q : SummonSquares(S, Player))
				{
					const int32 Mod = TerrainMod(Probe, TerrainAt(S, Q.X, Q.Y));
					const int32 Near = Foe ? FMath::Abs(Q.X - Foe->X) + FMath::Abs(Q.Y - Foe->Y) : 0;
					if (Mod > BestMod || (Mod == BestMod && Mod > ChosenMod && Near < BestNear)) { BestMod = Mod; BestNear = Near; Better = FIntPoint(Q.X, Q.Y); }
				}
				if (Better.X >= 0) { D.To = Better; }
			}
			// Nov 19 2026 (Justin: a first duel "so straightforward in guidance that they shouldn't even need to think"): before a pick only
			// the coach's own square lights, so one thing glows; picking a card still lights every square it can take.
			if (D.To.X >= 0) { D.Lit = { D.To }; }
		}
		else if (Step == ECoachStep::MoveUnits)
		{
			const FTurnLeft T = TurnLeft(S, Player);
			if (T.Ready.Num() > 0)
			{
				D.From = T.Ready[0];
				// Nov 19 2026 (round 47, the player journey walk: the coach pointed a new player's ATK 3 scout at a SQUIRE of ATK 20, and in 2D
				// one click on its square made the move: -17 chips): the move it shows never loses on purpose. Of every ready monster's moves:
				// a hit on the rival's leader, else an attack it wins on what it can see, else a step onto an empty square toward the rival's
				// leader; an attack it would lose, or one on a face-down card, only when nothing else is left.
				int32 BestScore = MIN_int32;
				for (const FIntPoint& From : T.Ready)
				{
					const FPiece* P = PieceAt(S, From.X, From.Y);
					if (!P) { continue; }
					for (const FSquare& Q : LegalMoves(S, *P))
					{
						const FPiece* Other = PieceAt(S, Q.X, Q.Y);
						if (Other && Other->Owner == Player) { continue; }
						const int32 Dy = Foe ? FMath::Abs(Q.Y - Foe->Y) : 0;
						const int32 Dist = Foe ? FMath::Abs(Q.X - Foe->X) + Dy : 0;
						int32 Score = 1000 - Dist * 10 - Dy; // an empty square, nearer the rival's leader first, and of two as near, the one forward
						if (Other && Other->Kind == EPieceKind::Leader) { Score = BesideHiddenCard(S, Player, Q.X, Q.Y) ? -1500 - Dist : 3000; } // Playtest 11: a trap beside her leader
						else if (Other && IsHiddenFrom(*Other, Player)) { Score = -1000 - Dist; }
						else if (Other)
						{
							const int32 Mine = EffectiveAtkAt(S, *P, Q.X, Q.Y);
							const int32 Theirs = Other->Stance == EStance::Def ? EffectiveDef(S, *Other) : EffectiveAtk(S, *Other);
							Score = Mine > Theirs ? 2000 + FMath::Min(Mine - Theirs, 999) : -2000 - Dist;
							// Playtest 10: an attack beside the rival's face-down card walks into a trap (a guard trap springs on it).
							if (BesideHiddenCard(S, Player, Q.X, Q.Y)) { Score = -1500 - Dist; }
						}
						if (Score > BestScore) { BestScore = Score; D.From = From; D.To = FIntPoint(Q.X, Q.Y); }
					}
				}
				if (D.To.X >= 0) { D.Lit = { D.To }; } // one square, as the card step (Nov 19 2026)
			}
		}
		return D;
	}

	const TCHAR* CoachHowTo(ECoachStep Step, bool bXR)
	{
		switch (Step)
		{
		case ECoachStep::PlayCard:  return bXR ? TEXT("PINCH A CARD AND SET IT ON A LIT SQUARE") : TEXT("CLICK A CARD, THEN A LIT SQUARE");
		case ECoachStep::MoveUnits: return bXR ? TEXT("PINCH A GOLD-MARKED MONSTER AND MOVE IT") : TEXT("CLICK A GOLD-MARKED MONSTER, THEN A LIT SQUARE");
		case ECoachStep::EndTurn:   return bXR ? TEXT("TURN THE HOURGLASS OVER TO END YOUR TURN") : TEXT("CLICK END TURN, OR PRESS [SPACE]");
		default:                    return TEXT("");
		}
	}

	const TCHAR* CoachWhy(ECoachStep Step)
	{
		switch (Step)
		{
		case ECoachStep::PlayCard:  return TEXT("A MONSTER ON THE BOARD FIGHTS FOR YOU");
		case ECoachStep::MoveUnits: return TEXT("REACH THEIR LEADER TO TAKE THEIR CHIPS");
		case ECoachStep::EndTurn:   return TEXT("THE RIVAL PLAYS, THEN YOUR HAND REFILLS");
		default:                    return TEXT("");
		}
	}

	const TCHAR* CoachDefense(bool bXR)
	{
		// Run v2 (docs/RUN_V2_PLAN.md §2.7, Q2; GAllowFaceDown 0): a card lands face-up in attack and turns to defense on the board, which
		// uses its move: the picked unit's DEFENSE [R] in 2D; in XR a pinch picks it and a second pinch on it switches it.
		if (!GAllowFaceDown)
		{
			return bXR ? TEXT("FOR DEFENSE: SET IT DOWN, THEN PINCH IT TWICE") : TEXT("FOR DEFENSE: PLAY IT, CLICK IT, THEN [R]");
		}
		// Nov 19 2026 (the player journey walk): XR's defense is face-down only, so the hand turns over first; a pinch on a face-up card
		// is refused (it said to pinch, and a first player's pinch did nothing).
		return bXR ? TEXT("FOR DEFENSE: TURN YOUR HAND OVER, THEN PINCH THE CARD WITH YOUR OTHER HAND")
			: TEXT("FOR DEFENSE: PRESS [T] TWICE FIRST"); // Nov 19 2026: the panel holds about 40 letters, and from face-up attack it takes two presses
	}

	ECoachStep CoachStep(const FTurnLeft& T)
	{
		if (!T.bMine) { return ECoachStep::None; }
		if (T.bCardLeft) { return ECoachStep::PlayCard; }
		return T.Ready.Num() > 0 ? ECoachStep::MoveUnits : ECoachStep::EndTurn;
	}

	const TCHAR* CoachTitle(ECoachStep Step)
	{
		switch (Step)
		{
		case ECoachStep::PlayCard:  return TEXT("PLAY ONE CARD");
		case ECoachStep::MoveUnits: return TEXT("MOVE OR ATTACK");
		case ECoachStep::EndTurn:   return TEXT("END YOUR TURN");
		default:                    return TEXT("");
		}
	}

	const TCHAR* CoachWhere(const FTurnLeft& T, ECoachStep Step)
	{
		// A summon, a set spell and a trap all go on a free square round your leader (SummonSquares); a card only goes anywhere
		// else by fusing into a monster of yours, and you have none yet.
		return Step == ECoachStep::PlayCard && T.Monsters == 0 ? TEXT("NEXT TO YOUR LEADER") : TEXT("");
	}

	// ============================== Playtest 10: the guided first duel (WarlokPlays.h) ==============================

	TArray<FIntPoint> ReachOf(const FState& S, const FPiece& Piece)
	{
		TArray<FIntPoint> Out;
		for (const FSquare& Q : LegalMoves(S, Piece)) { Out.AddUnique(FIntPoint(Q.X, Q.Y)); }
		return Out;
	}

	TArray<const FPiece*> LeaderReachedBy(const FState& S, int32 P)
	{
		// As the AI's LeaderThreats (WarlokRulesAI.cpp) sees it: a face-down monster only from beside it, a bound one not at all.
		TArray<const FPiece*> Out;
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return Out; }
		for (const FPiece* E : MonstersOf(S, 1 - P))
		{
			if (E->Bound > 0) { continue; }
			if (FMath::Max(FMath::Abs(E->X - L->X), FMath::Abs(E->Y - L->Y)) <= 1) { Out.Add(E); continue; }
			if (IsHiddenFrom(*E, P)) { continue; }
			for (const FSquare& M : LegalMoves(S, *E)) { if (M.X == L->X && M.Y == L->Y) { Out.Add(E); break; } }
		}
		return Out;
	}

	FString HiddenCardKind() { return GAllowFaceDown ? FString(TEXT("A MONSTER, A SPELL OR A TRAP")) : FString(TEXT("A TRAP")); }
	FString HiddenCardAdvice()
	{
		return GAllowFaceDown ? FString(TEXT("It stays hidden until it battles or its owner flips it. Attack it to see what it is."))
			: FString(TEXT("Only traps are set face-down. It springs when a monster steps on it or attacks beside it."));
	}
	FString HiddenCardShort() { return GAllowFaceDown ? FString(TEXT("WHAT IS IT?")) : FString(TEXT("A TRAP")); }
	int32 TurnShown(const FState& S) { return FMath::Clamp((S.Turn + 1) / 2, 1, FMath::Max(1, GTurnLimit)); }

	FCoachLesson CoachLesson(const FState& S, int32 Player, bool bXR, const TCHAR* RivalName)
	{
		// Measured (Warlok.Report.TableOne, 400 duels of table 1): a seat that plays the full AI's moves beats Hana 79% of the time; one
		// that played hand-written lesson moves 56%, and one that followed the old coach's pointer 30%. So the move shown is the full
		// AI's own from your seat, and the words say why it's the move: the plan that beats her, one move at a time.
		FCoachLesson L;
		if (Player < 0 || Player > 1 || S.IsOver() || S.Current != Player) { return L; }
		const FTurnLeft T = TurnLeft(S, Player);
		if (!T.bMine) { return L; }
		const FPlayer& Me = S.Players[Player];
		const FPiece* FoeLeader = LeaderOf(S, 1 - Player);
		auto Upper = [](const FPiece& P) { return P.Name.ToUpper(); };
		const TCHAR* CastHow = bXR ? TEXT("PINCH THE CARD AND TURN YOUR HAND OVER TO CAST IT") : TEXT("CLICK THE CARD, THEN CAST [F]");

		// The expert's move: the full AI from your seat (a run duel's seat already plays at 100).
		FState Expert = S;
		Expert.Log.Reset();
		Expert.Players[Player].AISkill = 100;
		const FAction A = AINextAction(Expert);
		const int32 HandAt = Me.Hand.IndexOfByPredicate([&A](const FCard& C) { return C.Id == A.CardId || (A.CardIds.Num() > 0 && C.Id == A.CardIds[0]); });
		const FPiece* Mover = A.PieceId.IsEmpty() ? nullptr : FindPiece(S, A.PieceId);
		const FPiece* Target = A.Type == EActionType::Move ? PieceAt(S, A.X, A.Y) : nullptr;

		// Her monsters that reach your leader next turn: a warning on whatever the move is, unless the move is the guard.
		const TArray<const FPiece*> Threats = LeaderReachedBy(S, Player);
		const FPiece* Big = nullptr;
		for (const FPiece* E : Threats) { if (!Big || EffectiveAtk(S, *E) > EffectiveAtk(S, *Big)) { Big = E; } }
		const FString GuardWhy = Big ? FString::Printf(TEXT("HER %s (%d ATK) CAN HIT YOUR LEADER NEXT TURN"), *Upper(*Big), EffectiveAtk(S, *Big)) : FString();

		auto Play = [&L](ECoachLesson Kind, int32 HandIndex, FIntPoint To)
		{
			L.Kind = Kind;
			L.Demo.Step = ECoachStep::PlayCard;
			L.Demo.HandIndex = HandIndex;
			L.Demo.To = To;
			if (To.X >= 0) { L.Demo.Lit = { To }; }
		};
		auto Move = [&L](ECoachLesson Kind, FIntPoint From, FIntPoint To)
		{
			L.Kind = Kind;
			L.Demo.Step = ECoachStep::MoveUnits;
			L.Demo.From = From;
			L.Demo.To = To;
			L.Demo.Lit = { To };
		};

		// An attack beside her face-down card walks into a trap (in run v2 only Ks are set), and the AI can't see one: the coach's own
		// move instead, which never attacks beside one.
		if (A.Type == EActionType::Move && Target && Target->Owner != Player && BesideHiddenCard(S, Player, A.X, A.Y))
		{
			L.Kind = ECoachLesson::Trap;
			L.Title = TEXT("MIND HER FACE-DOWN CARD");
			L.How = GAllowFaceDown ? TEXT("IT MAY BE A TRAP: DON'T ATTACK BESIDE IT") : TEXT("IT'S A TRAP: DON'T ATTACK BESIDE IT");
			L.Why = TEXT("A TRAP BESIDE HER MONSTER CAN DESTROY YOURS AND TAKE YOUR CHIPS");
			const FCoachDemo D = CoachDemo(S, Player, ECoachStep::MoveUnits);
			if (D.IsValid() && D.To.X >= 0 && !(D.To == FIntPoint(A.X, A.Y))) { L.Demo = D; }
			return L;
		}

		switch (A.Type)
		{
		case EActionType::Fuse:
		{
			FFusionResult Fr;
			TArray<FCard> Cards;
			for (const FString& Id : A.CardIds) { if (const FCard* C = Me.Hand.FindByPredicate([&Id](const FCard& X) { return X.Id == Id; })) { Cards.Add(*C); } }
			if (Cards.Num() < 2 || !FusionResult(Cards, Fr)) { return L; }
			Cards.Sort([](const FCard& X, const FCard& Y) { return X.Rank < Y.Rank; });
			Play(ECoachLesson::Straight, HandAt, FIntPoint(A.X, A.Y));
			L.Title = FString::Printf(TEXT("FUSE YOUR %s"), *HandName(Fr.Hand).ToUpper());
			L.How = bXR ? TEXT("PICK THE CARDS IN YOUR DRAWER, THEN SET THEM DOWN") : TEXT("PRESS [G] FOR YOUR BEST HAND, THEN THE LIT SQUARE");
			L.Why = FString::Printf(TEXT("%s MAKE A %s OF %d ATK: NOTHING OF HERS BEATS IT"),
				*FString::JoinBy(Cards, TEXT(" "), [](const FCard& C) { return RankLabel(C.Rank); }), *Fr.Name.ToUpper(), Fr.Atk);
			break;
		}
		case EActionType::Summon:
		{
			if (!Me.Hand.IsValidIndex(HandAt)) { return L; }
			const FCard& C = Me.Hand[HandAt];
			Play(ECoachLesson::Summon, HandAt, FIntPoint(A.X, A.Y));
			L.Title = TEXT("SUMMON YOUR STRONGEST");
			L.How = bXR ? FString::Printf(TEXT("PINCH YOUR %s AND SET IT ON THE LIT SQUARE"), *RankLabel(C.Rank))
				: FString::Printf(TEXT("CLICK YOUR %s, THEN THE LIT SQUARE"), *RankLabel(C.Rank));
			FPiece Probe;
			Probe.Kind = EPieceKind::Monster;
			Probe.Element = CardElement(C);
			L.Why = TerrainMod(Probe, TerrainAt(S, A.X, A.Y)) > 0
				? FString::Printf(TEXT("ON ITS HOME TERRAIN IT FIGHTS AT +%d AND WALKS %d"), GTerrainBonus, GFavorableSteps)
				: FString(TEXT("ONE MONSTER A TURN: YOUR STRONGEST, NEARER HER LEADER"));
			break;
		}
		case EActionType::Spell:
		{
			if (!Me.Hand.IsValidIndex(HandAt)) { return L; }
			const FCard& C = Me.Hand[HandAt];
			if (C.Rank == 11)
			{
				const FPiece* On = FindPiece(S, A.TargetId);
				if (!On) { return L; }
				const EElement El = SuitElement(C.Suit); // a J's element is its suit (a royal's), as its power-up reads it
				Play(ECoachLesson::PowerUp, HandAt, FIntPoint(On->X, On->Y));
				L.Title = GSpellsFree ? TEXT("SPELLS ARE FREE: POWER UP") : TEXT("POWER UP");
				L.How = bXR ? FString::Printf(TEXT("SET YOUR J ON YOUR %s"), *Upper(*On)) : FString::Printf(TEXT("CLICK YOUR J, THEN YOUR %s"), *Upper(*On));
				L.Why = FString::Printf(TEXT("A J GIVES +%d ATK/DEF, +%d ON A %s MONSTER"), PowerUpBonus(false), PowerUpBonus(true), *ElementName(El).ToUpper());
			}
			else if (C.Rank == 14 && C.Suit == ESuit::D)
			{
				const FPiece* Strong = nullptr;
				for (const FPiece* E : MonstersOf(S, 1 - Player)) { if (!IsHiddenFrom(*E, Player) && (!Strong || EffectiveAtk(S, *E) > EffectiveAtk(S, *Strong))) { Strong = E; } }
				Play(ECoachLesson::Answer, HandAt, FIntPoint(-1, -1));
				L.Title = TEXT("ANSWER HER STRONGEST");
				L.How = CastHow;
				L.Why = Strong ? FString::Printf(TEXT("YOUR A DESTROYS HER STRONGEST: HER %s (%d ATK)"), *Upper(*Strong), EffectiveAtk(S, *Strong))
					: FString(RoyalCardText(C).ToUpper());
			}
			else
			{
				Play(ECoachLesson::Spell, HandAt, FIntPoint(-1, -1));
				L.Title = FString::Printf(TEXT("CAST YOUR %s"), *RoyalCardName(C).ToUpper());
				L.How = CastHow;
				L.Why = RoyalCardText(C).ToUpper();
			}
			break;
		}
		case EActionType::SetTrap:
		{
			if (!Me.Hand.IsValidIndex(HandAt)) { return L; }
			Play(ECoachLesson::SetTrap, HandAt, FIntPoint(A.X, A.Y));
			L.Title = TEXT("SET YOUR TRAP");
			L.How = bXR ? TEXT("SET YOUR K ON THE LIT SQUARE BESIDE YOUR LEADER") : TEXT("CLICK YOUR K, THEN THE LIT SQUARE BESIDE YOUR LEADER");
			L.Why = FString::Printf(TEXT("SHE CAN'T SEE IT: %s"), *RoyalCardText(Me.Hand[HandAt]).ToUpper());
			break;
		}
		case EActionType::Move:
		{
			if (!Mover) { return L; }
			const FIntPoint From(Mover->X, Mover->Y), To(A.X, A.Y);
			if (Mover->Kind == EPieceKind::Leader)
			{
				const bool bGuard = Threats.Num() > 0;
				Move(bGuard ? ECoachLesson::Guard : ECoachLesson::Advance, From, To);
				L.Title = bGuard ? TEXT("GUARD YOUR LEADER") : TEXT("ADVANCE YOUR LEADER");
				L.How = bXR ? TEXT("PINCH YOUR LEADER AND MOVE IT TO THE LIT SQUARE") : TEXT("CLICK YOUR LEADER, THEN THE LIT SQUARE");
				L.Why = bGuard ? GuardWhy : FString(TEXT("YOU SUMMON BESIDE IT: CLOSER, AND OUT OF HER REACH"));
				return L;
			}
			const FMovePreview Pv = PreviewMove(S, Mover->Id, To.X, To.Y, RivalName);
			if (FoeLeader && To.X == FoeLeader->X && To.Y == FoeLeader->Y)
			{
				Move(ECoachLesson::Hit, From, To);
				L.Title = TEXT("HIT HER LEADER");
				L.How = bXR ? FString::Printf(TEXT("PINCH YOUR %s AND SET IT ON HER LEADER"), *Upper(*Mover))
					: FString::Printf(TEXT("CLICK YOUR %s, THEN HER LEADER"), *Upper(*Mover));
				L.Why = FString::Printf(TEXT("A HIT TAKES ITS ATK IN CHIPS: %s -%d"), RivalName, FMath::Max(0, Pv.ChipDelta));
			}
			else if (Target && Target->Owner != Player)
			{
				Move(ECoachLesson::Attack, From, To);
				L.Title = TEXT("ATTACK WHAT YOU BEAT");
				L.How = bXR ? FString::Printf(TEXT("PINCH YOUR %s AND SET IT ON HER %s"), *Upper(*Mover), *Upper(*Target))
					: FString::Printf(TEXT("CLICK YOUR %s, THEN HER %s"), *Upper(*Mover), *Upper(*Target));
				L.Why = Pv.Top;
			}
			else
			{
				Move(ECoachLesson::Move, From, To);
				L.Title = TEXT("CLOSE IN ON HER LEADER");
				L.How = bXR ? FString::Printf(TEXT("PINCH YOUR %s AND MOVE IT TO THE LIT SQUARE"), *Upper(*Mover))
					: FString::Printf(TEXT("CLICK YOUR %s, THEN THE LIT SQUARE"), *Upper(*Mover));
				L.Why = !Pv.Bottom.IsEmpty() ? Pv.Bottom
					: FString(MonstersOf(S, 1 - Player).Num() > 0 ? TEXT("OUT OF REACH OF HER STRONGER MONSTERS") : TEXT("EVERY STEP IS A STEP NEARER HER CHIPS"));
			}
			break;
		}
		case EActionType::Toggle:
		{
			if (!Mover) { return L; }
			const bool bToDef = Mover->Stance == EStance::Atk;
			Move(ECoachLesson::Defend, FIntPoint(Mover->X, Mover->Y), FIntPoint(Mover->X, Mover->Y));
			L.Title = bToDef ? TEXT("SWITCH TO DEFENSE") : TEXT("SWITCH TO ATTACK");
			L.How = bXR ? FString::Printf(TEXT("PINCH YOUR %s TWICE"), *Upper(*Mover)) : FString::Printf(TEXT("CLICK YOUR %s, THEN [R]"), *Upper(*Mover));
			L.Why = bToDef ? TEXT("HER MONSTER NEXT TO IT WOULD BEAT IT IN ATTACK; IN DEFENSE IT HOLDS") : TEXT("ITS SQUARE IS SAFE AGAIN: IN ATTACK IT CAN MOVE");
			break;
		}
		default:
			return L; // END TURN: the coach's own step says it
		}
		// The warning rides along on any move but the guard: her monster that reaches your leader next turn.
		if (!GuardWhy.IsEmpty() && L.IsValid() && L.Kind != ECoachLesson::Guard) { L.Why = L.Why.IsEmpty() ? GuardWhy : L.Why + TEXT("\n") + GuardWhy; }
		return L;
	}

	FFusionHint HintFusions(const TArray<FCard>& Hand, const TArray<int32>& Picked)
	{
		FFusionHint H;
		H.Best.Init(-1, Hand.Num());
		H.Partner.Init(false, Hand.Num());
		const int32 N = FMath::Min(Hand.Num(), 10); // the hand holds 8 at most: 1,023 stacks to try, a handful of microseconds
		uint32 PickMask = 0;
		for (const int32 i : Picked) { if (i >= 0 && i < N) { PickMask |= 1u << i; } }
		uint32 BestMask = 0;
		int32 BestCount = 99;
		TArray<FCard> Cards;
		for (uint32 M = 3; M < (1u << N); ++M)
		{
			const int32 C = static_cast<int32>(FPlatformMath::CountBits(M));
			if (C < 2 || C > 5) { continue; }
			Cards.Reset();
			for (int32 i = 0; i < N; ++i) { if (M & (1u << i)) { Cards.Add(Hand[i]); } }
			EHand Kind = EHand::High;
			if (!FusionCategory(Cards, Kind)) { continue; }
			const int32 K = static_cast<int32>(Kind);
			for (int32 i = 0; i < N; ++i) { if ((M & (1u << i)) && K > H.Best[i]) { H.Best[i] = K; } }
			// With cards picked: the best hand holding all of them, the fewest cards on a tie (the simplest way to make it).
			if (PickMask && (M & PickMask) == PickMask && (K > H.PickedBest || (K == H.PickedBest && C < BestCount)))
			{
				H.PickedBest = K;
				BestMask = M;
				BestCount = C;
			}
		}
		for (int32 i = 0; i < N; ++i) { H.Partner[i] = (BestMask & (1u << i)) != 0 && (PickMask & (1u << i)) == 0; }
		return H;
	}

	TArray<int32> BestFusionPicks(const TArray<FCard>& Hand, const TArray<int32>& Picked)
	{
		TArray<int32> Out;
		const int32 N = FMath::Min(Hand.Num(), 10);
		uint32 PickMask = 0;
		for (const int32 i : Picked) { if (i >= 0 && i < N) { PickMask |= 1u << i; } }
		uint32 BestMask = 0;
		int32 BestAtk = -1, BestCount = 99;
		TArray<FCard> Cards;
		for (uint32 M = 3; M < (1u << N); ++M)
		{
			const int32 C = static_cast<int32>(FPlatformMath::CountBits(M));
			if (C < 2 || C > 5 || (M & PickMask) != PickMask) { continue; }
			Cards.Reset();
			for (int32 i = 0; i < N; ++i) { if (M & (1u << i)) { Cards.Add(Hand[i]); } }
			FFusionResult Fr;
			if (!FusionResult(Cards, Fr)) { continue; }
			if (Fr.Atk > BestAtk || (Fr.Atk == BestAtk && C < BestCount))
			{
				BestAtk = Fr.Atk;
				BestCount = C;
				BestMask = M;
			}
		}
		for (int32 i = 0; i < N; ++i) { if ((BestMask & (1u << i)) && !(PickMask & (1u << i))) { Out.Add(i); } }
		return Out;
	}

	FString HintLabel(int32 Hand)
	{
		if (Hand < static_cast<int32>(EHand::Pair)) { return FString(); }
		if (Hand == static_cast<int32>(EHand::Three)) { return TEXT("3 OF A KIND"); }
		if (Hand == static_cast<int32>(EHand::Four)) { return TEXT("4 OF A KIND"); }
		return HandName(static_cast<EHand>(Hand)).ToUpper();
	}

	static FIntPoint DirectStrikeStopSquare(const FState& S, const FPiece& Attacker, int32 LeaderX, int32 LeaderY)
	{
		// Run v2 (GDiagonalSteps): the rules' own strike square (beside the leader any of the 8 ways, else the nearest of its walk),
		// as Move lands it while the chess sets are off.
		if (GDiagonalSteps != 0 && !GChessMoveSets)
		{
			FIntPoint From;
			return LeaderStrikeSquare(S, Attacker, LeaderX, LeaderY, From) ? From : FIntPoint(Attacker.X, Attacker.Y);
		}
		if (FMath::Abs(Attacker.X - LeaderX) + FMath::Abs(Attacker.Y - LeaderY) <= 1)
		{
			return FIntPoint(Attacker.X, Attacker.Y);
		}
		// Match core rules: stops on a reachable square adjacent to the rival leader, preferring the strongest attack square.
		FIntPoint Best(Attacker.X, Attacker.Y);
		int32 BestAtk = -1;
		for (const FSquare& Q : LegalMoves(S, Attacker))
		{
			if (FMath::Abs(Q.X - LeaderX) + FMath::Abs(Q.Y - LeaderY) == 1 && !PieceAt(S, Q.X, Q.Y))
			{
				const int32 A = EffectiveAtkAt(S, Attacker, Q.X, Q.Y);
				if (A > BestAtk) { BestAtk = A; Best = FIntPoint(Q.X, Q.Y); }
			}
		}
		return Best;
	}

	FMovePreview PreviewMove(const FState& S, const FString& PieceId, int32 ToX, int32 ToY, const FString& RivalShortName)
	{
		FMovePreview Out;
		if (ToX < 0 || ToY < 0 || ToX >= Board || ToY >= Board) { return Out; }
		const FPiece* Mover = FindPiece(S, PieceId);
		if (!Mover) { return Out; }
		const FString Foe = RivalShortName.IsEmpty() ? FString(TEXT("RIVAL")) : RivalShortName.ToUpper();
		const FPiece* Occ = PieceAt(S, ToX, ToY);

		// Captain stepping onto own unit (destroys it to clear room).
		if (Mover->Kind == EPieceKind::Leader && Occ && Occ->Owner == Mover->Owner)
		{
			Out.Outcome = EMoveOutcome::OwnStep;
			Out.Top = FString::Printf(TEXT("STEP OVER  \u00B7  DESTROYS %s"), *Occ->Name.ToUpper());
			Out.Bottom = TEXT("CLEARS ROOM AROUND YOUR CAPTAIN");
			return Out;
		}
		if (Mover->Kind != EPieceKind::Monster)
		{
			if (Mover->Kind == EPieceKind::Leader)
			{
				Out.Outcome = EMoveOutcome::Move;
				Out.Top = TEXT("MOVE CAPTAIN");
				Out.Bottom = TEXT("MOVES YOUR SUMMON ZONE HERE");
			}
			return Out;
		}

		const ETerrainKind DestT = TerrainAt(S, ToX, ToY);
		const int32 MyAtkHere = EffectiveAtkAt(S, *Mover, ToX, ToY);
		Out.MyAtk = MyAtkHere;

		// Direct hit on the rival leader!
		if (Occ && Occ->Owner != Mover->Owner && Occ->Kind == EPieceKind::Leader)
		{
			const FIntPoint Stop = DirectStrikeStopSquare(S, *Mover, ToX, ToY);
			const int32 StrikeAtk = EffectiveAtkAt(S, *Mover, Stop.X, Stop.Y);
			const int32 RivalLP = S.Players[Occ->Owner].LP;
			const int32 Ward = S.Players[Occ->Owner].Perks.LeaderGuard;
			const int32 Dmg = FMath::Max(0, StrikeAtk - Ward);
			Out.MyAtk = StrikeAtk;
			Out.ChipDelta = Dmg;
			const bool bLethal = Dmg >= RivalLP && !S.Players[Occ->Owner].Perks.bLastStand;
			Out.Outcome = bLethal ? EMoveOutcome::Lethal : EMoveOutcome::Direct;
			Out.Top = FString::Printf(TEXT("%s  \u00B7  %s -%d"), bLethal ? TEXT("LETHAL HIT!") : TEXT("DIRECT HIT"), *Foe, Dmg);
			Out.Bottom = bLethal ? TEXT("WINS THE DUEL!") : FString::Printf(TEXT("STRIKES LEADER FOR %d CHIPS"), Dmg);
			return Out;
		}

		// Battle against an enemy monster!
		if (Occ && Occ->Owner != Mover->Owner && Occ->Kind == EPieceKind::Monster)
		{
			if (IsHiddenFrom(*Occ, Mover->Owner))
			{
				Out.Outcome = EMoveOutcome::Hidden;
				Out.Top = FString::Printf(TEXT("ATTACK HIDDEN FOE  \u00B7  ATK %d"), MyAtkHere);
				Out.Bottom = TEXT("FLIPS FACE-UP ON CLASH");
				return Out;
			}
			const bool bDef = Occ->Stance == EStance::Def;
			const int32 TheirVal = bDef ? EffectiveDef(S, *Occ) : EffectiveAtk(S, *Occ);
			Out.TheirVal = TheirVal;
			const ETerrainKind Home = ElementHome(Mover->Element);
			const bool bCanConquer = GBattleConquest > 0 && Home != ETerrainKind::Normal && DestT != Home && DestT != ETerrainKind::Wall && DestT != ETerrainKind::Crush;
			const FString WinPayoff = GBattleConquest > 0
				? (bCanConquer ? FString::Printf(TEXT("CONQUER %s  \u00B7  +2 ATK/DEF TROPHY"), *FString(TerrainName(Home)).ToUpper())
					: FString(TEXT("BATTLE TROPHY  \u00B7  +2 ATK/DEF")))
				: FString();
			if (MyAtkHere > TheirVal)
			{
				Out.Outcome = EMoveOutcome::Win;
				Out.bConquers = bCanConquer;
				if (bDef)
				{
					Out.Top = FString::Printf(TEXT("BREAK DEF (%d VS %d)"), MyAtkHere, TheirVal);
				}
				else
				{
					const int32 Diff = MyAtkHere - TheirVal;
					Out.ChipDelta = Diff;
					Out.Top = FString::Printf(TEXT("WIN (%d VS %d)  \u00B7  %s -%d"), MyAtkHere, TheirVal, *Foe, Diff);
				}
				Out.Bottom = DestT == ETerrainKind::Crush && MyAtkHere >= 25
					? FString(TEXT("CRUSH DANGER!  \u00B7  ATK >= 25 SHATTERS"))
					: WinPayoff;
			}
			else if (MyAtkHere == TheirVal)
			{
				Out.Outcome = bDef ? EMoveOutcome::Stalemate : EMoveOutcome::Trade;
				Out.Top = bDef
					? FString::Printf(TEXT("STALEMATE (%d VS %d)  \u00B7  NO LOSS"), MyAtkHere, TheirVal)
					: FString::Printf(TEXT("TRADE (%d VS %d)  \u00B7  BOTH FALL"), MyAtkHere, TheirVal);
			}
			else
			{
				const int32 Diff = TheirVal - MyAtkHere;
				Out.Outcome = EMoveOutcome::Lose;
				Out.ChipDelta = -Diff;
				Out.Top = bDef
					? FString::Printf(TEXT("BOUNCE (%d VS %d)  \u00B7  YOU -%d"), MyAtkHere, TheirVal, Diff)
					: FString::Printf(TEXT("LOSE (%d VS %d)  \u00B7  YOU -%d"), MyAtkHere, TheirVal, Diff);
				Out.Bottom = bDef ? TEXT("ATTACKER REPELLED") : TEXT("YOUR MONSTER FALLS");
			}
			return Out;
		}

		// Empty square (or stepping onto rival hidden trap/set card which looks empty to player 0).
		if (DestT == ETerrainKind::Crush && MyAtkHere >= 25)
		{
			Out.Outcome = EMoveOutcome::CrushDanger;
			Out.Top = TEXT("CRUSH DANGER!");
			Out.Bottom = TEXT("ATK >= 25 SHATTERS ON ENTRY");
			return Out;
		}
		const int32 Mod = TerrainMod(*Mover, DestT);
		FPiece AtDest = *Mover;
		AtDest.X = ToX;
		AtDest.Y = ToY;
		const int32 MyDefHere = EffectiveDef(S, AtDest);
		if (Mod > 0)
		{
			Out.Outcome = EMoveOutcome::Move;
			Out.Top = FString::Printf(TEXT("%s +%d  \u00B7  %d-STEP SPEED"), *FString(TerrainName(DestT)).ToUpper(), Mod, GFavorableSteps);
			Out.Bottom = FString::Printf(TEXT("ATK %d  \u00B7  DEF %d HERE"), MyAtkHere, MyDefHere);
		}
		else if (Mod < 0)
		{
			Out.Outcome = EMoveOutcome::Move;
			Out.Top = FString::Printf(TEXT("%s %d ATK/DEF"), *FString(TerrainName(DestT)).ToUpper(), Mod);
			Out.Bottom = FString::Printf(TEXT("ATK %d  \u00B7  DEF %d HERE"), MyAtkHere, MyDefHere);
		}
		return Out;
	}

	FTerrainShiftPreview PreviewTerrainShift(const FState& S, const TArray<FString>& CardIds, int32 X, int32 Y, bool bFaceDown)
	{
		FTerrainShiftPreview Out;
		if (bFaceDown || CardIds.Num() == 0) { return Out; }
		const TArray<FCard>& Hand = S.Players[0].Hand;
		TArray<FCard> Cards;
		for (const FString& Id : CardIds)
		{
			if (const FCard* C = Hand.FindByPredicate([&Id](const FCard& H) { return H.Id == Id; })) { Cards.Add(*C); }
		}
		if (Cards.Num() == 0) { return Out; }

		auto AddValid = [&S, &Out](int32 Qx, int32 Qy)
		{
			if (Qx < 0 || Qy < 0 || Qx >= Board || Qy >= Board) { return; }
			if (TerrainAt(S, Qx, Qy) == ETerrainKind::Wall) { return; }
			Out.Squares.AddUnique(FIntPoint(Qx, Qy));
		};
		auto AddCross = [&AddValid](int32 Cx, int32 Cy)
		{
			AddValid(Cx, Cy);
			AddValid(Cx + 1, Cy); AddValid(Cx - 1, Cy);
			AddValid(Cx, Cy + 1); AddValid(Cx, Cy - 1);
		};
		auto AddZone = [&AddValid](int32 Cx, int32 Cy)
		{
			for (int32 Dy = -1; Dy <= 1; ++Dy) { for (int32 Dx = -1; Dx <= 1; ++Dx) { AddValid(Cx + Dx, Cy + Dy); } }
		};

		const bool bOnBoard = X >= 0 && Y >= 0 && X < Board && Y < Board;
		const FPiece* Host = bOnBoard ? PieceAt(S, X, Y) : nullptr;
		const bool bOwnMonHost = Host && Host->Owner == 0 && Host->Kind == EPieceKind::Monster;

		// Single royal spell cast face-up.
		if (Cards.Num() == 1 && IsSpellCard(Cards[0]) && !(bOwnMonHost && Cards[0].Rank != 11))
		{
			const FCard& C = Cards[0];
			if (C.Rank == 11)
			{
				if (bOwnMonHost)
				{
					Out.Terrain = ElementHome(SuitElement(C.Suit));
					AddCross(X, Y);
				}
				return Out;
			}
			if (C.Rank == 12)
			{
				Out.Terrain = ElementHome(SuitElement(C.Suit));
				AddZone(Board / 2, Board / 2);
				return Out;
			}
			if (C.Rank == 14)
			{
				if (C.Suit == WarlokCore::ESuit::H)
				{
					if (const FPiece* Strong = StrongestEnemyMonster(S, 0))
					{
						Out.Terrain = ETerrainKind::Sea;
						AddCross(Strong->X, Strong->Y);
					}
				}
				else if (C.Suit == WarlokCore::ESuit::D)
				{
					const FPiece* Strong = nullptr;
					for (const FPiece* M : MonstersOf(S, 1))
					{
						if (!Strong || EffectiveAtk(S, *M) > EffectiveAtk(S, *Strong)) { Strong = M; }
					}
					if (Strong)
					{
						Out.Terrain = ETerrainKind::Wasteland;
						AddValid(Strong->X, Strong->Y);
					}
				}
				else if (C.Suit == WarlokCore::ESuit::C)
				{
					const TArray<const FPiece*> Foes = MonstersOf(S, 1);
					if (Foes.Num() > 0)
					{
						Out.Terrain = ETerrainKind::Volcano;
						for (const FPiece* M : Foes) { AddValid(M->X, M->Y); }
					}
				}
				return Out;
			}
		}

		// Face-up poker fusion burst preview (hand fusion or field fusion onto own monster host).
		if (!bOnBoard) { return Out; }
		TArray<FCard> Stack = Cards;
		if (bOwnMonHost)
		{
			if (Host->bFusion) { Stack.Append(Host->FusionCards); }
			else if (Host->bHasCard) { Stack.Add(Host->Card); }
		}
		EHand Cat = EHand::High;
		// Run v2 Q4 (docs/RUN_V2_PLAN.md §2.4, §2.8: "fewer squares change colour"): a hand whose fusion fires no burst (BurstFires: under
		// v2 a Pair, Two Pair or Three) changes no tiles, so none glow for it.
		if (Stack.Num() >= 2 && Stack.Num() <= 5 && FusionCategory(Stack, Cat) && BurstFires(Cat))
		{
			switch (Cat)
			{
			case EHand::Pair:
				if (TerrainAt(S, X, Y) == ETerrainKind::Normal)
				{
					Out.Terrain = ETerrainKind::Mountain;
					AddValid(X, Y);
				}
				break;
			case EHand::TwoPair:
			case EHand::Three:
				Out.Terrain = ETerrainKind::Wasteland;
				AddCross(X, Y);
				break;
			case EHand::Straight:
				Out.Terrain = ETerrainKind::Mountain;
				AddCross(X, Y);
				break;
			case EHand::Flush:
			case EHand::StraightFlush:
				Out.Terrain = ETerrainKind::Sea;
				AddZone(X, Y);
				break;
			case EHand::FullHouse:
			case EHand::Four:
			case EHand::RoyalFlush:
				Out.Terrain = ETerrainKind::Volcano;
				AddZone(X, Y);
				break;
			default: break;
			}
		}
		return Out;
	}

	FString ShortBurstTag(EHand Hand)
	{
		// Run v2 Q4 (docs/RUN_V2_PLAN.md §2.8): a hand that fires no burst names none. The rules' own words decide it (FusionBurstText is
		// empty for such a hand, GBurstFromHand), and with GBurstChips 0 a burst takes no chips, so none are named. Today's tags as before.
		if (FusionBurstText(Hand).IsEmpty()) { return FString(); }
		const auto Chips = [](int32 N) { return GBurstChips ? FString::Printf(TEXT(" & -%d CHIPS"), N) : FString(); };
		switch (Hand)
		{
		case EHand::TwoPair:       return TEXT("WASTELAND +");
		case EHand::Three:         return TEXT("WASTELAND +") + Chips(5);
		case EHand::Straight:      return TEXT("MOUNTAIN +") + Chips(8);
		case EHand::Flush:         return TEXT("3X3 SEA & DRAW 1");
		case EHand::FullHouse:     return TEXT("3X3 VOLCANO & ALLIES +5");
		case EHand::Four:          return TEXT("3X3 VOLCANO") + Chips(12);
		case EHand::StraightFlush: return TEXT("3X3 SEA") + Chips(12);
		case EHand::RoyalFlush:    return TEXT("3X3 VOLCANO") + Chips(12);
		default:                   return FString();
		}
	}

	FString DescribePieceStatus(const FState& S, const FPiece& P)
	{
		if (P.Kind != EPieceKind::Monster) { return FString(); }
		TArray<FString> Parts;
		const ETerrainKind T = TerrainAt(S, P.X, P.Y);
		const int32 Mod = TerrainMod(P, T);
		if (Mod > 0)
		{
			Parts.Add(FString::Printf(TEXT("%s +%d"), *FString(TerrainName(T)).ToUpper(), Mod));
			if (!P.bFaceDown && GFavorableSteps > 1)
			{
				Parts.Add(FString::Printf(TEXT("%d-STEP SPEED"), GFavorableSteps));
			}
		}
		else if (Mod < 0)
		{
			Parts.Add(FString::Printf(TEXT("%s -%d"), *FString(TerrainName(T)).ToUpper(), -Mod));
		}
		if (P.PowerUp > 0)      { Parts.Add(FString::Printf(TEXT("BOOST +%d"), P.PowerUp)); }
		else if (P.PowerUp < 0) { Parts.Add(FString::Printf(TEXT("WEAKENED %d"), P.PowerUp)); }
		if (P.DefBonus > 0)     { Parts.Add(FString::Printf(TEXT("DEF +%d"), P.DefBonus)); }
		if (P.Bound > 0)        { Parts.Add(FString::Printf(TEXT("BOUND %dT"), P.Bound)); }
		if (!P.bFaceDown && EffectiveAtk(S, P) >= 25)
		{
			bool bHasCrush = false;
			for (int32 Y = 0; Y < Board && !bHasCrush; ++Y)
			{
				for (int32 X = 0; X < Board && !bHasCrush; ++X)
				{
					bHasCrush = S.Terrain[Y][X] == ETerrainKind::Crush;
				}
			}
			if (bHasCrush) { Parts.Add(TEXT("CRUSH RISK 25+")); }
		}
		return FString::Join(Parts, TEXT("  \u00B7  "));
	}

	FFieldFusionOffer BestFieldFusion(const FState& S, int32 Player)
	{
		FFieldFusionOffer Best;
		if (Player < 0 || Player > 1 || S.IsOver() || S.Players[Player].bCardPlayed) { return Best; }
		const FPiece* L = LeaderOf(S, Player);
		if (!L) { return Best; }
		const TArray<FCard>& Hand = S.Players[Player].Hand;
		const int32 N = FMath::Min(Hand.Num(), 10);
		if (N <= 0) { return Best; }

		int32 BestAtk = -1, BestHand = -1, BestCount = 99, BestGain = -1;
		TArray<FCard> Cards;
		for (const FPiece& P : S.Pieces)
		{
			if (P.Owner != Player || P.Kind != EPieceKind::Monster) { continue; }
			if (FMath::Max(FMath::Abs(P.X - L->X), FMath::Abs(P.Y - L->Y)) != 1) { continue; }
			TArray<FCard> HostCards;
			if (P.bFusion) { HostCards = P.FusionCards; }
			else if (P.bHasCard) { HostCards.Add(P.Card); }
			if (HostCards.Num() == 0 || HostCards.Num() >= 5) { continue; }
			const int32 MaxAdd = 5 - HostCards.Num();

			for (uint32 M = 1; M < (1u << N); ++M)
			{
				const int32 C = static_cast<int32>(FPlatformMath::CountBits(M));
				if (C < 1 || C > MaxAdd) { continue; }
				Cards = HostCards;
				for (int32 i = 0; i < N; ++i) { if (M & (1u << i)) { Cards.Add(Hand[i]); } }
				FFusionResult Fr;
				if (!FusionResult(Cards, Fr)) { continue; }
				const int32 Gain = Fr.Atk - P.BaseAtk;
				if (Gain <= 0) { continue; } // only surface genuine upgrades
				const int32 HandRank = static_cast<int32>(Fr.Hand);
				if (Fr.Atk > BestAtk
					|| (Fr.Atk == BestAtk && HandRank > BestHand)
					|| (Fr.Atk == BestAtk && HandRank == BestHand && C < BestCount)
					|| (Fr.Atk == BestAtk && HandRank == BestHand && C == BestCount && Gain > BestGain))
				{
					BestAtk = Fr.Atk;
					BestHand = HandRank;
					BestCount = C;
					BestGain = Gain;
					Best.HandIndices.Reset();
					for (int32 i = 0; i < N; ++i) { if (M & (1u << i)) { Best.HandIndices.Add(i); } }
					Best.HostSquare = FIntPoint(P.X, P.Y);
					Best.HostName = P.Name;
					Best.Result = Fr;
				}
			}
		}
		return Best;
	}
}
