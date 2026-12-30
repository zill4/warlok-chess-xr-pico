#include "Rules/WarlokRails.h"
#include "Rules/WarlokPlays.h"

namespace WarlokCore
{
	namespace
	{
		int32 Strongest(const TArray<FCard>& Hand)
		{
			int32 Best = -1;
			for (int32 i = 0; i < Hand.Num(); ++i)
			{
				if (IsNumber(Hand[i]) && (Best < 0 || Hand[i].Rank > Hand[Best].Rank)) { Best = i; }
			}
			return Best;
		}

		/** Turn 3's burn: the strongest number first, then up to three weaker numbers of ranks it doesn't hold, weakest first, so
		 *  the stack can make no hand. Empty when the hand has nothing to burn. */
		TArray<int32> BurnPicks(const TArray<FCard>& Hand)
		{
			TArray<int32> Out;
			const int32 Top = Strongest(Hand);
			if (Top < 0) { return Out; }
			TArray<int32> Weak;
			for (int32 i = 0; i < Hand.Num(); ++i)
			{
				if (i != Top && IsNumber(Hand[i]) && Hand[i].Rank < Hand[Top].Rank) { Weak.Add(i); }
			}
			Weak.Sort([&Hand](int32 A, int32 B) { return Hand[A].Rank < Hand[B].Rank; });
			Out.Add(Top);
			TSet<int32> Ranks = { Hand[Top].Rank };
			for (int32 i : Weak)
			{
				if (Out.Num() >= 4) { break; }
				if (Ranks.Contains(Hand[i].Rank)) { continue; }
				Ranks.Add(Hand[i].Rank);
				Out.Add(i);
			}
			if (Out.Num() < 2) { Out.Reset(); return Out; }
			TArray<FCard> Cards;
			for (int32 i : Out) { Cards.Add(Hand[i]); }
			if (PreviewStack(Cards).Kind != EStackKind::Failed) { Out.Reset(); }
			return Out;
		}

		/** Turn 2's face-down summon: prefers rank 6 or 7 (saving the 8 for Turn 4's fusion), else the second-strongest number. */
		int32 FaceDownPick(const TArray<FCard>& Hand)
		{
			for (int32 Want : { 6, 7 })
			{
				for (int32 i = 0; i < Hand.Num(); ++i)
				{
					if (IsNumber(Hand[i]) && Hand[i].Rank == Want) { return i; }
				}
			}
			const int32 Top = Strongest(Hand);
			int32 Second = -1;
			for (int32 i = 0; i < Hand.Num(); ++i)
			{
				if (i != Top && IsNumber(Hand[i]) && (Second < 0 || Hand[i].Rank > Hand[Second].Rank)) { Second = i; }
			}
			return Second >= 0 ? Second : Top;
		}

		/** Best empty summon square for a card: prefers home terrain (+3), avoids rival terrain (-3), then prefers forward/center. */
		bool BestEmptySummonFor(const FState& S, const FCard& Card, bool bKeepFrontOfLeaderFree, FIntPoint& Out)
		{
			const FPiece* L = LeaderOf(S, 0);
			FPiece Probe;
			Probe.Owner = 0;
			Probe.Kind = EPieceKind::Monster;
			Probe.Element = IsNumber(Card) ? CardElement(Card) : EElement::None; // as it will land (Playtest 4: GElementFromMonster)
			int32 BestScore = MIN_int32;
			for (const FSquare& Q : SummonSquares(S, 0))
			{
				if (PieceAt(S, Q.X, Q.Y)) { continue; }
				const int32 Mod = TerrainMod(Probe, TerrainAt(S, Q.X, Q.Y));
				// Keep the square straight ahead of the leader open on Turn 1 when an equally good square exists, so MoveCaptain steps straight forward.
				const bool bInFront = bKeepFrontOfLeaderFree && L && Q.X == L->X && Q.Y == L->Y + 1;
				const int32 Score = Mod * 100 + Q.Y * 10 - FMath::Abs(Q.X - Board / 2) * 2 - (bInFront ? 15 : 0);
				if (Score > BestScore) { BestScore = Score; Out = FIntPoint(Q.X, Q.Y); }
			}
			return BestScore > MIN_int32;
		}

		/** Turn 1 step 2: move your captain one square forward onto an empty tile to extend your summon zone. */
		bool CaptainStep(const FState& S, FIntPoint& From, FIntPoint& To)
		{
			const FPiece* L = LeaderOf(S, 0);
			if (!L || !CanAct(S, *L)) { return false; }
			const FPiece* Foe = LeaderOf(S, 1);
			int32 BestScore = MIN_int32;
			for (const FSquare& Q : LegalMoves(S, *L))
			{
				if (PieceAt(S, Q.X, Q.Y)) { continue; }
				const int32 Forward = Q.Y - L->Y;
				const int32 Dist = Foe ? FMath::Abs(Q.X - Foe->X) + FMath::Abs(Q.Y - Foe->Y) : 0;
				const int32 Score = Forward * 100 - Dist * 10 - FMath::Abs(Q.X - L->X) * 5;
				if (Score > BestScore) { BestScore = Score; From = FIntPoint(L->X, L->Y); To = FIntPoint(Q.X, Q.Y); }
			}
			return BestScore > MIN_int32;
		}

		/** A summon of the strongest number onto its best square: Turn 1 (face-up, home terrain +3) and fallback. */
		void SummonStep(const FState& S, FRailStep& St)
		{
			const int32 Pick = Strongest(S.Players[0].Hand);
			FIntPoint Sq;
			if (Pick >= 0 && BestEmptySummonFor(S, S.Players[0].Hand[Pick], S.Players[0].TurnsTaken == 0, Sq))
			{
				St.Lesson = ERailLesson::Summon;
				St.Cards = { Pick };
				St.To = Sq;
				return;
			}
			const FCoachDemo D = CoachDemo(S, 0, ECoachStep::PlayCard);
			if (!D.IsValid() || D.To.X < 0 || !S.Players[0].Hand.IsValidIndex(D.HandIndex)) { return; }
			St.Lesson = ERailLesson::Summon;
			St.Cards = { D.HandIndex };
			St.To = D.To;
		}

		bool MovedThisTurn(const FState& S)
		{
			for (const FPiece& P : S.Pieces)
			{
				if (P.Owner == 0 && P.Kind == EPieceKind::Monster && P.bActed) { return true; }
			}
			return false;
		}

		/** An attack one of your ready monsters wins on what it can see (turn 4's battle), the biggest margin first. */
		bool WinningAttack(const FState& S, FIntPoint& From, FIntPoint& To)
		{
			int32 BestMargin = 0;
			for (const FIntPoint& F : TurnLeft(S, 0).Ready)
			{
				const FPiece* P = PieceAt(S, F.X, F.Y);
				if (!P) { continue; }
				for (const FSquare& Q : LegalMoves(S, *P))
				{
					const FPiece* O = PieceAt(S, Q.X, Q.Y);
					if (!O || O->Owner == 0 || O->Kind != EPieceKind::Monster || IsHiddenFrom(*O, 0)) { continue; }
					const int32 Mine = EffectiveAtkAt(S, *P, Q.X, Q.Y);
					const int32 Theirs = O->Stance == EStance::Def ? EffectiveDef(S, *O) : EffectiveAtk(S, *O);
					if (Mine - Theirs > BestMargin) { BestMargin = Mine - Theirs; From = F; To = FIntPoint(Q.X, Q.Y); }
				}
			}
			return BestMargin > 0;
		}

		/** A step onto an empty square toward the rival's leader (the coach's choice of empty squares: nearer first, then forward); an
		 *  attack is only turn 4's lesson. */
		bool StepToward(const FState& S, FIntPoint& From, FIntPoint& To)
		{
			const FPiece* Foe = LeaderOf(S, 1);
			int32 BestScore = MIN_int32;
			for (const FIntPoint& F : TurnLeft(S, 0).Ready)
			{
				const FPiece* P = PieceAt(S, F.X, F.Y);
				if (!P) { continue; }
				for (const FSquare& Q : LegalMoves(S, *P))
				{
					if (PieceAt(S, Q.X, Q.Y)) { continue; }
					const int32 Dy = Foe ? FMath::Abs(Q.Y - Foe->Y) : 0;
					const int32 Dist = Foe ? FMath::Abs(Q.X - Foe->X) + Dy : 0;
					const int32 Score = 1000 - Dist * 10 - Dy;
					if (Score > BestScore) { BestScore = Score; From = F; To = FIntPoint(Q.X, Q.Y); }
				}
			}
			return BestScore > MIN_int32;
		}

		bool SameCards(const TArray<FString>& Ids, const TArray<FCard>& Hand, const TArray<int32>& Want, bool bOrdered)
		{
			if (Ids.Num() != Want.Num()) { return false; }
			for (int32 i = 0; i < Want.Num(); ++i)
			{
				if (!Hand.IsValidIndex(Want[i])) { return false; }
				if (bOrdered ? Ids[i] != Hand[Want[i]].Id : !Ids.Contains(Hand[Want[i]].Id)) { return false; }
			}
			return true;
		}

		FString CardIdAt(const FState& S, int32 HandIndex)
		{
			return S.Players[0].Hand.IsValidIndex(HandIndex) ? S.Players[0].Hand[HandIndex].Id : FString();
		}

		// ---------- run v2's script (GRailsV2; WarlokRails.h) ----------

		/** The best empty summon square for a monster of this element: its home terrain first, then forward, then the middle. */
		bool BestEmptySquareFor(const FState& S, EElement Element, FIntPoint& Out)
		{
			FPiece Probe;
			Probe.Owner = 0;
			Probe.Kind = EPieceKind::Monster;
			Probe.Element = Element;
			int32 BestScore = MIN_int32;
			for (const FSquare& Q : SummonSquares(S, 0))
			{
				if (PieceAt(S, Q.X, Q.Y)) { continue; }
				const int32 Score = TerrainMod(Probe, TerrainAt(S, Q.X, Q.Y)) * 100 + Q.Y * 10 - FMath::Abs(Q.X - Board / 2) * 2;
				if (Score > BestScore) { BestScore = Score; Out = FIntPoint(Q.X, Q.Y); }
			}
			return BestScore > MIN_int32;
		}

		/** Plays a card step on a copy and reads what stands on its square after: the ATK the board will show, and how much of it is
		 *  the square's. False when the rules refuse the step, so a step the rails show is one the rules take. */
		bool Landed(const FState& S, const FAction& A, const FIntPoint& At, FRailStep& St)
		{
			const FResult R = ApplyAction(S, A);
			if (!R.Ok()) { return false; }
			const FPiece* P = PieceAt(R.State, At.X, At.Y);
			if (!P || P->Owner != 0 || P->Kind != EPieceKind::Monster) { return false; }
			St.N1 = EffectiveAtk(R.State, *P);
			St.N3 = TerrainMod(*P, TerrainAt(R.State, At.X, At.Y));
			St.N2 = St.N1 - St.N3;
			St.Name = P->Name;
			return true;
		}

		bool SummonStepV2(const FState& S, FRailStep& St)
		{
			const TArray<FCard>& Hand = S.Players[0].Hand;
			const int32 Pick = Strongest(Hand);
			FIntPoint Sq;
			if (Pick < 0 || !BestEmptySquareFor(S, CardElement(Hand[Pick]), Sq)) { return false; }
			FRailStep Try = St;
			Try.Lesson = ERailLesson::Summon;
			Try.Cards = { Pick };
			Try.To = Sq;
			if (!Landed(S, FAction::Summon(Hand[Pick].Id, Sq.X, Sq.Y), Sq, Try)) { return false; }
			St = Try;
			return true;
		}

		/** The best poker hand in your hand, its cards low to high so the glow walks up the run. */
		bool FusionStepV2(const FState& S, FRailStep& St)
		{
			const TArray<FCard>& Hand = S.Players[0].Hand;
			TArray<int32> Picks = BestFusionPicks(Hand, {});
			for (int32 i : Picks) { if (!Hand.IsValidIndex(i)) { return false; } }
			Picks.Sort([&Hand](int32 A, int32 B) { return Hand[A].Rank < Hand[B].Rank; });
			TArray<FCard> Cards;
			TArray<FString> Ids;
			for (int32 i : Picks) { Cards.Add(Hand[i]); Ids.Add(Hand[i].Id); }
			FFusionResult Fr;
			FIntPoint Sq;
			if (Cards.Num() < 2 || !FusionResult(Cards, Fr) || !BestEmptySquareFor(S, Fr.Element, Sq)) { return false; }
			FRailStep Try = St;
			Try.Lesson = ERailLesson::Fusion;
			Try.Cards = Picks;
			Try.To = Sq;
			if (!Landed(S, FAction::Fuse(Ids, Sq.X, Sq.Y), Sq, Try)) { return false; }
			Try.Name = Fr.Name;
			Try.N2 = static_cast<int32>(Fr.Hand); // the hand it is, for the words (N1 stays the ATK it lands at)
			St = Try;
			return true;
		}

		/** The Jack lesson: a J in hand and the monster of yours it helps most, found by casting it on a copy. The monster gains,
		 *  and your other monsters lose nothing (a J's cross turns the squares round its monster; Playtest 12: the pointer put a J of
		 *  Ember on a Tide monster, +3 and then -5 on the Volcano it made). No lesson when no cast helps. */
		bool SpellStepV2(const FState& S, FRailStep& St)
		{
			const FPlayer& Me = S.Players[0];
			const TArray<const FPiece*> Mine = MonstersOf(S, 0);
			int32 Sum0 = 0;
			for (const FPiece* P : Mine) { Sum0 += EffectiveAtk(S, *P); }
			int32 BestGain = 0;
			for (int32 i = 0; i < Me.Hand.Num(); ++i)
			{
				if (Me.Hand[i].Rank != 11) { continue; }
				for (const FPiece* P : Mine)
				{
					const FResult R = ApplyAction(S, FAction::Spell(Me.Hand[i].Id, P->Id));
					if (!R.Ok()) { continue; }
					const FString Id = P->Id;
					const FPiece* After = R.State.Pieces.FindByPredicate([&Id](const FPiece& X) { return X.Id == Id; });
					if (!After) { continue; }
					int32 Sum1 = 0;
					for (const FPiece* Q : MonstersOf(R.State, 0)) { Sum1 += EffectiveAtk(R.State, *Q); }
					const int32 Was = EffectiveAtk(S, *P), Now = EffectiveAtk(R.State, *After);
					if (Now - Was > BestGain && Sum1 - Sum0 >= Now - Was)
					{
						BestGain = Now - Was;
						St.Lesson = ERailLesson::Spell;
						St.Cards = { i };
						St.To = FIntPoint(P->X, P->Y);
						St.TargetId = P->Id;
						St.N1 = Was;
						St.N2 = Now;
						St.Name = P->Name;
					}
				}
			}
			return BestGain > 0;
		}

		/** Your strongest ready monster that can reach her leader this turn. */
		bool LeaderHitV2(const FState& S, FIntPoint& From, FIntPoint& To)
		{
			const FPiece* Foe = LeaderOf(S, 1);
			if (!Foe) { return false; }
			int32 Best = 0;
			for (const FIntPoint& F : TurnLeft(S, 0).Ready)
			{
				const FPiece* P = PieceAt(S, F.X, F.Y);
				if (!P || P->Kind != EPieceKind::Monster) { continue; }
				for (const FSquare& Q : LegalMoves(S, *P))
				{
					if (Q.X != Foe->X || Q.Y != Foe->Y) { continue; }
					const int32 Atk = EffectiveAtk(S, *P);
					if (Atk > Best) { Best = Atk; From = F; To = FIntPoint(Q.X, Q.Y); }
				}
			}
			return Best > 0;
		}

		/** A step for one of your ready monsters onto an empty square nearer her leader: the one that ends nearest, the stronger
		 *  monster of two as near, a square that suits it of two as good. Your leader stays home: nothing of hers attacks on rails. */
		bool StepTowardV2(const FState& S, FIntPoint& From, FIntPoint& To)
		{
			const FPiece* Foe = LeaderOf(S, 1);
			if (!Foe) { return false; }
			auto Far = [Foe](int32 X, int32 Y) { return FMath::Max(FMath::Abs(X - Foe->X), FMath::Abs(Y - Foe->Y)); };
			int32 BestScore = MIN_int32;
			for (const FIntPoint& F : TurnLeft(S, 0).Ready)
			{
				const FPiece* P = PieceAt(S, F.X, F.Y);
				if (!P || P->Kind != EPieceKind::Monster) { continue; }
				const int32 Now = Far(P->X, P->Y);
				for (const FSquare& Q : LegalMoves(S, *P))
				{
					if (PieceAt(S, Q.X, Q.Y) || Far(Q.X, Q.Y) >= Now) { continue; }
					const int32 Score = -Far(Q.X, Q.Y) * 1000 + EffectiveAtk(S, *P) * 4 + TerrainMod(*P, TerrainAt(S, Q.X, Q.Y)) * 3 - FMath::Abs(Q.X - Foe->X);
					if (Score > BestScore) { BestScore = Score; From = F; To = FIntPoint(Q.X, Q.Y); }
				}
			}
			return BestScore > MIN_int32;
		}

		/** Fills a move step's words from the rules' own preview of it: your ATK, theirs, the chips she loses. */
		void MoveStepV2(const FState& S, ERailLesson Lesson, const FIntPoint& From, const FIntPoint& To, FRailStep& St)
		{
			St.Lesson = Lesson;
			St.From = From;
			St.To = To;
			const FPiece* P = PieceAt(S, From.X, From.Y);
			const FPiece* O = PieceAt(S, To.X, To.Y);
			St.Name = P ? P->Name : FString();
			St.bLeaderHit = O && O->Kind == EPieceKind::Leader;
			if (P && O)
			{
				const FMovePreview Pv = PreviewMove(S, P->Id, To.X, To.Y);
				St.N1 = Pv.MyAtk;
				St.N2 = Pv.TheirVal;
				St.N3 = Pv.ChipDelta;
			}
		}

		FRailStep RailStepV2(const FState& S)
		{
			FRailStep St;
			const FPlayer& Me = S.Players[0];
			St.Turn = Me.TurnsTaken;
			if (Me.TurnsTaken >= RailTurns) { St.Lesson = ERailLesson::Done; return St; }
			// The turn's monster: from turn 2 the best poker hand you hold (the stacked deal's Straight), else your strongest card.
			if (!Me.bCardPlayed)
			{
				if (Me.TurnsTaken >= 1 && FusionStepV2(S, St)) { return St; }
				if (SummonStepV2(S, St)) { return St; }
			}
			// Turn 3 on: the Jack, where it helps.
			if (Me.TurnsTaken >= 2 && SpellStepV2(S, St)) { return St; }
			// Turn 2 on: one move. Her leader if you reach it, else an attack you win, else a step toward her.
			if (Me.TurnsTaken >= 1 && !MovedThisTurn(S))
			{
				FIntPoint From, To;
				if (LeaderHitV2(S, From, To) || WinningAttack(S, From, To)) { MoveStepV2(S, ERailLesson::Battle, From, To, St); return St; }
				if (StepTowardV2(S, From, To)) { MoveStepV2(S, ERailLesson::Move, From, To, St); return St; }
			}
			St = FRailStep();
			St.Turn = Me.TurnsTaken;
			St.Lesson = ERailLesson::EndTurn;
			return St;
		}

		const TCHAR* RailTitleV2(ERailLesson L)
		{
			switch (L)
			{
			case ERailLesson::Summon:  return TEXT("PLAY A MONSTER");
			case ERailLesson::Fusion:  return TEXT("FUSE A POKER HAND");
			case ERailLesson::Spell:   return TEXT("CAST A SPELL");
			case ERailLesson::Move:    return TEXT("MOVE TOWARD HER LEADER");
			case ERailLesson::Battle:  return TEXT("ATTACK");
			case ERailLesson::EndTurn: return TEXT("END YOUR TURN");
			default:                   return TEXT("");
			}
		}

		/** Run v2's words: the step on top, one rule under it with the board's own numbers (FRailStep::N1..N3). */
		FRailPrompt RailLivePromptV2(const FState& S, const FRailStep& St, const TArray<int32>& Picked, bool bPieceSelected, bool bXR, const TCHAR* RivalName)
		{
			FRailPrompt P;
			const TArray<FCard>& Hand = S.Players[0].Hand;
			auto Label = [&Hand](int32 Idx) -> FString { return Hand.IsValidIndex(Idx) ? CardLabel(Hand[Idx]) : FString(TEXT("CARD")); };
			const TCHAR* Pick = bXR ? TEXT("PINCH") : TEXT("CLICK");
			const int32 Staged = Picked.Num();
			P.Title = FString::Printf(TEXT("TUTORIAL %d/%d  \u00B7  %s"), St.Turn + 1, RailTurns, RailStepTitle(St));
			const FString Who = St.Name.ToUpper();
			switch (St.Lesson)
			{
			case ERailLesson::Summon:
			{
				P.SubTotal = 2;
				P.SubStep = Staged == 0 ? 1 : 2;
				if (Staged == 0) { P.Action = FString::Printf(TEXT("STEP 1/2: %s THE GLOWING %s"), Pick, *Label(St.Cards[0])); }
				else if (St.N3 > 0 && bXR) { P.Action = FString::Printf(TEXT("STEP 2/2: DROP IT ON THE GLOWING +%d SQUARE"), St.N3); }
				else if (St.N3 > 0) { P.Action = FString::Printf(TEXT("STEP 2/2: CLICK THE GLOWING +%d SQUARE"), St.N3); }
				else { P.Action = bXR ? TEXT("STEP 2/2: DROP IT ON THE GLOWING SQUARE") : TEXT("STEP 2/2: CLICK THE GLOWING SQUARE"); }
				const FString Rank = Hand.IsValidIndex(St.Cards[0]) ? RankLabel(Hand[St.Cards[0]].Rank) : FString(TEXT("MONSTER"));
				// Its ATK and the square's part of it, as the board will show them. A later turn with no home square beside your leader
				// says the other rule a summon has: where a monster may land.
				P.Why = St.N3 > 0 ? FString::Printf(TEXT("YOUR %s FIGHTS AT %d ATK HERE: %d, +%d ON ITS HOME TERRAIN"), *Rank, St.N1, St.N2, St.N3)
					: St.Turn == 0 ? FString::Printf(TEXT("A MONSTER FIGHTS WITH ITS ATK: YOUR %s HAS %d"), *Rank, St.N1)
					: FString::Printf(TEXT("MONSTERS LAND BESIDE YOUR LEADER. NO HOME SQUARE THERE NOW: YOUR %s FIGHTS AT %d"), *Rank, St.N1);
				break;
			}
			case ERailLesson::Fusion:
			{
				const int32 N = St.Cards.Num();
				P.SubTotal = N + 1;
				P.SubStep = FMath::Min(Staged, N) + 1;
				if (Staged < N)
				{
					int32 Next = St.Cards[0];
					for (int32 Ci : St.Cards) { if (!Picked.Contains(Ci)) { Next = Ci; break; } }
					P.Action = FString::Printf(TEXT("STEP %d/%d: %s THE GLOWING %s"), P.SubStep, P.SubTotal, Pick, *Label(Next));
				}
				else if (bXR) { P.Action = FString::Printf(TEXT("STEP %d/%d: DROP THEM ON THE GLOWING SQUARE"), P.SubStep, P.SubTotal); }
				else { P.Action = FString::Printf(TEXT("STEP %d/%d: CLICK THE GLOWING SQUARE"), P.SubStep, P.SubTotal); }
				TArray<FString> Ranks;
				for (int32 Ci : St.Cards) { if (Hand.IsValidIndex(Ci)) { Ranks.Add(RankLabel(Hand[Ci].Rank)); } }
				// The ATK its card shows, and the square's part beside it (the card and the line over the hand say 35; the board, 40).
				const FString Run = FString::Join(Ranks, TEXT(" ")), HandIs = HandName(static_cast<EHand>(St.N2)).ToUpper();
				P.Why = St.N3 > 0 ? FString::Printf(TEXT("%s IS A %s: THEY FUSE INTO ONE %s OF %d ATK, +%d ON THIS SQUARE"), *Run, *HandIs, *Who, St.N1 - St.N3, St.N3)
					: FString::Printf(TEXT("%s IS A %s: THEY FUSE INTO ONE %s OF %d ATK"), *Run, *HandIs, *Who, St.N1);
				break;
			}
			case ERailLesson::Spell:
				P.SubTotal = 2;
				P.SubStep = Staged == 0 ? 1 : 2;
				P.Action = Staged == 0 ? FString::Printf(TEXT("STEP 1/2: %s THE GLOWING %s"), Pick, *Label(St.Cards[0]))
					: FString(bXR ? TEXT("STEP 2/2: LAY IT ON YOUR GLOWING MONSTER") : TEXT("STEP 2/2: CLICK YOUR GLOWING MONSTER"));
				P.Why = FString::Printf(TEXT("SPELLS ARE FREE: THIS JACK TAKES YOUR %s FROM %d TO %d ATK"), *Who, St.N1, St.N2);
				break;
			case ERailLesson::Move:
				P.SubTotal = 2;
				P.SubStep = bPieceSelected ? 2 : 1;
				P.Action = !bPieceSelected ? FString::Printf(TEXT("STEP 1/2: %s YOUR GLOWING %s"), Pick, *Who)
					: FString(bXR ? TEXT("STEP 2/2: SET IT ON THE GLOWING SQUARE") : TEXT("STEP 2/2: CLICK THE GLOWING SQUARE"));
				P.Why = TEXT("HER LEADER HOLDS HER CHIPS: BRING YOUR MONSTERS TO IT");
				break;
			case ERailLesson::Battle:
				P.SubTotal = 2;
				P.SubStep = bPieceSelected ? 2 : 1;
				if (!bPieceSelected) { P.Action = FString::Printf(TEXT("STEP 1/2: %s YOUR GLOWING %s"), Pick, *Who); }
				else if (St.bLeaderHit) { P.Action = bXR ? TEXT("STEP 2/2: DROP IT ON HER LEADER") : TEXT("STEP 2/2: CLICK HER LEADER"); }
				else { P.Action = bXR ? TEXT("STEP 2/2: DROP IT ON HER GLOWING MONSTER") : TEXT("STEP 2/2: CLICK HER GLOWING MONSTER"); }
				if (St.bLeaderHit)
				{
					P.Why = St.N3 >= S.Players[1].LP ? FString::Printf(TEXT("A HIT TAKES ITS ATK IN CHIPS: THIS ONE TAKES HER LAST %d. YOU WIN"), S.Players[1].LP)
						: FString::Printf(TEXT("A HIT TAKES ITS ATK IN CHIPS: %s -%d. AT 0 CHIPS YOU WIN"), RivalName, St.N3);
				}
				else
				{
					P.Why = St.N3 > 0 ? FString::Printf(TEXT("THE HIGHER ATK WINS: %d VS %d. THE DIFFERENCE COMES OFF HER CHIPS: %s -%d"), St.N1, St.N2, RivalName, St.N3)
						: FString::Printf(TEXT("THE HIGHER ATK WINS: %d VS %d"), St.N1, St.N2);
				}
				break;
			case ERailLesson::EndTurn:
				P.SubTotal = 1;
				P.SubStep = 1;
				P.Action = bXR ? TEXT("TURN THE HOURGLASS OVER TO END YOUR TURN") : TEXT("CLICK END TURN (OR PRESS [SPACE])");
			{
				// The draw as the rules make it (ApplyAction's turn start): GDrawPerTurn cards a turn, or with 0 back up to GHandSize.
				// The screen check of Playtest 12 caught this line saying "BACK UP TO 5" in run v2, which draws 2.
				const FString DrawLine = GDrawPerTurn == 1 ? FString(TEXT("YOU DRAW 1 CARD"))
					: GDrawPerTurn > 1 ? FString::Printf(TEXT("YOU DRAW %d CARDS"), GDrawPerTurn)
					: FString::Printf(TEXT("YOU DRAW BACK UP TO %d CARDS"), GHandSize);
				P.Why = St.Turn == 0 ? FString::Printf(TEXT("ONE MONSTER A TURN. %s PLAYS, THEN %s"), RivalName, *DrawLine)
					: FString::Printf(TEXT("%s PLAYS, THEN %s"), RivalName, *DrawLine);
			}
				break;
			default:
				break;
			}
			return P;
		}
	}

	int32 GRailsV2 = 0;
	bool RailsV2() { return GRailsV2 != 0 && GAllowFaceDown == 0; }

	FRailStep RailStep(const FState& S)
	{
		FRailStep St;
		if (S.IsOver() || S.Current != 0) { return St; }
		if (RailsV2()) { return RailStepV2(S); } // Playtest 12: run v2's own script
		const FPlayer& Me = S.Players[0];
		St.Turn = Me.TurnsTaken;
		if (Me.TurnsTaken >= RailTurns) { St.Lesson = ERailLesson::Done; return St; }
		// The turn's card first.
		if (!Me.bCardPlayed && Me.Hand.Num() > 0)
		{
			switch (Me.TurnsTaken)
			{
			case 0:
				SummonStep(S, St); // Turn 1: face-up summon onto +3 home terrain
				break;
			case 1:
			{
				// Turn 2: face-down summon onto a forward square unlocked by moving your captain.
				const int32 Pick = FaceDownPick(Me.Hand);
				FIntPoint Sq;
				if (Pick >= 0 && BestEmptySummonFor(S, Me.Hand[Pick], false, Sq))
				{
					St.Lesson = ERailLesson::SummonFaceDown;
					St.Cards = { Pick };
					St.To = Sq;
				}
				break;
			}
			case 2:
			{
				// Turn 3: no pair in hand — burn weak cards behind your strongest card so you draw fresh cards next turn.
				const TArray<int32> Burn = BurnPicks(Me.Hand);
				FIntPoint Sq;
				if (Burn.Num() >= 2 && BestEmptySummonFor(S, Me.Hand[Burn[0]], false, Sq))
				{
					St.Lesson = ERailLesson::Burn;
					St.Cards = Burn;
					St.To = Sq;
				}
				break;
			}
			case 3:
			{
				// Turn 4: fuse the new pair you drew from burning weak cards onto an empty summon square!
				const TArray<int32> Pair = BestFusionPicks(Me.Hand, {});
				TArray<FCard> PairCards;
				for (int32 i : Pair) { if (Me.Hand.IsValidIndex(i)) { PairCards.Add(Me.Hand[i]); } }
				FFusionResult Fr;
				FIntPoint Sq(-1, -1);
				if (Pair.Num() >= 2 && FusionResult(PairCards, Fr))
				{
					FPiece Probe;
					Probe.Owner = 0;
					Probe.Kind = EPieceKind::Monster;
					Probe.Element = Fr.Element;
					int32 BestScore = MIN_int32;
					for (const FSquare& Q : SummonSquares(S, 0))
					{
						if (PieceAt(S, Q.X, Q.Y)) { continue; }
						const int32 Score = TerrainMod(Probe, TerrainAt(S, Q.X, Q.Y)) * 100 + Q.Y * 10 - FMath::Abs(Q.X - Board / 2) * 2;
						if (Score > BestScore) { BestScore = Score; Sq = FIntPoint(Q.X, Q.Y); }
					}
					if (Sq.X >= 0)
					{
						St.Lesson = ERailLesson::Fusion;
						St.Cards = Pair;
						St.To = Sq;
					}
				}
				break;
			}
			case 4:
			{
				// Turn 5: cast the Jack spell to power up your strongest monster.
				int32 Jack = -1;
				for (int32 i = 0; i < Me.Hand.Num() && Jack < 0; ++i) { if (Me.Hand[i].Rank == 11) { Jack = i; } }
				const FPiece* Best = nullptr;
				for (const FPiece* P : MonstersOf(S, 0)) { if (!Best || EffectiveAtk(S, *P) > EffectiveAtk(S, *Best)) { Best = P; } }
				if (Jack >= 0 && Best)
				{
					St.Lesson = ERailLesson::Spell;
					St.Cards = { Jack };
					St.To = FIntPoint(Best->X, Best->Y);
					St.TargetId = Best->Id;
				}
				break;
			}
			default:
				break;
			}
			if (St.Lesson == ERailLesson::None) { SummonStep(S, St); }
			if (St.Lesson != ERailLesson::None) { return St; }
		}
		// Turn 1 step 2: move your captain forward to extend your summon zone up the board.
		if (Me.TurnsTaken == 0)
		{
			FIntPoint From, To;
			if (CaptainStep(S, From, To))
			{
				St.Lesson = ERailLesson::MoveCaptain;
				St.From = From;
				St.To = To;
				return St;
			}
		}
		// Turns 2..5: move a monster (or attack a weaker monster on Turn 4 / 5 when in reach).
		if (Me.TurnsTaken >= 1 && !MovedThisTurn(S))
		{
			FIntPoint From, To;
			if (Me.TurnsTaken >= RailTurns - 2 && WinningAttack(S, From, To))
			{
				St.Lesson = ERailLesson::Battle;
				St.From = From;
				St.To = To;
				return St;
			}
			if (StepToward(S, From, To))
			{
				St.Lesson = ERailLesson::Move;
				St.From = From;
				St.To = To;
				return St;
			}
		}
		St.Lesson = ERailLesson::EndTurn;
		return St;
	}

	bool RailAllows(const FState& S, const FAction& A, FString& Why)
	{
		const FRailStep St = RailStep(S);
		if (!St.IsLesson()) { return true; }
		const TArray<FCard>& Hand = S.Players[0].Hand;
		bool bOk = false;
		switch (St.Lesson)
		{
		case ERailLesson::Summon:
			bOk = A.Type == EActionType::Summon && A.CardId == CardIdAt(S, St.Cards[0]) && FIntPoint(A.X, A.Y) == St.To && !A.bFaceDown && A.Stance == EStance::Atk;
			break;
		case ERailLesson::SummonFaceDown:
			// Accepts face-down ATK or face-down DEF so players who turn the card over (and optionally sideways) succeed smoothly.
			bOk = A.Type == EActionType::Summon && A.CardId == CardIdAt(S, St.Cards[0]) && FIntPoint(A.X, A.Y) == St.To && A.bFaceDown;
			break;
		case ERailLesson::Fusion:
			bOk = A.Type == EActionType::Fuse && SameCards(A.CardIds, Hand, St.Cards, false) && FIntPoint(A.X, A.Y) == St.To && !A.bFaceDown;
			break;
		case ERailLesson::Burn:
		{
			// The strong card first, then any of the lesson's weak cards (at least one): it fails, and the strong card lands.
			bOk = A.Type == EActionType::Fuse && A.CardIds.Num() >= 2 && A.CardIds[0] == CardIdAt(S, St.Cards[0]) && FIntPoint(A.X, A.Y) == St.To && !A.bFaceDown;
			for (int32 i = 1; bOk && i < A.CardIds.Num(); ++i)
			{
				bool bWeak = false;
				for (int32 k = 1; k < St.Cards.Num(); ++k) { bWeak |= A.CardIds[i] == CardIdAt(S, St.Cards[k]); }
				bOk = bWeak;
			}
			break;
		}
		case ERailLesson::Spell:
			bOk = A.Type == EActionType::Spell && A.CardId == CardIdAt(S, St.Cards[0]) && A.TargetId == St.TargetId;
			break;
		case ERailLesson::MoveCaptain:
		case ERailLesson::Move:
		case ERailLesson::Battle:
		{
			const FPiece* P = PieceAt(S, St.From.X, St.From.Y);
			bOk = A.Type == EActionType::Move && P && A.PieceId == P->Id && FIntPoint(A.X, A.Y) == St.To;
			break;
		}
		case ERailLesson::EndTurn:
			bOk = A.Type == EActionType::End;
			break;
		default:
			bOk = true;
			break;
		}
		if (!bOk)
		{
			Why = St.Lesson == ERailLesson::SummonFaceDown && A.Type == EActionType::Summon && !A.bFaceDown
				? FString(TEXT("FLIP IT FACE-DOWN FIRST"))
				: St.Lesson == ERailLesson::Summon && A.Type == EActionType::Summon && A.bFaceDown
				? FString(TEXT("FLIP IT FACE-UP FIRST")) // playtest 1 on the Mac: the card comes up face-down
				: FString::Printf(TEXT("FIRST, %s"), RailTitle(St.Lesson));
		}
		return bOk;
	}

	void RailDeal(FState& S)
	{
		struct FCardSpec { int32 Rank; ESuit Suit; };
		auto Stack = [](FPlayer& Pl, const TArray<FCardSpec>& HandSpecs, const TArray<FCardSpec>& TopSpecs)
		{
			TArray<FCard> All = Pl.Hand;
			All.Append(Pl.Deck);
			const int32 HandN = Pl.Hand.Num();
			auto Take = [&All](FCardSpec Spec, TArray<FCard>& Into)
			{
				int32 i = All.IndexOfByPredicate([Spec](const FCard& C) { return C.Rank == Spec.Rank && C.Suit == Spec.Suit; });
				if (i == INDEX_NONE) { i = All.IndexOfByPredicate([Spec](const FCard& C) { return C.Rank == Spec.Rank; }); }
				if (i != INDEX_NONE) { Into.Add(All[i]); All.RemoveAt(i); }
			};
			TArray<FCard> Front;
			for (FCardSpec Sp : HandSpecs) { Take(Sp, Front); }
			for (FCardSpec Sp : TopSpecs) { Take(Sp, Front); }
			Front.Append(All);
			Pl.Hand.Reset();
			Pl.Deck.Reset();
			for (int32 i = 0; i < Front.Num(); ++i) { (i < HandN ? Pl.Hand : Pl.Deck).Add(Front[i]); }
		};
		// Scripted 5-turn tutorial deal (exact ranks & suits for Table 1 Keep Gate, supports both 7-card Balatro hand & 5-card):
		S.bScriptedDeal = true;
		if (RailsV2())
		{
			// Playtest 12, run v2's script: a drafted deck holds one card of each rank on any suit, so the deal goes by rank (a rank
			// asked on a suit the deck lacks falls back to the rank). A hand of 5:
			//  - turn 1: 10 2 3 4 5 -> play the 10;
			//  - turn 2: draws the 6 -> 2 3 4 5 6, a Straight, fused;
			//  - turn 3: draws J 9 8 7 Q -> the 9, the Jack where it helps;
			//  - turns 4 and 5: K, A and whatever is left -> the 8, the 7.
			// Hers: low numbers, so each monster she walks up is one yours beats.
			Stack(S.Players[0],
				{ { 10, ESuit::S }, { 2, ESuit::S }, { 3, ESuit::S }, { 4, ESuit::S }, { 5, ESuit::S } },
				{ { 6, ESuit::S }, { 11, ESuit::S }, { 9, ESuit::S }, { 8, ESuit::S }, { 7, ESuit::S }, { 12, ESuit::S }, { 13, ESuit::S }, { 14, ESuit::S } });
			Stack(S.Players[1],
				{ { 2, ESuit::S }, { 3, ESuit::S }, { 4, ESuit::S }, { 5, ESuit::S }, { 7, ESuit::S } },
				{ { 6, ESuit::S }, { 8, ESuit::S }, { 9, ESuit::S } });
			return;
		}
		if (S.Players[0].Hand.Num() >= 7)
		{
			// 7-card hand (no accidental pair, straight, or flush on Turns 1-3):
			//  - Turn 1 hand (7): 9♠ (Mountain +5!), 6♥ (Turn 2 face-down), 8♦ (kept for Turn 4 Pair), 2♣, 3♦, 5♠, K♣
			//  - Turn 2 draw (1): Q♦ -> play 6♥ face-down, move 9♠ 3 steps from Mountain!
			//  - Turn 3 draw (1): 10♣ -> hand {8♦, 2♣, 3♦, 5♠, K♣, Q♦, 10♣} (no hand!) -> burn 2♣, 3♦, 5♠ behind 10♣!
			//  - Turn 4 draw (4): 8♠ (pairs 8♦!), J♠ (Gale Surge for Turn 5!), 4♥, 7♦ -> fuse 8♦ + 8♠ into Squire!
			//  - Turn 5 draw (2): 9♥, 5♦ -> cast J♠ Gale Surge (+9 & Mountain cross!) and battle!
			Stack(S.Players[0],
				{ { 9, ESuit::S }, { 6, ESuit::H }, { 8, ESuit::D }, { 2, ESuit::C }, { 3, ESuit::D }, { 5, ESuit::S }, { 13, ESuit::C } },
				{ { 12, ESuit::D }, { 10, ESuit::C }, { 8, ESuit::S }, { 11, ESuit::S }, { 4, ESuit::H }, { 7, ESuit::D }, { 9, ESuit::H }, { 5, ESuit::D } });
		}
		else
		{
			Stack(S.Players[0],
				{ { 9, ESuit::S }, { 7, ESuit::H }, { 8, ESuit::D }, { 2, ESuit::D }, { 4, ESuit::H } },
				{ { 3, ESuit::C }, { 10, ESuit::C }, { 8, ESuit::S }, { 11, ESuit::S }, { 5, ESuit::H }, { 6, ESuit::C }, { 9, ESuit::H }, { 5, ESuit::D } });
		}
		// The rival: low and unpaired, so its scripted monsters are ones yours beat cleanly.
		Stack(S.Players[1],
			{ { 2, ESuit::H }, { 3, ESuit::D }, { 4, ESuit::C }, { 5, ESuit::S }, { 7, ESuit::C }, { 2, ESuit::D }, { 3, ESuit::H } },
			{ { 2, ESuit::C }, { 3, ESuit::S }, { 4, ESuit::D } });
	}

	bool RailRivalAction(const FState& S, FAction& Out)
	{
		if (S.IsOver() || S.Current != 1 || S.Players[0].TurnsTaken > RailTurns) { return false; }
		if (S.Players[0].TurnsTaken == RailTurns) { return false; } // your fourth turn is over: the AI plays from here
		const FPlayer& Me = S.Players[1];
		const TArray<const FPiece*> Mine = MonstersOf(S, 1);
		// Its first turn: its weakest number, on its best square.
		if (Mine.Num() == 0 && !Me.bCardPlayed)
		{
			int32 Weak = -1;
			for (int32 i = 0; i < Me.Hand.Num(); ++i) { if (IsNumber(Me.Hand[i]) && (Weak < 0 || Me.Hand[i].Rank < Me.Hand[Weak].Rank)) { Weak = i; } }
			FSquare Sq;
			if (Weak >= 0 && BestSummonSquare(S, 1, Sq))
			{
				Out = FAction::Summon(Me.Hand[Weak].Id, Sq.X, Sq.Y);
				return true;
			}
		}
		// Then each turn one monster walks toward your nearest monster, onto empty squares only: it never attacks on rails.
		const TArray<const FPiece*> Yours = MonstersOf(S, 0);
		for (const FPiece* P : Mine)
		{
			if (P->bActed || P->bSick || P->Bound > 0 || Yours.Num() == 0) { continue; }
			auto DistTo = [&Yours](int32 X, int32 Y)
			{
				int32 D = MAX_int32;
				for (const FPiece* Y2 : Yours) { D = FMath::Min(D, FMath::Max(FMath::Abs(Y2->X - X), FMath::Abs(Y2->Y - Y))); }
				return D;
			};
			const int32 Now = DistTo(P->X, P->Y);
			int32 Best = Now;
			FIntPoint To(-1, -1);
			for (const FSquare& Q : LegalMoves(S, *P))
			{
				if (PieceAt(S, Q.X, Q.Y)) { continue; }
				const int32 D = DistTo(Q.X, Q.Y);
				if (D >= 1 && D < Best) { Best = D; To = FIntPoint(Q.X, Q.Y); }
			}
			if (To.X >= 0)
			{
				Out = FAction::MoveTo(P->Id, To.X, To.Y);
				return true;
			}
		}
		Out = FAction::EndTurn();
		return true;
	}

	ECoachStep RailCoachStep(ERailLesson L)
	{
		switch (L)
		{
		case ERailLesson::Summon:
		case ERailLesson::SummonFaceDown:
		case ERailLesson::Fusion:
		case ERailLesson::Burn:
		case ERailLesson::Spell:   return ECoachStep::PlayCard;
		case ERailLesson::MoveCaptain:
		case ERailLesson::Move:
		case ERailLesson::Battle:  return ECoachStep::MoveUnits;
		case ERailLesson::EndTurn: return ECoachStep::EndTurn;
		default:                   return ECoachStep::None;
		}
	}

	FCoachDemo RailDemo(const FState& S, const FRailStep& St, const TArray<int32>& Picked)
	{
		FCoachDemo D;
		if (!St.IsLesson()) { return D; }
		D.Step = RailCoachStep(St.Lesson);
		if (St.IsCardLesson())
		{
			// The next card to pick, in the lesson's order; once all are up, the pointer leaves from the first.
			D.HandIndex = St.Cards[0];
			for (int32 i : St.Cards) { if (!Picked.Contains(i)) { D.HandIndex = i; break; } }
			D.To = St.To;
		}
		else if (St.IsMoveLesson())
		{
			D.From = St.From;
			D.To = St.To;
		}
		if (D.To.X >= 0) { D.Lit = { D.To }; }
		return D;
	}

	void RailFilterPlays(const FState& S, FPlaysResult& R)
	{
		const FRailStep St = RailStep(S);
		if (!St.IsLesson()) { return; }
		TMap<FIntPoint, FPlay> Keep;
		FString AtTo;
		if (St.IsCardLesson())
		{
			// The step's square takes the cards once the stack is the lesson's own (both cards of the pair, the strong card and a weak one, or face-down).
			FString Why;
			if (const FPlay* P = R.Plays.Find(St.To); P && RailAllows(S, P->Action, Why)) { Keep.Add(St.To, *P); }
			else if (St.Lesson == ERailLesson::SummonFaceDown && R.Plays.Contains(St.To)) { AtTo = TEXT("FLIP IT FACE-DOWN FIRST"); }
			else if (St.Lesson == ERailLesson::Summon && R.Plays.Contains(St.To)) { AtTo = TEXT("FLIP IT FACE-UP FIRST"); }
			else if (St.Cards.Num() > 1) { AtTo = TEXT("FIRST, PICK THE OTHER GLOWING CARDS"); }
		}
		for (const TPair<FIntPoint, FPlay>& KV : R.Plays)
		{
			if (!Keep.Contains(KV.Key)) { R.Errors.Add(KV.Key, KV.Key == St.To && !AtTo.IsEmpty() ? AtTo : FString::Printf(TEXT("FIRST, %s"), RailTitle(St.Lesson))); }
		}
		R.Plays = MoveTemp(Keep);
		if (R.bAnyPlay && !(St.IsCardLesson() && R.AnyPlay.Action.Type == EActionType::Spell && St.Lesson == ERailLesson::Spell))
		{
			R.bAnyPlay = false;
			R.AnyError = FString::Printf(TEXT("FIRST, %s"), RailTitle(St.Lesson));
		}
	}

	bool RailCardPick(const FState& S, int32 HandIndex, const TArray<int32>& Picked, FString& Why)
	{
		const FRailStep St = RailStep(S);
		if (!St.IsLesson()) { return true; }
		if (Picked.Contains(HandIndex)) { return true; } // putting a card back is always fine
		if (!St.IsCardLesson())
		{
			Why = FString::Printf(TEXT("FIRST, %s"), RailTitle(St.Lesson));
			return false;
		}
		if (!St.Cards.Contains(HandIndex))
		{
			Why = St.Cards.Num() > 1 ? FString(TEXT("THE GLOWING CARDS FOR THIS LESSON")) : FString(TEXT("THE GLOWING CARD FOR THIS LESSON"));
			return false;
		}
		// A burn's strong card goes first: the first card is the one that lands.
		if (St.Lesson == ERailLesson::Burn && Picked.Num() == 0 && HandIndex != St.Cards[0])
		{
			Why = TEXT("THE STRONG CARD FIRST: THE FIRST CARD IS THE ONE THAT LANDS");
			return false;
		}
		return true;
	}

	FString RailPanelTitle(const FRailStep& St)
	{
		return FString::Printf(TEXT("TUTORIAL %d/%d  ·  %s"), St.Turn + 1, RailTurns, RailTitle(St.Lesson));
	}

	FRailPrompt RailLivePrompt(const FState& S, const FRailStep& St, const TArray<int32>& Picked,
		bool bPendingFaceDown, bool bPieceSelected, bool bXR, bool bDrawerOpen, const TCHAR* RivalName)
	{
		FRailPrompt P;
		if (!St.IsLesson()) { return P; }
		if (RailsV2()) { return RailLivePromptV2(S, St, Picked, bPieceSelected, bXR, RivalName); }
		P.Title = RailPanelTitle(St);
		P.Why = RailWhy(St.Lesson);
		const TArray<FCard>& Hand = S.Players[0].Hand;
		auto Label = [&](int32 Idx) -> FString { return Hand.IsValidIndex(Idx) ? CardLabel(Hand[Idx]) : FString(TEXT("CARD")); };
		const int32 Staged = Picked.Num();
		switch (St.Lesson)
		{
		case ERailLesson::Summon:
			// Playtest 1 on the Mac (2026-11-24): a card comes up face-down (PlayStartsFaceDown), so this face-up lesson's second step
			// is the flip: the button or [T] in 2D, the holding hand turned over in XR. Already face-up, it goes straight to the square.
			P.SubTotal = 3;
			if (Staged == 0)
			{
				P.SubStep = 1;
				P.Action = bXR ? FString::Printf(TEXT("STEP 1/3: PINCH THE GLOWING %s"), *Label(St.Cards[0]))
					: FString::Printf(TEXT("STEP 1/3: CLICK THE GLOWING %s"), *Label(St.Cards[0]));
			}
			else if (bPendingFaceDown)
			{
				P.SubStep = 2;
				P.Action = bXR ? FString(TEXT("STEP 2/3: TURN YOUR HAND OVER TO FLIP IT FACE-UP"))
					: FString(TEXT("STEP 2/3: FLIP IT FACE-UP  ·  PRESS [T]"));
			}
			else
			{
				P.SubStep = 3;
				P.Action = bXR ? FString::Printf(TEXT("STEP 3/3: DROP IT ON THE +%d SQUARE"), GTerrainBonus)
					: FString::Printf(TEXT("STEP 3/3: CLICK THE GLOWING +%d SQUARE"), GTerrainBonus);
			}
			break;
		case ERailLesson::MoveCaptain:
			P.SubTotal = 2;
			P.SubStep = bPieceSelected ? 2 : 1;
			P.Action = !bPieceSelected
				? (bXR ? TEXT("STEP 1/2: PINCH YOUR CAPTAIN") : TEXT("STEP 1/2: CLICK YOUR CAPTAIN"))
				: (bXR ? TEXT("STEP 2/2: SET YOUR CAPTAIN 1 STEP FORWARD") : TEXT("STEP 2/2: CLICK THE GLOWING SQUARE AHEAD"));
			break;
		case ERailLesson::SummonFaceDown:
			// Playtest 1 on the Mac (2026-11-24): the card already comes up face-down, so the lesson is pick, then put down; a card
			// flipped face-up on the way is turned back first.
			P.SubTotal = 2;
			if (Staged == 0)
			{
				P.SubStep = 1;
				P.Action = bXR ? FString::Printf(TEXT("STEP 1/2: PINCH THE GLOWING %s"), *Label(St.Cards[0]))
					: FString::Printf(TEXT("STEP 1/2: CLICK THE GLOWING %s"), *Label(St.Cards[0]));
			}
			else if (!bPendingFaceDown)
			{
				P.SubStep = 2;
				P.Action = bXR ? TEXT("STEP 2/2: TURN YOUR HAND OVER: FACE-DOWN AGAIN")
					: TEXT("STEP 2/2: FLIP IT FACE-DOWN  ·  PRESS [T]");
			}
			else
			{
				P.SubStep = 2;
				P.Action = bXR ? TEXT("STEP 2/2: DROP IT FACE-DOWN ON THE GLOWING SQUARE")
					: TEXT("STEP 2/2: CLICK THE GLOWING SQUARE");
			}
			break;
		case ERailLesson::Burn:
			if (bXR)
			{
				P.SubTotal = 4;
				const bool bHasStrong = St.Cards.Num() > 0 && Picked.Contains(St.Cards[0]);
				const bool bBurnReady = bHasStrong && Staged >= 2;
				if (!bBurnReady && !bDrawerOpen)
				{
					P.SubStep = 1;
					P.Action = TEXT("PULL THE FUSION DRAWER OPEN FIRST");
				}
				else if (!bHasStrong)
				{
					P.SubStep = 1;
					P.Action = FString::Printf(TEXT("STEP 1/4: PUT STRONG %s IN THE DRAWER FIRST"), *Label(St.Cards[0]));
				}
				else if (!bBurnReady)
				{
					P.SubStep = 2;
					P.Action = TEXT("STEP 2/4: ADD WEAK GLOWING CARDS TO BURN");
				}
				else if (bDrawerOpen)
				{
					P.SubStep = 3;
					P.Action = TEXT("STEP 3/4: SLIDE THE DRAWER SHUT TO BURN");
				}
				else
				{
					P.SubStep = 4;
					P.Action = TEXT("STEP 4/4: DROP THE STACK ON THE GLOWING SQUARE");
				}
			}
			else
			{
				P.SubTotal = 3;
				if (Staged == 0)
				{
					P.SubStep = 1;
					P.Action = FString::Printf(TEXT("STEP 1/3: CLICK STRONG %s FIRST (IT STAYS)"), *Label(St.Cards[0]));
				}
				else if (Staged < 2)
				{
					P.SubStep = 2;
					P.Action = TEXT("STEP 2/3: CLICK A WEAK GLOWING CARD TO BURN");
				}
				else
				{
					P.SubStep = 3;
					P.Action = TEXT("STEP 3/3: CLICK THE GLOWING SQUARE TO BURN & DRAW");
				}
			}
			break;
		case ERailLesson::Fusion:
			if (bXR)
			{
				P.SubTotal = 4;
				const bool bFuseReady = St.Cards.Num() > 0 && Staged >= St.Cards.Num();
				if (!bFuseReady && !bDrawerOpen)
				{
					P.SubStep = 1;
					P.Action = TEXT("PULL THE FUSION DRAWER OPEN FIRST");
				}
				else if (Staged == 0)
				{
					P.SubStep = 1;
					P.Action = FString::Printf(TEXT("STEP 1/4: PUT FIRST GLOWING %s IN THE DRAWER"), *Label(St.Cards[0]));
				}
				else if (!bFuseReady)
				{
					P.SubStep = 2;
					int32 NextCard = St.Cards.Num() > 1 ? St.Cards[1] : St.Cards[0];
					for (int32 Ci : St.Cards) { if (!Picked.Contains(Ci)) { NextCard = Ci; break; } }
					P.Action = FString::Printf(TEXT("STEP 2/4: PUT %s IN THE DRAWER TO PAIR"), *Label(NextCard));
				}
				else if (bDrawerOpen)
				{
					P.SubStep = 3;
					P.Action = TEXT("STEP 3/4: SLIDE THE DRAWER SHUT TO FUSE");
				}
				else
				{
					P.SubStep = 4;
					P.Action = TEXT("STEP 4/4: DROP THE FUSED STACK ON THE GLOWING SQUARE");
				}
			}
			else
			{
				P.SubTotal = 3;
				if (Staged == 0)
				{
					P.SubStep = 1;
					P.Action = FString::Printf(TEXT("STEP 1/3: CLICK THE FIRST GLOWING %s"), *Label(St.Cards[0]));
				}
				else if (Staged < St.Cards.Num())
				{
					P.SubStep = 2;
					const int32 NextCard = St.Cards.Num() > 1 ? St.Cards[1] : St.Cards[0];
					P.Action = FString::Printf(TEXT("STEP 2/3: CLICK %s TO COMPLETE THE PAIR"), *Label(NextCard));
				}
				else
				{
					P.SubStep = 3;
					P.Action = TEXT("STEP 3/3: CLICK THE GLOWING SQUARE TO FUSE SQUIRE");
				}
			}
			break;
		case ERailLesson::Spell:
			P.SubTotal = 2;
			if (Staged == 0)
			{
				P.SubStep = 1;
				P.Action = bXR ? FString::Printf(TEXT("STEP 1/2: PINCH THE GLOWING %s SPELL"), *Label(St.Cards[0]))
					: FString::Printf(TEXT("STEP 1/2: CLICK THE GLOWING %s SPELL"), *Label(St.Cards[0]));
			}
			else
			{
				P.SubStep = 2;
				P.Action = bXR ? TEXT("STEP 2/2: LAY IT ON YOUR GLOWING MONSTER")
					: TEXT("STEP 2/2: CLICK YOUR GLOWING MONSTER");
			}
			break;
		case ERailLesson::Move:
			P.SubTotal = 2;
			P.SubStep = bPieceSelected ? 2 : 1;
			P.Action = !bPieceSelected
				? (bXR ? TEXT("STEP 1/2: PINCH YOUR GLOWING MONSTER") : TEXT("STEP 1/2: CLICK YOUR GLOWING MONSTER"))
				: (bXR ? TEXT("STEP 2/2: SET IT ON THE GLOWING SQUARE") : TEXT("STEP 2/2: CLICK THE GLOWING SQUARE"));
			break;
		case ERailLesson::Battle:
			P.SubTotal = 2;
			P.SubStep = bPieceSelected ? 2 : 1;
			P.Action = !bPieceSelected
				? (bXR ? TEXT("STEP 1/2: PINCH YOUR GLOWING MONSTER") : TEXT("STEP 1/2: CLICK YOUR GLOWING MONSTER"))
				: (bXR ? TEXT("STEP 2/2: DROP IT ON THE RIVAL MONSTER TO ATTACK") : TEXT("STEP 2/2: CLICK THE RIVAL MONSTER TO ATTACK"));
			break;
		case ERailLesson::EndTurn:
			P.SubTotal = 1;
			P.SubStep = 1;
			P.Action = bXR ? TEXT("TURN THE HOURGLASS OVER TO END YOUR TURN") : TEXT("CLICK END TURN (OR PRESS [SPACE])");
			break;
		default:
			break;
		}
		return P;
	}

	const TCHAR* RailStepTitle(const FRailStep& St)
	{
		return RailsV2() && St.Lesson == ERailLesson::Battle && St.bLeaderHit ? TEXT("HIT HER LEADER") : RailTitle(St.Lesson);
	}

	const TCHAR* RailTitle(ERailLesson L)
	{
		if (RailsV2()) { return RailTitleV2(L); }
		switch (L)
		{
		case ERailLesson::Summon:         return TEXT("PLAY A MONSTER FACE-UP");
		case ERailLesson::MoveCaptain:    return TEXT("MOVE YOUR CAPTAIN");
		case ERailLesson::SummonFaceDown: return TEXT("PLAY A CARD FACE-DOWN");
		case ERailLesson::Burn:           return TEXT("BURN WEAK CARDS TO DRAW MORE");
		case ERailLesson::Fusion:         return TEXT("FUSE YOUR NEW PAIR");
		case ERailLesson::Spell:          return TEXT("CAST GALE SURGE (TERRAIN SPELL)");
		case ERailLesson::Move:           return TEXT("MOVE TOWARD THEIR LEADER");
		case ERailLesson::Battle:         return TEXT("ATTACK & CONQUER THE TILE");
		case ERailLesson::EndTurn:        return TEXT("END YOUR TURN");
		default:                          return TEXT("");
		}
	}

	const TCHAR* RailHowTo(ERailLesson L, bool bXR)
	{
		if (RailsV2())
		{
			// Run v2's script: the same moves, without a flip, a captain's step or a pair.
			switch (L)
			{
			case ERailLesson::Summon:  return bXR ? TEXT("PINCH THE GLOWING CARD AND SET IT ON THE GLOWING SQUARE") : TEXT("CLICK THE GLOWING CARD, THEN THE GLOWING SQUARE");
			case ERailLesson::Fusion:  return bXR ? TEXT("THE GLOWING CARDS IN THE DRAWER, SHUT IT, SET IT DOWN") : TEXT("CLICK EACH GLOWING CARD, THEN THE GLOWING SQUARE");
			case ERailLesson::Spell:   return bXR ? TEXT("PINCH THE JACK AND LAY IT ON YOUR GLOWING MONSTER") : TEXT("CLICK THE JACK, THEN YOUR GLOWING MONSTER");
			case ERailLesson::Move:    return bXR ? TEXT("PINCH YOUR GLOWING MONSTER AND SET IT ON THE GLOWING SQUARE") : TEXT("CLICK YOUR GLOWING MONSTER, THEN THE GLOWING SQUARE");
			case ERailLesson::Battle:  return bXR ? TEXT("PINCH YOUR GLOWING MONSTER AND SET IT ON THE GLOWING ONE OF HERS") : TEXT("CLICK YOUR GLOWING MONSTER, THEN THE GLOWING ONE OF HERS");
			case ERailLesson::EndTurn: return bXR ? TEXT("TURN THE HOURGLASS OVER TO END YOUR TURN") : TEXT("CLICK END TURN, OR PRESS [SPACE]");
			default:                   return TEXT("");
			}
		}
		switch (L)
		{
		case ERailLesson::Summon:         return bXR ? TEXT("PINCH THE GLOWING CARD AND SET IT ON THE +5 SQUARE")
			: TEXT("CLICK THE GLOWING CARD, THEN THE GLOWING +5 SQUARE");
		case ERailLesson::MoveCaptain:    return bXR ? TEXT("PINCH YOUR CAPTAIN AND SET IT ONE SQUARE FORWARD")
			: TEXT("CLICK YOUR CAPTAIN, THEN THE GLOWING SQUARE AHEAD");
		case ERailLesson::SummonFaceDown: return bXR ? TEXT("PINCH THE GLOWING CARD, TURN YOUR HAND OVER, SET IT DOWN")
			: TEXT("CLICK THE GLOWING CARD, CLICK [FLIP FACE-DOWN], THEN CLICK THE SQUARE");
		case ERailLesson::Burn:           return bXR ? TEXT("STRONG CARD IN THE DRAWER FIRST, THEN WEAK ONES; SHUT IT, SET IT DOWN")
			: TEXT("CLICK THE STRONG CARD FIRST, THEN THE WEAK ONES, THEN THE GLOWING SQUARE");
		case ERailLesson::Fusion:         return bXR ? TEXT("BOTH GLOWING 8S IN THE DRAWER, SHUT IT, SET IT DOWN")
			: TEXT("CLICK BOTH GLOWING CARDS, THEN THE GLOWING SQUARE");
		case ERailLesson::Spell:          return bXR ? TEXT("PINCH THE JACK AND LAY IT ON YOUR GLOWING MONSTER")
			: TEXT("CLICK THE JACK, THEN YOUR GLOWING MONSTER");
		case ERailLesson::Move:           return bXR ? TEXT("PINCH YOUR GLOWING MONSTER AND SET IT ON THE GLOWING SQUARE")
			: TEXT("CLICK YOUR GLOWING MONSTER, THEN THE GLOWING SQUARE");
		case ERailLesson::Battle:         return bXR ? TEXT("PINCH YOUR GLOWING MONSTER AND SET IT ON THEIRS")
			: TEXT("CLICK YOUR GLOWING MONSTER, THEN THEIRS");
		case ERailLesson::EndTurn:        return bXR ? TEXT("TURN THE HOURGLASS OVER TO END YOUR TURN")
			: TEXT("CLICK END TURN, OR PRESS [SPACE]");
		default:                          return TEXT("");
		}
	}

	const TCHAR* RailWhy(ERailLesson L)
	{
		if (RailsV2())
		{
			// Run v2's script: the rule alone (RailLivePrompt says it with the board's numbers).
			switch (L)
			{
			case ERailLesson::Summon:  return TEXT("A MONSTER FIGHTS WITH ITS ATK, AND GETS MORE ON ITS HOME TERRAIN");
			case ERailLesson::Fusion:  return TEXT("A POKER HAND FUSES INTO ONE STRONGER MONSTER");
			case ERailLesson::Spell:   return TEXT("SPELLS ARE FREE: A JACK POWERS UP A MONSTER");
			case ERailLesson::Move:    return TEXT("HER LEADER HOLDS HER CHIPS: BRING YOUR MONSTERS TO IT");
			case ERailLesson::Battle:  return TEXT("THE HIGHER ATK WINS, AND THE DIFFERENCE COMES OFF HER CHIPS");
			case ERailLesson::EndTurn: return TEXT("THE RIVAL PLAYS, THEN YOU DRAW BACK UP");
			default:                   return TEXT("");
			}
		}
		switch (L)
		{
		case ERailLesson::Summon:         return TEXT("HOME TERRAIN GIVES +5 ATK/DEF AND 3-STEP SPEED");
		case ERailLesson::MoveCaptain:    return TEXT("YOUR CAPTAIN MOVES YOUR SUMMON ZONE UP THE BOARD");
		case ERailLesson::SummonFaceDown: return TEXT("FACE-DOWN HIDES YOUR CARD FROM THE RIVAL UNTIL IT FIGHTS");
		case ERailLesson::Burn:           return TEXT("FIRST CARD LANDS, REST BURN SO YOUR HAND REFILLS FRESH");
		case ERailLesson::Fusion:         return TEXT("POKER HANDS FUSE INTO HUGE MONSTERS WITH BONUS EFFECTS");
		case ERailLesson::Spell:          return TEXT("JACKS BOOST AN ALLY AND TRANSFORM NEARBY TILES TO THEIR TERRAIN"); // the number: the card's words (GRoyalScale)
		case ERailLesson::Move:           return TEXT("HOME TERRAIN LETS FACE-UP MONSTERS STEP UP TO 3 SQUARES");
		case ERailLesson::Battle:         return TEXT("WINNING A CLASH DEALS CHIP DAMAGE & CONQUERS THE TILE");
		case ERailLesson::EndTurn:        return TEXT("THE RIVAL PLAYS, THEN YOUR HAND REFILLS BACK TO 7");
		default:                          return TEXT("");
		}
	}

	// 2 since 2026-11-25 (Justin: "make Unreal start fusions face-down too", as the web duel): a fusion starts face-down as well,
	// and flipping it face-up before it lands keeps its Fusion Burst.
	int32 GPlayFaceDown = 2;

	bool PlayStartsFaceDown(const FState& S, bool bRails, bool bTrap, bool bSpell, bool bFusion)
	{
		if (bTrap) { return true; }   // a trap is always set face-down
		if (bSpell) { return false; } // a J / Q / A casts face-up; the flip sets it for later
		if (!GAllowFaceDown) { return false; } // run v2: face-up only (Justin, Playtest 3), the K above still sets face-down
		if (bRails)
		{
			// The burn and fusion lessons ask for their own play face-up (RailAllows), so they start that way, one step fewer.
			const ERailLesson L = RailStep(S).Lesson;
			if (L == ERailLesson::Burn || L == ERailLesson::Fusion) { return false; }
		}
		return bFusion ? GPlayFaceDown >= 2 : GPlayFaceDown >= 1;
	}
}
