from dataclasses import dataclass

from Options import (Accessibility, Choice, DeathLink, DefaultOnToggle, OptionGroup, PerGameCommonOptions, ProgressionBalancing,
                     Range)

from .Data import MAX_BOUNTY_CHECKS, MAX_GANG_KILLS, MAX_HAT_TRICKS, MAX_MINIGAME_WINS


class Goal(Choice):
    """What completes your game.

    John Story: finish all 57 story missions as John.
    Full Story: also finish the epilogue as Jack ("Remember My Family").
    New Austin Only: a shorter run that ends with the raft to Mexico ("We Shall Be Together in Paradise"). Only New Austin
    has checks."""
    display_name = "Goal"
    option_john_story = 0
    option_full_story = 1
    option_new_austin = 2
    default = 0


class WeaponMode(Choice):
    """How you get weapons.

    Vanilla: find and buy weapons as normal. Weapons are not items.
    Cattleman Start: start with the Cattleman Revolver. Every other weapon is an item.
    Random Start: start with one random weapon. Every other weapon is an item."""
    display_name = "Weapon Mode"
    option_vanilla = 0
    option_cattleman_start = 1
    option_random_start = 2
    default = 1


class IncludeStrangerMissions(DefaultOnToggle):
    """Finishing a stranger's whole story is a check."""
    display_name = "Include Stranger Missions"


class IncludeGangHideouts(DefaultOnToggle):
    """Clearing a gang hideout is a check."""
    display_name = "Include Gang Hideouts"


class GangKillChecks(Range):
    """Kill checks per gang, one for every 5 kills. Mission enemies don't count. 0 turns them off."""
    display_name = "Gang Member Kill Checks"
    range_start = 0
    range_end = MAX_GANG_KILLS
    default = 5


class HatTricks(Range):
    """Hat trick checks: shoot a hat off someone without killing them. 0 turns them off."""
    display_name = "Hat Trick Checks"
    range_start = 0
    range_end = MAX_HAT_TRICKS
    default = 5


class MinigameWins(Range):
    """Win checks per minigame (poker, blackjack, liar's dice, five finger fillet, horseshoes, arm wrestling, duels).
    0 turns them off."""
    display_name = "Minigame Win Checks"
    range_start = 0
    range_end = MAX_MINIGAME_WINS
    default = 3


class BountyChecks(Range):
    """Bounty checks: finish wanted-poster bounties, dead or alive. 0 turns them off.
    They need the Bounty License item: bounties you turn in before it arrives are sent when it does."""
    display_name = "Bounty Checks"
    range_start = 0
    range_end = MAX_BOUNTY_CHECKS
    default = 5


class FameRanks(DefaultOnToggle):
    """Reaching each fame title is a check (Greenhorn to Legend)."""
    display_name = "Fame Rank Checks"


class HonorRanks(Choice):
    """Reaching honor titles is a check.

    Good: Honest Joe, Peacemaker, Hero.
    Bad: Rustler, Road Agent, Desperado.
    Off: no honor checks."""
    display_name = "Honor Rank Checks"
    option_off = 0
    option_good = 1
    option_bad = 2
    default = 1


class IncludeShops(DefaultOnToggle):
    """Buying gear, maps, guns and outfits in shops is a check, once per item in any shop that sells it. Horse deeds can't
    be bought."""
    display_name = "Include Shop Purchases"


class TrapPercentage(Range):
    """Percentage of filler items replaced by traps."""
    display_name = "Trap Percentage"
    range_start = 0
    range_end = 100
    default = 25


class AnimalTrapWeight(Range):
    """How often the animal ambush trap is picked: a random predator attacks."""
    display_name = "Animal Ambush Trap Weight"
    range_start = 0
    range_end = 100
    default = 6


class GangTrapWeight(Range):
    """How often the gang attack trap is picked: a gang rides in and attacks."""
    display_name = "Gang Attack Trap Weight"
    range_start = 0
    range_end = 100
    default = 8


class DrunkTrapWeight(Range):
    """How often the drunk trap is picked: John is drunk for 30 seconds."""
    display_name = "Drunk Trap Weight"
    range_start = 0
    range_end = 100
    default = 8


class SlowMotionTrapWeight(Range):
    """How often the slow motion trap is picked: time slows down for 10 seconds."""
    display_name = "Slow Motion Trap Weight"
    range_start = 0
    range_end = 100
    default = 5


class OutOfBulletsTrapWeight(Range):
    """How often the out of bullets trap is picked: your ammo is emptied and half comes back after 20 seconds."""
    display_name = "Out of Bullets Trap Weight"
    range_start = 0
    range_end = 100
    default = 6


class LightningStormTrapWeight(Range):
    """How often the lightning trap is picked: three strikes land close to John."""
    display_name = "Lightning Storm Trap Weight"
    range_start = 0
    range_end = 100
    default = 5


class DuelTrapWeight(Range):
    """How often the duel trap is picked: a gunman calls you out. Win and it counts as a duel win; lose and you die."""
    display_name = "Duel Trap Weight"
    range_start = 0
    range_end = 100
    default = 6


class DeadEyeDrainTrapWeight(Range):
    """How often the Dead Eye drain trap is picked: your Dead Eye meter is emptied."""
    display_name = "Dead Eye Drain Trap Weight"
    range_start = 0
    range_end = 100
    default = 3


@dataclass
class RDROptions(PerGameCommonOptions):
    goal: Goal
    weapon_mode: WeaponMode
    include_stranger_missions: IncludeStrangerMissions
    include_gang_hideouts: IncludeGangHideouts
    gang_kill_checks: GangKillChecks
    hat_tricks: HatTricks
    minigame_wins: MinigameWins
    bounty_checks: BountyChecks
    fame_ranks: FameRanks
    honor_ranks: HonorRanks
    include_shops: IncludeShops
    trap_percentage: TrapPercentage
    animal_trap_weight: AnimalTrapWeight
    gang_trap_weight: GangTrapWeight
    drunk_trap_weight: DrunkTrapWeight
    slowmo_trap_weight: SlowMotionTrapWeight
    out_of_bullets_trap_weight: OutOfBulletsTrapWeight
    lightning_storm_trap_weight: LightningStormTrapWeight
    duel_trap_weight: DuelTrapWeight
    dead_eye_drain_trap_weight: DeadEyeDrainTrapWeight
    death_link: DeathLink


# Sections of the template YAML and the WebHost options page. Options not listed here land in "Game Options".
rdr_option_groups = [
    OptionGroup("Game Options", [Goal, WeaponMode, ProgressionBalancing, Accessibility]),
    OptionGroup("Checks", [IncludeStrangerMissions, IncludeGangHideouts, GangKillChecks, HatTricks, MinigameWins,
                           BountyChecks, FameRanks, HonorRanks, IncludeShops]),
    OptionGroup("Traps", [TrapPercentage, AnimalTrapWeight, GangTrapWeight, DrunkTrapWeight, SlowMotionTrapWeight, OutOfBulletsTrapWeight,
                          LightningStormTrapWeight, DuelTrapWeight, DeadEyeDrainTrapWeight]),
    OptionGroup("Multiplayer", [DeathLink]),
]
