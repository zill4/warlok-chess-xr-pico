// Warlok Chess duel rules core (V1). Spec: Obsidian "Warlok Chess - Rules" / "- Cards" / "- Maps".
// Originally a line-for-line port of the TypeScript engine (branch web-duel, web/src/engine). Since Oct 18 2026
// the web duel is frozen and THIS core is the source of truth (the TS parity test is a historical baseline only). Pure C++ on UE Core containers only: no UObjects, actors, widgets or timers,
// so the same rules drive desktop, mobile and XR presentation and run headless in automation tests.
#pragma once

#include "CoreMinimal.h"

namespace WarlokCore
{
	enum class ESuit : uint8 { S, H, D, C };
	enum class EElement : uint8 { None, Wind, Water, Earth, Fire };
	// Backlog B6: the ten DotR terrain kinds (+ Volcano, kept from the V1 maps). Labyrinth is Wall.
	// Values are appended so the original six keep their numbers (and the golden hash).
	// PLACEHOLDER (B6): Forest, Meadow, Dark, Toon and Crush have NO rules effect yet (neutral like Normal).
	enum class ETerrainKind : uint8 { Normal, Mountain, Sea, Wasteland, Volcano, Wall, Forest, Meadow, Dark, Toon, Crush };
	inline constexpr ETerrainKind Labyrinth = ETerrainKind::Wall;
	inline constexpr int32 NumTerrainKinds = 11;
	/** One chess movement pattern. A card's movement is a SET of these (FMoveSet); legal moves are the union.
	 *  Values are bit indices; Pawn was appended (Backlog A1) so the original values stay stable. */
	enum class EMove : uint8 { King, Knight, Bishop, Rook, Queen, Pawn };
	constexpr int32 NumMoves = 6;
	/** Bitmask of EMove patterns (Backlog A1: per-card movement sets; any card can be any mix of types). */
	using FMoveSet = uint8;
	constexpr FMoveSet MoveBit(EMove M) { return static_cast<FMoveSet>(1u << static_cast<uint8>(M)); }
	constexpr bool HasMove(FMoveSet Set, EMove M) { return (Set & MoveBit(M)) != 0; }
	namespace MoveSets
	{
		constexpr FMoveSet None   = 0;
		constexpr FMoveSet King   = MoveBit(EMove::King);
		constexpr FMoveSet Pawn   = MoveBit(EMove::Pawn);
		constexpr FMoveSet Knight = MoveBit(EMove::Knight);
		constexpr FMoveSet Bishop = MoveBit(EMove::Bishop);
		constexpr FMoveSet Rook   = MoveBit(EMove::Rook);
		constexpr FMoveSet Queen  = MoveBit(EMove::Queen);
		constexpr FMoveSet All    = King | Pawn | Knight | Bishop | Rook | Queen;
	}

	/** PROVISIONAL (Backlog A1): pawn specifics (direction, capture, promotion) are TBD in card design.
	 *  true  = chess-style pawn: one step straight forward onto an EMPTY square, captures one step diagonally forward.
	 *  false = simple forward pawn: one step forward or diagonally forward, moving or capturing on any of them.
	 *  "Forward" is +Y for player 0 and -Y for player 1. No double step, no promotion. Single switch; tests may flip it. */
	WARLOKCHESS_API extern bool GPawnProvisionalChessRules;

	/** Slider cap (DECIDED Oct 18 4:19 PM: "cap for now, like chess"): bishop/rook/queen patterns travel at most
	 *  this many squares. Single tunable, FOR NOW 3. 0 = unlimited (the legacy V1 / TS rule). */
	WARLOKCHESS_API extern int32 GSliderMaxSquares;
	/** Playtest 11 (Justin, 2026-10-27/28): "We should remove the chess move set for now. It is cool but too complicated",
	 *  then strict Duelists of the Roses movement ("the rulebook ... is a strict guide for us"; docs/RULESET.md). false (the rule
	 *  now): every unit, monster or leader, steps one square up, down, left or right, never diagonally, whatever its card or
	 *  fusion row says (the rows keep their chess sets for later). true brings the chess sets back. Tests may flip it. */
	WARLOKCHESS_API extern bool GChessMoveSets;
	/** Playtest 11, DotR (manual p.33): a face-up monster on favourable terrain (its element's home, where it gets the bonus)
	 *  may take up to this many orthogonal steps, each through an empty square (2: the 12 squares within two steps). The first
	 *  piece it meets ends the move: an enemy there is the one it attacks, and a rival leader is hit from a square beside it.
	 *  Face-down it takes one step, so its range gives nothing away. A balance knob (warlok.Balance.HomeSteps, see below). */
	WARLOKCHESS_API extern int32 GFavorableSteps;
	/** Phase F4: % chance the AI summons face-down (bluff). 0 = never. PLACEHOLDER */
	WARLOKCHESS_API extern int32 GAIBluffPercent;
	/** Oct 30 2026: the AI keeps this many free squares round its leader beyond the ones the rival could fill on its next turn,
	 *  so it has squares to summon on and is never surrounded: it sets no wall that leaves fewer, walks units off the ring and
	 *  moves its leader when short. 0 = the old AI. (Built for Justin's "Teach the AI instead", while a leader's own units still
	 *  walled it in; since his rule of the same day they never do, RULESET §8.) */
	WARLOKCHESS_API extern int32 GAIKeepFree;
	/** Run v2 (docs/RUN_V2_PLAN.md §2.5; Justin, Playtest 3, 2026-11-25: the rival should "Attack more"). Each default is
	 *  today's AI, so the golden hash and the Warlok.Core tests hold; `warlok.Preset v2` turns them on (WarlokDuelGameMode.cpp).
	 *  GAITrapOnlyThreatened 1: a K is set only when one of your units can reach the AI's leader next turn (today: when one
	 *  is within 3 squares). GAISummonFirst 1: no fusion, then its strongest monster before board spells, the heal and any
	 *  trap. GAIWalkDistance 1: progress toward your leader counts orthogonal walking steps round walls, any way with GDiagonalSteps
	 *  (units don't block: they move; today: king steps). GAIStepWeight per step
	 *  of progress (today 65), GAIDanger off a square it could lose on (today 65), GAICaptainReach for a square it can hit
	 *  your leader from next turn (today 0). GAIMisjudgeForward 1: a misjudged move never steps away from your leader. */
	WARLOKCHESS_API extern int32 GAITrapOnlyThreatened;
	WARLOKCHESS_API extern int32 GAISummonFirst;
	WARLOKCHESS_API extern int32 GAIWalkDistance;
	WARLOKCHESS_API extern int32 GAIStepWeight;
	WARLOKCHESS_API extern int32 GAIDanger;
	WARLOKCHESS_API extern int32 GAICaptainReach;
	WARLOKCHESS_API extern int32 GAIMisjudgeForward;
	/** Run v2 (Playtest 8): the most spells and traps the AI plays in one turn while spells are free (GSpellsFree), so a spell that
	 *  draws can't loop it. 3 (the Playtest 8 build). warlok.AI.FreeSpells. */
	WARLOKCHESS_API extern int32 GAIFreeSpells;
	// Phase F5: Trap = a K card set face-down on a square (appended so Leader/Monster keep their values).
	// Spell (playtest 4, Justin 2026-10-23): a J, Q or A set face-down next to the leader; flipping it casts it.
	enum class EPieceKind : uint8 { Leader, Monster, Trap, Spell };
	enum class EStance : uint8 { Atk, Def };
	enum class EHand : uint8 { High, Pair, TwoPair, Three, Straight, Flush, FullHouse, Four, StraightFlush, RoyalFlush };
	// Forfeit (appended, Oct 31 2026): the pause menu's FORFEIT DUEL; the rules never set it themselves.
	enum class EWinReason : uint8 { None, LP, DeckOut, Checkmate, TurnLimit, Forfeit };
	// Phase F (appended): SetTrap = place a K trap face-down next to your leader; Flip = reveal your face-down monster.
	// SetSpell (appended, playtest 4): a J/Q/A set face-down next to your leader. Flipping a set spell casts it.
	enum class EActionType : uint8 { Summon, Fuse, Spell, Move, Toggle, End, SetTrap, Flip, SetSpell };
	// Phase F (appended): Trap = a trap triggered (PieceId = trap, OtherId = the enemy that set it off); Reveal = a flip.
	enum class EEventKind : uint8 { Summon, Fusion, Spell, Move, Battle, Direct, Turn, GameOver, Trap, Reveal, Effect };
	/** Oct 24 2026 (Justin: monster effects, "one line fine for now"): a number monster's FLIP effect. It resolves when its
	 *  owner flips it face-up, or after the battle that turned it face-up (attacking or attacked). Reveals by a spell
	 *  (House Lights) don't trigger it. */
	enum class EMonsterEffect : uint8 { None, Sting, Burn, Reveal, Stun, Heal, Harden, Rally, Draw };
	/** Phase F5: an Entry trap fires when an enemy monster moves onto (attacks) its square; a Guard trap fires when an
	 *  enemy attacks one of its owner's pieces on an adjacent square (and fizzles if stepped on). */
	enum class ETrapKind : uint8 { None, Entry, Guard };

	constexpr int32 Board = 7;
	/** Balance knobs (Justin, 2026-10-28: polish and balance in the 2D game in the editor). The rules read them at run time,
	 *  so the console changes them live as warlok.Balance.* (WarlokDuelGameMode.cpp): chips from the next duel, the rest
	 *  at once. These defaults are the ruleset (docs/RULESET.md), pinned by the Warlok.Core tests and the golden hash; a new
	 *  default is Justin's decision, recorded there. */
	namespace BalanceDefaults
	{
		/** The chips each side starts a duel with: their life (Justin, Oct 31 2026: "every player starts with 100 chips that's
		 *  their new life points, but we don't use that term life points anymore we just say chips"). Was 4000 LP (DotR). */
		constexpr int32 StartLP = 100;
		constexpr int32 TurnLimit = 30;     // fast, decisive duels (was 40; DotR: 100)
		constexpr int32 TerrainBonus = 5;   // DotR ±500 LP on 100-chip scale: high-stakes terrain swing (was 3)
		// Playtest 18 (2026-11-11, Justin: "When a card is on a terrain it gains power from it should glow that elements color and
		// be able to move 2 extra spaces in movement"): three steps on its home terrain, two more than elsewhere. DotR: 2.
		constexpr int32 FavorableSteps = 3; // GFavorableSteps, warlok.Balance.HomeSteps
		constexpr int32 DrawPerTurn = 0;    // 0: draw back up to GHandSize each turn (playtest 26: always a full hand)
		constexpr int32 HandSize = 7;       // Balatro-style 7-card hand for frequent fusions (was 5; Deep Pocket -> 8)
		constexpr int32 HandMax = 9;        // no draw while you hold this many (with DrawPerTurn > 0)
		constexpr int32 PlayerDrawAssist = 1; // 1: Balatro-style synergy draw for player 0 using own deck cards (0 = raw shuffle)
		constexpr int32 BattleConquest = 1;   // 1: winning a battle converts the square to victor's home terrain + +2 trophy
		constexpr int32 FirstDraw = 0;      // 1: the player going first starts with a card more. docs/RULESET.md §1, Open: Justin's call
		constexpr int32 FusionStats = 1;    // Justin 2026-10-29: a fusion's ATK/DEF from its cards (0: the fixed table's stats)
		/** Balatro-paced fusion ladder (Pair to Royal Flush): strictly increasing per tier (weakest Pair 15 > Ace 14),
		 *  with tighter gaps so +-5 terrain swings and spells can create exciting tactical upsets and 12-18 turn duels! */
		constexpr const TCHAR* FusionFloors = TEXT("14 21 27 33 38 43 49 55 64");
		constexpr const TCHAR* FusionMults = TEXT("0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5");
	}
	WARLOKCHESS_API extern int32 GStartLP;
	WARLOKCHESS_API extern int32 GTurnLimit;
	WARLOKCHESS_API extern int32 GTerrainBonus;
	WARLOKCHESS_API extern int32 GDrawPerTurn;
	WARLOKCHESS_API extern int32 GHandSize;
	WARLOKCHESS_API extern int32 GHandMax;
	WARLOKCHESS_API extern int32 GPlayerDrawAssist;
	WARLOKCHESS_API extern int32 GBattleConquest;
	WARLOKCHESS_API extern int32 GFirstDraw;
	WARLOKCHESS_API extern int32 GFusionStats;
	WARLOKCHESS_API extern FString GFusionFloors;
	WARLOKCHESS_API extern FString GFusionMults;
	/** Run v2 (docs/RUN_V2_PLAN.md §2.7, §4; Justin, Playtest 3: "ban placing cards face down for now"). 1 (today): monsters,
	 *  fusions and set spells may come up face-down. 0: monsters, fusions and J/Q/A always land face-up; a K still sets
	 *  face-down as a trap and steps a square (Q1). warlok.Balance.AllowFaceDown. */
	WARLOKCHESS_API extern int32 GAllowFaceDown;
	/** Run v2 Q4: the weakest hand whose fusion fires its burst, as an EHand (1, today: every fusion from a Pair; 4: a Straight
	 *  and up). warlok.Balance.BurstFromHand. */
	WARLOKCHESS_API extern int32 GBurstFromHand;
	/** Run v2 Q4: 1 (today): a burst takes the rival's chips as well as changing tiles; 0: it changes tiles only.
	 *  warlok.Balance.BurstChips. */
	WARLOKCHESS_API extern int32 GBurstChips;
	/** Playtest 4 (Justin, 2026-11-26, docs/CARD_FACE_V2.md: "it should make sense with the name and look of the card. Like we have
	 *  a magma dragon that is strong in water which makes 0 sense"; the rule: "From the monster"). 0 (today): every card's element
	 *  is its suit's. 1: a monster-deck number card takes its monster's element (WarlokMonsters::MonsterElement: the Magma Drake is
	 *  Fire on the 7 of hearts and the 7 of diamonds); classic cards and royals keep their suit's, fusions their row's, and the
	 *  suits still make the poker hands. Read it through CardElement. warlok.Balance.ElementFromMonster. */
	WARLOKCHESS_API extern int32 GElementFromMonster;
	/** Playtest 4 (Justin, 2026-11-26: "You should be able to move diagnol"). 0 (today): DotR's steps, up, down, left or right
	 *  (GChessMoveSets). 1: every unit, monster or leader, and a set spell or trap, steps to any of the 8 squares round it, and a
	 *  face-up monster's home-terrain walk (GFavorableSteps) goes any way too; a diagonal enemy is attacked as an orthogonal one is,
	 *  and a leader is struck from the nearest square of the walk beside it (LeaderStrikeSquare). The win ring, the summon squares
	 *  and the field-fusion squares were always the 8 round a leader. warlok.Balance.DiagonalSteps. */
	WARLOKCHESS_API extern int32 GDiagonalSteps;
	/** Playtest 4 (Justin, 2026-11-26: "I should be able to play as many spells as I want per turn but only one monster"). 0 (today):
	 *  one card play a turn, a summon, a fusion, a spell or a trap. 1: a J, Q or A cast or set and a K set as a trap are free, any
	 *  number a turn; the monster play stays one a turn: a summon or a fusion from the hand, onto an empty square or into your own
	 *  monster, whatever it lands as (a fusion that fails and plays its first card still spends it, so a failed stack is no free way
	 *  to burn cards). FPlayer::bCardPlayed then reads "the turn's monster is down"; FPlayer::SpellsPlayed counts the free plays.
	 *  warlok.Balance.SpellsFree. */
	WARLOKCHESS_API extern int32 GSpellsFree;
	/** Playtest 10 (Justin, 2026-11-27: "the first opponent is a little tough ... If you can't reason a good way to beat her that means
	 *  we need to really think about how we can balance and improve the game design"). The royals' numbers, in percent: a J's power-up,
	 *  the chips an A or a Q deals or heals, a trap's chips and drain, an A's or a Q's team buff. 100 (today): the ruleset's, sized for
	 *  fusions of 15 to 100 ATK. Run v2's first decks hold one card of each rank, lone monsters of 2 to 10, where a +9 power-up or a
	 *  +5 team buff outweighs the monsters, so v2 halves them. A kill threshold (a K of spades kills ATK up to 18) isn't scaled. The
	 *  card words and the AI read the same numbers (RoyalNumber). warlok.Balance.RoyalScale. */
	WARLOKCHESS_API extern int32 GRoyalScale;
	/** A royal's number as the rules use it now: Base scaled by GRoyalScale, rounded half up, at least 1. */
	WARLOKCHESS_API int32 RoyalNumber(int32 Base);
	/** The chips these spells take from the rival as the rules deal them: the A of spades (Gale Strike), the A of clubs (Inferno Nova)
	 *  on FoeMonsters monsters, the Q of clubs (Volcanic Surge). The AI's finishing sums read them. */
	WARLOKCHESS_API int32 StrikeChips();
	WARLOKCHESS_API int32 RainChips(int32 FoeMonsters);
	WARLOKCHESS_API int32 VolcanoChips();
	/** The chips a heart or club K's trap takes from the attacker's side when it springs. */
	WARLOKCHESS_API int32 TrapChips();
	/** A J's power-up on a monster: +Match when the monster's element is the J's, else +Any (both RoyalNumber). */
	WARLOKCHESS_API int32 PowerUpBonus(bool bMatch);
	/** Run v2: does this hand's fusion fire its burst (GBurstFromHand)? */
	WARLOKCHESS_API bool BurstFires(EHand Hand);
	constexpr int32 HandSize = BalanceDefaults::HandSize;
	constexpr int32 FieldLimit = 5;
	constexpr int32 TrapLimit = 2;      // Phase F5: face-down traps per side (not counted in FieldLimit). PLACEHOLDER
	/** Phase F4: what a player assumes about a card it can't see (about a mid number card), in chips. PLACEHOLDER */
	constexpr int32 HiddenGuessAtk = 6;
	constexpr int32 HiddenGuessDef = 5;
	constexpr int32 NoWinner = -1;
	constexpr int32 Draw = 2;

	struct WARLOKCHESS_API FCard
	{
		FString Id;      // unique within a game, e.g. "p0-7H"
		int32 Rank = 2;  // 2..14 (11 J, 12 Q, 13 K, 14 A)
		ESuit Suit = ESuit::S;
		bool operator==(const FCard& O) const { return Id == O.Id; }
	};

	struct WARLOKCHESS_API FPiece
	{
		FString Id;
		int32 Owner = 0;
		EPieceKind Kind = EPieceKind::Monster;
		FString Name;
		int32 X = 0;
		int32 Y = 0;
		int32 BaseAtk = 0;
		int32 BaseDef = 0;
		int32 PowerUp = 0;   // J Power-Up bonus (+ATK and +DEF; Gravity Well makes it negative)
		int32 DefBonus = 0;  // Phase F5: DEF-only bonus (Q-diamond Gilded Reserve)
		bool bFaceDown = false; // Phase F4: hidden from the opponent until it moves, battles or flips (traps: until triggered)
		FMoveSet Moves = MoveSets::King; // movement set (Backlog A1); leaders are always King
		EElement Element = EElement::None;
		EStance Stance = EStance::Atk;
		bool bActed = false; // used its one action this turn
		bool bDefSwitched = false; // playtest 5 / UX item 4: its move this turn went on a stance switch (it may switch back and forth)
		bool bSick = false;  // summoned this turn
		int32 Bound = 0;     // spellbound for this many more of its owner's turns
		bool bHasCard = false;
		FCard Card;          // number monster source card
		bool bFusion = false;
		EHand FusionHand = EHand::High;
		TArray<FCard> FusionCards;
	};

	/** A run's talismans in a duel (Justin, Oct 30 2026: the cashier's passives, WarlokRun::ETalisman). WarlokRun::MakeDuel
	 *  sets player 0's; the rival has none, and all zero changes nothing. */
	struct FPerks
	{
		int32 ElementBonus[5] = {};   // by EElement: that element's monsters +ATK and +DEF (the banners)
		int32 LeaderGuard = 0;        // a monster's direct attack on your leader deals this much less
		bool bLastStand = false;      // once a duel: a hit that would take your last chip leaves you on 1 (then it's spent)
	};

	struct WARLOKCHESS_API FPlayer
	{
		/** The player's chips: their life in a duel (Oct 31 2026: chips, not life points; the code keeps the name LP). */
		int32 LP = GStartLP;
		/** The most a heal restores to: the chips you started the duel with (Oct 30 2026: a run brings its own). */
		int32 MaxLP = GStartLP;
		TArray<FCard> Deck;
		TArray<FCard> Hand;
		TArray<FCard> Grave;
		int32 TurnsTaken = 0;
		/** The turn's one card play is spent: a summon, a fusion, a spell or a trap. With GSpellsFree on only a monster play spends
		 *  it, so it reads "the turn's monster is down" (the HUDs' CARD PLAYED, the coach's card step). */
		bool bCardPlayed = false;
		/** The spells and traps played from the hand this turn, cast or set (GSpellsFree lets any number past the turn's one play;
		 *  the AI stops at a few). Reset each turn; not saved, as it only counts the turn in hand. */
		int32 SpellsPlayed = 0;
		FPerks Perks;
		/** How well the AI plays this side, 0 to 100 (Justin, Nov 2 2026: "tune the level of skill of each opponent so the first one
		 *  generally is kind of dumb and doesn't always make the best plays"; WarlokRulesAI.cpp). 100 is the full AI: your seat in
		 *  the sims, and the golden set. WarlokRun::ApplyRivalSkill sets the rival's from its table; it isn't saved, a resumed duel
		 *  takes it again. */
		int32 AISkill = 100;
	};

	struct WARLOKCHESS_API FState
	{
		FString MapId;
		ETerrainKind Terrain[Board][Board]; // [y][x], y = 0 is player 0's home row
		TArray<FPiece> Pieces;
		FPlayer Players[2];
		int32 Current = 0;
		int32 Turn = 1;
		int32 Winner = NoWinner; // 0, 1, Draw (2) or NoWinner (-1)
		EWinReason WinReason = EWinReason::None;
		TArray<FString> Log;
		int32 NextId = 1;
		uint32 Seed = 0;
		bool bScriptedDeal = false; // true while RailDeal owns the deck order (disables synergy draw swaps)

		bool IsOver() const { return Winner != NoWinner; }
	};

	struct WARLOKCHESS_API FAction
	{
		EActionType Type = EActionType::End;
		FString CardId;          // summon / spell
		TArray<FString> CardIds; // fuse
		FString TargetId;        // spell (J Power-Up)
		FString PieceId;         // move / toggle
		int32 X = 0;
		int32 Y = 0;
		bool bFaceDown = false;          // Phase F4: summon / fuse face-down (SET)
		EStance Stance = EStance::Atk;   // Phase F4: summon / fuse position

		static FAction Summon(const FString& Card, int32 InX, int32 InY, bool bInFaceDown = false, EStance InStance = EStance::Atk) { FAction A; A.Type = EActionType::Summon; A.CardId = Card; A.X = InX; A.Y = InY; A.bFaceDown = bInFaceDown; A.Stance = InStance; return A; }
		static FAction Fuse(const TArray<FString>& Cards, int32 InX, int32 InY, bool bInFaceDown = false, EStance InStance = EStance::Atk) { FAction A; A.Type = EActionType::Fuse; A.CardIds = Cards; A.X = InX; A.Y = InY; A.bFaceDown = bInFaceDown; A.Stance = InStance; return A; }
		static FAction SetTrap(const FString& Card, int32 InX, int32 InY) { FAction A; A.Type = EActionType::SetTrap; A.CardId = Card; A.X = InX; A.Y = InY; return A; }
		/** Flip a face-down monster, or cast a set spell (Target: a J power-up's monster). */
		static FAction Flip(const FString& Piece, const FString& Target = FString()) { FAction A; A.Type = EActionType::Flip; A.PieceId = Piece; A.TargetId = Target; return A; }
		static FAction SetSpell(const FString& Card, int32 InX, int32 InY) { FAction A; A.Type = EActionType::SetSpell; A.CardId = Card; A.X = InX; A.Y = InY; return A; }
		static FAction Spell(const FString& Card, const FString& Target = FString()) { FAction A; A.Type = EActionType::Spell; A.CardId = Card; A.TargetId = Target; return A; }
		static FAction MoveTo(const FString& Piece, int32 InX, int32 InY) { FAction A; A.Type = EActionType::Move; A.PieceId = Piece; A.X = InX; A.Y = InY; return A; }
		static FAction Toggle(const FString& Piece) { FAction A; A.Type = EActionType::Toggle; A.PieceId = Piece; return A; }
		static FAction EndTurn() { return FAction(); }

		/** Stable text form (identical to the TS parity harness), e.g. "summon:p0-7H@3,1". */
		FString ToString() const;
	};

	struct WARLOKCHESS_API FEvent
	{
		EEventKind Kind = EEventKind::Turn;
		FString PieceId;     // summon / fusion / move / battle attacker / direct attacker
		FString OtherId;     // battle defender
		EHand Hand = EHand::High;
		FCard Card;          // spell
		FString Text;
		bool bAttackerDied = false;
		bool bDefenderDied = false;
		int32 Damage[2] = { 0, 0 }; // chips lost by player 0 / player 1
		// Phase F3/F5 presentation data.
		int32 AtkValue = 0;        // battle / direct: attacker's effective ATK
		int32 DefValue = 0;        // battle: defender's ATK, or DEF when defending
		bool bDefending = false;   // battle: defender was in DEF stance
		bool bDefenderWasHidden = false; // battle: the defender was face-down until this attack
		bool bTrapFizzled = false; // trap: a guard trap stepped on (no effect); also a set spell stepped on (destroyed)
		bool bNoEffect = false;    // spell: activated with its condition unmet, so nothing happened (playtest 4)
		bool bFusionFailed = false; // summon / spell / trap set: this was the last card of a fusion that made no hand (DotR)
		FString TargetId;          // trap (guard): the friendly piece the attack was aimed at
		int32 Player = 0;    // turn: whose turn starts; gameOver: winner (0, 1, Draw)
		EWinReason Reason = EWinReason::None;
	};

	struct WARLOKCHESS_API FResult
	{
		FState State;
		TArray<FEvent> Events;
		FString Error; // empty on success (State is the new state); else State is the unchanged input
		bool Ok() const { return Error.IsEmpty(); }
	};

	struct FSquare { int32 X = 0; int32 Y = 0; bool bAttack = false; };

	struct WARLOKCHESS_API FCombatOutcome
	{
		bool bAttackerDies = false;
		bool bDefenderDies = false;
		int32 AttackerOwnerDamage = 0;
		int32 DefenderOwnerDamage = 0;
		bool operator==(const FCombatOutcome& O) const
		{
			return bAttackerDies == O.bAttackerDies && bDefenderDies == O.bDefenderDies
				&& AttackerOwnerDamage == O.AttackerOwnerDamage && DefenderOwnerDamage == O.DefenderOwnerDamage;
		}
	};

	struct WARLOKCHESS_API FFusionResult
	{
		EHand Hand = EHand::High;
		FString Name;
		int32 Atk = 0;
		int32 Def = 0;
		FMoveSet Moves = MoveSets::King;
		EElement Element = EElement::None;
	};

	struct FMapDef { const TCHAR* Id; const TCHAR* Name; const TCHAR* Blurb; const TCHAR* Rows[Board]; };

	// ---------- rng (mulberry32, identical to the TS engine) ----------
	struct WARLOKCHESS_API FRng
	{
		uint32 A;
		explicit FRng(uint32 Seed) : A(Seed) {}
		double Next();
	};
	WARLOKCHESS_API void Shuffle(TArray<FCard>& Items, FRng& Rand);

	// ---------- cards ----------
	WARLOKCHESS_API EElement SuitElement(ESuit Suit);
	/** A card's element: the element of the monster it summons, and the one its face and texts name. SuitElement(Card.Suit),
	 *  except a monster-deck number card while GElementFromMonster is on: its monster's (WarlokMonsters::MonsterElement). Royals
	 *  keep their suit's (their spells are the suit's), and a fusion takes its row's (FusionResult), not its cards'. */
	WARLOKCHESS_API EElement CardElement(const FCard& Card);
	WARLOKCHESS_API TCHAR SuitLetter(ESuit Suit);
	WARLOKCHESS_API FString SuitGlyph(ESuit Suit);
	WARLOKCHESS_API FString ElementName(EElement E);      // Gale / Tide / Stone / Ember
	WARLOKCHESS_API ETerrainKind ElementHome(EElement E);
	WARLOKCHESS_API EElement ElementOpposed(EElement E);
	/** Short terrain-affinity tags for cards & details: e.g. "MOUNTAIN +3", "WASTELAND -3" (empty for None). */
	WARLOKCHESS_API FString HomeTerrainHint(EElement E);
	/** Playtest 9 (Justin, 2026-11-26: "the element tiles on the board are still mapped to the suits vs. the elements"): what a square of
	 *  terrain T does, in TerrainMod's own terms: "GALE +5  ·  STONE -5", the element at home there and the one it weakens, named by
	 *  element while a monster's element is its own (GElementFromMonster), by suit while every element is its suit's ("SPADES +5  ·
	 *  DIAMONDS -5"). Empty for a terrain no element calls home. The board's square tooltip says this (MatchHUDWidgetI). */
	WARLOKCHESS_API FString TerrainBonusText(ETerrainKind T);
	WARLOKCHESS_API FString RivalTerrainHint(EElement E);
	WARLOKCHESS_API FString RankLabel(int32 Rank);
	WARLOKCHESS_API FString CardLabel(const FCard& Card);
	WARLOKCHESS_API bool IsNumber(const FCard& Card);
	WARLOKCHESS_API bool IsRoyal(const FCard& Card);
	WARLOKCHESS_API int32 MonsterLevel(const FCard& Card);
	WARLOKCHESS_API int32 MonsterAtk(const FCard& Card);
	WARLOKCHESS_API int32 MonsterDef(const FCard& Card);
	WARLOKCHESS_API FString MonsterName(const FCard& Card);
	WARLOKCHESS_API FString MonsterType(const FCard& Card);
	WARLOKCHESS_API EMonsterEffect MonsterEffect(const FCard& Card);
	/** Chips (Oct 31 2026: life and money are chips): "1 CHIP", "5 CHIPS" (bUpper; else "1 chip", "5 chips"), bSigned "+5 CHIPS". */
	WARLOKCHESS_API FString ChipsText(int32 N, bool bUpper = true, bool bSigned = false);
	/** Chips as the case's chips, worth 25, 10, 5 and 1 (Oct 31 2026, Justin: the case tray's stacking, board A2, in the case's
	 *  tray and the XR rack): five 1s plus the odd ones, up to four 5s and four 10s, the rest in 25s; 100 is one 25, four 10s,
	 *  six 5s and five 1s. Out: 25s, 10s, 5s, 1s, always exactly Chips. */
	WARLOKCHESS_API void ChipStacks(int32 Chips, int32 Out[4]);
	/** The one-line effect for the card face ("FLIP: You gain 5 chips."), empty for a vanilla monster. */
	WARLOKCHESS_API FString MonsterEffectText(const FCard& Card);  // Oct 24: Dragon, Bird, Reptile, Beast, Fiend, Warrior, Machine, Spellcaster, Aqua, Insect, Plant, Spirit
	/** Movement set of the monster a number card summons (placeholder card table, Backlog A1). */
	WARLOKCHESS_API FMoveSet CardMoveSet(const FCard& Card);

	// ---------- movement sets (Backlog A1) ----------
	/** Strongest single pattern in a set, for presentation (piece mesh/icon): Queen > Rook > Bishop > Knight > Pawn > King. */
	WARLOKCHESS_API EMove PrimaryMove(FMoveSet Set);
	WARLOKCHESS_API FString MoveName(EMove M);
	/** e.g. "King", "Rook+Knight". Empty set -> "None". */
	WARLOKCHESS_API FString MoveSetLabel(FMoveSet Set);
	/** Movement line for a card / stat plate: the full set label ("Rook+Knight"); empty for the plain King default. */
	WARLOKCHESS_API FString PlateMoveLabel(FMoveSet Set);

	// ---------- placeholder card table (Backlog A1) ----------
	/** One row per number card (rank 2..10 x 4 suits) in the single, rebalanceable card table. */
	struct FNumberCardRow { int32 Rank; ESuit Suit; int32 Level; int32 Atk; int32 Def; FMoveSet Moves; };
	/** One row per poker hand in the fusion table: a standard fusion card with its own name, element and stats, the same for
	 *  every deck and player (Justin, Oct 29 2026). High Card never fuses (Pair minimum, DECIDED Oct 18). */
	struct FFusionRow { EHand Hand; const TCHAR* Tier; const TCHAR* Title; int32 Atk; int32 Def; FMoveSet Moves; EElement Element; };
	WARLOKCHESS_API const FNumberCardRow* FindNumberCardRow(int32 Rank, ESuit Suit);
	WARLOKCHESS_API const FFusionRow& FusionRow(EHand Hand);
	/** A fusion's ATK or DEF is its hand's floor plus its multiplier on the average of the cards fused. Justin, Oct 29 2026: "a
	 *  multiplier to the average power of the cards you combine starting with pair and going up, that way a weak pair isn't as
	 *  strong as a big pair"; Nov 1: "an Ace would lose to a 2 pair of 2s just like in poker". Multipliers alone can't do that
	 *  (a pair of 2s beats an Ace only at x7.5, and a pair of Aces then hits for 105 of your 100 chips), so each hand has a floor. */
	WARLOKCHESS_API float FusionFloor(EHand Hand);
	WARLOKCHESS_API float FusionMultiplier(EHand Hand);
	/** The weakest and strongest ATK this hand can make, for the rules page (pinned against every hand by a Warlok.Core test). */
	WARLOKCHESS_API void FusionAtkRange(EHand Hand, int32& OutLo, int32& OutHi);
	/** A card's power when fused: a number its ATK (DEF) from the card table, J/Q/K/A 100 (80) x their rank, as numbers are. */
	WARLOKCHESS_API int32 FusionCardPower(const FCard& Card, bool bDef);
	WARLOKCHESS_API int32 NumNumberCardRows();
	WARLOKCHESS_API const FNumberCardRow& NumberCardRowByIndex(int32 Index);
	/** Checks every number card and every fusion hand has exactly one row with a non-empty movement set. */
	WARLOKCHESS_API bool ValidateCardTable(FString& OutError);
	WARLOKCHESS_API TArray<FCard> MakeDeck(const FString& Owner);
	/** Royal category by rank (J Power-Up, Q Heal, K Trap, A Spell). */
	WARLOKCHESS_API FString RoyalSpellName(int32 Rank);
	WARLOKCHESS_API FString RoyalSpellText(int32 Rank);
	/** Phase F5: each of the 16 royals is its own original placeholder card (name + effect text). */
	WARLOKCHESS_API FString RoyalCardName(const FCard& Card);
	WARLOKCHESS_API FString RoyalCardText(const FCard& Card);
	WARLOKCHESS_API bool IsTrapCard(const FCard& Card);         // K = trap
	WARLOKCHESS_API bool IsSpellCard(const FCard& Card);        // J, Q, A: cast from the hand, or set face-down and flipped
	WARLOKCHESS_API ETrapKind TrapKindOf(const FCard& Card);     // Entry (K-spade, K-diamond) / Guard (K-heart, K-club)
	WARLOKCHESS_API FCard MakeCard(const FString& Id, int32 Rank, ESuit Suit);

	// ---------- combat (DotR battle table) ----------
	WARLOKCHESS_API FCombatOutcome ResolveCombat(int32 AtkVal, int32 DefVal, bool bDefenderDefending);

	// ---------- poker / fusion ----------
	WARLOKCHESS_API FString HandName(EHand Hand);
	WARLOKCHESS_API int32 HandSizeRequired(EHand Hand);
	WARLOKCHESS_API EHand EvaluateHand(const TArray<FCard>& Cards);
	/** Pair+ AND every card scores (no kickers); false otherwise. */
	WARLOKCHESS_API bool FusionCategory(const TArray<FCard>& Cards, EHand& OutHand);
	/** The hand's standard fusion card (its FusionRow): the ranks and suits of the fused cards change nothing. */
	WARLOKCHESS_API bool FusionResult(const TArray<FCard>& Cards, FFusionResult& Out);
	WARLOKCHESS_API FMoveSet FusionMoveSet(EHand Hand);
	WARLOKCHESS_API FString FusionTier(EHand Hand);
	/** Short description of a poker fusion's signature on-summon burst effect (for cards, rules, and fusion banners). */
	WARLOKCHESS_API FString FusionBurstText(EHand Hand);

	// ---------- maps ----------
	WARLOKCHESS_API int32 NumMaps();
	WARLOKCHESS_API const FMapDef& GetMapByIndex(int32 Index);
	WARLOKCHESS_API const FMapDef* FindMap(const FString& Id);
	WARLOKCHESS_API bool ParseMap(const FMapDef& Def, ETerrainKind (&Out)[Board][Board]);

	// ---------- game ----------
	inline int32 Other(int32 P) { return P == 0 ? 1 : 0; }
	inline bool InBounds(int32 X, int32 Y) { return X >= 0 && Y >= 0 && X < Board && Y < Board; }
	WARLOKCHESS_API FState NewGame(uint32 Seed, const FString& MapId = TEXT("crossroads"));
	/** Backlog D (run loop): a duel with explicit decks (run deck vs rival deck). NewGame() == this with MakeDeck("p0"/"p1"). */
	WARLOKCHESS_API FState NewGameWithDecks(uint32 Seed, const FString& MapId, const TArray<FCard>& Deck0, const TArray<FCard>& Deck1);
	WARLOKCHESS_API ETerrainKind TerrainAt(const FState& S, int32 X, int32 Y);
	/** Display name of a terrain kind, DotR naming (Wall shows as "Labyrinth"). */
	WARLOKCHESS_API const TCHAR* TerrainName(ETerrainKind T);
	WARLOKCHESS_API const FPiece* PieceAt(const FState& S, int32 X, int32 Y);
	WARLOKCHESS_API const FPiece* FindPiece(const FState& S, const FString& Id);
	WARLOKCHESS_API const FPiece* LeaderOf(const FState& S, int32 P);
	WARLOKCHESS_API TArray<const FPiece*> MonstersOf(const FState& S, int32 P);
	WARLOKCHESS_API int32 TerrainMod(const FPiece& Piece, ETerrainKind T);
	WARLOKCHESS_API int32 EffectiveAtk(const FState& S, const FPiece& Piece);
	WARLOKCHESS_API int32 EffectiveAtkAt(const FState& S, const FPiece& Piece, int32 X, int32 Y);
	WARLOKCHESS_API int32 EffectiveDef(const FState& S, const FPiece& Piece);
	WARLOKCHESS_API bool CanAct(const FState& S, const FPiece& Piece);
	/** Flip face-up or switch DEF -> ATK: the piece's owner on their turn, not spellbound. Doesn't need (or use) its move. */
	WARLOKCHESS_API bool CanChangeFace(const FState& S, const FPiece& Piece);
	/** A leader's moves include its own pieces' squares (Justin, 2026-10-30): stepping onto one destroys it. With GDiagonalSteps on,
	 *  each step goes to any of the 8 squares round the unit. */
	WARLOKCHESS_API TArray<FSquare> LegalMoves(const FState& S, const FPiece& Piece);
	/** Run v2 (GDiagonalSteps 1): the square a monster strikes a rival leader at (LeaderX, LeaderY) from. Beside it already (any of
	 *  the 8 squares), its own; else the nearest square of its home-terrain walk beside the leader, the one it hits hardest from on
	 *  a tie (its terrain), then the step order. False when no walk of its reaches a square beside the leader. Move and the move
	 *  preview (WarlokPlays.cpp) both read it while the switch is on; off, today's DotR landing stands. */
	WARLOKCHESS_API bool LeaderStrikeSquare(const FState& S, const FPiece& Attacker, int32 LeaderX, int32 LeaderY, FIntPoint& Out);
	WARLOKCHESS_API TArray<FSquare> SummonSquares(const FState& S, int32 P);
	/** P's leader is surrounded: every square round it on the board and off Labyrinth holds a rival piece (its own never count). */
	WARLOKCHESS_API bool IsCheckmated(const FState& S, int32 P);
	/** The current player's turn play is unspent (with GSpellsFree on: its monster isn't down yet; spells stay free after it). */
	WARLOKCHESS_API bool CanPlayCard(const FState& S);
	/** Run v2 (GSpellsFree 1): this card on its own is a free play, a J, Q or A cast or set or a K set as a trap, so it can still be
	 *  played once the turn's monster is down. Always false with the switch off (one card a turn). For the HUDs' words. */
	WARLOKCHESS_API bool IsFreePlay(const FCard& Card);
	WARLOKCHESS_API const FPiece* StrongestEnemyMonster(const FState& S, int32 P);
	WARLOKCHESS_API TArray<const FPiece*> TrapsOf(const FState& S, int32 P);
	/** Face-down set cards (traps and spells): what the rival sees as "a card". */
	inline bool IsSetCard(const FPiece& P) { return P.Kind == EPieceKind::Trap || P.Kind == EPieceKind::Spell; }
	/** Phase F4: true when Viewer can't see this piece's card (face-down and not Viewer's own). */
	WARLOKCHESS_API bool IsHiddenFrom(const FPiece& Piece, int32 Viewer);
	/** Phase F4: the stats Viewer believes (HiddenGuessAtk/Def for a card it can't see). The AI only uses these for enemies. */
	WARLOKCHESS_API int32 PerceivedAtk(const FState& S, const FPiece& Piece, int32 Viewer);
	WARLOKCHESS_API int32 PerceivedDef(const FState& S, const FPiece& Piece, int32 Viewer);
	/** The reducer: validates and applies one action for S.Current. Never mutates Prev. */
	WARLOKCHESS_API FResult ApplyAction(const FState& Prev, const FAction& Action);

	// ---------- AI (basic greedy, Rules §8): ONE action at a time; call until End ----------
	struct FBestFusion { TArray<FCard> Cards; int32 Atk = 0; };
	WARLOKCHESS_API bool BestFusion(const FState& S, int32 P, FBestFusion& Out);
	WARLOKCHESS_API bool BestSummonSquare(const FState& S, int32 P, FSquare& Out);
	WARLOKCHESS_API FAction AINextAction(const FState& S);

	/** Plays one AI-vs-AI game to the end exactly like the TS parity harness (an illegal AI action
	 *  is replaced by End). OutTrace gets one ToString() per attempted action. Returns step count. */
	struct FSimSummary { int32 Winner = NoWinner; EWinReason Reason = EWinReason::None; int32 Turn = 0; int32 LP0 = 0; int32 LP1 = 0; int32 Steps = 0; uint32 TraceHash = 0; };
	WARLOKCHESS_API FSimSummary SimulateAIGame(uint32 Seed, const FString& MapId, TArray<FString>* OutTrace = nullptr, TFunction<void(const FState&)> OnStep = nullptr);
	/** Same as SimulateAIGame but from a prepared start state (run duels). */
	WARLOKCHESS_API FSimSummary SimulateAIGameFrom(FState S, TFunction<void(const FState&, const FAction&, const FResult&)> OnAction = nullptr);
	WARLOKCHESS_API uint32 Fnv1a(const FString& Text, uint32 Hash = 2166136261u);
	WARLOKCHESS_API FString WinReasonName(EWinReason R);
}
