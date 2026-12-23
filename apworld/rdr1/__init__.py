from typing import Any, Dict, List

from BaseClasses import ItemClassification, Region, Tutorial
from Options import OptionError
from worlds.AutoWorld import WebWorld, World

from .Data import (ALL_FILLERS, AREA_GATES, BOUNTY_LICENSE_ITEM, CHAPTER_DEAD_EYE, CLUSTER_NAMES, DEAD_EYE_DRAIN_TRAP, DEAD_EYE_ITEM, DEAD_EYE_LEVELS,
                   DEFAULT_START_WEAPON, DRUNK_TRAP, DUEL_TRAP, EARLY_OUTFITS, FILLER_DEFAULT_WEIGHT, FILLER_WEIGHTS,
                   FINAL_CLUSTER, GAME_NAME, GANG_TRAP, GUNS, LIGHTNING_TRAP, NEW_AUSTIN_CLUSTERS, NEW_AUSTIN_FINAL_CLUSTER,
                   NEW_AUSTIN_STRANGERS, OUT_OF_BULLETS_TRAP, OUTFITS, RANDOM_ANIMAL_TRAP, SETH_GATE_ITEM,
                   SETH_GATED_CLUSTERS, SLOWMO_TRAP, STORY_LOCKED_OUTFITS, WEAPONS)
from .Items import RDRItem, item_name_groups, item_name_to_id, item_table
from .Locations import RDRLocation, location_name_groups, location_name_to_id, location_table
from .Options import RDROptions, rdr_option_groups

from worlds.LauncherComponents import Component, Type, components, icon_paths, launch_subprocess


def launch_client(*args: str) -> None:
    from .Client import launch
    launch_subprocess(launch, name="RDR1Client", args=args)


icon_paths["rdr1_icon"] = f"ap:{__name__}/icon.png"   # 48x48: Archipelago logo (MIT) on an original Western frame, no game artwork
components.append(Component("Red Dead Redemption Client", func=launch_client, component_type=Type.CLIENT,
                            game_name="Red Dead Redemption", supports_uri=True, icon="rdr1_icon"))


class RDRWeb(WebWorld):
    theme = "dirt"
    setup_en = Tutorial(
        "Multiworld Setup Guide",
        "A guide to setting up Red Dead Redemption (PC) for Archipelago.",
        "English",
        "setup_en.md",
        "setup/en",
        ["jhastert1"],
    )
    tutorials = [setup_en]
    option_groups = rdr_option_groups


class RDRWorld(World):
    """
    Red Dead Redemption: former outlaw John Marston hunts down his old gang across the American
    frontier and Mexico to win back his family. Story missions play in their normal order and each one is
    a check, Dead Eye upgrades are earned from other worlds, and checks are spread across missions, strangers, gang
    hideouts, hat tricks, minigames, shops and more.
    """
    game = GAME_NAME
    web = RDRWeb()
    options_dataclass = RDROptions
    options: RDROptions
    topology_present = False

    item_name_to_id = item_name_to_id
    location_name_to_id = location_name_to_id
    item_name_groups = item_name_groups
    location_name_groups = location_name_groups

    required_client_version = (0, 5, 0)

    # ------------------------------------------------------------------ helpers

    def _rule(self, chapter: str):
        """Story chapters are not items: missions play in the vanilla order and every mission is just a check. Logic only
        expects the Dead Eye levels John would have reached by that point of the story (pacing), plus the Seth Missions
        Gate in a New Austin Only run."""
        dead_eye = CHAPTER_DEAD_EYE[chapter]
        player = self.player
        gate = self.options.goal == "new_austin" and chapter in SETH_GATED_CLUSTERS
        if gate and dead_eye:
            return lambda state: state.has(SETH_GATE_ITEM, player) and state.has(DEAD_EYE_ITEM, player, dead_eye)
        if gate:
            return lambda state: state.has(SETH_GATE_ITEM, player)
        if dead_eye == 0:
            return None
        return lambda state: state.has(DEAD_EYE_ITEM, player, dead_eye)

    def _in_new_austin(self, name: str, data) -> bool:
        """New Austin Only goal: is this location part of the short run?"""
        if data.category == "story":
            return data.area in NEW_AUSTIN_CLUSTERS
        if data.category == "stranger":
            return name in NEW_AUSTIN_STRANGERS
        # 0.6.7: New Austin itself, or anything that opens with a New Austin chapter (Liar's Dice with Seth, Gaptooth Breach
        # with the Irish missions). The Fort Mercer hideout opens after the raft, so it is not part of the short run.
        return data.area == "New Austin" or data.area in NEW_AUSTIN_CLUSTERS

    def _location_enabled(self, data, name: str = "") -> bool:
        o = self.options
        if o.goal == "new_austin" and not self._in_new_austin(name, data):
            return False
        cat = data.category
        if cat == "story":
            return True
        if cat == "stranger":
            return bool(o.include_stranger_missions)
        if cat == "hideout":
            return bool(o.include_gang_hideouts)
        if cat == "gang_kill":
            return data.index <= o.gang_kill_checks.value
        if cat == "hat_trick":
            return data.index <= o.hat_tricks.value
        if cat == "minigame":
            return data.index <= o.minigame_wins.value
        if cat == "bounty":
            return data.index <= o.bounty_checks.value
        if cat == "shop":
            return bool(o.include_shops)
        if cat == "rank":
            if data.group == "fame":
                return bool(o.fame_ranks)
            return (data.group == "honor_good" and o.honor_ranks == "good") or (data.group == "honor_bad" and o.honor_ranks == "bad")
        return False

    # ------------------------------------------------------------------ generation

    def generate_early(self) -> None:
        mode = self.options.weapon_mode
        self.starting_weapon = None
        if mode == "cattleman_start":
            self.starting_weapon = DEFAULT_START_WEAPON
        elif mode == "random_start":
            self.starting_weapon = self.random.choice(GUNS)
        for outfit in EARLY_OUTFITS:   # the game re-hands these out mid-story; place them early (sphere 1)
            self.multiworld.early_items[self.player][outfit] = 1
        if self.options.goal == "new_austin":   # a short run: the gate comes early, from anyone's world (sphere 1)
            self.multiworld.early_items[self.player][SETH_GATE_ITEM] = 1

    def create_regions(self) -> None:
        multiworld, player = self.multiworld, self.player

        menu = Region("Menu", player, multiworld)
        multiworld.regions.append(menu)

        cluster_regions: Dict[str, Region] = {}
        for name in CLUSTER_NAMES:
            region = Region(name, player, multiworld)
            multiworld.regions.append(region)
            cluster_regions[name] = region
            menu.connect(region, f"Menu -> {name}", self._rule(name))

        area_regions: Dict[str, Region] = {}
        for area, gate in AREA_GATES.items():
            region = Region(area, player, multiworld)
            multiworld.regions.append(region)
            area_regions[area] = region
            menu.connect(region, f"Menu -> {area}", self._rule(gate))

        for name, data in location_table.items():
            if not self._location_enabled(data, name):
                continue
            parent = cluster_regions[data.area] if data.area in cluster_regions else area_regions[data.area]
            location = RDRLocation(player, name, data.code, parent)
            if data.category == "bounty":   # 0.6.6: bounties also need the Bounty License
                location.access_rule = lambda state: state.has(BOUNTY_LICENSE_ITEM, player)
            parent.locations.append(location)

        # Goal events
        if self.options.goal == "full_story":
            epilogue = Region("Edgar Ross Epilogue", player, multiworld)
            multiworld.regions.append(epilogue)
            menu.connect(epilogue, "Menu -> Edgar Ross Epilogue", self._rule(FINAL_CLUSTER))
            goal_location = RDRLocation(player, "Edgar Ross Epilogue Complete", None, epilogue)
            epilogue.locations.append(goal_location)
        elif self.options.goal == "new_austin":
            region = cluster_regions[NEW_AUSTIN_FINAL_CLUSTER]
            goal_location = RDRLocation(player, "New Austin Story Complete", None, region)
            region.locations.append(goal_location)
        else:
            region = cluster_regions[FINAL_CLUSTER]
            goal_location = RDRLocation(player, "John Marston's Story Complete", None, region)
            region.locations.append(goal_location)
        goal_location.place_locked_item(RDRItem("Victory", ItemClassification.progression, None, player))
        multiworld.completion_condition[player] = lambda state: state.has("Victory", player)

    def create_item(self, name: str) -> RDRItem:
        data = item_table[name]
        return RDRItem(name, data.classification, data.code, self.player)

    def get_filler_item_name(self) -> str:
        weights = [FILLER_WEIGHTS.get(name, FILLER_DEFAULT_WEIGHT) for name in ALL_FILLERS]
        return self.random.choices(ALL_FILLERS, weights)[0]

    def _trap_weights(self) -> Dict[str, int]:
        """Every active trap and its YAML weight (the plugin picks the animal for the animal ambush)."""
        o = self.options
        return {RANDOM_ANIMAL_TRAP: o.animal_trap_weight.value, GANG_TRAP: o.gang_trap_weight.value,
                DEAD_EYE_DRAIN_TRAP: o.dead_eye_drain_trap_weight.value, DRUNK_TRAP: o.drunk_trap_weight.value,
                SLOWMO_TRAP: o.slowmo_trap_weight.value, OUT_OF_BULLETS_TRAP: o.out_of_bullets_trap_weight.value,
                LIGHTNING_TRAP: o.lightning_storm_trap_weight.value, DUEL_TRAP: o.duel_trap_weight.value}

    def _random_trap(self) -> str:
        weights = self._trap_weights()
        if sum(weights.values()) == 0:
            return self.get_filler_item_name()
        return self.random.choices(list(weights), list(weights.values()))[0]

    def create_items(self) -> None:
        multiworld, player = self.multiworld, self.player

        if self.starting_weapon:
            multiworld.push_precollected(self.create_item(self.starting_weapon))

        pool: List[RDRItem] = []
        pool += [self.create_item(DEAD_EYE_ITEM) for _ in range(DEAD_EYE_LEVELS)]
        if self.options.goal == "new_austin":
            pool.append(self.create_item(SETH_GATE_ITEM))   # any player's world; placed early (generate_early)
        if self.options.bounty_checks.value > 0:
            pool.append(self.create_item(BOUNTY_LICENSE_ITEM))
        if self.options.weapon_mode != "vanilla":
            pool += [self.create_item(w) for w in WEAPONS if w != self.starting_weapon]
        pool += [self.create_item(o) for o in OUTFITS if o not in STORY_LOCKED_OUTFITS]   # outfits are always items

        unfilled = len(multiworld.get_unfilled_locations(player))
        if self.options.goal == "new_austin" and len(pool) > unfilled:
            # Short run: fewer locations than guns + outfits. Keep every Dead Eye level, drop outfits, then guns, at random.
            extra = [i for i in pool if i.name not in (DEAD_EYE_ITEM, SETH_GATE_ITEM, BOUNTY_LICENSE_ITEM)]
            self.random.shuffle(extra)
            extra.sort(key=lambda i: 0 if i.name.startswith("Outfit: ") else 1)
            for item in extra[:len(pool) - unfilled]:
                pool.remove(item)
        remaining = unfilled - len(pool)
        if remaining < 0:
            raise OptionError(f"{self.player_name}: {len(pool)} items but only {unfilled} locations. "
                              f"Enable more check categories.")

        trap_count = round(remaining * self.options.trap_percentage.value / 100)
        for _ in range(trap_count):
            pool.append(self.create_item(self._random_trap()))
        for _ in range(remaining - trap_count):
            pool.append(self.create_item(self.get_filler_item_name()))

        multiworld.itempool += pool

    def fill_slot_data(self) -> Dict[str, Any]:
        o = self.options
        return {
            "goal": o.goal.value,
            "weapon_mode": o.weapon_mode.value,
            "starting_weapon": self.starting_weapon,
            "gang_kill_checks": o.gang_kill_checks.value,
            "hat_tricks": o.hat_tricks.value,
            "minigame_wins": o.minigame_wins.value,
            "include_stranger_missions": bool(o.include_stranger_missions),
            "include_gang_hideouts": bool(o.include_gang_hideouts),
            "include_shops": bool(o.include_shops),
            "death_link": bool(o.death_link),
            "trap_weights": self._trap_weights(),
            "bounty_checks": o.bounty_checks.value,
            "bounty_license": o.bounty_checks.value > 0,
            "fame_ranks": bool(o.fame_ranks),
            "honor_ranks": o.honor_ranks.current_key,
        }
