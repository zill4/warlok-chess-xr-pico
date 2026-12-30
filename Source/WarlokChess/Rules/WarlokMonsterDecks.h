// Oct 26 2026 (Justin): the five monster decks (Samurai, Dragons, Arcane, Undead, Golems).
//
// Every number card (2-10) of a monster deck is one monster: its own name, its own card art and its one 3D model, never
// recoloured. Ranks 2-4 are one monster for all four suits, 5-7 one for the black suits and one for the red, 8-10 one per
// suit: 21 monsters a deck (Saved/pipeline/monsters/<id>/picks.json; models in /Game/WarlokChess/Monsters/<id>/, imported
// by Tools/setup_monsters_content.py). Royals (J/Q/K/A) keep their spell and trap cards.
// Presentation only: ATK/DEF, effects and card mixes are the classic ones. A card belongs to a monster deck when its id
// carries the deck's tag after the owner ("p0.drg-9C"; Playtest 7, or a monster of its own on any suit: "p0.drg_7b-x5-7H"); plain ids
// ("p0-9C") are the classic cards, so the quick duel, the
// classic starter decks and every existing test are unchanged. The one rule a monster brings (Playtest 4, Justin 2026-11-26:
// "From the monster"): with WarlokCore::GElementFromMonster on, its card's element is the monster's own (MonsterElement).
#pragma once

#include "CoreMinimal.h"
#include "WarlokRulesCore.h"

namespace WarlokMonsters
{
	enum class EDeck : uint8 { None, Samurai, Dragons, Arcane, Undead, Golems };
	constexpr int32 NumDecks = 5;

	/** "sam", "drg", "arc", "und", "gol"; empty for None. */
	WARLOKCHESS_API const TCHAR* Tag(EDeck Deck);
	/** "Samurai", "Dragons", "Arcane", "Undead", "Golems"; empty for None. */
	WARLOKCHESS_API FString DeckName(EDeck Deck);
	/** The card id prefix for an owner ("p0", "p1") playing Deck: "p0.drg", or just "p0" for None. */
	WARLOKCHESS_API FString IdPrefix(const FString& Owner, EDeck Deck);
	/** The monster deck a card belongs to (from its id), None for a classic card. */
	WARLOKCHESS_API EDeck DeckOfCard(const WarlokCore::FCard& Card);
	/** "drg_9c": the deck tag, the rank, then the suit letter (8-10), b or r (5-7) or nothing (2-4). Empty for None or a
	 *  royal. */
	WARLOKCHESS_API FString MonsterId(EDeck Deck, int32 Rank, WarlokCore::ESuit Suit);
	/** MonsterId for a number card of a monster deck, else empty. Playtest 7: a card that carries a monster of its own in its tag (the
	 *  draft's random suits: "p0.drg_7b-x57-7H", the black Dragons 7 on a 7 of hearts) wears that one, when it is of the card's rank. */
	WARLOKCHESS_API FString MonsterIdOfCard(const WarlokCore::FCard& Card);
	/** Playtest 7: the card id prefix for an owner's card wearing this monster whatever its suit ("p0.drg_7b"); just Owner when the id
	 *  isn't one of the 105. */
	WARLOKCHESS_API FString MonsterPrefix(const FString& Owner, const FString& MonsterId);
	/** Playtest 7: every monster of a rank, deck by deck (2-4: five, one a deck; 5-7: ten; 8-10: twenty). */
	WARLOKCHESS_API TArray<FString> MonstersOfRank(int32 Rank);
	/** A monster id's rank ("drg_10h" -> 10); 0 when it has none. */
	WARLOKCHESS_API int32 MonsterRank(const FString& MonsterId);
	/** The monster's name ("Volcano Dragon Lord"); empty when the id is not one of the 105. */
	WARLOKCHESS_API FString MonsterName(const FString& MonsterId);
	/** Playtest 4 (Justin, 2026-11-26: "From the monster"; docs/CARD_FACE_V2.md): the monster's own element, from its name and
	 *  look, whatever suit it sits on ("drg_7r", the Magma Drake on the 7 of hearts and the 7 of diamonds, is Fire). Ranks 8-10
	 *  are their suit's. EElement::None when the id is not one of the 105. The rules read it through WarlokCore::CardElement,
	 *  and only while WarlokCore::GElementFromMonster is on. */
	WARLOKCHESS_API WarlokCore::EElement MonsterElement(const FString& MonsterId);
	/** Playtest 4: a monster deck's creature type for the card's type line ("Dragon", "Warrior", "Spellcaster", "Undead", "Golem"),
	 *  read through WarlokCore::MonsterType while GElementFromMonster is on. Empty for None. Placeholder words until each monster
	 *  has its own trait (docs/CARD_FACE_V2.md, "Still open"). */
	WARLOKCHESS_API FString DeckMonsterType(EDeck Deck);
	/** The folder under /Game/WarlokChess/Monsters for a monster id (und_6b is the Wraith Archer pilot,
	 *  "pilot_wraith_archer"), or nullptr. OutHeightCm = the board height by rank (50 cm at 2 .. 78 cm at 10). */
	WARLOKCHESS_API const TCHAR* RigId(const FString& MonsterId, float* OutHeightCm = nullptr);
	/** Every monster id (105), deck by deck. */
	WARLOKCHESS_API TArray<FString> AllMonsterIds();
	/** The monster deck a run rival plays, by run node id: c1 Hana Samurai, c2 Silas Marrow Arcane, n2 Ottilie Undead,
	 *  c3 Vesper Golems, boss Celestine Dragons. Mira (n1) mirrors the player's deck (Justin, Oct 29 2026: Mira plays a
	 *  monster deck too; the mirror was the proposal he went ahead with), so she keeps the classic cards only against a
	 *  classic deck. A Mixed run (Playtest 5) has no deck of its own: WarlokRun::RivalMonsterDeck passes the one its seed picks. */
	WARLOKCHESS_API EDeck RivalDeck(const FString& NodeId, EDeck PlayerDeck);
	/** Text with the deck tag taken out of every card id in it ("p1.sam-9C+p1.sam-3H" -> "p1-9C+p1-3H"). The AI's bluff
	 *  roll and the duel trace hashes go through this, so a monster deck plays exactly as the classic cards (the
	 *  smoke-test hashes stay the same). */
	WARLOKCHESS_API FString ClassicIds(const FString& Text);
}
