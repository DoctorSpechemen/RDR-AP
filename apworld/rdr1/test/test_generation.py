from . import RDRTestBase


class TestDefaults(RDRTestBase):
    """Default options: John story goal, Cattleman start."""


class TestFullStoryEverything(RDRTestBase):
    options = {
        "goal": "full_story",
        "gang_kill_checks": 10,
        "hat_tricks": 15,
    }


class TestVanillaWeapons(RDRTestBase):
    options = {"weapon_mode": "vanilla"}


class TestRandomStartWeapon(RDRTestBase):
    options = {"weapon_mode": "random_start", "trap_percentage": 50}


class TestMinimal(RDRTestBase):
    options = {
        "include_stranger_missions": False,
        "include_gang_hideouts": False,
        "hat_tricks": 0,
        "minigame_wins": 0,
        "weapon_mode": "vanilla",
    }

    def test_final_mission_needs_only_dead_eye(self):
        mission = "The Last Enemy That Shall Be Destroyed"
        self.collect_all_but(["Progressive Dead Eye"])
        self.assertFalse(self.can_reach_location(mission))
        for _ in range(4):
            self.collect_by_name("Progressive Dead Eye")
        self.assertTrue(self.can_reach_location(mission))

    def test_no_mission_items(self):
        names = {item.name for item in self.multiworld.itempool} | {item.name for item in self.multiworld.precollected_items[self.player]}
        self.assertNotIn("Armadillo Arrival", names)
        self.assertNotIn("The Burning", names)
        self.assertTrue(self.can_reach_location("The Burning"))  # chapter 1 needs nothing


class TestManyTraps(RDRTestBase):
    options = {"trap_percentage": 60}


class TestBeta21Features(RDRTestBase):
    options = {"bounty_checks": 20, "lightning_storm_trap_weight": 50, "trap_percentage": 50}

    def test_bounties_in_seed(self):
        names = {loc.name for loc in self.multiworld.get_locations(self.player)}
        for i in range(1, 21):
            self.assertIn(f"Bounty {i}", names)

    def test_slot_data(self):
        data = self.world.fill_slot_data()
        self.assertNotIn("trap_link", data)
        self.assertNotIn("found_item_popups", data)
        self.assertIn("Lightning Storm Trap", data["trap_weights"])


class TestBountyLicense(RDRTestBase):
    """0.6.6: bounties need the Bounty License item."""
    options = {"bounty_checks": 20}

    def test_license_in_pool_once(self):
        self.assertEqual(sum(1 for i in self.multiworld.itempool if i.name == "Bounty License"), 1)
        self.assertTrue(self.world.fill_slot_data()["bounty_license"])

    def test_bounties_need_license(self):
        self.collect_all_but(["Bounty License"])
        for i in (1, 9, 17, 20):
            self.assertFalse(self.can_reach_location(f"Bounty {i}"), f"Bounty {i} without the license")
        self.collect_by_name(["Bounty License"])
        for i in (1, 9, 17, 20):
            self.assertTrue(self.can_reach_location(f"Bounty {i}"), f"Bounty {i} with the license")

    def test_other_checks_do_not_need_it(self):
        self.collect_all_but(["Bounty License"])
        for name in ("Exodus in America", "The Last Enemy That Shall Be Destroyed", "Hat Trick 1", "Bounty Hunters: 5 Kills"):
            self.assertTrue(self.can_reach_location(name), name)


class TestNewAustinKeepsLicense(RDRTestBase):
    options = {"goal": "new_austin", "bounty_checks": 8, "gang_kill_checks": 0, "hat_tricks": 0, "minigame_wins": 0,
               "include_shops": False, "include_stranger_missions": False, "include_gang_hideouts": False}

    def test_license_survives_the_small_pool(self):
        self.assertEqual(sum(1 for i in self.multiworld.itempool if i.name == "Bounty License"), 1)


class TestNoBounties(RDRTestBase):
    options = {"bounty_checks": 0}

    def test_no_license_without_bounties(self):
        self.assertFalse(any(i.name == "Bounty License" for i in self.multiworld.itempool))
        self.assertFalse(self.world.fill_slot_data()["bounty_license"])

    def test_no_bounties(self):
        names = {loc.name for loc in self.multiworld.get_locations(self.player)}
        self.assertFalse(any(n.startswith("Bounty ") and n[7:].isdigit() for n in names))  # not "Bounty Hunters: 5 Kills"



class TestNoHerbert(RDRTestBase):
    options = {"trap_percentage": 100}

    def test_herbert_never_placed(self):
        items = [item.name for item in self.multiworld.itempool if item.player == self.player]
        self.assertTrue(any("Trap" in n for n in items))
        self.assertNotIn("Herbert Moon Trap", items)
        self.assertNotIn("Herbert Moon Trap", self.world.fill_slot_data()["trap_weights"])


class TestRickettsNeedsTargetPainting(RDRTestBase):
    options = {"weapon_mode": "vanilla"}

    def test_gunslinger_needs_dead_eye_3(self):
        self.collect_all_but(["Progressive Dead Eye"])
        dead_eye = self.get_items_by_name("Progressive Dead Eye")
        self.collect(dead_eye[:2])
        self.assertTrue(self.can_reach_location("Civilization, At Any Price"))   # rest of Mexico: Dead Eye 1
        self.assertFalse(self.can_reach_location("The Gunslinger's Tragedy"))
        self.assertFalse(self.can_reach_location("Cowards Die Many Times"))      # comes after Landon's missions
        self.collect(dead_eye[2:3])
        self.assertTrue(self.can_reach_location("The Gunslinger's Tragedy"))
        self.assertTrue(self.can_reach_location("Cowards Die Many Times"))


class TestDuelTrap(RDRTestBase):
    options = {"trap_percentage": 100, "duel_trap_weight": 50}

    def test_duel_trap_in_pool(self):
        from ..Items import item_table
        items = [item.name for item in self.multiworld.itempool if item.player == self.player]
        self.assertIn("Duel Trap", items)
        self.assertEqual(self.world.fill_slot_data()["trap_weights"]["Duel Trap"], 50)
        # ids are append-only: the duel trap comes after the consumables
        self.assertGreater(item_table["Duel Trap"].code, item_table["Chewing Tobacco"].code)


class TestDuelTrapOff(RDRTestBase):
    options = {"trap_percentage": 100, "duel_trap_weight": 0}

    def test_no_duel_trap_at_weight_0(self):
        items = [item.name for item in self.multiworld.itempool if item.player == self.player]
        self.assertNotIn("Duel Trap", items)


class TestRebelKillsAfterReyes(RDRTestBase):
    options = {"weapon_mode": "vanilla", "gang_kill_checks": 5}

    def test_rebel_kills_need_dead_eye_3(self):
        self.collect_all_but(["Progressive Dead Eye"])
        dead_eye = self.get_items_by_name("Progressive Dead Eye")
        self.collect(dead_eye[:2])
        self.assertTrue(self.can_reach_location("Banditos: 5 Kills"))
        self.assertFalse(self.can_reach_location("Reyes' Rebels: 5 Kills"))
        self.collect(dead_eye[2:3])
        self.assertTrue(self.can_reach_location("Reyes' Rebels: 5 Kills"))


class TestRanks(RDRTestBase):
    options = {"fame_ranks": True, "honor_ranks": "bad"}

    def test_rank_locations(self):
        names = {loc.name for loc in self.multiworld.get_locations(self.player)}
        self.assertIn("Fame Rank: Legend", names)
        self.assertIn("Honor Rank: Desperado", names)
        self.assertNotIn("Honor Rank: Hero", names)
        self.assertEqual(self.world.fill_slot_data()["honor_ranks"], "bad")


class TestRanksOff(RDRTestBase):
    options = {"fame_ranks": False, "honor_ranks": "off"}

    def test_no_rank_locations(self):
        names = {loc.name for loc in self.multiworld.get_locations(self.player)}
        self.assertFalse(any(n.startswith(("Fame Rank", "Honor Rank")) for n in names))


class TestDusterEarly(RDRTestBase):
    options = {}

    def test_duster_is_early(self):
        self.assertEqual(self.multiworld.early_items[self.player].get("Outfit: Duster Coat"), 1)
        self.assertTrue(any(i.name == "Outfit: Duster Coat" for i in self.multiworld.itempool if i.player == self.player))


class TestMinigameAreas(RDRTestBase):
    def test_liars_dice_and_arm_wrestling_gated(self):
        dice = self.multiworld.get_location("Liar's Dice: Win 1", self.player)
        arm = self.multiworld.get_location("Arm Wrestling: Win 1", self.player)
        poker = self.multiworld.get_location("Poker: Win 1", self.player)
        self.assertEqual(dice.parent_region.name, "Seth's Graveyard")
        self.assertEqual(arm.parent_region.name, "Nuevo Paraiso")
        self.assertEqual(poker.parent_region.name, "New Austin")


class TestNewAustinGoal(RDRTestBase):
    options = {"goal": "new_austin", "weapon_mode": "cattleman_start"}

    def test_only_new_austin(self):
        from ..Data import NEW_AUSTIN_CLUSTERS, NEW_AUSTIN_STRANGERS
        from ..Locations import location_table
        names = {loc.name for loc in self.multiworld.get_locations(self.player) if loc.address is not None}
        for name in names:
            data = location_table[name]
            if data.category == "story":
                self.assertIn(data.area, NEW_AUSTIN_CLUSTERS, name)
            elif data.category == "stranger":
                self.assertIn(name, NEW_AUSTIN_STRANGERS, name)
            else:
                self.assertIn(data.area, ["New Austin"] + NEW_AUSTIN_CLUSTERS, name)
        for gone in ("Mexican Caesar", "Banditos: 5 Kills", "Nosalida Hideout: Cleared", "Bounty 9", "Shop - Bandito Scrap",
                     "Arm Wrestling: Win 1", "Fame Rank: Mercenary", "Funny Man", "I Know You"):
            self.assertNotIn(gone, names)
        self.assertIn("We Shall Be Together in Paradise", names)
        self.assertIn("Liar's Dice: Win 1", names)
        self.assertIn("Treasure Hunters: 5 Kills", names)
        self.assertIn("Cattle Rustlers: 5 Kills", names)   # the Bollard Twins gang
        self.assertNotIn("Smugglers: 5 Kills", names)

    def test_goal_after_last_irish_mission(self):
        goal = self.multiworld.get_location("New Austin Story Complete", self.player)
        self.assertEqual(goal.parent_region.name, "Crossing the Border")


class TestNewAustinSmallest(RDRTestBase):
    # fewest locations: every optional category off -> guns and outfits get trimmed so it still generates
    options = {"goal": "new_austin", "weapon_mode": "cattleman_start",
               "include_stranger_missions": False, "include_gang_hideouts": False, "include_shops": False,
               "gang_kill_checks": 0, "hat_tricks": 0, "minigame_wins": 0, "bounty_checks": 0,
               "fame_ranks": False, "honor_ranks": "off"}

    def test_generates_with_all_dead_eye(self):
        pool = [i.name for i in self.multiworld.itempool if i.player == self.player]
        self.assertEqual(pool.count("Progressive Dead Eye"), 4)


class TestSethGate(RDRTestBase):
    options = {"goal": "new_austin"}

    def test_gate_in_pool_and_needed(self):
        from BaseClasses import CollectionState
        pool = [i.name for i in self.multiworld.itempool if i.player == self.player]
        self.assertEqual(pool.count("Seth Missions Gate"), 1)
        self.assertEqual(self.multiworld.early_items[self.player].get("Seth Missions Gate"), 1)
        state = CollectionState(self.multiworld)
        seth = self.multiworld.get_location("Exhuming and Other Fine Hobbies", self.player)
        burning = self.multiworld.get_location("The Burning", self.player)
        self.assertTrue(burning.can_reach(state))
        self.assertFalse(seth.can_reach(state))
        state.collect(self.world.create_item("Seth Missions Gate"), True)
        self.assertTrue(seth.can_reach(state))
        irish = self.multiworld.get_location("Liars, Cheats and Other Proud Americans", self.player)
        self.assertFalse(irish.can_reach(state))   # also needs Dead Eye 1
        state.collect(self.world.create_item("Progressive Dead Eye"), True)
        self.assertTrue(irish.can_reach(state))


class TestNoSethGateOtherGoals(RDRTestBase):
    options = {"goal": "john_story"}

    def test_no_gate(self):
        pool = [i.name for i in self.multiworld.itempool if i.player == self.player]
        self.assertNotIn("Seth Missions Gate", pool)


class TestUnlockOrder(RDRTestBase):
    """0.6.7: checks sit where the game really opens them (game scripts + wiki hideout table)."""
    options = {"goal": "john_story"}

    def _dead_eye(self, n):
        for item in self.get_items_by_name("Progressive Dead Eye")[:n]:
            self.collect(item)

    def test_behind_landon(self):
        late = ["My Sister's Keeper", "Must a Savior Die?", "Aztec Gold", "Eva in Peril", "I Know You", "Lights, Camera, Action",
                "Shop - LeMat Revolver", "Cowards Die Many Times"]
        self._dead_eye(2)
        for name in late:
            self.assertFalse(self.can_reach_location(name), name)
        self._dead_eye(3)
        for name in late:
            self.assertTrue(self.can_reach_location(name), name)

    def test_after_the_start(self):
        mid = ["Funny Man", "Who Are You to Judge?", "Fort Mercer Hideout: Cleared", "Gaptooth Breach Hideout: Cleared",
               "Tesoro Azul Hideout: Cleared", "Poppycock", "Love is the Opiate"]
        for name in mid:
            self.assertFalse(self.can_reach_location(name), name)
        for name in ("Twin Rocks Hideout: Cleared", "Tumbleweed Hideout: Cleared", "Pike's Basin Hideout: Cleared", "Jenny's Faith"):
            self.assertTrue(self.can_reach_location(name), name)
        self._dead_eye(1)
        for name in mid:
            self.assertTrue(self.can_reach_location(name), name)


class TestUnlockOrderNewAustin(RDRTestBase):
    options = {"goal": "new_austin"}

    def test_short_run_locations(self):
        names = {loc.name for loc in self.multiworld.get_locations(self.player)}
        for name in ("Fort Mercer Hideout: Cleared", "Lights, Camera, Action", "Funny Man", "I Know You"):
            self.assertNotIn(name, names)
        for name in ("Gaptooth Breach Hideout: Cleared", "Who Are You to Judge?", "Twin Rocks Hideout: Cleared"):
            self.assertIn(name, names)

    def test_seth_gate_holds_them(self):
        self.collect_all_but(["Seth Missions Gate"])
        for name in ("Gaptooth Breach Hideout: Cleared", "Who Are You to Judge?", "Liar's Dice: Win 1"):
            self.assertFalse(self.can_reach_location(name), name)
        self.collect_by_name(["Seth Missions Gate"])
        for name in ("Gaptooth Breach Hideout: Cleared", "Who Are You to Judge?"):
            self.assertTrue(self.can_reach_location(name), name)
