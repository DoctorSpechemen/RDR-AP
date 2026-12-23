from typing import Dict, NamedTuple

from BaseClasses import Item, ItemClassification

from .Data import (ANIMAL_TRAPS, BASE_ID, CLUSTER_NAMES, CONSUMABLES, DEAD_EYE_DRAIN_TRAP, DEAD_EYE_ITEM, DRUNK_TRAP, EXTRA_TRAPS,
                   FILLER_ITEMS, GAME_NAME, GANG_TRAP, LATE_TRAPS, OUTFITS, RANDOM_ANIMAL_TRAP, REMOVED_FILLERS, REMOVED_TRAPS,
                   BOUNTY_LICENSE_ITEM, SETH_GATE_ITEM, STORY_LOCKED_OUTFITS, WEAPONS)

# every trap item in id order (the late traps get their ids after the consumables, see _build)
EARLY_TRAPS = ANIMAL_TRAPS + [RANDOM_ANIMAL_TRAP, GANG_TRAP, DEAD_EYE_DRAIN_TRAP, DRUNK_TRAP] + EXTRA_TRAPS


class RDRItem(Item):
    game = GAME_NAME


class ItemData(NamedTuple):
    code: int
    classification: ItemClassification


def _build() -> Dict[str, ItemData]:
    table: Dict[str, ItemData] = {}
    code = BASE_ID

    def add(name: str, classification: ItemClassification) -> None:
        nonlocal code
        table[name] = ItemData(code, classification)
        code += 1

    code += len(CLUSTER_NAMES)  # ids of the removed mission cluster items stay reserved, so later ids do not move
    add(DEAD_EYE_ITEM, ItemClassification.progression)
    for name in WEAPONS:
        add(name, ItemClassification.useful)
    for name in FILLER_ITEMS:
        add(name, ItemClassification.filler)
    code += REMOVED_FILLERS
    for name in OUTFITS:
        add(name, ItemClassification.filler)
    for name in EARLY_TRAPS:
        add(name, ItemClassification.trap)
    code += 1   # id of the removed Ricketts joke trap
    for name in CONSUMABLES:
        add(name, ItemClassification.filler)
    for name in LATE_TRAPS:
        add(name, ItemClassification.trap)
    add(SETH_GATE_ITEM, ItemClassification.progression)   # Beta 3.1, New Austin Only goal
    add(BOUNTY_LICENSE_ITEM, ItemClassification.progression)   # 0.6.6: bounties need it (appended id)
    # Event item used for the goal; has no id.
    return table


item_table: Dict[str, ItemData] = _build()
item_name_to_id: Dict[str, int] = {name: data.code for name, data in item_table.items()}

item_name_groups = {
    "Weapons": set(WEAPONS),
    "Traps": set(EARLY_TRAPS + LATE_TRAPS) - set(REMOVED_TRAPS),
    "Filler": set(FILLER_ITEMS) | set(CONSUMABLES),
    "Consumables": set(CONSUMABLES),
    "Outfits": set(OUTFITS) - STORY_LOCKED_OUTFITS,
}
