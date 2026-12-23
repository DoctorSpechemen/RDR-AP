#include <cstring>
#include <pch.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <filesystem>

// RDR-AP: RedHook plugin for the Red Dead Redemption (PC) Archipelago randomizer. v8.2, Beta 4.2.
//
// The plugin and the Archipelago client talk through plain files in the game folder:
//   rdr1_ap_items.txt                    written by the client: seed, options, F9 tally lines, every received item
//   rdr1_ap_seeds\<seed>\rdr1_ap_outbox.txt  written here: one found location per line (the client sends them)
//   rdr1_ap_seeds\<seed>\rdr1_ap_progress.txt  this seed's counters (gang kills, hat tricks, wins, bounties, Dead Eye, ...)
//   rdr1_ap_deaths.txt                   DeathLink out;  rdr1_ap_in.txt  commands in (DeathLink, "sendcheck", tests)
//   rdr1_ap_hashmap.txt / rdr1_ap_scriptmap.txt  mission objective hashes and mission / stranger script names (data files)
//   rdr1_ap_test.log                     the log (attach it to bug reports)
//
// What it does: applies received items (weapons, Progressive Dead Eye, outfits, cash, fame/honor, consumables, traps),
// detects checks (story missions, stranger stories, gang kills, hideouts, hat tricks, minigame wins, bounties, fame and
// honor ranks, shop purchases), enforces the item rules (weapons and outfits that were not received are taken away, horse
// deeds and found items are blocked in shops), locks gated missions (Landon until Dead Eye 3; Seth until the Seth Missions
// Gate in a New Austin Only run) and shows the pop-ups and the F9 tally.
//
// Keys: F9 = Archipelago tally (30 s, F9 again closes it). F7 / End are test keys (position, stat snapshot).
//
// Player-facing commands (rdr1_ap_in.txt, one per line): sendcheck <location>, tallycolor 0|1, verbose 0|1.
// Everything else in the command list below (weapon, spawn, statdump, outfitgive, apitem, ...) is a test command from the
// development builds; it is kept for testing and will be hidden in Release 1.0.
//
// History: v4-v5 were the feasibility test plugin (kill/hit watcher, stat scans, shop probes, mission recorder); v6 is the
// randomizer. Decisions and test results are kept as "vX.Y:" comments next to the code they explain.

static const char* LOG_PATH = "rdr1_ap_test.log";

// v5.22: every multiworld gets its own save folder, rdr1_ap_seeds\<seed>\ (progress, received weapons, shop purchases, outbox).
// Old test files in the game folder are never sent; switching seeds switches folders, so an old run can be picked up again.
static std::string g_seedDir;

static std::string ApFile(const char* _Name)
{
	return g_seedDir.empty() ? std::string(_Name) : g_seedDir + "\\" + _Name;
}
static const char* IN_PATH = "rdr1_ap_in.txt";
static const char* SCRIPTS_PATH = "rdr1_ap_scripts.txt";

// How many stat ids to scan with the stat key. 256 ran fine. If the game ever crashes during a scan, the last
// "stat scan: reading id N" line in the log shows how far it got.
// Can be changed while playing: put "statmax 512" in rdr1_ap_in.txt (the stat tracking then recalibrates).
static int g_statScanMax = 256;

// How far from the player the test cougar spawns.
static const float COUGAR_SPAWN_DISTANCE = 14.0f;   // Beta: was 4 m, ambushes were too close to fight back

// v6.2: spawn spots on real ground. Spawning at John's height a few metres away put a gang member high in the air on hilly ground
// (tester). The plugin remembers where John has stood (every 2 s, the last ~4 minutes) and spawns at one of those spots that is
// the right distance away. Only when John has not moved enough does it fall back to the old "same height as John" spot.
struct Crumb { float x, y, z; };
static std::deque<Crumb> g_crumbs;

static void CrumbTick(ULONGLONG _Now)
{
	static ULONGLONG s_next = 0;

	if (_Now < s_next) { return; }

	s_next = _Now + 2000;

	if (GAME::GET_GAME_STATE() != 3) { return; }

	Vector3 p = ACTOR::GET_POSITION(ACTOR::GET_PLAYER_ACTOR(-1));

	if (!g_crumbs.empty())
	{
		const Crumb& last = g_crumbs.back();
		float dx = p.x - last.x, dz = p.z - last.z;                // v6.5: the game is Y-up: x and z are the ground plane

		if (dx * dx + dz * dz < 9.0f) { return; }                  // stood still: nothing new
		if (dx * dx + dz * dz > 250000.0f) { g_crumbs.clear(); }    // > 500 m in 2 s = a load or fast travel: forget the trail
	}

	g_crumbs.push_back({ p.x, p.y, p.z });

	if (g_crumbs.size() > 120) { g_crumbs.pop_front(); }
}

// Picks a ground spot _MinD.._MaxD metres from John; false if there is none (then the caller uses its own spot).
static bool GroundSpot(const Vector3& _From, float _MinD, float _MaxD, float& _X, float& _Y, float& _Z, float _MaxDy = 25.0f)
{
	std::vector<const Crumb*> good;

	for (const Crumb& c : g_crumbs)
	{
		float dx = c.x - _From.x, dz = c.z - _From.z, d2 = dx * dx + dz * dz;   // v6.5: ground plane x/z, height y

		if (d2 >= _MinD * _MinD && d2 <= _MaxD * _MaxD && std::fabs(c.y - _From.y) < _MaxDy) { good.push_back(&c); }
	}

	if (good.empty()) { return false; }

	const Crumb* c = good[std::rand() % good.size()];

	_X = c->x; _Y = c->y; _Z = c->z;

	return true;
}

// v6.5: positions are (x, height, z): the game is Y-up (its scripts raise .y before a ground test). Before v6.5 every spawn
// offset went into x and HEIGHT, so trap spawns lay on a line and some floated (tester: "one of the enemies was way up in the
// sky"). Around() gives a spot _Distance metres away on the ground plane, at John's height.
static void Around(const Vector3& _From, float _Angle, float _Distance, float& _X, float& _Y, float& _Z)
{
	_X = _From.x + std::cos(_Angle) * _Distance;
	_Y = _From.y;
	_Z = _From.z + std::sin(_Angle) * _Distance;
}

static const int MAX_ACTORS = 4096;



struct WeaponEntry
{
	WeaponModel id;
	const char* name;
};

static const WeaponEntry TEST_WEAPONS[] =
{
	{ WEAPON_REVOLVER_Cattleman, "Cattleman Revolver" },
	{ WEAPON_REVOLVER_Schofield, "Schofield Revolver" },
	{ WEAPON_REVOLVER_DoubleAction, "Double Action Revolver" },
	{ WEAPON_REVOLVER_Lemat, "LeMat Revolver" },
	{ WEAPON_PISTOL_Volcanic, "Volcanic Pistol" },
	{ WEAPON_PISTOL_SemiAuto, "Semi-Auto Pistol" },
	{ WEAPON_PISTOL_HighPower, "High Power Pistol" },
	{ WEAPON_PISTOL_Mauser, "Mauser Pistol" },
	{ WEAPON_REPEATER_Carbine, "Carbine Repeater" },
	{ WEAPON_REPEATER_Winchester, "Winchester Repeater" },
	{ WEAPON_REPEATER_Henry, "Henry Repeater" },
	{ WEAPON_REPEATER_Evans, "Evans Repeater" },
	{ WEAPON_RIFLE_Springfield, "Springfield Rifle" },
	{ WEAPON_RIFLE_BoltAction, "Bolt Action Rifle" },
	{ WEAPON_RIFLE_Buffalo, "Buffalo Rifle" },
	{ WEAPON_SHOTGUN_SawedOff, "Sawed-Off Shotgun" },
	{ WEAPON_SHOTGUN_DoubleBarrel, "Double Barrel Shotgun" },
	{ WEAPON_SHOTGUN_PumpAction, "Pump Action Shotgun" },
	{ WEAPON_SHOTGUN_SemiAuto, "Semi-Auto Shotgun" },
	{ WEAPON_SNIPERRIFLE_RollingBlock, "Rolling Block Rifle" },
	{ WEAPON_SNIPERRIFLE_Carcano, "Carcano Rifle" },
	{ WEAPON_THROWN_ThrowingKnife, "Throwing Knives" },
	{ WEAPON_THROWN_FireBottle, "Fire Bottles" },
	{ WEAPON_THROWN_Dynamite, "Dynamite" },
	{ WEAPON_THROWN_Tomahawk, "Tomahawk" },
	{ WEAPON_MELEE_Knife, "Knife" },
	{ WEAPON_LASSO_Lasso, "Lasso" },
	{ WEAPON_BOW_ShortBow, "Short Bow" },   // #28: Undead Nightmare weapon, not part of the randomizer; listed so it can be removed
};

static const int TEST_WEAPON_COUNT = (int)(sizeof(TEST_WEAPONS) / sizeof(TEST_WEAPONS[0]));

static int g_weaponIndex = 0;

// Weapons the (future) client gave us, weapons that showed up some other way (mission rewards, pickups), and
// the guns the player owned last time we looked.
static std::set<int> g_apGranted;
static std::set<int> g_strayLocked;   // v8.5: guns taken away this session (their lock is undone at every load)
static std::string g_lastMissionScript;   // script of the story mission in progress ("" = free roam)
static bool g_apMode = false;            // v5.21: true once the client has written an items file for a seed ("apmode 1" for tests)
static int g_gangKillChecks = 10;    // v6.3: from the YAML via the client ("option gang_kill_checks N"): checks per gang
static int g_hatTrickChecks = 15;    // v6.3: "option hat_tricks N"
static int g_minigameWins = 5;       // v6.4: "option minigame_wins N": win checks per minigame in this seed
static int g_bountyChecks = 20;      // v6.4: "option bounty_checks N"
static bool g_bountyLicenseOn = false;        // v8.3: "option bounty_license on|off": this seed has the Bounty License item
static bool g_bountyLicenseReceived = false;  // the "Bounty License" item is in the client's item list
static bool g_fameRanks = false;     // v7.0: "option fame_ranks on|off"
static int g_honorRanks = 0;         // v7.0: "option honor_ranks off|good|bad" -> 0 / 1 / 2
static bool g_vanillaWeapons = false;    // v5.21: option weapon_mode vanilla: weapons are not items, nothing is taken away
static ULONGLONG g_syncQuietUntil = 0;   // v5.20: the weapon watch ignores changes until this time (set after a sync)
static std::set<int> g_pendingReclaim;
static std::set<int> g_prevOwned;
static bool g_ownedKnown = false;



static std::deque<std::string> g_recentLog;
static bool g_consoleMirror = false;   // "ui console 1": also print every log line into the F8 console (CORE::_LOG_MESSAGE)

// v8.0: the log and the objectives CSV were never trimmed. Once one is over 3 MB it becomes "<name>.old" (replacing the last
// .old) when the plugin starts, so there is always recent history for a bug report and the files stay small.
static bool RotateIfLarge(const char* _Path)
{
	std::ifstream in(_Path, std::ios::binary | std::ios::ate);

	if (!in || (long long)in.tellg() < 3LL * 1024 * 1024) { return false; }

	in.close();

	std::string old = std::string(_Path) + ".old";

	std::remove(old.c_str());

	return std::rename(_Path, old.c_str()) == 0;
}

static void Log(const std::string& _Line)
{
	// v5.20k: keep the log stream open (was reopened on every line) and flush every line so a crash loses nothing.
	static bool rotated = RotateIfLarge(LOG_PATH) | RotateIfLarge("rdr1_ap_objectives.csv");
	static std::ofstream file(LOG_PATH, std::ios::app);

	(void)rotated;

	file << GetTickCount64() << " " << _Line << std::endl;

	g_recentLog.push_back(_Line);

	if (g_consoleMirror)
	{
		CORE::_LOG_MESSAGE(_Line.c_str());
	}

	while (g_recentLog.size() > 12)
	{
		g_recentLog.pop_front();
	}
}



// "quiet 1" in the input file turns all on-screen messages off (they trip stat_message_showing, which we want clean).
static bool g_quiet = false;

static void Say(const std::string& _Text, float _Seconds = 6.0f)
{
	if (g_quiet)
	{
		return;
	}

	HUD::PRINT_HELP_B(_Text.c_str(), _Seconds, true, 1, 0, 0, 0, 0);
}

// v5.21 alpha: Archipelago styled messages. "uitags 0" strips the colour tags if the game ever prints them literally.
static bool g_uiTags = false;   // v5.22: off by default, the help box only showed the first tagged line

static std::string Tag(const char* _Color, const std::string& _Text)
{
	return g_uiTags ? std::string("<") + _Color + ">" + _Text + "</" + _Color + ">" : _Text;
}

// v6.4: player-facing lines stay 4 s (was 6; test command output keeps 6), progress counters 3 s
static void ApSay(const std::string& _Body, float _Seconds = 4.0f)
{
	// v5.22: one plain line. The tagged header + new lines only ever showed "ARCHIPELAGO" in game.
	std::string line = _Body;

	for (size_t pos = line.find('\n'); pos != std::string::npos; pos = line.find('\n', pos)) { line.replace(pos, 1, " - "); }

	Say(line, _Seconds);
}

// Big centred title (the game's own "mission" style text) plus a help line, used for traps.
// Beta: only the big centred text (no top-left help box). PRINT_BIG has no size argument; its 4th argument is a style the
// scripts use as 0 or 2, so "bigstyle <n>" lets us try the others for a smaller look.
static int g_bigStyle = 2;

static void ApBig(const std::string& _Title, const std::string& _Body)
{
	if (g_quiet) { return; }

	std::string text = _Title + (_Body.empty() ? "" : " - " + _Body);

	HUD::PRINT_BIG(text.c_str(), 3.0f, true, g_bigStyle, 0);
}

// v6.2: sounds for pop-ups (game menu sounds, names from the game's own scripts). "sounds 0" / YAML option turns them off.
static bool g_sounds = true;
static bool g_foundPopups = true;

static void ApSound(const char* _Name)
{
	if (!g_sounds || g_quiet) { return; }

	AUDIO::PLAY_SOUND_FRONTEND(_Name);
}

// v6.2: "You found X for Player": a short line at the bottom of the screen when one of our checks sends an item to someone else.
static void FoundPopup(const std::string& _Text)
{
	if (!g_foundPopups || g_quiet) { return; }

	HUD::PRINT_SMALL_B(_Text.c_str(), 4.0f, true, 1, 0, 0, 0);

	ApSound("HUD_MENU_SELECT_MASTER");
}



static std::string Trim(const std::string& _Text)
{
	size_t a = _Text.find_first_not_of(" \t\r\n");
	size_t b = _Text.find_last_not_of(" \t\r\n");

	if (a == std::string::npos)
	{
		return "";
	}

	return _Text.substr(a, b - a + 1);
}



static bool KeyEdge(KeyCode _Key, bool& _WasDown)
{
	bool down = REDHOOK::IS_KEY_PRESSED(_Key);

	bool edge = down && !_WasDown;

	_WasDown = down;

	return edge;
}



static float Distance(const Vector3& _A, const Vector3& _B)
{
	float dx = _A.x - _B.x;
	float dy = _A.y - _B.y;
	float dz = _A.z - _B.z;

	return std::sqrt(dx * dx + dy * dy + dz * dz);
}



// ---------------------------------------------------------------------------------------------
// Change watcher: logs a value the first time it is seen and every time it changes afterwards.
// ---------------------------------------------------------------------------------------------

static std::map<std::string, long long> g_lastValues;

// v6.2: the noisiest log lines (HUD/controllable watches, every shot and hit) only appear with "verbose 1". Checks, items, traps,
// kills, missions and errors are always logged.
static bool g_verbose = false;
static bool QuietWatch(const std::string& _Name)
{
	return !g_verbose && (_Name == "hud_showing_objective" || _Name.rfind("player_controllable", 0) == 0 || _Name == "stat_message_showing"
		|| _Name == "cutscene_playing" || _Name == "last_note_objective");
}

static void WatchValue(const std::string& _Name, long long _Value)
{
	auto it = g_lastValues.find(_Name);

	if (it == g_lastValues.end())
	{
		g_lastValues[_Name] = _Value;

		if (!QuietWatch(_Name)) { Log("watch " + _Name + " = " + std::to_string(_Value)); }

		return;
	}

	if (it->second != _Value)
	{
		if (!QuietWatch(_Name)) { Log("watch " + _Name + ": " + std::to_string(it->second) + " -> " + std::to_string(_Value)); }

		it->second = _Value;
	}
}



// ---------------------------------------------------------------------------------------------
// Item tests
// ---------------------------------------------------------------------------------------------

static std::string WeaponLabel(WeaponModel _Weapon)
{
	const char* name = WEAPON::GET_WEAPON_INTERNAL_NAME(_Weapon);

	return std::to_string((int)_Weapon) + "(" + (name ? name : "?") + ")";
}



// What the game says the player is carrying: the weapon wheel slots and the weapon in hand.
static std::string WheelDump(Actor _Player)
{
	std::string text = "in_hand=" + WeaponLabel(INVENTORY::GET_WEAPON_IN_HAND(_Player)) + " wheel:";

	for (int i = 0; i < 12; i++)
	{
		text += " [" + std::to_string(i) + "]=" + WeaponLabel(INVENTORY::GET_WEAPON_EQUIPPED(_Player, i));
	}

	return text;
}



// Logs, for every weapon in the test list, whether the player has it, whether it is locked, its category and ammo.
static void DumpWeapons()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Log("weapon dump: " + WheelDump(player));

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		const WeaponEntry& weapon = TEST_WEAPONS[i];

		Log("weapon dump: #" + std::to_string(i + 1) + " " + weapon.name
			+ " id=" + WeaponLabel(weapon.id)
			+ " has=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id))
			+ " locked=" + std::to_string(WEAPON::IS_WEAPONENUM_LOCKED(weapon.id))
			+ " category=" + std::to_string((int)WEAPON::GET_WEAPON_CATEGORY_FROM_ENUM(weapon.id))
			+ " ammo_type=" + std::to_string((int)WEAPON::GET_AMMO_ENUM(weapon.id))
			+ " weapon_ammo=" + std::to_string(INVENTORY::ACTOR_GET_WEAPON_AMMO(player, weapon.id)));
	}

	Say("Weapon dump written to the log");
}



// Gives one weapon and tells the log exactly which attempt worked.
//   step 1: plain give
//   step 2: unlock the weapon first (if the game says it is locked), then give
//   step 3: give with the third argument set to 1
//   step 4 (only when _Swap is true): delete every OTHER test weapon of the same category from the player, then give.
//           This removes weapons from the player! It tests whether a category slot is already taken.
static void GiveWeapon(int _Index, bool _Swap)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	const WeaponEntry& weapon = TEST_WEAPONS[_Index];

	bool locked = WEAPON::IS_WEAPONENUM_LOCKED(weapon.id);
	WeaponCategory category = WEAPON::GET_WEAPON_CATEGORY_FROM_ENUM(weapon.id);
	bool hadBefore = INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id);

	Log(std::string("give weapon: begin ") + weapon.name + " id=" + WeaponLabel(weapon.id)
		+ " locked=" + std::to_string(locked) + " category=" + std::to_string((int)category)
		+ " had_before=" + std::to_string(hadBefore) + " swap=" + std::to_string(_Swap)
		+ " " + WheelDump(player));

	int step = 1;

	// v5 log: locked weapons (the Schofield and most others) only arrive after being unlocked, so unlock first.
	if (locked)
	{
		WEAPON::SET_WEAPONENUM_LOCKED(weapon.id, false);
	}

	INVENTORY::GIVE_WEAPON_TO_ACTOR(player, weapon.id, 0, true, false);

	bool has = INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id);

	if (!has)
	{
		step = 2;

		if (locked)
		{
			WEAPON::SET_WEAPONENUM_LOCKED(weapon.id, false);
		}

		INVENTORY::GIVE_WEAPON_TO_ACTOR(player, weapon.id, 0, true, false);

		has = INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id);
	}

	if (!has)
	{
		step = 3;

		INVENTORY::GIVE_WEAPON_TO_ACTOR(player, weapon.id, 1, true, false);

		has = INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id);
	}

	if (!has && _Swap)
	{
		step = 4;

		for (int i = 0; i < TEST_WEAPON_COUNT; i++)
		{
			const WeaponEntry& other = TEST_WEAPONS[i];

			if (i != _Index && WEAPON::GET_WEAPON_CATEGORY_FROM_ENUM(other.id) == category && INVENTORY::ACTOR_HAS_WEAPON(player, other.id))
			{
				Log(std::string("give weapon: swap removes ") + other.name);

				INVENTORY::DELETE_WEAPON_FROM_ACTOR(player, other.id);
			}
		}

		INVENTORY::GIVE_WEAPON_TO_ACTOR(player, weapon.id, 0, true, false);

		has = INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id);
	}

	if (has)
	{
		g_apGranted.insert((int)weapon.id);
		g_pendingReclaim.erase((int)weapon.id);
	}

	AmmoType ammo = WEAPON::GET_AMMO_ENUM(weapon.id);

	if (has && (int)ammo > 0)
	{
		INVENTORY::ACTOR_ADD_INV_AMMO(player, ammo, 20.0f, false, true);
	}

	Log(std::string("give weapon: result ") + weapon.name + " has_after=" + std::to_string(has)
		+ " worked_at_step=" + (has ? std::to_string(step) : std::string("none"))
		+ " ammo_type=" + std::to_string((int)ammo)
		+ " weapon_ammo=" + std::to_string(INVENTORY::ACTOR_GET_WEAPON_AMMO(player, weapon.id))
		+ " " + WheelDump(player));

	if (!has) { ApSay(Tag("red", "Could not give ") + weapon.name + " (see log)"); }   // v5.21: success is announced by the caller
}



static void GiveNextWeapon()
{
	GiveWeapon(g_weaponIndex, false);

	g_weaponIndex = (g_weaponIndex + 1) % TEST_WEAPON_COUNT;
}



static std::string Lower(std::string _Text)
{
	for (char& c : _Text)
	{
		c = (char)std::tolower((unsigned char)c);
	}

	return _Text;
}



// "weapon", "weapon 2", "weapon schofield", "weapon swap schofield", "weapon swap 2"
static void WeaponCommand(const std::string& _Args)
{
	std::string args = _Args;

	bool swap = false;

	if (args.rfind("swap", 0) == 0)
	{
		swap = true;

		size_t start = args.find_first_not_of(" \t", 4);

		args = start == std::string::npos ? std::string() : args.substr(start);
	}

	if (args.empty())
	{
		GiveNextWeapon();

		return;
	}

	int index = -1;

	if (args.find_first_not_of("0123456789") == std::string::npos)
	{
		index = std::atoi(args.c_str()) - 1;
	}
	else
	{
		std::string needle = Lower(args);

		for (int i = 0; i < TEST_WEAPON_COUNT; i++)
		{
			if (Lower(TEST_WEAPONS[i].name).find(needle) != std::string::npos)
			{
				index = i;

				break;
			}
		}
	}

	if (index < 0 || index >= TEST_WEAPON_COUNT)
	{
		Log("weapon command: no weapon matches '" + args + "'");

		Say("No weapon matches: " + args);

		return;
	}

	GiveWeapon(index, swap);
}



static void MaxAmmo()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	const AmmoType types[] =
	{
		AMMO_TYPE_PISTOL, AMMO_TYPE_REVOLVER, AMMO_TYPE_REPEATER, AMMO_TYPE_RIFLE, AMMO_TYPE_SHOTGUN,
		AMMO_TYPE_SNIPERRIFLE, AMMO_TYPE_THROWING_KNIFE, AMMO_TYPE_FIRE_BOTTLE, AMMO_TYPE_DYNAMITE, AMMO_TYPE_TOMAHAWK,
	};

	for (AmmoType type : types)
	{
		float maxAmount = INVENTORY::ACTOR_GET_INV_AMMO_MAX_AMOUNT(player, type);

		float before = INVENTORY::ACTOR_GET_INV_AMMO(player, type, false);

		if (maxAmount > 0.0f)
		{
			INVENTORY::ACTOR_SET_INV_AMMO(player, type, maxAmount, false);
		}

		float after = INVENTORY::ACTOR_GET_INV_AMMO(player, type, false);

		Log("max ammo: type=" + std::to_string((int)type) + " max=" + std::to_string(maxAmount) + " before=" + std::to_string(before) + " after=" + std::to_string(after));
	}


}



// v5.15 gear probe: "itemdump [n]" lists the first n inventory entries (default 64) by index with their CRC, HAS_ITEM and
// count. Run it before and after "additem Bandolier" (or after buying gear) and compare. "itemdel <crc> [count]" tries
// DELETE_ITEM(player, crc, count) on a CRC taken from the dump.
static void ItemDump(int _Max)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Log("itemdump: begin, indexes 0.." + std::to_string(_Max - 1));

	char hex[16];

	for (int i = 0; i < _Max; i++)
	{
		int crc = INVENTORY::ACTOR_GET_ITEM_CRC_AT_INDEX(player, i);

		if (crc == 0 || crc == -1)
		{
			continue;
		}

		snprintf(hex, sizeof(hex), "%08X", (unsigned)crc);

		Log("itemdump: index=" + std::to_string(i) + " crc=0x" + hex
			+ " has=" + std::to_string(INVENTORY::HAS_ITEM(player, crc))
			+ " count=" + std::to_string(INVENTORY::GET_ITEM_COUNT(player, crc))
			+ " is_weapon=" + std::to_string(INVENTORY::IS_ITEM_WEAPON_BY_CRC(crc)));
	}

	Log("itemdump: end");

	Say("Item dump written to the log");
}

// v5.19: items are looked up by a hash of their name (Jenkins one-at-a-time, lower case; this is the guess to be tested).
static int NameHash(const std::string& _Name)
{
	unsigned int hash = 0;

	for (char c : _Name)
	{
		hash += (unsigned char)std::tolower((unsigned char)c);
		hash += (hash << 10);
		hash ^= (hash >> 6);
	}

	hash += (hash << 3);
	hash ^= (hash >> 11);
	hash += (hash << 15);

	return (int)hash;
}

// v5.20k: the decompiled scripts show HAS_ITEM("HONOR_ROSARY", actor) and DELETE_ITEM("HONOR_ROSARY", actor, 0): the item NAME comes
// first and the actor second. The old hash-first wrappers read garbage and crashed the game, so these call the natives directly.
static int ItemHasByName(const char* _Name, Actor _Actor)
{
	return Invoke<0xB426267D, int>(_Name, _Actor);
}

static void ItemDeleteByName(const char* _Name, Actor _Actor, int _Count)
{
	Invoke<0xEFECF4F9, void>(_Name, _Actor, _Count);
}

static void ItemDelete(const std::string& _Args)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	std::string name = Trim(_Args);
	int count = 1;

	size_t space = name.find_last_of(' ');

	if (space != std::string::npos)
	{
		std::string tail = Trim(name.substr(space + 1));

		if (!tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos)
		{
			count = std::atoi(tail.c_str());

			name = Trim(name.substr(0, space));
		}
	}

	int before = ItemHasByName(name.c_str(), player);

	Log("itemdel: '" + name + "' has_before=" + std::to_string(before));

	if (!before)
	{
		Log("itemdel: not owned, nothing deleted");

		return;
	}

	ItemDeleteByName(name.c_str(), player, count);

	Log("itemdel: has_after=" + std::to_string(ItemHasByName(name.c_str(), player)));
}

static void ItemHas(const std::string& _Args)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	std::string name = Trim(_Args);

	Log("itemhas: '" + name + "' has=" + std::to_string(ItemHasByName(name.c_str(), player)));
}

// v5.20k script globals. RedHook exposes GetGlobalPtr(); the decompiled scripts keep the stat table in Global_54086[stat id] as
// floats (0 money, 1 honor, 3 notoriety, 9 missions completed, 10 missions failed, 11 missions replayed, 26.. kills by type).
// The slot size is not known, so both 8-byte and 4-byte slots are logged and compared against a stat we know (money).
static void GlobalReadCommand(const std::string& _Args)
{
	int index = 0, count = 1;

	{
		char* end = nullptr;

		index = (int)std::strtol(_Args.c_str(), &end, 10);
		count = (int)std::strtol(end, nullptr, 10);
	}

	if (count < 1) { count = 1; }
	if (count > 64) { count = 64; }

	uintptr_t base = GetGlobalPtr();

	if (base == 0 || index < 0 || index > 200000)
	{
		Log("globalread: bad base or index, base=" + std::to_string((unsigned long long)base));

		return;
	}

	for (int i = 0; i < count; i++)
	{
		const unsigned char* p8 = (const unsigned char*)(base + (uintptr_t)(index + i) * 8);
		const unsigned char* p4 = (const unsigned char*)(base + (uintptr_t)(index + i) * 4);

		float f8, f4;
		long long i8;
		int i4;

		std::memcpy(&f8, p8, 4);
		std::memcpy(&i8, p8, 8);
		std::memcpy(&f4, p4, 4);
		std::memcpy(&i4, p4, 4);

		Log("global " + std::to_string(index + i) + ": slot8 int64=" + std::to_string(i8) + " float=" + std::to_string(f8)
			+ " | slot4 int=" + std::to_string(i4) + " float=" + std::to_string(f4));
	}
}

// v5.20m: the stat table is an array of 8-byte script slots (float in the low 4 bytes), element 0 is the count, so stat id N lives
// at 4-byte index 54086 + 2 * (N + 1). Money was confirmed this way (442 read as 442, missions completed 4).
static float* StatPtr(int _Id)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { return nullptr; }

	return (float*)(base + (uintptr_t)(54086 + 2 * (_Id + 1)) * 4);
}

static float StatGet(int _Id)
{
	float* p = StatPtr(_Id);

	return p ? *p : -1.0f;
}

// v5.20m: the game's scripts redraw the HUD cash with UI_SET_MONEY("nMoneyText", "Dmoney_amount", money) after every payout.
// The hash is the Jenkins hash of the native name (same scheme as GET_PLAYER_ACTOR = 0xE8CFDD53), not in the SDK header.
static void RefreshMoneyHud()
{
	float* p = StatPtr(0);

	if (!p) { return; }

	Invoke<0xF71BD93A, void>("nMoneyText", "Dmoney_amount", (int)*p);

	Log("hud money redrawn with " + std::to_string((int)*p));
}

// v5.21 alpha: the game's own popups. Cash uses PRINT_MONEY exactly like the mission scripts do (label "sn_mny", 7.5 s,
// "HUD_MENU_MESSAGE_BOX_ALERT_MASTER"). Honor and fame use SET_STAT_MESSAGE like the scripts' STAT_INCREASE helper
// (label hash, "+75" text, 3 s, ...). "statpopups 0" switches them off if one ever misbehaves.
static bool g_statPopups = true;

static void StatPopup(int _Id, float _Before, float _After)
{
	if (g_quiet || !g_statPopups) { return; }

	int delta = (int)std::lround(_After - _Before);

	if (delta == 0) { return; }

	if (_Id == 0)
	{
		HUD::PRINT_MONEY("sn_mny", (int)std::lround(_Before), delta, 7.5f, 0.0f, "HUD_MENU_MESSAGE_BOX_ALERT_MASTER");

		return;
	}

	const char* label = _Id == 1 ? "sn_hnrr" : (_Id == 3 ? "sn_ntrr" : nullptr);

	if (label == nullptr) { return; }

	std::string text = std::string(delta > 0 ? "+" : "-") + std::to_string(delta > 0 ? delta : -delta);

	int percent = _Id == 3 ? (int)(std::min)(100.0f, (std::max)(0.0f, _After / 50.0f)) : -1;

	HUD::SET_STAT_MESSAGE(NameHash(label), text.c_str(), 3.0f, "", 2, (float)percent, 0, delta > 0 ? 0 : 1, _Id == 3 ? 1 : 0, 0, 0, 0, 0);
}

// "statadd|statsub|statset <name> <value>": name is cash, honor, fame, bounty or a raw stat id. Logs before and after.
static int StatIdFromName(const std::string& _Name)
{
	std::string n = Lower(_Name);

	if (n == "cash" || n == "money") return 0;
	if (n == "honor") return 1;
	if (n == "fame") return 3;   // sn_ntrr (notoriety raw, +1 on a civilian kill)
	if (n == "bounty") return 223;   // sn_btus (US bounty); sn_bttl (222) and sn_bbo (252) moved with it, StatChangeCommand keeps them in step
	if (!n.empty() && n.find_first_not_of("0123456789") == std::string::npos) return std::atoi(n.c_str());

	return -1;
}

static void StatChangeCommand(const std::string& _Mode, const std::string& _Args)
{
	std::string args = Trim(_Args);
	size_t space = args.find(' ');

	if (space == std::string::npos) { Log("stat" + _Mode + ": usage <name> <value>"); return; }

	int id = StatIdFromName(Trim(args.substr(0, space)));
	float value = (float)std::atof(Trim(args.substr(space + 1)).c_str());
	float* p = (id >= 0) ? StatPtr(id) : nullptr;

	if (!p) { Log("stat" + _Mode + ": unknown stat or no global pointer"); return; }

	float before = *p;

	if (_Mode == "add") *p = before + value;
	else if (_Mode == "sub") *p = (id == 1) ? (before - value) : (std::max)(0.0f, before - value);   // honor may go negative
	else *p = value;

	Log("stat" + _Mode + ": id " + std::to_string(id) + " " + std::to_string(before) + " -> " + std::to_string(*p));

	if (id == 0 || id == 1 || id == 3) { StatPopup(id, before, *p); }

	if (id == 0) { RefreshMoneyHud(); }

	if (id == 1)
	{
		// the game keeps honor between -5000 and 5000 and tells the HUD with SET_PLAYER_CURRENT_HONOR(player 0, raw) (decompiled scripts)
		if (*p > 5000.0f) { *p = 5000.0f; }
		if (*p < -5000.0f) { *p = -5000.0f; }

		Invoke<0x4D918005, void>(0, *p);

		Log("stat" + _Mode + ": honor refreshed with SET_PLAYER_CURRENT_HONOR(0, " + std::to_string(*p) + ")");
	}
	else if (id == 3)
	{
		Invoke<0x4B0D6152, void>(0, *p);

		Log("stat" + _Mode + ": fame refreshed with SET_PLAYER_CURRENT_NOTORIETY(0, " + std::to_string(*p) + ")");
	}

	if (id == 223)
	{
		// bounty: the total (222) and the other counter (252) were 40 together with sn_btus after one $40 crime
		for (int other : { 222, 252 })
		{
			float* q = StatPtr(other);

			if (q) { *q = *p; Log("stat" + _Mode + ": id " + std::to_string(other) + " kept in step -> " + std::to_string(*q)); }
		}
	}
}

// "cashadd <n>": experimental cash filler. Writes money into the stat slot and logs before/after (watch the HUD).
static void CashAddCommand(int _Amount)
{
	float* p = StatPtr(0);

	if (!p) { Log("cashadd: no global pointer"); return; }

	float before = *p;

	*p = before + (float)_Amount;

	Log("cashadd: " + std::to_string(before) + " -> " + std::to_string(*p));

	RefreshMoneyHud();

	StatPopup(0, before, *p);
}

// "stats": money, honor, notoriety, missions completed/failed/replayed and the first kill counters, from Global_54086.
static void StatsCommand()
{
	static const int IDS[] = { 0, 1, 2, 3, 4, 8, 9, 10, 11, 26, 27, 28, 29, 30, 31, 408, 409 };

	for (int id : IDS)
	{
		Log("stat " + std::to_string(id) + ": " + std::to_string(StatGet(id)));
	}
}

// Cash probe: INVENTORY::ADD_ITEM takes an item NAME. We do not know the name of the money item yet, so this lets
// you try names from the input file without rebuilding.
static void AddItem(const std::string& _Name, int _Count)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	int result = INVENTORY::ADD_ITEM(_Name.c_str(), player, _Count);

	Log("additem: name=" + _Name + " count=" + std::to_string(_Count) + " result=" + std::to_string(result));

	Say("additem " + _Name + " x" + std::to_string(_Count) + " -> " + std::to_string(result));
}



static int FindWeaponIndex(const std::string& _Text)
{
	if (_Text.empty())
	{
		return -1;
	}

	if (_Text.find_first_not_of("0123456789") == std::string::npos)
	{
		int index = std::atoi(_Text.c_str()) - 1;

		return (index >= 0 && index < TEST_WEAPON_COUNT) ? index : -1;
	}

	std::string needle = Lower(_Text);

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (Lower(TEST_WEAPONS[i].name).find(needle) != std::string::npos)
		{
			return i;
		}
	}

	return -1;
}

static bool OnWheel(Actor _Player, WeaponModel _Weapon)
{
	for (int i = 0; i < 12; i++)
	{
		if (INVENTORY::GET_WEAPON_EQUIPPED(_Player, i) == _Weapon)
		{
			return true;
		}
	}

	return false;
}

// "weaponlock schofield 1" locks it again, "weaponlock schofield 0" unlocks it. Question this answers: if the plugin
// re-locks every weapon the player has not received yet, can they still buy it in a gun shop?
static void WeaponLockCommand(const std::string& _Args)
{
	size_t space = _Args.find_last_of(' ');

	if (space == std::string::npos)
	{
		Log("weaponlock: use  weaponlock <name|number> <0|1>");

		return;
	}

	int index = FindWeaponIndex(Trim(_Args.substr(0, space)));

	if (index < 0)
	{
		Log("weaponlock: no weapon matches '" + _Args + "'");

		return;
	}

	bool lock = Trim(_Args.substr(space + 1)) != "0";

	WEAPON::SET_WEAPONENUM_LOCKED(TEST_WEAPONS[index].id, lock);

	Log(std::string("weaponlock: ") + TEST_WEAPONS[index].name + " locked=" + std::to_string(WEAPON::IS_WEAPONENUM_LOCKED(TEST_WEAPONS[index].id))
		+ " owned=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(ACTOR::GET_PLAYER_ACTOR(-1), TEST_WEAPONS[index].id)));

	Say(std::string(TEST_WEAPONS[index].name) + (lock ? " locked" : " unlocked"));
}

// v5.14: takes one weapon away and puts it back in the "never received" state: deleted from the inventory, locked again
// (so gun shops block it like any weapon that has not been received yet), and forgotten by the AP-granted list and the
// stray-weapon list. Returns true if the weapon was owned before.
// v8.5: no lock any more (except the excluded Short Bow): the lock is world wide, a locked gun is given to no one, and mission
// enemies spawned unarmed (Dec 19 playtest). Shops do not use it (a locked Buffalo Rifle still showed on the shelf); shop checks
// are blocked by the shop code. The gun is remembered so the next load undoes any lock an older build left on it.
static bool RemoveWeaponByIndex(int _Index, bool _Lock = false)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	const WeaponEntry& entry = TEST_WEAPONS[_Index];

	bool owned = INVENTORY::ACTOR_HAS_WEAPON(player, entry.id);

	if (owned)
	{
		INVENTORY::DELETE_WEAPON_FROM_ACTOR(player, entry.id);
	}

	if (_Lock) { WEAPON::SET_WEAPONENUM_LOCKED(entry.id, true); }
	else { g_strayLocked.insert((int)entry.id); }

	g_apGranted.erase((int)entry.id);
	g_pendingReclaim.erase((int)entry.id);

	g_ownedKnown = false;

	// v5.19e: a weapon that was removed while it was the selected one (a bought, still-locked gun) leaves the holster stuck, so
	// the Knife is put back in hand to reset it. The bow is skipped (it is never in hand).
	if (owned && GetTickCount64() >= g_syncQuietUntil && entry.id != WEAPON_MELEE_Knife && entry.id != WEAPON_LASSO_Lasso && entry.id != WEAPON_BOW_ShortBow
		&& GAME::GET_GAME_STATE() == 3 && !CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING())
	{
		int inHand = (int)INVENTORY::GET_WEAPON_IN_HAND(player);

		if (inHand == -1 || inHand == (int)entry.id)
		{
			INVENTORY::ACTOR_PUT_WEAPON_IN_HAND(player, WEAPON_MELEE_Knife, true);

			Log("removeweapon: holster reset, Knife put in hand");
		}
	}

	Log(std::string("removeweapon: ") + entry.name + " was_owned=" + std::to_string(owned)
		+ " still_owned=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(player, entry.id))
		+ " locked=" + std::to_string(WEAPON::IS_WEAPONENUM_LOCKED(entry.id)));

	return owned;
}

// "removeweapon schofield" or "removeweapon 7".
static void RemoveWeaponCommand(const std::string& _Args)
{
	int index = FindWeaponIndex(_Args);

	if (index < 0)
	{
		Log("removeweapon: no weapon matches '" + _Args + "'  (use  removeweapon <name|number>)");

		return;
	}

	bool owned = RemoveWeaponByIndex(index);

	Say(std::string(TEST_WEAPONS[index].name) + (owned ? " removed" : " was not owned"));
}

// "removeall" removes every weapon in the list. "removeall keep cattleman, lasso" keeps the ones named (comma separated,
// names or numbers).
static void RemoveAllCommand(const std::string& _Args)
{
	std::set<int> keep;

	std::string rest = Trim(_Args);

	if (rest.rfind("keep", 0) == 0)
	{
		rest = Trim(rest.substr(4));

		size_t start = 0;

		while (start <= rest.size())
		{
			size_t comma = rest.find(',', start);

			std::string token = Trim(rest.substr(start, comma == std::string::npos ? std::string::npos : comma - start));

			if (!token.empty())
			{
				int index = FindWeaponIndex(token);

				if (index >= 0) { keep.insert(index); } else { Log("removeall: keep '" + token + "' matches no weapon, ignored"); }
			}

			if (comma == std::string::npos)
			{
				break;
			}

			start = comma + 1;
		}
	}
	else if (!rest.empty())
	{
		Log("removeall: use  removeall  or  removeall keep <name>, <name>");

		return;
	}

	int removed = 0;

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (keep.count(i))
		{
			continue;
		}

		if (RemoveWeaponByIndex(i))
		{
			removed++;
		}
	}

	Log("removeall: removed " + std::to_string(removed) + " weapons, kept " + std::to_string(keep.size()));

	Say("Removed " + std::to_string(removed) + " weapons");
}

// Giving a weapon you already own does not move it back onto the wheel (seen in the v5.1 log). This tries to equip an
// OWNED weapon: step 1 puts it in hand, step 3 deletes it and gives it again.
static void EquipWeapon(int _Index)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	const WeaponEntry& weapon = TEST_WEAPONS[_Index];

	if (!INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id))
	{
		Log(std::string("equip: ") + weapon.name + " is not owned, giving it");

		GiveWeapon(_Index, false);

		return;
	}

	Log(std::string("equip: begin ") + weapon.name + " on_wheel=" + std::to_string(OnWheel(player, weapon.id)) + " " + WheelDump(player));

	int step = 0;

	if (!OnWheel(player, weapon.id))
	{
		step = 1;

		INVENTORY::ACTOR_PUT_WEAPON_IN_HAND(player, weapon.id, true);

		ScriptWait(100);
	}

	if (!OnWheel(player, weapon.id))
	{
		step = 3;

		INVENTORY::DELETE_WEAPON_FROM_ACTOR(player, weapon.id);

		WEAPON::SET_WEAPONENUM_LOCKED(weapon.id, false);

		INVENTORY::GIVE_WEAPON_TO_ACTOR(player, weapon.id, 0, true, false);
	}

	Log(std::string("equip: result ") + weapon.name + " on_wheel=" + std::to_string(OnWheel(player, weapon.id)) + " owned=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(player, weapon.id))
		+ " last_step=" + std::to_string(step) + " " + WheelDump(player));

	Say(std::string("Equip: ") + weapon.name);
}



// ---------------------------------------------------------------------------------------------
// Trap test: random animal ambush, with several different ways of trying to make it hostile, plus tracking
// ---------------------------------------------------------------------------------------------

struct AnimalEntry
{
	const char* key;
	const char* label;
	ActorModel model;
	Species species;
	bool hostile;
	int weight;
};

static const AnimalEntry ANIMALS[] =
{
	{ "cougar",  "Cougar",       ACTOR_ANIMAL_NOR_Cougar,        SPECIES_COUGAR, true,  3 },
	{ "bear",    "Black Bear",   ACTOR_ANIMAL_NOR_Bear,          SPECIES_BEAR,   true,  0 },   // Release 1.0: off at random (author)
	{ "grizzly", "Grizzly Bear", ACTOR_ANIMAL_NOR_GrizzlyBear,   SPECIES_BEAR,   true,  2 },
	{ "wolf",    "Wolf",         ACTOR_ANIMAL_NOR_Wolf,          SPECIES_WOLF,   true,  0 },   // v6.5c: weight 0 = never picked at
	{ "coyote",  "Coyote",       ACTOR_ANIMAL_Coyote,            SPECIES_COYOTE, true,  0 },   // random (tester), still spawnable by
	{ "boar",    "Wild Boar",    ACTOR_ANIMAL_NOR_WildBoar,      SPECIES_BOAR,   true,  0 },   // name ("spawn wolf")
	{ "bobcat",  "Bobcat",       ACTOR_ANIMAL_MEX_BobCat,        SPECIES_BOBCAT, true,  0 },   // Release 1.0: off at random
	{ "snake",   "Snake",        ACTOR_ANIMAL_Snake,             SPECIES_SNAKE,  true,  0 },   // Release 1.0: off at random
	{ "rabbit",  "Rabbit",       ACTOR_ANIMAL_Rabbit02,          SPECIES_RABBIT, false, 0 },   // Release 1.0: off at random (was the rare joke ambush)
};

static const int ANIMAL_COUNT = (int)(sizeof(ANIMALS) / sizeof(ANIMALS[0]));

static int g_animalRecipe = 0;
static const int ANIMAL_RECIPES = 4;
static int g_spawnCounter = 0;

static Actor g_trackedAnimal = -1;
static std::string g_trackedLabel;
static int g_trackedRecipe = -1;
static ULONGLONG g_trackStart = 0;
static ULONGLONG g_trackNext = 0;

// Every animal we create is remembered so it can be removed again. The v5.1 test showed spawns starting to
// return actor id 0 after ~60 animals, so old ones are destroyed after ANIMAL_LIFETIME_MS or once more than
// MAX_ALIVE_ANIMALS exist.
struct SpawnedAnimal
{
	Actor actor;
	ULONGLONG time;
};

static std::vector<SpawnedAnimal> g_spawned;
static const ULONGLONG ANIMAL_LIFETIME_MS = 60000;
static const size_t MAX_ALIVE_ANIMALS = 12;

static void DestroySpawned(size_t _Index, const char* _Why)
{
	Actor actor = g_spawned[_Index].actor;

	if (ENTITY::IS_ACTOR_VALID(actor))
	{
		OBJECT::DESTROY_ACTOR(actor);
	}

	Log(std::string("animal cleanup: destroyed actor ") + std::to_string((int)actor) + " (" + _Why + ")");

	g_spawned.erase(g_spawned.begin() + _Index);
}

static void CleanupAnimals(ULONGLONG _Now, bool _All)
{
	for (size_t i = 0; i < g_spawned.size();)
	{
		bool old = _Now > g_spawned[i].time + ANIMAL_LIFETIME_MS;

		if (_All || old || !ENTITY::IS_ACTOR_VALID(g_spawned[i].actor))
		{
			DestroySpawned(i, _All ? "animalclear" : old ? "lifetime" : "gone");

			continue;
		}

		i++;
	}

	while (g_spawned.size() > MAX_ALIVE_ANIMALS)
	{
		DestroySpawned(0, "too many alive");
	}
}

static int PickRandomAnimal()
{
	int total = 0;

	for (int i = 0; i < ANIMAL_COUNT; i++)
	{
		total += ANIMALS[i].weight;
	}

	int roll = std::rand() % total;

	for (int i = 0; i < ANIMAL_COUNT; i++)
	{
		if (roll < ANIMALS[i].weight)
		{
			return i;
		}

		roll -= ANIMALS[i].weight;
	}

	return 0;
}

// _Recipe -1 = next one in the cycle (0,1,2,3).
static void SpawnAnimal(int _AnimalIndex, int _Recipe)
{
	const AnimalEntry& animal = ANIMALS[_AnimalIndex];

	STREAM::STREAMING_REQUEST_ACTOR(animal.model, true, true);

	ULONGLONG start = GetTickCount64();

	while (!STREAM::STREAMING_IS_ACTOR_LOADED(animal.model, 0) && GetTickCount64() < start + 3000)
	{
		ScriptWait(0);
	}

	if (!STREAM::STREAMING_IS_ACTOR_LOADED(animal.model, 0))
	{
		Log(std::string("spawn ") + animal.key + ": model did not load");

		Say(std::string(animal.label) + " model did not load (see log)");

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Vector3 position = ACTOR::GET_POSITION(player);

	// Random direction around the player.
	float angle = (float)(std::rand() % 628) / 100.0f;

	float x, y, z;

	Around(position, angle, COUGAR_SPAWN_DISTANCE, x, y, z);

	GroundSpot(position, COUGAR_SPAWN_DISTANCE - 4.0f, COUGAR_SPAWN_DISTANCE + 12.0f, x, y, z);   // v6.2: real ground if we have it

	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	std::string objectName = "ap_trap_animal_" + std::to_string(g_spawnCounter++);

	Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), animal.model, Vector2(x, y + 1.0f), z, Vector2(), 0.0f);

	if ((int)actor <= 0)
	{
		Log(std::string("spawn ") + animal.key + ": FAILED, CREATE_ACTOR_IN_LAYOUT returned " + std::to_string((int)actor) + " (spawned animals still alive: " + std::to_string(g_spawned.size()) + ")");

		Say(std::string(animal.label) + " spawn failed (see log)");

		return;
	}

	g_spawned.push_back({ actor, GetTickCount64() });

	int recipe = _Recipe;

	if (recipe < 0)
	{
		recipe = g_animalRecipe;

		g_animalRecipe = (g_animalRecipe + 1) % ANIMAL_RECIPES;
	}

	Log(std::string("spawn ") + animal.key + ": actor id " + std::to_string((int)actor) + " hostile=" + std::to_string(animal.hostile)
		+ " recipe " + (animal.hostile ? std::to_string(recipe) : std::string("none")) + " distance " + std::to_string(COUGAR_SPAWN_DISTANCE));

	if (animal.hostile)
	{
		AI_ANIMAL::ANIMAL_ACTOR_SET_DOCILE(actor, false);

		// Every parameter below is a guess (attacker, victim) taken from the SDK's unnamed arguments.
		switch (recipe)
		{
			case 0:
			{
				ENTITY::SET_ANIMAL_CAN_ATTACK(actor, 1);
				AI_MEMORY::MEMORY_CONSIDER_AS_ENEMY(actor, player);
				AI_MEMORY::MEMORY_ATTACK_ON_SIGHT(actor, player);
				TASKS::TASK_KILL_CHAR(actor, player);
			}
			break;
			case 1:
			{
				// Species-wide: affects all animals of this species until the game restarts.
				AI_ANIMAL::ANIMAL_SPECIES_REL_SET_CAN_ATTACK((int)animal.species, SPECIES_HUMAN, 1);
				TASKS::TASK_ANIMAL_CIRCLE_AGGRESSIVELY(actor, player);
			}
			break;
			case 2:
			{
				ENTITY::SET_ANIMAL_CAN_ATTACK(actor, 1);
				TASKS::TASK_MELEE_ATTACK(actor, player, 0);
			}
			break;
			default:
			{
				ENTITY::SET_ANIMAL_CAN_ATTACK(actor, 1);
				AI_ANIMAL::ANIMAL_SPECIES_REL_SET_CAN_ATTACK((int)animal.species, SPECIES_HUMAN, 1);
				AI_MEMORY::MEMORY_CONSIDER_AS_ENEMY(actor, player);
				AI_MEMORY::MEMORY_ATTACK_ON_SIGHT(actor, player);
				TASKS::TASK_MELEE_ATTACK(actor, player, 0);
			}
			break;
		}
	}

	g_trackedAnimal = actor;
	g_trackedLabel = animal.key;
	g_trackedRecipe = animal.hostile ? recipe : -1;
	g_trackStart = GetTickCount64();
	g_trackNext = 0;

	if (animal.hostile) { ApBig(std::string(animal.label) + " Ambush!", "Something is hunting you..."); }
	else { ApSay("A " + std::string(animal.label) + " wanders by. Harmless."); }
}


// v5.18 gang attack trap: "gangattack [walton|bandito|rebel|rustler|raider|miner|criminal] [count]" spawns count armed outlaws
// of that gang 10-14 m away and sets them on the player. Models come from the community eActorEnum list.
struct GangSpawn
{
	const char* key;
	int faction;               // -1 = leave the model's own faction
	ActorModel models[4];
};

static const GangSpawn GANG_SPAWNS[] =
{
	{ "walton",   25, { ACTOR_GANG_DRUNKNDIRTY_Medium01,  ACTOR_GANG_DRUNKNDIRTY_Medium02,  ACTOR_GANG_DRUNKNDIRTY_Medium03,  ACTOR_GANG_DRUNKNDIRTY_Easy01 } },
	{ "bandito",  12, { ACTOR_GANG_BANDITO_Medium01,      ACTOR_GANG_BANDITO_Medium02,      ACTOR_GANG_BANDITO_Medium03,      ACTOR_GANG_BANDITO_Easy01 } },
	{ "rebel",    27, { ACTOR_GANG_MEXICANREBEL_Medium01, ACTOR_GANG_MEXICANREBEL_Easy01,   ACTOR_GANG_MEXICANREBEL_Easy02,   ACTOR_GANG_MEXICANREBEL_Easy03 } },
	{ "rustler",  14, { ACTOR_GANG_CATTLERUSTLER_Medium01, ACTOR_GANG_CATTLERUSTLER_Medium02, ACTOR_GANG_CATTLERUSTLER_Medium03, ACTOR_GANG_CATTLERUSTLER_Easy01 } },
	{ "raider",   15, { ACTOR_GANG_INDIANRAIDER_Medium01, ACTOR_GANG_INDIANRAIDER_Medium02, ACTOR_GANG_INDIANRAIDER_Medium03, ACTOR_GANG_INDIANRAIDER_Easy01 } },
	{ "miner",    -1, { ACTOR_GANG_CRAZYMINER_Medium01,   ACTOR_GANG_CRAZYMINER_Medium02,   ACTOR_GANG_CRAZYMINER_Medium03,   ACTOR_GANG_CRAZYMINER_Easy01 } },
	{ "criminal", 13, { ACTOR_CAUCASIAN_GENERICCRIMINAL_Medium01, ACTOR_CAUCASIAN_GENERICCRIMINAL_Medium02, ACTOR_CAUCASIAN_GENERICCRIMINAL_Medium03, ACTOR_CAUCASIAN_GENERICCRIMINAL_Easy01 } },
	{ "lawmen",    8, { ACTOR_LAW_CAUCASIAN_SHERIFF_Medium01, ACTOR_LAW_CAUCASIAN_SHERIFF_Medium02, ACTOR_LAW_CAUCASIAN_SHERIFF_Medium03, ACTOR_LAW_CAUCASIAN_SHERIFF_Medium04 } },
	{ "zombie",   -1, { ACTOR_UN_ZOMBIE_Bruiser_01, ACTOR_UN_ZOMBIE_Fast_01, ACTOR_UN_ZOMBIE_Bruiser_02, ACTOR_UN_ZOMBIE_Fast_02 } },
};

static const int GANG_SPAWN_COUNT = (int)(sizeof(GANG_SPAWNS) / sizeof(GANG_SPAWNS[0]));

// v5.20m "crimeprobe [explosion] [size]": tries to make the game think John killed a civilian (so the law system creates a real crime and
// bounty). Spawns a victim and a witness (two farmers, passive) about 10 m away, then an explosion OWNED BY JOHN goes off on the victim.
// The explosion owner is the only native we know that attributes damage to a chosen actor. Watch stat_bounty / stat_honor in the log.
static void CrimeProbe(const std::string& _Args)
{
	std::string name = "ManureExplosion";
	float size = 1.5f;

	{
		std::string a = Trim(_Args);

		if (!a.empty())
		{
			size_t sp = a.find(' ');
			name = a.substr(0, sp);

			if (sp != std::string::npos) { size = (float)std::atof(Trim(a.substr(sp + 1)).c_str()); }
		}
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);
	Vector3 position = ACTOR::GET_POSITION(player);
	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	ActorModel model = ACTOR_CAUCASIAN_FEMALE_Farmer01;

	STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

	ULONGLONG start = GetTickCount64();

	while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 3000) { ScriptWait(0); }

	if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0)) { Log("crimeprobe: model did not load"); return; }

	float angle = (float)(std::rand() % 628) / 100.0f;
	Actor victim = 0, witness = 0;

	for (int n = 0; n < 2; n++)
	{
		float a = angle + 0.5f * (float)n;
		float d = 10.0f + 2.0f * (float)n;
		float x, y, z;

		Around(position, a, d, x, y, z);

		std::string objectName = "ap_crime_" + std::to_string(g_spawnCounter++);

		Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), model, Vector2(x, y + 1.0f), z, Vector2(), 0.0f);

		if ((int)actor <= 0) { Log("crimeprobe: spawn failed for actor " + std::to_string(n)); continue; }

		g_spawned.push_back({ actor, GetTickCount64() });

		if (n == 0) { victim = actor; } else { witness = actor; }
	}

	if ((int)victim <= 0) { Log("crimeprobe: no victim"); return; }

	Log("crimeprobe: victim " + std::to_string((int)victim) + " witness " + std::to_string((int)witness) + ", waiting 2 s before the blast");

	ULONGLONG t0 = GetTickCount64();

	while (GetTickCount64() < t0 + 2000) { ScriptWait(0); }

	Vector3 sphere;

	sphere.x = size; sphere.y = size; sphere.z = size;

	Vector3 blast = ACTOR::GET_POSITION(victim);

	Log("crimeprobe: explosion '" + name + "' size " + std::to_string(size) + " owner=player on the victim, victim health before="
		+ std::to_string(HEALTH::GET_ACTOR_HEALTH(victim)));

	EXPLOSION::_CREATE_EXPLOSION(&blast, name.c_str(), player, &sphere, false);

	Say("crimeprobe fired");
}

static float g_gangDistanceBase = 22.0f;   // v5.20m: metres from John where an attack group spawns (the bounty trap uses 40)

static void GangAttack(const std::string& _Args)
{
	std::string text = Lower(_Args);
	int count = 3;

	size_t space = text.find_last_of(' ');

	if (space != std::string::npos)
	{
		std::string tail = Trim(text.substr(space + 1));

		if (!tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos)
		{
			count = std::atoi(tail.c_str());

			text = Trim(text.substr(0, space));
		}
	}
	else if (!text.empty() && text.find_first_not_of("0123456789") == std::string::npos)
	{
		count = std::atoi(text.c_str());

		text.clear();
	}

	if (count < 1) { count = 1; }
	if (count > 5) { count = 5; }

	// v6.5h: a random gang is one of the first seven (walton .. criminal). Lawmen have their own trap (posse), and the Undead
	// Nightmare zombies were in the random pick too (tester got zombies from a gang attack). "gangattack zombie" still works.
	int gang = text.empty() ? std::rand() % 7 : -1;

	for (int i = 0; i < GANG_SPAWN_COUNT && gang < 0; i++)
	{
		if (text == GANG_SPAWNS[i].key) { gang = i; }
	}

	if (gang < 0)
	{
		Log("gangattack: unknown gang '" + text + "'  (walton bandito rebel rustler raider miner criminal lawmen zombie)");

		return;
	}

	const GangSpawn& info = GANG_SPAWNS[gang];

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Vector3 position = ACTOR::GET_POSITION(player);

	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	for (int n = 0; n < count; n++)
	{
		ActorModel model = info.models[n % 4];

		STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

		ULONGLONG start = GetTickCount64();

		while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 3000)
		{
			ScriptWait(0);
		}

		if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0))
		{
			Log(std::string("gangattack ") + info.key + ": model " + std::to_string((int)model) + " did not load");

			continue;
		}

		float angle = (float)(std::rand() % 628) / 100.0f;
		float distance = g_gangDistanceBase + (float)(std::rand() % 5);

		float x, y, z;

		Around(position, angle, distance, x, y, z);

		GroundSpot(position, distance - 6.0f, distance + 25.0f, x, y, z);   // v6.2: a spot John stood on, so nobody floats

		std::string objectName = "ap_trap_gang_" + std::to_string(g_spawnCounter++);

		Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), model, Vector2(x, y + 1.0f), z, Vector2(), 0.0f);

		if ((int)actor <= 0)
		{
			Log(std::string("gangattack ") + info.key + ": spawn FAILED, id " + std::to_string((int)actor));

			continue;
		}

		g_spawned.push_back({ actor, GetTickCount64() });

		if (info.faction >= 0)
		{
			FACTION::SET_ACTOR_FACTION(actor, info.faction);
		}

		INVENTORY::GIVE_WEAPON_TO_ACTOR(actor, WEAPON_REVOLVER_Cattleman, 1, false, false);
		INVENTORY::ACTOR_PUT_WEAPON_IN_HAND(actor, WEAPON_REVOLVER_Cattleman, true);

		AI_MEMORY::MEMORY_CONSIDER_AS_ENEMY(actor, player);
		AI_MEMORY::MEMORY_ATTACK_ON_SIGHT(actor, player);
		TASKS::TASK_KILL_CHAR(actor, player);

		Log(std::string("gangattack ") + info.key + ": spawned model " + std::to_string((int)model) + " actor " + std::to_string((int)actor)
			+ " faction now " + std::to_string(FACTION::GET_ACTOR_FACTION(actor)) + " at " + std::to_string((int)distance) + " m");
	}

	// v6.2: no second message here, the trap warning already said it (tester: every trap showed two)
}

// "spawn" = random animal, next recipe.  "spawn wolf" = that animal.  "spawn wolf 2" = that animal and recipe 2.
static void SpawnCommand(const std::string& _Args)
{
	if (_Args.empty())
	{
		SpawnAnimal(PickRandomAnimal(), -1);

		return;
	}

	std::string name = Lower(_Args);
	int recipe = -1;

	size_t space = name.find_last_of(' ');

	if (space != std::string::npos)
	{
		std::string tail = Trim(name.substr(space + 1));

		if (!tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos)
		{
			recipe = std::atoi(tail.c_str()) % ANIMAL_RECIPES;

			name = Trim(name.substr(0, space));
		}
	}

	for (int i = 0; i < ANIMAL_COUNT; i++)
	{
		if (name == ANIMALS[i].key)
		{
			SpawnAnimal(i, recipe);

			return;
		}
	}

	Log("spawn command: unknown animal '" + name + "'");

	Say("Unknown animal: " + name);
}

static void TrackAnimal(ULONGLONG _Now)
{
	if (g_trackedAnimal < 0 || _Now < g_trackNext)
	{
		return;
	}

	g_trackNext = _Now + 1000;

	if (_Now > g_trackStart + 25000)
	{
		Log("animal track: end (" + g_trackedLabel + " recipe " + std::to_string(g_trackedRecipe) + ")");

		g_trackedAnimal = -1;

		return;
	}

	if (!ENTITY::IS_ACTOR_VALID(g_trackedAnimal))
	{
		Log("animal track: actor no longer valid (" + g_trackedLabel + " recipe " + std::to_string(g_trackedRecipe) + ")");

		g_trackedAnimal = -1;

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	float distance = Distance(ACTOR::GET_POSITION(player), ACTOR::GET_POSITION(g_trackedAnimal));

	Log("animal track: " + g_trackedLabel + " recipe=" + std::to_string(g_trackedRecipe) + " t=" + std::to_string((_Now - g_trackStart) / 1000) + "s dist=" + std::to_string(distance) + " engaged_in_combat=" + std::to_string(AI_MISC::IS_AI_ACTOR_ENGAGED_IN_COMBAT(g_trackedAnimal)) + " player_health=" + std::to_string(HEALTH::GET_ACTOR_HEALTH(player)) + " animal_health=" + std::to_string(HEALTH::GET_ACTOR_HEALTH(g_trackedAnimal)));
}



// ---------------------------------------------------------------------------------------------
// Bounty probes. There is NO known getter, so the result has to be read off the game itself:
// pause menu (bounty / notoriety), wanted poster, how lawmen and townspeople react.
// ---------------------------------------------------------------------------------------------

static void BountyCommand(const std::string& _Kind, const std::string& _Value)
{
	float value = (float)std::atof(_Value.c_str());

	if (_Kind == "notoriety")
	{
		ACTOR::SET_PLAYER_CURRENT_NOTORIETY(value);

		Log("bounty probe: SET_PLAYER_CURRENT_NOTORIETY(" + std::to_string(value) + ")");

		Say("Notoriety set to " + std::to_string(value) + ".\nCheck the pause menu / lawmen.");
	}
	else if (_Kind == "wantedfx")
	{
		if (_Value == "off")
		{
			HUD::WANTEDFX_SET_LEVEL(0.0f);
			HUD::WANTEDFX_ENABLED(false);

			Log("bounty probe: wantedfx off");

			Say("Wanted effect off");
		}
		else
		{
			HUD::WANTEDFX_ENABLED(true);
			HUD::WANTEDFX_SET_LEVEL(value);

			Log("bounty probe: WANTEDFX_ENABLED(true) WANTEDFX_SET_LEVEL(" + std::to_string(value) + ")");

			Say("Wanted effect level " + std::to_string(value));
		}
	}
	else if (_Kind == "paybounty")
	{
		int result = PC::SET_PAYING_BOUNTY((int)value);

		Log("bounty probe: SET_PAYING_BOUNTY(" + std::to_string((int)value) + ") returned " + std::to_string(result));

		Say("SET_PAYING_BOUNTY(" + std::to_string((int)value) + ") -> " + std::to_string(result));
	}
}



// ---------------------------------------------------------------------------------------------
// Kill / hit watcher
// ---------------------------------------------------------------------------------------------

static Actor g_actorBuffer[MAX_ACTORS];
static double g_scanMaxMs = 0.0;
static double g_scanTotalMs = 0.0;
static int g_scanCount = 0;
static int g_lastActorCount = 0;

struct ActorMemo
{
	bool dead = false;
	int lastHitTime = 0;
	bool hasHat = false;
	bool hatEquipped = false;
};

static std::map<int, ActorMemo> g_actorMemo;

// v5.14 hat trick rule (set by the user): the player fired recently + the hat came off + the actor is NOT dead = success.
// An actor that is dead (at that moment, or still dead a moment later) = failure.
static ULONGLONG g_lastShotMs = 0;
static const ULONGLONG HAT_FIRED_WINDOW_MS = 1500;
static const ULONGLONG HAT_CONFIRM_MS = 850;   // v8.0: was 1500 (tester)

struct HatCandidate
{
	int actor;
	ULONGLONG due;
};

static std::vector<HatCandidate> g_hatCandidates;

// v5.14: drunk trap. "drunk <seconds>" makes John drunk for that long ("drunk 0" sobers him up). The state is re-applied
// once a second while it lasts, in case the game clears it, and ended when the time is up.
static ULONGLONG g_drunkUntil = 0;
static bool g_mgProbe = false;   // v5.20k: "mgprobe 1|0"

// v5.14: shove trap test. "shove [explosion name] [distance] [size]" creates a small explosion <distance> metres from John
// in a random direction (defaults: Dynamite, 3, 2) and watches for 4 seconds whether he went ragdoll and how much health
// it cost. The explosion names the game accepts are unknown, so try a few; a wrong name probably does nothing.
static ULONGLONG g_shoveUntil = 0;
static float g_shoveHealth0 = 0.0f;
static bool g_shoveRagdoll = false;
static bool g_shoveSafe = false;
static bool g_firstActorScan = true;


// v5.18: gang kill counter. Faction ids come from the community eFaction enum (index = id). Kills made under faction 19
// (PlayerEnemy = scripted mission enemies) are deliberately not counted. Counts survive until the game restarts.
struct GangInfo
{
	int faction;
	const char* key;
	const char* name;
};

static const GangInfo GANGS[] =
{
	{ 25, "walton",   "Walton's Gang" },
	{ 12, "bandito",  "Banditos" },
	{ 24, "treasure", "Treasure Hunters" },
	{ 27, "rebel",    "Reyes' Rebels" },
	{ 26, "smuggler", "Smugglers" },
	{ 14, "rustler",  "Cattle Rustlers" },
	{ 15, "raider",   "Indian Raiders" },
	{ 16, "soldier",  "Mexican Soldiers" },
	{ 11, "bounty",   "Bounty Hunters" },
};


// ---------------------------------------------------------------------------------------------
// v5.20m saved progress ("rdr1_ap_progress.txt", lines "key value"). Two jobs:
//   1. gang kill totals used to live in memory only and started from 0 at every launch; they are saved now.
//   2. high-water marks for game counters that a save reload sets back (random encounters = sn_btin). A check for the Nth
//      encounter is only sent when the counter climbs ABOVE the highest value ever seen, so a reload to an older save has to
//      get past the old number again before anything new is sent. The first run (no entry) starts at the current value, so the
//      encounters already in the save do not all fire at once. "progress" logs it, "progress reset" starts over.
// ---------------------------------------------------------------------------------------------
#define PROGRESS_PATH (ApFile("rdr1_ap_progress.txt").c_str())
static std::map<std::string, long long> g_progress;
static bool g_progressLoaded = false;

static void ProgressLoad()
{
	if (g_progressLoaded) { return; }

	g_progressLoaded = true;

	// v6.2 fix: one entry per line, the value is the LAST word. The old "in >> key >> value" stopped at the first key with a space
	// ("gang:Walton's Gang 23"), so every entry after it (hat tricks, minigame wins, ...) was lost at each game start (tester).
	std::ifstream in(PROGRESS_PATH);
	std::string line;

	while (std::getline(in, line))
	{
		line = Trim(line);

		size_t space = line.find_last_of(' ');

		if (line.empty() || space == std::string::npos) { continue; }

		g_progress[Trim(line.substr(0, space))] = std::atoll(line.c_str() + space + 1);
	}
}

static void ProgressSave()
{
	std::ofstream out(PROGRESS_PATH, std::ios::trunc);

	for (const auto& kv : g_progress) { out << kv.first << " " << kv.second << "\n"; }
}

static void ProgressSet(const std::string& _Key, long long _Value)
{
	ProgressLoad();

	g_progress[_Key] = _Value;

	ProgressSave();
}

static bool ProgressHas(const std::string& _Key)
{
	ProgressLoad();

	return g_progress.count(_Key) != 0;
}

static long long ProgressGet(const std::string& _Key)
{
	ProgressLoad();

	auto it = g_progress.find(_Key);

	return it == g_progress.end() ? 0 : it->second;
}

static const int GANG_COUNT = (int)(sizeof(GANGS) / sizeof(GANGS[0]));
static int g_gangKills[GANG_COUNT];
static bool g_gangKillsLoaded = false;

static void GangKillsLoad()
{
	if (g_gangKillsLoaded) { return; }

	g_gangKillsLoaded = true;

	for (int i = 0; i < GANG_COUNT; i++) { g_gangKills[i] = (int)ProgressGet(std::string("gang:") + GANGS[i].name); }
}
static std::set<int> g_gangKilledActors;

static void SendCheck(const std::string& _Location);

// Beta: hideout and gang camp outlaws are spawned by scripts and carry faction 19, like story mission enemies, so the faction
// alone missed every kill at Twin Rocks. Outside story missions a faction-19 kill is credited to the gang its MODEL belongs to.
struct GangModel { ActorModel model; const char* gang; };

static const GangModel GANG_MODELS[] =
{
	{ ACTOR_MEXICAN_ARMY_Easy01, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy02, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy03, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy04, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy05, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy06, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy07, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy08, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy09, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy10, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy11, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Easy12, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Medium01, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Medium02, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Medium03, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Hard01, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Hard02, "Mexican Soldiers" },
	{ ACTOR_MEXICAN_ARMY_Hard03, "Mexican Soldiers" },
	{ ACTOR_GANG_INDIANRAIDER_Easy01, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Easy02, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Easy03, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Medium01, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Medium02, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Medium03, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Medium04, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Hard01, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Hard02, "Indian Raiders" },
	{ ACTOR_GANG_INDIANRAIDER_Hard03, "Indian Raiders" },
	{ ACTOR_GANG_CATTLERUSTLER_Easy01, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Easy02, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Easy03, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Medium01, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Medium02, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Medium03, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Hard01, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Hard02, "Cattle Rustlers" },
	{ ACTOR_GANG_CATTLERUSTLER_Hard03, "Cattle Rustlers" },
	{ ACTOR_GANG_DRUNKNDIRTY_Easy01, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Easy02, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Easy03, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Medium01, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Medium02, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Medium03, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Hard01, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Hard02, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Hard03, "Walton's Gang" },
	{ ACTOR_GANG_DRUNKNDIRTY_Hard03_W, "Walton's Gang" },
	{ ACTOR_GANG_BANDITO_Easy01, "Banditos" },
	{ ACTOR_GANG_BANDITO_Easy02, "Banditos" },
	{ ACTOR_GANG_BANDITO_Easy03, "Banditos" },
	{ ACTOR_GANG_BANDITO_Medium01, "Banditos" },
	{ ACTOR_GANG_BANDITO_Medium02, "Banditos" },
	{ ACTOR_GANG_BANDITO_Medium03, "Banditos" },
	{ ACTOR_GANG_BANDITO_Hard01, "Banditos" },
	{ ACTOR_GANG_BANDITO_Hard02, "Banditos" },
	{ ACTOR_GANG_BANDITO_Hard03, "Banditos" },
	{ ACTOR_GANG_CRAZYMINER_Easy01, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Easy02, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Easy03, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Medium01, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Medium02, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Medium03, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Medium04, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Medium05, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Hard01, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Hard02, "Treasure Hunters" },
	{ ACTOR_GANG_CRAZYMINER_Hard03, "Treasure Hunters" },
	{ ACTOR_GANG_MEXICANREBEL_Easy01, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Easy02, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Easy03, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Easy04, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Easy05, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium01, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium02, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium03, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium04, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium05, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium06, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium07, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Medium08, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Hard01, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Hard02, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Hard03, "Reyes' Rebels" },
	{ ACTOR_GANG_MEXICANREBEL_Hard04, "Reyes' Rebels" },

};

static void CountGangKill(Actor _Actor, bool _ByPlayer)
{
	if (!_ByPlayer || g_gangKilledActors.count((int)_Actor))
	{
		return;
	}

	if (g_gangKilledActors.size() > 2000)
	{
		g_gangKilledActors.clear();   // v5.20k: actor ids are recycled, so the set is bounded
	}

	int faction = FACTION::GET_ACTOR_FACTION(_Actor);

	if (faction == 19 && g_lastMissionScript.empty())
	{
		ActorModel model = OBJECT::GET_ACTOR_ENUM(_Actor);

		for (const GangModel& gm : GANG_MODELS)
		{
			if (gm.model != model) { continue; }

			for (int i = 0; i < GANG_COUNT; i++)
			{
				if (std::string(GANGS[i].name) == gm.gang) { faction = GANGS[i].faction; Log(std::string("gang kill by model: ") + gm.gang); }
			}
		}
	}

	for (int i = 0; i < GANG_COUNT; i++)
	{
		if (GANGS[i].faction == faction)
		{
			g_gangKilledActors.insert((int)_Actor);

			GangKillsLoad();

			g_gangKills[i]++;

			ProgressSet(std::string("gang:") + GANGS[i].name, g_gangKills[i]);

			Log(std::string("GANG KILL: ") + GANGS[i].name + " (faction " + std::to_string(faction) + ") total=" + std::to_string(g_gangKills[i]));

			// v5.23: small progress line (the milestone kill shows the check instead). v6.3: only while this seed still has
			// kill checks left for the gang (no "3/5" lines after the last one).
			if (g_gangKills[i] % 5 != 0 && g_gangKills[i] < 5 * g_gangKillChecks)
			{
				ApSay(std::string(GANGS[i].name) + ": " + std::to_string(g_gangKills[i] % 5) + "/5", 3.0f);
			}

			// v5.20k: a check every 5 kills, up to 50 (location "<Gang>: <n> Kills"). v6.4: only up to this seed's limit (the
			// server ignored the rest, but they cluttered the log and the client).
			if (g_gangKills[i] % 5 == 0 && g_gangKills[i] <= (std::min)(50, 5 * g_gangKillChecks))
			{
				SendCheck(std::string(GANGS[i].name) + ": " + std::to_string(g_gangKills[i]) + " Kills");
			}

			return;
		}
	}

	if (faction == 19)
	{
		Log("gang kill ignored: faction 19 (scripted mission enemy)");
	}
}


static std::string DescribeActor(Actor _Actor, Actor _Player)
{
	float distance = Distance(ACTOR::GET_POSITION(_Player), ACTOR::GET_POSITION(_Actor));

	int zone = -1;

	bool zoneOk = HEALTH::GET_LAST_HIT_ZONE(_Actor, &zone);

	return "actor=" + std::to_string((int)_Actor)
		+ " faction=" + std::to_string(FACTION::GET_ACTOR_FACTION(_Actor))
		+ " species=" + std::to_string(AI_ANIMAL::ANIMAL_ACTOR_GET_SPECIES(_Actor))
		+ " weapon=" + std::to_string((int)HEALTH::GET_LAST_HIT_WEAPON(_Actor))
		+ " zone=" + (zoneOk ? std::to_string(zone) : std::string("none"))
		+ " flags=" + std::to_string(HEALTH::GET_LAST_HIT_FLAGS(_Actor))
		+ " damage=" + std::to_string(HEALTH::GET_LAST_DAMAGE(_Actor))
		+ " health=" + std::to_string(HEALTH::GET_ACTOR_HEALTH(_Actor))
		+ " dist=" + std::to_string(distance);
}

static void ScanActors()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	int count = REDHOOK::WORLD_GET_ALL_ACTORS(g_actorBuffer);

	if (count < 0)
	{
		count = 0;
	}

	if (count > MAX_ACTORS)
	{
		Log("actor scan: count " + std::to_string(count) + " exceeds buffer " + std::to_string(MAX_ACTORS));

		count = MAX_ACTORS;
	}

	g_lastActorCount = count;

	if (g_firstActorScan)
	{
		Log("actor scan: first scan found " + std::to_string(count) + " actors");

		g_firstActorScan = false;
	}

	// Did something hurt the player? Logs who (this is the real "did the animal attack me" signal).
	{
		static int playerHitTime = -1;

		int hitTime = HEALTH::GET_LAST_HIT_TIME(player);

		if (playerHitTime != -1 && hitTime != playerHitTime)
		{
			Actor attacker = HEALTH::GET_LAST_ATTACKER(player);

			if (g_verbose) Log("player hit: health=" + std::to_string(HEALTH::GET_ACTOR_HEALTH(player))
				+ (((int)attacker > 0 && ENTITY::IS_ACTOR_VALID(attacker)) ? " by " + DescribeActor(attacker, player) : std::string(" attacker unknown")));
		}

		playerHitTime = hitTime;
	}

	std::map<int, ActorMemo> next;

	for (int i = 0; i < count; i++)
	{
		Actor actor = g_actorBuffer[i];

		if (actor == player || !ENTITY::IS_ACTOR_VALID(actor))
		{
			continue;
		}

		bool dead = HEALTH::IS_ACTOR_DEAD(actor);
		int hitTime = HEALTH::GET_LAST_HIT_TIME(actor);

		// Hat trick candidates: does this actor still own / wear a hat?
		bool hasHat = INVENTORY::HAS_ACCESSORY_ENUM(actor, ACCESSORY_HAT);
		bool hatEquipped = INVENTORY::IS_ACCESSORY_EQUIPPPED(actor, ACCESSORY_HAT);

		ActorMemo memo;

		auto it = g_actorMemo.find(actor);

		if (it == g_actorMemo.end())
		{
			// First time we see this actor: remember its state silently.
			memo.dead = dead;
			memo.lastHitTime = hitTime;
			memo.hasHat = hasHat;
			memo.hatEquipped = hatEquipped;
		}
		else
		{
			memo = it->second;

			if (hitTime != memo.lastHitTime)
			{
				memo.lastHitTime = hitTime;

				if (HEALTH::GET_LAST_ATTACKER(actor) == player)
				{
					if (g_verbose) { Log("hit by player: " + DescribeActor(actor, player)); }
				}
			}

			if (dead && !memo.dead)
			{
				bool byPlayer = HEALTH::GET_LAST_ATTACKER(actor) == player;

				Log(std::string("kill: by_player=") + (byPlayer ? "1" : "0") + " " + DescribeActor(actor, player));

				CountGangKill(actor, byPlayer);
			}

			// Anything that changes about the hat gets logged, with who hit this actor last, so a shot-off hat
			// shows up here even if it does not count as a normal hit.
			if (hasHat != memo.hasHat || hatEquipped != memo.hatEquipped)
			{
				bool byPlayer = HEALTH::GET_LAST_ATTACKER(actor) == player;

				Log("hat change: actor=" + std::to_string((int)actor)
					+ " has_hat " + std::to_string(memo.hasHat) + "->" + std::to_string(hasHat)
					+ " equipped " + std::to_string(memo.hatEquipped) + "->" + std::to_string(hatEquipped)
					+ " dead=" + std::to_string(dead)
					+ " last_attacker_is_player=" + std::to_string(byPlayer)
					+ " " + DescribeActor(actor, player));

				if (memo.hasHat && !hasHat)
				{
					ULONGLONG nowMs = GetTickCount64();
					bool firedRecently = g_lastShotMs != 0 && nowMs - g_lastShotMs <= HAT_FIRED_WINDOW_MS;

					if (!firedRecently)
					{
						Log("HAT TRICK ignored: actor=" + std::to_string((int)actor) + " lost its hat but the player had not fired in the last "
							+ std::to_string(HAT_FIRED_WINDOW_MS) + " ms");
					}
					else if (dead)
					{
						Log("HAT TRICK failed: actor=" + std::to_string((int)actor) + " is dead");
					}
					else
					{
						Log("HAT TRICK candidate: actor=" + std::to_string((int)actor) + " player fired " + std::to_string(nowMs - g_lastShotMs)
							+ " ms ago, hat off, actor alive (confirming in " + std::to_string(HAT_CONFIRM_MS) + " ms)");

						g_hatCandidates.push_back({ (int)actor, nowMs + HAT_CONFIRM_MS });
					}
				}

				memo.hasHat = hasHat;
				memo.hatEquipped = hatEquipped;
			}

			memo.dead = dead;
		}

		next[actor] = memo;
	}

	g_actorMemo.swap(next);

	for (size_t i = 0; i < g_hatCandidates.size();)
	{
		if (GetTickCount64() >= g_hatCandidates[i].due)
		{
			Actor actor = (Actor)g_hatCandidates[i].actor;

			if (!ENTITY::IS_ACTOR_VALID(actor))
			{
				Log("HAT TRICK failed: actor=" + std::to_string(g_hatCandidates[i].actor) + " no longer exists");
			}
			else if (HEALTH::IS_ACTOR_DEAD(actor))
			{
				Log("HAT TRICK failed: actor=" + std::to_string(g_hatCandidates[i].actor) + " died right after");
			}
			else
			{
				Log("HAT TRICK SUCCESS: actor=" + std::to_string(g_hatCandidates[i].actor));

				// hat tricks are checks "Hat Trick 1".."Hat Trick 15" (count saved in the progress file; beta 2: 15, was 5).
				long long tricks = ProgressGet("hattricks") + 1;

				ProgressSet("hattricks", tricks);

				// v6.3: past the seed's last hat trick check nothing is shown
				if (tricks <= g_hatTrickChecks) { SendCheck("Hat Trick " + std::to_string(tricks)); }
			}

			g_hatCandidates.erase(g_hatCandidates.begin() + i);
		}
		else
		{
			i++;
		}
	}
}



// ---------------------------------------------------------------------------------------------
// Stat snapshot / diff (find which stat ids hold cash, kills, hat tricks, missions...)
// ---------------------------------------------------------------------------------------------

static bool g_hasSnapshot = false;
static std::vector<int> g_prevInts;
static std::vector<float> g_prevFloats;
static std::vector<bool> g_noisy;

static bool IntChanged(int _A, int _B)
{
	return _A != _B;
}

static bool FloatChanged(float _A, float _B)
{
	return std::isfinite(_A) && std::isfinite(_B) && std::fabs(_A - _B) > 0.0001f;
}

static void ReadStats(std::vector<int>& _Ints, std::vector<float>& _Floats, bool _Verbose)
{
	_Ints.assign(g_statScanMax, 0);
	_Floats.assign(g_statScanMax, 0.0f);

	for (int i = 0; i < g_statScanMax; i++)
	{
		if (_Verbose && i % 32 == 0)
		{
			Log("stat scan: reading id " + std::to_string(i));
		}

		_Ints[i] = STAT::GET_SAGPLAYER_STAT_INT(i);
		_Floats[i] = STAT::GET_SAGPLAYER_STAT_FLOAT(i);
	}
}

static void StatSnapshot()
{
	if (!g_hasSnapshot)
	{
		Say("Calibrating stats, stand still for 2 seconds...");

		std::vector<int> ints;
		std::vector<float> floats;

		ReadStats(ints, floats, true);

		g_noisy.assign(g_statScanMax, false);

		for (int sample = 0; sample < 4; sample++)
		{
			ULONGLONG until = GetTickCount64() + 500;

			while (GetTickCount64() < until)
			{
				ScriptWait(0);
			}

			std::vector<int> newInts;
			std::vector<float> newFloats;

			ReadStats(newInts, newFloats, false);

			for (int i = 0; i < g_statScanMax; i++)
			{
				if (IntChanged(newInts[i], ints[i]) || FloatChanged(newFloats[i], floats[i]))
				{
					g_noisy[i] = true;
				}
			}

			ints = newInts;
			floats = newFloats;
		}

		std::string list;
		int count = 0;

		for (int i = 0; i < g_statScanMax; i++)
		{
			if (g_noisy[i])
			{
				list += " " + std::to_string(i);

				count++;
			}
		}

		Log("stat calibration: " + std::to_string(count) + " self-changing ids will be ignored:" + list);

		g_prevInts = ints;
		g_prevFloats = floats;
		g_hasSnapshot = true;

		Log("stat snapshot: baseline taken for ids 0.." + std::to_string(g_statScanMax - 1));

		Say("Stat baseline ready");

		return;
	}

	std::vector<int> ints;
	std::vector<float> floats;

	ReadStats(ints, floats, false);

	int changes = 0;

	for (int i = 0; i < g_statScanMax; i++)
	{
		if (g_noisy[i])
		{
			continue;
		}

		if (IntChanged(ints[i], g_prevInts[i]))
		{
			Log("stat " + std::to_string(i) + " int: " + std::to_string(g_prevInts[i]) + " -> " + std::to_string(ints[i]));

			changes++;
		}

		if (FloatChanged(floats[i], g_prevFloats[i]))
		{
			Log("stat " + std::to_string(i) + " float: " + std::to_string(g_prevFloats[i]) + " -> " + std::to_string(floats[i]));

			changes++;
		}
	}

	Log("stat diff: " + std::to_string(changes) + " changes (self-changing ids ignored)");

	Say("Stat diff logged: " + std::to_string(changes) + " changes");

	g_prevInts = ints;
	g_prevFloats = floats;
}



// Lists every stat whose value looks like a medal: an int of 1..4, or a float that is exactly 1.0 .. 4.0.
// Compare the counts with the medals on the Stats page (how many bronze / silver / gold).
static void StatDump()
{
	std::vector<int> ints;
	std::vector<float> floats;

	ReadStats(ints, floats, false);

	int intCount[5] = {};
	int floatCount[5] = {};
	int hits = 0;

	for (int i = 0; i < g_statScanMax; i++)
	{
		bool intHit = ints[i] >= 1 && ints[i] <= 4;
		bool floatHit = std::isfinite(floats[i]) && floats[i] >= 1.0f && floats[i] <= 4.0f && floats[i] == std::floor(floats[i]);

		if (intHit || floatHit)
		{
			Log("statdump: id=" + std::to_string(i) + " int=" + std::to_string(ints[i]) + " float=" + std::to_string(floats[i]));

			hits++;
		}

		if (intHit)
		{
			intCount[ints[i]]++;
		}

		if (floatHit)
		{
			floatCount[(int)floats[i]]++;
		}
	}

	Log("statdump: scanned " + std::to_string(g_statScanMax) + " ids, " + std::to_string(hits) + " hits. int values 1/2/3/4 = "
		+ std::to_string(intCount[1]) + "/" + std::to_string(intCount[2]) + "/" + std::to_string(intCount[3]) + "/" + std::to_string(intCount[4])
		+ ", float values 1/2/3/4 = "
		+ std::to_string(floatCount[1]) + "/" + std::to_string(floatCount[2]) + "/" + std::to_string(floatCount[3]) + "/" + std::to_string(floatCount[4]));

	Say("Stat dump written to the log");
}



// Dead Eye probes. "deadeye multilock 0" etc. Each call logs the points / active state afterwards.
static void DeadEyeCommand(const std::string& _Args)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	std::string sub = _Args;
	std::string value;

	size_t space = _Args.find(' ');

	if (space != std::string::npos)
	{
		sub = Trim(_Args.substr(0, space));
		value = Trim(_Args.substr(space + 1));
	}

	float number = (float)std::atof(value.c_str());
	bool flag = number != 0.0f;

	if (sub == "multilock") { ACTOR::SET_DEADEYE_MULTILOCK_ENABLE(player, flag); }
	else if (sub == "paint") { ACTOR::SET_DEADEYE_TARGETPAINT_ENABLE(player, flag); }
	else if (sub == "head") { ACTOR::SET_DEADEYE_LOCKS_ON_HEAD_ONLY(player, flag); }
	else if (sub == "disable") { ACTOR::SET_DISABLE_DEADEYE(player, flag); }
	else if (sub == "infinite") { ACTOR::SET_INFINITE_DEADEYE(player, flag); }
	else if (sub == "locks") { ACTOR::SET_ALLOW_DEADEYE_LOCKS(player, flag ? 1 : 0); }
	else if (sub == "points") { ACTOR::SET_PLAYER_DEADEYE_POINTS(player, number, true); }
	else if (sub == "maxpoints") { ACTOR::SET_MAX_DEADEYE_POINTS(player, (int)number); }
	else if (sub == "regen") { ACTOR::SET_DEADEYE_REGENERATION_RATE(player, number, false); }
	else if (sub == "timescale") { ACTOR::SET_DEADEYE_TIMESCALE(player, number); }
	else if (sub != "status")
	{
		Log("deadeye: unknown sub-command '" + sub + "'");

		Say("Unknown deadeye option: " + sub);

		return;
	}

	Log("deadeye: " + sub + " " + value + " -> points=" + std::to_string(ACTOR::GET_PLAYER_DEADEYE_POINTS(player))
		+ " active=" + std::to_string(ACTOR::IS_PLAYER_DEADEYE(player)));

	Say("deadeye " + sub + " " + value);
}



// Finds stats equal to a number you can see on screen (for example your cash). Tries the number as an int and a float,
// and the same number x100 (in case money is stored in cents).
static void StatFind(double _Target)
{
	std::vector<int> ints;
	std::vector<float> floats;

	ReadStats(ints, floats, false);

	const double targets[2] = { _Target, _Target * 100.0 };

	int hits = 0;

	for (int i = 0; i < g_statScanMax; i++)
	{
		for (double target : targets)
		{
			bool intHit = (double)ints[i] == target;
			bool floatHit = std::isfinite(floats[i]) && std::fabs((double)floats[i] - target) < 0.01;

			if (intHit || floatHit)
			{
				Log("statfind: id=" + std::to_string(i) + " matches " + std::to_string(target) + " int=" + std::to_string(ints[i]) + " float=" + std::to_string(floats[i]));

				hits++;
			}
		}
	}

	Log("statfind: " + std::to_string(hits) + " hits for " + std::to_string(_Target) + " (also tried x100)");

	Say("statfind: " + std::to_string(hits) + " hits");
}



// ---------------------------------------------------------------------------------------------
// Mission recorder / detector prototype (objective-hash approach)
//
// rdr1_ap_objectives.csv  every objective-hash change, every game popup (stat message) and every label you set.
//                         Lines look like: time_ms,event,value,x,y,z,label
// Input-file commands:    mission <name>        label what you are about to do (written to the CSV)
//                         missionend passed|failed   close the label
// ---------------------------------------------------------------------------------------------

static const char* OBJECTIVES_PATH = "rdr1_ap_objectives.csv";

static std::string g_missionLabel;
static long long g_prevObjectiveHash = 0;
static bool g_objectiveHashKnown = false;
static int g_prevPopup = 0;
static std::map<int, ULONGLONG> g_strayDue;          // v5.20m: stray weapon id -> tick when a free roam pickup is taken away (5 s)

static void CsvLine(const std::string& _Event, const std::string& _Value)
{
	Vector3 p = ACTOR::GET_POSITION(ACTOR::GET_PLAYER_ACTOR(-1));

	std::ofstream file(OBJECTIVES_PATH, std::ios::app);

	file << GetTickCount64() << "," << _Event << "," << _Value << "," << p.x << "," << p.y << "," << p.z << "," << g_missionLabel << "\n";
}

static void ReclaimWeapons(const char* _Reason);

// v5.17 journal probe: logs what the journal says about the targeted entry (progress, type, flags, detail count).
// Called on every objective change and at every cutscene end, so a journal value that flips at mission completion shows up.
static float BitsToFloat(int _Bits);
static void JournalProbe(const char* _Why)
{
	int entry = JOURNAL::GET_TARGETED_JOURNAL_ENTRY();

	std::string text = std::string("journal probe (") + _Why + "): targeted=" + std::to_string(entry);

	if (entry != 0 && entry != -1)
	{
		text += " progress=" + std::to_string(BitsToFloat(JOURNAL::GET_JOURNAL_ENTRY_PROGRESS(entry)))
			+ " type=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_TYPE(entry))
			+ " misc=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_MISC_FLAG(entry))
			+ " updated=" + std::to_string(JOURNAL::IS_JOURNAL_ENTRY_UPDATED(entry))
			+ " details=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_NUM_DETAILS(entry));
	}

	Log(text);
}

// "journaldump": the community native database says GET_NUM_JOURNAL_ENTRIES_IN_LIST takes an include-hidden flag (not a
// list id) and GET_JOURNAL_ENTRY_IN_LIST takes (index, include-hidden). Progress is a float whose bits come back in an int.
static float BitsToFloat(int _Bits)
{
	float value;

	std::memcpy(&value, &_Bits, sizeof(value));

	return value;
}

static void JournalDump()
{
	for (int hidden = 0; hidden < 2; hidden++)
	{
		int count = JOURNAL::GET_NUM_JOURNAL_ENTRIES_IN_LIST(hidden);

		Log("journaldump: include_hidden=" + std::to_string(hidden) + " entries=" + std::to_string(count));

		for (int i = 0; i < count && i < 400; i++)
		{
			int entry = JOURNAL::GET_JOURNAL_ENTRY_IN_LIST(i, hidden);

			Log("journaldump: hidden=" + std::to_string(hidden) + " index=" + std::to_string(i) + " entry=" + std::to_string(entry)
				+ " type=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_TYPE(entry))
				+ " progress=" + std::to_string(BitsToFloat(JOURNAL::GET_JOURNAL_ENTRY_PROGRESS(entry)))
				+ " misc=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_MISC_FLAG(entry))
				+ " updated=" + std::to_string(JOURNAL::IS_JOURNAL_ENTRY_UPDATED(entry))
				+ " details=" + std::to_string(JOURNAL::GET_JOURNAL_ENTRY_NUM_DETAILS(entry)));
		}
	}

	Say("Journal dump written to the log");
}


static bool g_prevCutscene = false;
static bool g_cutsceneKnown = false;

static void WatchMissionSignals(ULONGLONG)
{
	long long hash = JOURNAL::GET_LAST_NOTE_OBJECTIVE();

	if (!g_objectiveHashKnown)
	{
		g_prevObjectiveHash = hash;
		g_objectiveHashKnown = true;
	}
	else if (hash != g_prevObjectiveHash)
	{
		g_prevObjectiveHash = hash;

		CsvLine("objective", std::to_string(hash));

		JournalProbe("objective");
	}

	bool cutscene = CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING() != 0;

	if (!g_cutsceneKnown)
	{
		g_prevCutscene = cutscene;
		g_cutsceneKnown = true;
	}
	else if (cutscene != g_prevCutscene)
	{
		g_prevCutscene = cutscene;

		CsvLine(cutscene ? "cutscene_start" : "cutscene_end", std::to_string(g_prevObjectiveHash));

		if (!cutscene) { JournalProbe("cutscene end"); }
	}

	int popup = HUD::IS_STAT_MESSAGE_SHOWING();

	if (popup != g_prevPopup)
	{
		g_prevPopup = popup;

		CsvLine(popup ? "popup_on" : "popup_off", std::to_string(popup));
	}
}

static void MissionCommand(const std::string& _Command)
{
	if (_Command.rfind("missionend", 0) == 0)
	{
		std::string result = Trim(_Command.substr(10));

		CsvLine("label_end", result.empty() ? "unspecified" : result);

		Log("mission label ended: " + g_missionLabel + " " + result);

		g_missionLabel.clear();
	}
	else
	{
		g_missionLabel = Trim(_Command.substr(7));

		CsvLine("label_start", g_missionLabel);

		Log("mission label started: " + g_missionLabel);
	}
}



// Will be used by the client to decide when it is safe to hand over items and traps.
static bool SafeToDeliver()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	return GAME::GET_GAME_STATE() == 3 && !HEALTH::IS_ACTOR_DEAD(player) && !CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING() && !MINIGAME::IS_MINIGAME_RUNNING();
}



// ---------------------------------------------------------------------------------------------
// Stray weapons: guns that arrive outside Archipelago (mission rewards, pickups) are marked when they appear and taken
// away again after the mission is over, unless the client gave them to the player in the meantime.
//   weaponwatch runs once a second; "reclaim" (input file) forces the removal; the mission-complete prototype
//   calls it automatically. Removal only happens when SafeToDeliver() is true, otherwise it waits.
// ---------------------------------------------------------------------------------------------

static bool IsGun(WeaponModel _Weapon)
{
	int category = (int)WEAPON::GET_WEAPON_CATEGORY_FROM_ENUM(_Weapon);

	return category >= (int)WEAPON_CATEGORY_PISTOL && category <= (int)WEAPON_CATEGORY_SNIPERRIFLE;
}

static void ShopWeaponBought(int _WeaponId);

static void WeaponWatch()
{
	// v5.14: a baseline taken while the game is still loading (game_state 5) saw 0 guns, and the whole save's inventory
	// then looked "gained outside AP". Only watch in normal play, and start over after every load.
	if (GAME::GET_GAME_STATE() != 3 || GetTickCount64() < g_syncQuietUntil)
	{
		g_ownedKnown = false;

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	// v5.19e: the Short Bow (Undead Nightmare content, excluded from the randomizer) comes back after every respawn/checkpoint
	// restore, so it is removed again whenever it is seen.
	{
		int bow = FindWeaponIndex("short bow");

		if (bow >= 0 && INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[bow].id))
		{
			Log("excluded weapon: Short Bow found, removing it");

			RemoveWeaponByIndex(bow, true);   // Undead Nightmare content: stays locked
		}
	}

	std::set<int> owned;

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (IsGun(TEST_WEAPONS[i].id) && INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[i].id))
		{
			owned.insert((int)TEST_WEAPONS[i].id);
		}
	}

	if (!g_ownedKnown)
	{
		g_prevOwned = owned;
		g_ownedKnown = true;

		Log("weapon watch: baseline, player owns " + std::to_string(owned.size()) + " of the test guns");

		return;
	}

	// Several guns appearing in one second is an inventory restore (load, respawn), not a pickup.
	int appeared = 0;

	for (int id : owned)
	{
		if (!g_prevOwned.count(id) && !g_apGranted.count(id)) { appeared++; }
	}

	if (appeared >= 3)
	{
		Log("weapon watch: " + std::to_string(appeared) + " guns appeared at once, treated as an inventory restore (not marked)");

		g_prevOwned = owned;

		return;
	}

	for (int id : owned)
	{
		if (!g_prevOwned.count(id) && !g_apGranted.count(id) && !g_pendingReclaim.count(id))
		{
			g_pendingReclaim.insert(id);

			Log("weapon gained outside AP: id=" + std::to_string(id) + " (marked, will be removed after the mission). objective_hash=" + std::to_string(JOURNAL::GET_LAST_NOTE_OBJECTIVE()));

			ShopWeaponBought(id);

			// v5.20m: every stray gun is taken away 5 s after it appears, in free roam and in missions alike
			// (thrown weapons such as dynamite are not guns and are never marked).
			if (g_pendingReclaim.count(id) && !g_apGranted.count(id) && g_apMode && !g_vanillaWeapons)
			{
				g_strayDue[id] = GetTickCount64() + 5000;

				Log("stray gun: id=" + std::to_string(id) + " will be removed in 5 s");
			}
		}
	}

	g_prevOwned = owned;

	// due free roam pickups
	if (!g_strayDue.empty() && SafeToDeliver())
	{
		bool removed = false;

		for (auto it = g_strayDue.begin(); it != g_strayDue.end();)
		{
			int id = it->first;

			if (GetTickCount64() < it->second) { ++it; continue; }

			WeaponModel weapon = (WeaponModel)id;

			if (!g_apGranted.count(id) && INVENTORY::ACTOR_HAS_WEAPON(player, weapon))
			{
				INVENTORY::DELETE_WEAPON_FROM_ACTOR(player, weapon);

				// v8.5: no longer locked. The lock is the game's own "gun unlocked" flag and it is world wide: tester's
				// Justice in Pike's Basin had every Bollard gang member unarmed after the Cattleman and Carbine were locked here.
				g_strayLocked.insert(id);

				Log(std::string("stray gun removed: ") + WeaponLabel(weapon) + ", still_owned=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(player, weapon)));

				removed = true;
			}

			g_pendingReclaim.erase(id);

			it = g_strayDue.erase(it);
		}

		if (removed)
		{
			ApSay(Tag("red", "That weapon isn't yours to keep."));

			g_ownedKnown = false;
		}
	}
}

static void ReclaimWeapons(const char* _Reason)
{
	if (g_vanillaWeapons) { g_pendingReclaim.clear(); return; }   // v5.21: vanilla weapon mode keeps every pickup

	if (g_pendingReclaim.empty())
	{
		return;
	}

	if (!SafeToDeliver())
	{
		Log(std::string("reclaim: deferred (") + _Reason + "), not safe right now");

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	for (int id : g_pendingReclaim)
	{
		WeaponModel weapon = (WeaponModel)id;

		if (!g_apGranted.count(id) && INVENTORY::ACTOR_HAS_WEAPON(player, weapon))
		{
			INVENTORY::DELETE_WEAPON_FROM_ACTOR(player, weapon);

			g_strayLocked.insert(id);   // v8.5: not locked any more, see the stray gun code

			Log(std::string("reclaim: removed ") + WeaponLabel(weapon) + " (" + _Reason + "), still_owned=" + std::to_string(INVENTORY::ACTOR_HAS_WEAPON(player, weapon)));
		}
	}

	g_pendingReclaim.clear();

	g_ownedKnown = false;
}



// Shop probe. The shop screen is built by the game's own script; these natives work on item handles whose numbers we do
// not know. Open a shop menu FIRST, then run "shopscan 16" (start small). It logs every handle with a price, quantity,
// blocked flag or misc flag. "shopblock <handle> <0|1>" then blocks/unblocks one item, so you can see whether it vanishes.
static void ShopScan(int _Max)
{
	if (_Max < 4) { _Max = 4; }
	if (_Max > 256) { _Max = 256; }

	Log("shop scan: begin, handles 0.." + std::to_string(_Max - 1));

	for (int i = 0; i < _Max; i++)
	{
		int price = SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(i);
		int sell = SHOP::SHOP_GET_ITEM_SELL_PRICE(i);
		int quantity = SHOP::SHOP_GET_ITEM_QUANTITY(i);
		int blocked = SHOP::SHOP_IS_ITEM_BLOCKED(i);
		int flag = SHOP::SHOP_GET_ITEM_MISC_FLAG(i);

		if (price != 0 || sell != 0 || quantity != 0 || blocked != 0 || flag != 0)
		{
			Log("shop scan: handle=" + std::to_string(i) + " price=" + std::to_string(price) + " sell=" + std::to_string(sell) + " quantity=" + std::to_string(quantity) + " blocked=" + std::to_string(blocked) + " flag=" + std::to_string(flag));
		}
	}

	Log("shop scan: end");

	Say("Shop scan written to the log");
}

// v5.14: the shop rebuilds its item list each time it is opened, so a block or price set once is lost on re-entry.
// "shopblock <handle> <0|1>" and "shopprice <handle> <price>" remember the setting and apply it now. While
// "shopwatch 1" is on, a tick 4 times a second re-applies the remembered settings and logs every change of price,
// quantity or blocked state (that is how a purchase shows up). Turn shopwatch on only with a shop open, off afterwards.
// "shopclear" forgets the settings. Handles are different in every shop, so clear them when you change shops.
struct ShopOverride
{
	bool hasBlocked = false;
	int blocked = 0;
	bool hasPrice = false;
	int price = 0;
};

static std::map<int, ShopOverride> g_shopOverrides;
static bool g_shopWatch = false;

// v5.14: "after <seconds> <command>" runs a command later, so a command can be sent and then a menu (shop) opened in the
// game, since leaving the game window closes the menu. When due, the command is appended to the input file.
static std::vector<std::pair<ULONGLONG, std::string>> g_delayed;
static const int SHOP_WATCH_HANDLES = 32;
static int g_shopSnapshot[SHOP_WATCH_HANDLES][3];
static bool g_shopSnapshotValid = false;

static void ShopSetCommand(const std::string& _Command)
{
	bool isPrice = _Command.rfind("shopprice ", 0) == 0;

	std::string rest = Trim(_Command.substr(10));
	size_t sp = rest.find(' ');

	std::string handleText = sp == std::string::npos ? rest : Trim(rest.substr(0, sp));
	std::string valueText = sp == std::string::npos ? std::string() : Trim(rest.substr(sp + 1));

	if (handleText.empty() || handleText.find_first_not_of("0123456789") != std::string::npos
		|| valueText.empty() || valueText.find_first_not_of("0123456789") != std::string::npos)
	{
		Log(isPrice ? "shopprice: use  shopprice <handle number> <price>  (example: shopprice 3 10)"
					: "shopblock: use  shopblock <handle number> <0|1>  (example: shopblock 3 1; the word 'handle' is not typed)");

		return;
	}

	int handle = std::atoi(handleText.c_str());
	int value = std::atoi(valueText.c_str());

	ShopOverride& entry = g_shopOverrides[handle];

	if (isPrice)
	{
		entry.hasPrice = true;
		entry.price = value;

		SHOP::SHOP_SET_ITEM_PURCHASE_PRICE(handle, value);

		Log("shop price: handle=" + std::to_string(handle) + " set to " + std::to_string(value) + ", now price=" + std::to_string(SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(handle)));
	}
	else
	{
		entry.hasBlocked = true;
		entry.blocked = value != 0;

		SHOP::SHOP_SET_ITEM_BLOCKED(handle, value != 0);

		Log("shop block: handle=" + std::to_string(handle) + " set to " + std::to_string(value != 0) + ", now blocked=" + std::to_string(SHOP::SHOP_IS_ITEM_BLOCKED(handle)));
	}
}

static void ShopWatchTick()
{
	for (int i = 0; i < SHOP_WATCH_HANDLES; i++)
	{
		auto found = g_shopOverrides.find(i);

		if (found != g_shopOverrides.end())
		{
			const ShopOverride& entry = found->second;

			if (entry.hasPrice && SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(i) != entry.price)
			{
				SHOP::SHOP_SET_ITEM_PURCHASE_PRICE(i, entry.price);

				Log("shopwatch: re-applied price " + std::to_string(entry.price) + " on handle " + std::to_string(i));
			}

			if (entry.hasBlocked && SHOP::SHOP_IS_ITEM_BLOCKED(i) != entry.blocked)
			{
				SHOP::SHOP_SET_ITEM_BLOCKED(i, entry.blocked);

				Log("shopwatch: re-applied blocked=" + std::to_string(entry.blocked) + " on handle " + std::to_string(i));
			}
		}

		int now[3] = { SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(i), SHOP::SHOP_GET_ITEM_QUANTITY(i), SHOP::SHOP_IS_ITEM_BLOCKED(i) };

		if (g_shopSnapshotValid)
		{
			if (now[0] != g_shopSnapshot[i][0]) { Log("shopwatch: handle=" + std::to_string(i) + " price " + std::to_string(g_shopSnapshot[i][0]) + " -> " + std::to_string(now[0])); }
			if (now[1] != g_shopSnapshot[i][1]) { Log("shopwatch: handle=" + std::to_string(i) + " quantity " + std::to_string(g_shopSnapshot[i][1]) + " -> " + std::to_string(now[1])); }
			if (now[2] != g_shopSnapshot[i][2]) { Log("shopwatch: handle=" + std::to_string(i) + " blocked " + std::to_string(g_shopSnapshot[i][2]) + " -> " + std::to_string(now[2])); }
		}

		for (int k = 0; k < 3; k++) { g_shopSnapshot[i][k] = now[k]; }
	}

	g_shopSnapshotValid = true;
}

// v5.15 (now v5.23 ShopTick): each gear/weapon/map/tailor item in a shop is an Archipelago location. Nothing is blocked
// that has not been found (a blocked item could never send its check); buying it sends the check, and a bought weapon is
// taken away again unless Archipelago already gave it. Consumables are never touched.
#define OUTBOX_PATH (ApFile("rdr1_ap_outbox.txt").c_str())

static bool g_shopRules = false;
static std::vector<std::pair<ULONGLONG, int>> g_shopRemovals;   // (time, weapon index) removal attempts for bought weapons

// v5.21 alpha: every location is written to the outbox once. Repeats (mission replays, reloads) are logged but not resent, and
// do not pop up again. The client reads the outbox and sends LocationChecks for every line.
static std::set<std::string> g_sentChecks;
static bool g_sentLoaded = false;

static void LoadSentChecks()
{
	if (!g_sentLoaded)
	{
		g_sentLoaded = true;

		std::ifstream in(OUTBOX_PATH);
		std::string line;

		while (std::getline(in, line)) { line = Trim(line); if (!line.empty()) { g_sentChecks.insert(line); } }
	}
}

static void SendCheck(const std::string& _Location)
{
	LoadSentChecks();

	if (g_sentChecks.count(_Location))
	{
		Log("CHECK (already sent): " + _Location);

		return;
	}

	g_sentChecks.insert(_Location);

	Log("CHECK: " + _Location);

	std::ofstream out(OUTBOX_PATH, std::ios::app);

	out << _Location << "\n";

	// v5.24: no popup for found locations (only received items are announced)
}

static void SendNextWin(const std::string& _Game)
{
	LoadSentChecks();

	for (int n = 1; n <= (std::min)(5, g_minigameWins); n++)
	{
		std::string loc = _Game + ": Win " + std::to_string(n);

		if (!g_sentChecks.count(loc)) { Log("MINIGAME WIN: " + _Game + " -> " + loc); SendCheck(loc); return; }
	}

	Log("MINIGAME WIN: " + _Game + " (all " + std::to_string((std::min)(5, g_minigameWins)) + " win checks already sent)");
}

// ---------------------------------------------------------------------------------------------
// v5.20 weapon sync. The game restores an older checkpoint inventory after a death/reload/respawn, which can lose weapons
// Archipelago gave and bring back ones it did not (the Short Bow). The received weapons are kept in rdr1_ap_received.txt (one
// weapon name per line) and re-applied after every load: missing received weapons are given, everything else is removed.
//   received add <weapon>     record it as received and give it now         received remove <weapon>   forget it and take it away
//   received list | received clear                                          sync 1|0   automatic sync after loads on/off
//   sync now                  run the sync immediately
// ---------------------------------------------------------------------------------------------
#define RECEIVED_PATH (ApFile("rdr1_ap_received.txt").c_str())
static std::set<int> g_received;           // TEST_WEAPONS indexes
static bool g_receivedLoaded = false;
static bool g_syncOn = false;
static int g_syncPrevState = -1;
static ULONGLONG g_syncAt = 0;
static ULONGLONG g_syncGiveUp = 0;

static void SaveReceived()
{
	std::ofstream out(RECEIVED_PATH, std::ios::trunc);

	for (int i : g_received) { out << TEST_WEAPONS[i].name << "\n"; }
}

static void LoadReceived()
{
	g_receivedLoaded = true;

	std::ifstream in(RECEIVED_PATH);

	std::string line;

	while (std::getline(in, line))
	{
		int index = FindWeaponIndex(Trim(line));

		if (index >= 0) { g_received.insert(index); }
	}

	Log("received: " + std::to_string(g_received.size()) + " weapons loaded from " + std::string(RECEIVED_PATH));
}

static bool IsProtectedWeapon(int _Index)
{
	return TEST_WEAPONS[_Index].id == WEAPON_MELEE_Knife || TEST_WEAPONS[_Index].id == WEAPON_LASSO_Lasso;
}

static void SyncNow(const char* _Reason)
{
	if (!g_receivedLoaded) { LoadReceived(); }

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	int given = 0;
	int removed = 0;

	g_syncQuietUntil = GetTickCount64() + 6000;   // v5.20k: set first so removals during the sync skip the knife holster reset

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (IsProtectedWeapon(i)) { continue; }

		bool has = INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[i].id) != 0;

		if (g_received.count(i))
		{
			if (!has)
			{
				GiveWeapon(i, false);

				given++;
			}
			else
			{
				g_apGranted.insert((int)TEST_WEAPONS[i].id);
				g_pendingReclaim.erase((int)TEST_WEAPONS[i].id);
			}
		}
		else if (has)
		{
			RemoveWeaponByIndex(i);

			removed++;
		}
	}

	g_ownedKnown = false;
	g_syncQuietUntil = GetTickCount64() + 6000;

	Log(std::string("SYNC (") + _Reason + "): received=" + std::to_string(g_received.size()) + " given=" + std::to_string(given) + " removed=" + std::to_string(removed)
		+ " " + WheelDump(player));
}

static void ReceivedCommand(const std::string& _Args)
{
	if (!g_receivedLoaded) { LoadReceived(); }

	std::string args = Trim(_Args);

	if (args == "list")
	{
		std::string text = "received list:";

		for (int i : g_received) { text += std::string(" [") + TEST_WEAPONS[i].name + "]"; }

		Log(text);

		return;
	}

	if (args == "clear")
	{
		g_received.clear();

		SaveReceived();

		Log("received: cleared");

		return;
	}

	bool add = args.rfind("add ", 0) == 0;
	bool remove = args.rfind("remove ", 0) == 0;

	if (!add && !remove)
	{
		Log("received: use  received add|remove <weapon>,  received list,  received clear");

		return;
	}

	int index = FindWeaponIndex(Trim(args.substr(add ? 4 : 7)));

	if (index < 0 || IsProtectedWeapon(index))
	{
		Log("received: no weapon matches '" + args + "'");

		return;
	}

	if (add)
	{
		g_received.insert(index);

		SaveReceived();

		if (!INVENTORY::ACTOR_HAS_WEAPON(ACTOR::GET_PLAYER_ACTOR(-1), TEST_WEAPONS[index].id)) { GiveWeapon(index, false); }
		else { g_apGranted.insert((int)TEST_WEAPONS[index].id); }

		Log(std::string("received: added ") + TEST_WEAPONS[index].name);
	}
	else
	{
		g_received.erase(index);

		SaveReceived();

		RemoveWeaponByIndex(index);

		Log(std::string("received: removed ") + TEST_WEAPONS[index].name);
	}
}

static void SyncTick(ULONGLONG _Now)
{
	int state = GAME::GET_GAME_STATE();

	if (g_syncPrevState == 5 && state == 3 && g_syncOn)
	{
		g_syncAt = _Now + 3000;
		g_syncGiveUp = _Now + 90000;

		Log("sync: load finished, sync scheduled");
	}

	g_syncPrevState = state;

	if (!g_syncOn || g_syncAt == 0 || _Now < g_syncAt)
	{
		return;
	}

	bool safe = state == 3 && !CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING() && ACTOR::IS_PLAYER_CONTROLLABLE(-1)
		&& !HEALTH::IS_ACTOR_DEAD(ACTOR::GET_PLAYER_ACTOR(-1));

	if (safe)
	{
		SyncNow("after load");

		g_syncAt = 0;
	}
	else
	{
		// v8.2 (tester): the sync used to give up after 90 s. The opening of a new game (Blackwater, the train) is longer than
		// that, so the starting gun and every gun received so far only turned up after the next load. It now keeps waiting.
		if (g_syncGiveUp != 0 && _Now > g_syncGiveUp) { Log("sync: still waiting for a safe moment"); g_syncGiveUp = 0; }

		g_syncAt = _Now + 1000;
	}
}

// ---------------------------------------------------------------------------------------------
// v5.20 brawl trap: "brawl [brute|undertaker|preacher|miner|zombie]". John gets drunk for 3 s, a melee-only enemy is spawned
// next to him and set on him, and the enemy is removed again after 7 s. The shove tracker logs ragdoll and health lost.
// ---------------------------------------------------------------------------------------------
static Actor g_brawlActor = -1;
static ULONGLONG g_brawlDespawnAt = 0;

static void BrawlCommand(const std::string& _Args)
{
	std::string key = Lower(Trim(_Args));

	ActorModel model = ACTOR_GANG_DRUNKNDIRTY_Hard01;

	if (key == "undertaker") { model = ACTOR_CAUCASIAN_MALE_Undertaker01; }
	else if (key == "preacher") { model = ACTOR_CAUCASIAN_MALE_Preacher01; }
	else if (key == "miner") { model = ACTOR_GANG_CRAZYMINER_Hard01; }
	else if (key == "zombie") { model = ACTOR_UN_ZOMBIE_Bruiser_01; }

	STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

	ULONGLONG start = GetTickCount64();

	while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 3000)
	{
		ScriptWait(0);
	}

	if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0))
	{
		Log("brawl: model " + std::to_string((int)model) + " (" + key + ") did not load");

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Vector3 position = ACTOR::GET_POSITION(player);

	float angle = (float)(std::rand() % 628) / 100.0f;

	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	std::string objectName = "ap_trap_brawl_" + std::to_string(g_spawnCounter++);

	Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), model, Vector2(position.x + std::cos(angle) * 3.0f, position.y + 1.0f), position.z + std::sin(angle) * 3.0f, Vector2(), 0.0f);

	if ((int)actor <= 0)
	{
		Log("brawl: spawn FAILED, id " + std::to_string((int)actor));

		return;
	}

	g_spawned.push_back({ actor, GetTickCount64() });

	// v5.20k: the brute spawned with a gun and shot John (80 -> 22 health). Strip every weapon so only fists are left.
	INVENTORY::DELETE_ALL_WEAPONS_FROM_ACTOR(actor);

	g_brawlActor = actor;
	g_brawlDespawnAt = GetTickCount64() + 7000;

	HEALTH::SET_ACTOR_DRUNK(player, true);

	g_drunkUntil = GetTickCount64() + 3000;

	g_shoveHealth0 = HEALTH::GET_ACTOR_HEALTH(player);
	g_shoveRagdoll = false;
	g_shoveSafe = false;
	g_shoveUntil = GetTickCount64() + 7000;

	AI_MEMORY::MEMORY_CONSIDER_AS_ENEMY(actor, player);
	AI_MEMORY::MEMORY_ATTACK_ON_SIGHT(actor, player);
	TASKS::TASK_MELEE_ATTACK(actor, player, 0);

	Log("brawl: " + (key.empty() ? std::string("brute") : key) + " spawned, actor " + std::to_string((int)actor) + " faction " + std::to_string(FACTION::GET_ACTOR_FACTION(actor)) + ", health before=" + std::to_string(g_shoveHealth0));

	Say("Brawl!");
}

static void BrawlTick(ULONGLONG _Now)
{
	if (g_brawlActor < 0)
	{
		return;
	}

	// v5.20k: safety, the brawler leaves early when John is low (a trap should hurt, not kill).
	bool low = HEALTH::GET_ACTOR_HEALTH(ACTOR::GET_PLAYER_ACTOR(-1)) < 35.0f;

	if (_Now < g_brawlDespawnAt && !low)
	{
		return;
	}

	if (ENTITY::IS_ACTOR_VALID(g_brawlActor)) { OBJECT::DESTROY_ACTOR(g_brawlActor); }

	Log("brawl: enemy " + std::to_string((int)g_brawlActor) + " removed");

	g_brawlActor = -1;
}

// ---------------------------------------------------------------------------------------------
// v5.20 more traps (all untested):
//   slowmo [seconds] [scale]       REDHOOK::SET_TIME_SCALE for a while (default 6 s at 0.35), then back to 1.0
//   storm [seconds]                stormy weather with rain and lightning for a while (default 120 s), then the old weather
//   stampede [sheep|goat|pig|chicken] [count]   a herd (default 8) spawns around John and follows him; removed after 45 s
//   outofbullets                   empties the ammo of every owned gun and of every ammo type
//   (the posse of lawmen is "gangattack lawmen [count]"; "gangattack zombie" tests the Undead Nightmare zombie models)
// ---------------------------------------------------------------------------------------------
static ULONGLONG g_slowUntil = 0;
static ULONGLONG g_stormUntil = 0;
static Weather g_stormPrevWeather = WEATHER_CLEAR;
static ULONGLONG g_herdDespawnAt = 0;
static std::vector<Actor> g_herd;

static void SlowmoCommand(const std::string& _Args)
{
	float seconds = 6.0f;
	float scale = 0.35f;

	std::string args = Trim(_Args);

	if (!args.empty())
	{
		size_t space = args.find(' ');

		seconds = (float)std::atof(args.substr(0, space).c_str());

		if (space != std::string::npos) { scale = (float)std::atof(Trim(args.substr(space + 1)).c_str()); }
	}

	if (seconds <= 0.0f) { seconds = 6.0f; }
	if (scale <= 0.05f || scale > 1.0f) { scale = 0.35f; }

	REDHOOK::SET_TIME_SCALE(scale);

	g_slowUntil = GetTickCount64() + (ULONGLONG)(seconds * 1000.0f);

	Log("slowmo: time scale " + std::to_string(scale) + " for " + std::to_string(seconds) + " s, reads back " + std::to_string(REDHOOK::GET_TIME_SCALE()));

	// v6.2: no second message here, the trap warning already said it (tester: every trap showed two)
}

static void StormCommand(const std::string& _Args)
{
	int seconds = std::atoi(Trim(_Args).c_str());

	if (seconds <= 0) { seconds = 120; }

	if (g_stormUntil == 0) { g_stormPrevWeather = WEATHER::GET_WEATHER(); }

	WEATHER::SET_WEATHER(WEATHER_STORMY, 5.0f);
	WEATHER::SET_RAIN_AMOUNT(1.0f);
	WEATHER::SET_LIGHTNING_AMOUNT(1.0f);

	g_stormUntil = GetTickCount64() + (ULONGLONG)seconds * 1000;

	Log("storm: stormy weather for " + std::to_string(seconds) + " s, previous weather " + std::to_string((int)g_stormPrevWeather) + ", now " + std::to_string((int)WEATHER::GET_WEATHER()));
}

// v6.2 lightning storm trap: three lightning strikes hit the ground 5-12 m from John (flash, thunder and a blast where it lands:
// close enough to hurt if he does not move, not on top of him). No weather change: the storm arrived far too late.
static std::vector<ULONGLONG> g_strikes;

static void LightningCommand()
{
	// v6.2: strikes only. The stormy weather took far too long to roll in (tester), so the weather is left alone.
	ULONGLONG now = GetTickCount64();

	g_strikes = { now + 1500, now + 4500 + (ULONGLONG)(std::rand() % 1500), now + 8500 + (ULONGLONG)(std::rand() % 2000) };

	Log("lightning: 3 strikes queued");
}

// ---------------------------------------------------------------------------------------------
// v6.5: Duel trap ("A Challenger Approaches..."). A gunman spawns and the game's own dueling minigame starts, launched the way
// the game's random duel challenges and the poker cheat duel launch it:
//   LAUNCH_NEW_SCRIPT_WITH_ARGS("content/Mini_Games/Dueling/Dueling", args, 32, 0)
// with 32 four-byte argument slots (from poker01.c / beat_duel_rude.c; offsets there are in bytes):
//   [0] player actor   [2] opponent actor   [4..6] player position   [7..9] opponent position   [10] "Duel_StayOut" volume
//   [17] 100 (the poker duel; random challenges use 50 + 15 per duel won, up to 150)   [20] difficulty 0..2   [21] -2 (none)
// The minigame counts a won duel in stat 451 itself, so the minigame tracker sends the next "Duels: Win N". Losing kills John,
// so DeathLink goes out like any other death (user choice). Experimental: "duelprobe" runs it without the trap warning, and every
// step is logged.
// ---------------------------------------------------------------------------------------------
static const char* DUEL_SCRIPT = "content/Mini_Games/Dueling/Dueling";
static int g_duelState = 0;            // 0 idle, 1 waiting for the script to stream, 2 duel running
static Actor g_duelOpponent = 0;
static int g_duelScript = 0;
static ULONGLONG g_duelStateAt = 0;

static void DuelCleanup(const std::string& _Why)
{
	Log("duel: " + _Why);

	g_duelState = 0;
	g_duelScript = 0;

	if (g_duelOpponent != 0) { g_spawned.push_back({ g_duelOpponent, GetTickCount64() }); }   // removed later with the other spawns

	g_duelOpponent = 0;

	AUDIO::AUDIO_MUSIC_RELEASE_CONTROL(0, 0);   // back to the game's own music
}

// v6.5d: duel music. Setting a mood alone played nothing (test 2026-11-05): the game's duel challenges first force one of the
// region songs (FTR_ = New Austin, MEX_ = Mexico, NRT_ = West Elizabeth) and then switch its mood. Same here.
static void DuelMusic()
{
	static const char* SONGS[] = { "FTR_SONG_02", "FTR_SONG_03", "FTR_SONG_07", "MEX_SONG_01", "MEX_SONG_03", "NRT_SONG_04" };

	AUDIO::AUDIO_MUSIC_FORCE_TRACK(SONGS[std::rand() % 6], "SUSPENSE_LOW", 0, 500, -1, -1.0f, 0);
	AUDIO::AUDIO_MUSIC_SET_MOOD("SUSPENSE_LOW", 0, -1, -1);
}

// v6.5d: on foot = not on a horse, not on a wagon or other vehicle (test: a duel started on a wagon and "freaked out")
static bool OnFoot()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	return !RIDING::IS_ACTOR_RIDING(player) && !RIDING::IS_ACTOR_MOUNTED(player) && !VEHICLES::IS_ACTOR_RIDING_VEHICLE(player);
}

static bool g_duelWaitFoot = false;   // the warning was shown, but John got onto a horse or wagon before the duel: wait

static void DuelCommand()
{
	if (g_duelState != 0) { Log("duel: already running"); return; }

	if (!OnFoot())
	{
		if (!g_duelWaitFoot) { Log("duel: John is riding, waiting until he is on foot"); }

		g_duelWaitFoot = true;
		return;
	}

	g_duelWaitFoot = false;

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);
	Vector3 position = ACTOR::GET_POSITION(player);

	// v6.5c: a gunslinger, not a gang member (test: a town guard shot the gang challenger before the duel started)
	static const ActorModel GUNSLINGERS[] = { ACTOR_CAUCASIAN_MALE_Gunslinger04, ACTOR_CAUCASIAN_MALE_Gunslinger05,
		ACTOR_CAUCASIAN_MALE_Gunslinger06, ACTOR_CAUCASIAN_MALE_Gunslinger07, ACTOR_CAUCASIAN_MALE_Gunslinger08,
		ACTOR_CAUCASIAN_MALE_Gunslinger09, ACTOR_CAUCASIAN_MALE_Gunslinger10, ACTOR_HISPANIC_MALE_Gunslinger02,
		ACTOR_HISPANIC_MALE_Gunslinger03, ACTOR_HISPANIC_MALE_Gunslinger04, ACTOR_HISPANIC_MALE_Gunslinger05 };
	ActorModel model = GUNSLINGERS[std::rand() % (sizeof(GUNSLINGERS) / sizeof(GUNSLINGERS[0]))];

	STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

	ULONGLONG start = GetTickCount64();

	while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 3000) { ScriptWait(0); }

	if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0)) { Log("duel: model did not load"); return; }

	// about 12 m away on the ground (a spot John stood on if there is one)
	float x, y, z;

	Around(position, (float)(std::rand() % 628) / 100.0f, 12.0f, x, y, z);
	GroundSpot(position, 9.0f, 16.0f, x, y, z, 2.5f);   // v6.5c: level with John (test: one spawned off a cliff)

	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");
	std::string objectName = "ap_trap_duel_" + std::to_string(g_spawnCounter++);

	g_duelOpponent = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), model, Vector2(x, y + 1.0f), z, Vector2(), 0.0f);

	if ((int)g_duelOpponent <= 0) { g_duelOpponent = 0; Log("duel: spawn FAILED"); return; }

	INVENTORY::GIVE_WEAPON_TO_ACTOR(g_duelOpponent, WEAPON_REVOLVER_Cattleman, 1, false, false);

	Invoke<0x11E57A92, void>(DUEL_SCRIPT);   // SCRIPT::STREAMING_REQUEST_SCRIPT

	g_duelState = 1;
	g_duelStateAt = GetTickCount64();

	DuelMusic();

	Log("duel: challenger model " + std::to_string((int)model) + " actor " + std::to_string((int)g_duelOpponent)
		+ ", requesting the dueling script");
}

static void DuelTick(ULONGLONG _Now)
{
	if (g_duelWaitFoot && g_duelState == 0 && OnFoot() && SafeToDeliver()) { DuelCommand(); return; }

	if (g_duelState == 0) { return; }

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	if (g_duelState == 1)
	{
		if (!HEALTH::IS_ACTOR_ALIVE(g_duelOpponent)) { DuelCleanup("challenger died before the duel"); return; }

		// v6.5b: the game's scripts launch the duel without requesting it first (test 1: STREAMING_IS_SCRIPT_LOADED never said
		// yes). Every 0.7 s one launch attempt, cycling through path spellings, each logged; up to 12 attempts.
		static const char* PATHS[] = { "content/Mini_Games/Dueling/Dueling", "$/content/Mini_Games/Dueling/Dueling",
			"content/mini_games/dueling/dueling", "Dueling" };
		static ULONGLONG s_nextTry = 0;
		static int s_tries = 0;

		if (_Now < s_nextTry) { return; }

		if (_Now < g_duelStateAt + 100) { s_tries = 0; }   // a new duel

		if (s_tries >= 12) { s_tries = 0; DuelCleanup("the dueling script would not launch (12 tries, see above)"); return; }

		const char* path = PATHS[s_tries % 4];

		s_tries++;
		s_nextTry = _Now + 700;

		Invoke<0x11E57A92, void>(path);   // SCRIPT::STREAMING_REQUEST_SCRIPT (harmless if not needed)

		int loaded = Invoke<0xB5B4AEAD, int>(path);   // SCRIPT::STREAMING_IS_SCRIPT_LOADED

		Vector3 me = ACTOR::GET_POSITION(player);
		Vector3 him = ACTOR::GET_POSITION(g_duelOpponent);

		// heading from the challenger towards John, degrees about the up axis (only orients the stay-out box)
		float heading = std::atan2(me.x - him.x, me.z - him.z) * 57.29578f;

		static Layout s_duelLayout = 0;

		if (s_duelLayout == 0) { s_duelLayout = OBJECT::CREATE_LAYOUT("ap_duel_layout"); }

		static int s_volume = 0;

		if (s_volume == 0) { s_volume = Invoke<0xA17311E4, int>(s_duelLayout, "Duel_StayOut", 2, him.x, him.y, him.z, 0.0f, heading, 0.0f, 10.0f, 10.0f, 15.0f); }

		int duelWins = (int)StatGet(451);
		int args[32] = { 0 };

		args[0] = (int)player;
		args[2] = (int)g_duelOpponent;
		std::memcpy(&args[4], &me, sizeof(float) * 3);
		std::memcpy(&args[7], &him, sizeof(float) * 3);
		args[10] = s_volume;
		args[17] = (std::min)(150, 50 + 15 * duelWins);
		args[20] = duelWins <= 1 ? 0 : duelWins <= 3 ? 1 : 2;
		args[21] = -2;

		g_duelScript = Invoke<0xA602F586, int>(path, args, 32, 0);   // SCRIPT::LAUNCH_NEW_SCRIPT_WITH_ARGS

		bool valid = g_duelScript != 0 && CORE::IS_SCRIPT_VALID(g_duelScript);

		Log("duel: try " + std::to_string(s_tries) + " '" + path + "' loaded=" + std::to_string(loaded) + " -> script id "
			+ std::to_string(g_duelScript) + (valid ? " RUNNING" : " not valid") + " (layout " + std::to_string((int)s_duelLayout)
			+ ", volume " + std::to_string(s_volume) + ", wins " + std::to_string(duelWins) + ", difficulty " + std::to_string(args[20]) + ")");

		if (!valid) { return; }

		s_tries = 0;
		s_volume = 0;   // the next duel gets its own box
		g_duelState = 2;
		g_duelStateAt = _Now;
		return;
	}

	if (g_duelState == 2 && !CORE::IS_SCRIPT_VALID(g_duelScript))
	{
		int result = DECORATOR::DECOR_GET_INT((Object)player, "iDuelResult");

		DuelCleanup("finished after " + std::to_string((_Now - g_duelStateAt) / 1000) + " s, iDuelResult " + std::to_string(result)
			+ ", John " + (HEALTH::IS_ACTOR_ALIVE(player) ? "alive" : "dead") + ", duels won stat " + std::to_string((int)StatGet(451)));
	}
}

static void LightningTick(ULONGLONG _Now)
{
	while (!g_strikes.empty() && _Now >= g_strikes.front())
	{
		g_strikes.erase(g_strikes.begin());

		Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

		if ((int)player <= 0) { continue; }

		Vector3 p = ACTOR::GET_POSITION(player);
		float a = (float)(std::rand() % 628) / 100.0f;
		float d = 5.0f + (float)(std::rand() % 8);

		Vector3 blast;
		Around(p, a, d, blast.x, blast.y, blast.z);

		Vector3 sphere;
		sphere.x = 2.5f; sphere.y = 2.5f; sphere.z = 2.5f;

		WEATHER::TRIGGER_LIGHTNING_SEQUENCE();
		AUDIO::AUDIO_PLAY_DISTANT_THUNDER();
		EXPLOSION::_CREATE_EXPLOSION(&blast, "ExplosionMedium", (Actor)0, &sphere, false);

		Log("lightning: strike " + std::to_string(d) + " m from John");
	}
}

static void StampedeCommand(const std::string& _Args)
{
	std::string kind;   // v5.20k: no kind given = a random big animal
	int count = 8;

	{
		std::string args = Lower(Trim(_Args));
		size_t space = args.find(' ');
		std::string first = args.substr(0, space);

		if (!first.empty() && first.find_first_not_of("0123456789") == std::string::npos) { count = std::atoi(first.c_str()); }
		else if (!first.empty()) { kind = first; }

		if (space != std::string::npos) { count = std::atoi(Trim(args.substr(space + 1)).c_str()); }
	}

	if (count < 1) { count = 1; }
	if (count > 12) { count = 12; }

	if (kind.empty())
	{
		kind = "buffalo";   // v6.5d: the stampede is always buffalo (tester); "stampede elk" etc. still work as test commands
	}

	ActorModel model = ACTOR_ANIMAL_Sheep;

	if (kind == "buffalo") { model = ACTOR_ANIMAL_NOR_Buffalo; }
	else if (kind == "elk") { model = ACTOR_ANIMAL_NOR_Elk; }
	else if (kind == "bighorn") { model = ACTOR_ANIMAL_BigHorn; }
	else if (kind == "boar") { model = ACTOR_ANIMAL_NOR_WildBoar; }
	else if (kind == "deer") { model = ACTOR_ANIMAL_Deer; }
	else if (kind == "goat") { model = ACTOR_ANIMAL_Goat01; }
	else if (kind == "pig") { model = ACTOR_ANIMAL_Pig; }
	else if (kind == "chicken") { model = ACTOR_ANIMAL_Chicken; }

	STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

	ULONGLONG start = GetTickCount64();

	while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 3000)
	{
		ScriptWait(0);
	}

	if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0))
	{
		Log("stampede: model for '" + kind + "' did not load");

		return;
	}

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	Vector3 position = ACTOR::GET_POSITION(player);

	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	int made = 0;

	// v6.5c: the herd starts together on one side and charges at John (before it appeared all around him at 4-7 m). v7.1
	// (tester): 35-45 m was too far, now about 20 m (16-25). The start is a spot John walked over if there is one that far.
	float angle = (float)(std::rand() % 628) / 100.0f;
	float cx, cy, cz;

	Around(position, angle, 20.0f, cx, cy, cz);
	GroundSpot(position, 16.0f, 25.0f, cx, cy, cz, 12.0f);

	float hx = position.x - cx, hz = position.z - cz, len = std::sqrt(hx * hx + hz * hz);

	if (len < 1.0f) { len = 1.0f; }

	hx /= len; hz /= len;   // the direction of the charge (towards John)

	for (int i = 0; i < count; i++)
	{
		float side = ((float)(std::rand() % 1600) / 100.0f) - 8.0f;   // across the charge, -8..8 m
		float back = ((float)(std::rand() % 800) / 100.0f);           // along it, 0..8 m behind the front

		float ax = cx + (-hz) * side - hx * back;
		float az = cz + hx * side - hz * back;

		std::string objectName = "ap_trap_herd_" + std::to_string(g_spawnCounter++);

		Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, objectName.c_str(), model, Vector2(ax, cy + 1.0f), az, Vector2(), 0.0f);

		if ((int)actor <= 0) { continue; }

		g_herd.push_back(actor);

		TASKS::TASK_FOLLOW_ACTOR(actor, player);

		// v5.20k: they arrive running (a stampede) instead of strolling.
		ENTITY::SET_ACTOR_MIN_SPEED_ABSOLUTE(actor, 6.0f);

		made++;
	}

	g_herdDespawnAt = GetTickCount64() + 45000;

	Log("stampede: " + kind + " x" + std::to_string(made) + " of " + std::to_string(count) + " spawned " + std::to_string((int)len)
		+ " m away, charging at John");

	// v6.2: no second message here, the trap warning already said it (tester: every trap showed two)
}

// v5.20k: half of the emptied ammo comes back after 20 s ("You recovered some of your bullets...").
static std::map<int, float> g_obWeaponAmmo;   // weapon index -> loaded ammo before the trap
static float g_obInvAmmo[16];                 // ammo type -> reserve before the trap
static ULONGLONG g_obRestoreAt = 0;

static void OutOfBulletsCommand()
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	int emptied = 0;

	if (g_obRestoreAt == 0)   // a second trap while one is pending keeps the original amounts
	{
		g_obWeaponAmmo.clear();

		for (int i = 0; i < TEST_WEAPON_COUNT; i++)
		{
			if (INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[i].id) && (int)WEAPON::GET_AMMO_ENUM(TEST_WEAPONS[i].id) > 0)
			{
				g_obWeaponAmmo[i] = INVENTORY::ACTOR_GET_WEAPON_AMMO(player, TEST_WEAPONS[i].id);
			}
		}

		for (int type = 3; type <= 12; type++)
		{
			g_obInvAmmo[type] = INVENTORY::ACTOR_GET_INV_AMMO(player, (AmmoType)type, false);
		}
	}

	g_obRestoreAt = GetTickCount64() + 20000;

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[i].id) && (int)WEAPON::GET_AMMO_ENUM(TEST_WEAPONS[i].id) > 0)
		{
			INVENTORY::ACTOR_SET_WEAPON_AMMO(player, TEST_WEAPONS[i].id, 0.0f);

			emptied++;
		}
	}

	for (int type = 3; type <= 12; type++)
	{
		INVENTORY::ACTOR_SET_INV_AMMO(player, (AmmoType)type, 0.0f, false);
	}

	std::string text = "outofbullets: emptied " + std::to_string(emptied) + " weapons;";

	for (int i = 0; i < TEST_WEAPON_COUNT; i++)
	{
		if (INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[i].id) && (int)WEAPON::GET_AMMO_ENUM(TEST_WEAPONS[i].id) > 0)
		{
			text += std::string(" ") + TEST_WEAPONS[i].name + "=" + std::to_string(INVENTORY::ACTOR_GET_WEAPON_AMMO(player, TEST_WEAPONS[i].id));
		}
	}

	Log(text);

	// v6.2: no second message here, the trap warning already said it (tester: every trap showed two)
}

static void OutOfBulletsRestoreTick(ULONGLONG _Now)
{
	if (g_obRestoreAt == 0 || _Now < g_obRestoreAt)
	{
		return;
	}

	g_obRestoreAt = 0;

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	std::string text = "outofbullets: restored half:";

	for (const auto& entry : g_obWeaponAmmo)
	{
		if (INVENTORY::ACTOR_HAS_WEAPON(player, TEST_WEAPONS[entry.first].id))
		{
			// v5.21: a Max Ammo received during the 20 s must not be undone, so the restore only ever raises the ammo.
			float half = (std::max)(std::floor(entry.second / 2.0f), INVENTORY::ACTOR_GET_WEAPON_AMMO(player, TEST_WEAPONS[entry.first].id));

			INVENTORY::ACTOR_SET_WEAPON_AMMO(player, TEST_WEAPONS[entry.first].id, half);

			text += std::string(" ") + TEST_WEAPONS[entry.first].name + "=" + std::to_string(half);
		}
	}

	for (int type = 3; type <= 12; type++)
	{
		if (g_obInvAmmo[type] > 0.0f)
		{
			float current = INVENTORY::ACTOR_GET_INV_AMMO(player, (AmmoType)type, false);

			INVENTORY::ACTOR_SET_INV_AMMO(player, (AmmoType)type, (std::max)(current, std::floor(g_obInvAmmo[type] / 2.0f)), false);

			text += " type" + std::to_string(type) + "=" + std::to_string(std::floor(g_obInvAmmo[type] / 2.0f));
		}
	}

	Log(text);

	ApBig("You've recovered some of your bullets...", "");
}

// v5.20k "modelprobe <from> <to>": spawns each actor model id briefly, logs its species and removes it again. Used to find which
// ids are the zombie humans in this install (1204 and 1214 came out as cougars).
static void ModelProbeCommand(const std::string& _Args)
{
	int from = 0, to = 0;

	{
		char* end = nullptr;

		from = (int)std::strtol(_Args.c_str(), &end, 10);
		to = (int)std::strtol(end, nullptr, 10);
	}

	if (from <= 0 || to < from) { Log("modelprobe: use  modelprobe <from> <to>"); return; }
	if (to - from > 60) { to = from + 60; }

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);
	Vector3 position = ACTOR::GET_POSITION(player);
	Layout layout = OBJECT::FIND_NAMED_LAYOUT("PlayerLayout");

	for (int id = from; id <= to; id++)
	{
		ActorModel model = (ActorModel)id;

		STREAM::STREAMING_REQUEST_ACTOR(model, true, true);

		ULONGLONG start = GetTickCount64();

		while (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0) && GetTickCount64() < start + 400) { ScriptWait(0); }

		if (!STREAM::STREAMING_IS_ACTOR_LOADED(model, 0)) { Log("modelprobe " + std::to_string(id) + ": did not load"); continue; }

		std::string name = "ap_probe_" + std::to_string(g_spawnCounter++);

		Actor actor = OBJECT::CREATE_ACTOR_IN_LAYOUT(layout, name.c_str(), model, Vector2(position.x + 25.0f, position.y + 1.0f), position.z, Vector2(), 0.0f);

		if ((int)actor <= 0) { Log("modelprobe " + std::to_string(id) + ": spawn failed"); continue; }

		ScriptWait(0);

		Log("modelprobe " + std::to_string(id) + ": species=" + std::to_string(AI_ANIMAL::ANIMAL_ACTOR_GET_SPECIES(actor)) + " health=" + std::to_string(HEALTH::GET_ACTOR_HEALTH(actor)));

		OBJECT::DESTROY_ACTOR(actor);
	}

	Log("modelprobe: done");
}

static ULONGLONG g_passoutUntil = 0;

static void StoryLocksTick(ULONGLONG _Now);

// v7.0: fame and honor rank checks. Reaching a title sends "Fame Rank: <title>" / "Honor Rank: <title>". Cut-offs: Greenhorn 1000,
// Buckaroo 2000, Mercenary 4000 seen in play (2026-11-05); Honest Joe at exactly 1000 (2026-11-07: 880 -> 1080, the 1500 guess
// was wrong). Honor now follows the fame pattern, 1000 / 2000 / 4000 (outlaw mirrored); fame doubles, capped at 10000 by the
// game. A reload can't send one twice.
static void RankTick()
{
	if (!g_apMode || (!g_fameRanks && g_honorRanks == 0)) { return; }

	struct Rank { const char* name; float cut; };
	static const Rank FAME[] = { { "Greenhorn", 1000 }, { "Buckaroo", 2000 }, { "Mercenary", 4000 }, { "Gunslinger", 8000 }, { "Legend", 10000 } };
	static const Rank GOOD[] = { { "Honest Joe", 1000 }, { "Peacemaker", 2000 }, { "Hero", 4000 } };
	static const Rank BAD[] = { { "Rustler", -1000 }, { "Road Agent", -2000 }, { "Desperado", -4000 } };

	float fame = StatGet(3), honor = StatGet(1);

	LoadSentChecks();

	if (g_fameRanks)
	{
		for (const Rank& r : FAME)
		{
			std::string loc = std::string("Fame Rank: ") + r.name;

			if (fame >= r.cut && !g_sentChecks.count(loc)) { Log("RANK: fame " + std::to_string((int)fame) + " -> " + loc); SendCheck(loc); }
		}
	}

	if (g_honorRanks == 1)
	{
		for (const Rank& r : GOOD)
		{
			std::string loc = std::string("Honor Rank: ") + r.name;

			if (honor >= r.cut && !g_sentChecks.count(loc)) { Log("RANK: honor " + std::to_string((int)honor) + " -> " + loc); SendCheck(loc); }
		}
	}
	else if (g_honorRanks == 2)
	{
		for (const Rank& r : BAD)
		{
			std::string loc = std::string("Honor Rank: ") + r.name;

			if (honor <= r.cut && !g_sentChecks.count(loc)) { Log("RANK: honor " + std::to_string((int)honor) + " -> " + loc); SendCheck(loc); }
		}
	}
}

static void MoreTrapsTick(ULONGLONG _Now)
{
	if (g_passoutUntil != 0 && _Now >= g_passoutUntil)
	{
		Actor wakePlayer = ACTOR::GET_PLAYER_ACTOR(-1);

		g_passoutUntil = 0;

		HEALTH::SET_ACTOR_PASSED_OUT(wakePlayer, 0);
		HEALTH::SET_ACTOR_DRUNK(wakePlayer, false);

		Log("passout: timer over, woke John, is_drunk=" + std::to_string(HEALTH::IS_ACTOR_DRUNK(wakePlayer)));
	}

	OutOfBulletsRestoreTick(_Now);

	if (g_slowUntil != 0 && (_Now >= g_slowUntil || HEALTH::IS_ACTOR_DEAD(ACTOR::GET_PLAYER_ACTOR(-1))))
	{
		REDHOOK::SET_TIME_SCALE(1.0f);

		g_slowUntil = 0;

		Log("slowmo: back to normal speed, reads back " + std::to_string(REDHOOK::GET_TIME_SCALE()));
	}

	if (g_stormUntil != 0 && _Now < g_stormUntil)
	{
		// v5.20k: the first test left the weather at 1 (Fair), so scripted weather may overwrite it. Reapply every second.
		static ULONGLONG s_nextStorm = 0;

		if (_Now >= s_nextStorm)
		{
			s_nextStorm = _Now + 1000;

			WEATHER::SET_WEATHER(WEATHER_STORMY, 5.0f);
			WEATHER::SET_RAIN_AMOUNT(1.0f);
			WEATHER::SET_LIGHTNING_AMOUNT(1.0f);

			static int s_stormLogs = 0;

			if (s_stormLogs++ % 5 == 0)
			{
				Log("storm: weather reads " + std::to_string((int)WEATHER::GET_WEATHER()));
			}

			if (std::rand() % 6 == 0) { WEATHER::TRIGGER_CLOUD_LIGHTNING_SEQUENCE(); }
		}
	}

	LightningTick(_Now);
	DuelTick(_Now);
	StoryLocksTick(_Now);
	RankTick();

	if (g_stormUntil != 0 && _Now >= g_stormUntil)
	{
		WEATHER::SET_WEATHER(g_stormPrevWeather, 0.5f);
		WEATHER::SET_RAIN_AMOUNT(0.0f);
		WEATHER::SET_LIGHTNING_AMOUNT(0.0f);
		WEATHER::SET_AUTO_WIND();

		g_stormUntil = 0;

		Log("storm: over, weather set back to " + std::to_string((int)g_stormPrevWeather) + ", now " + std::to_string((int)WEATHER::GET_WEATHER()));
	}

	if (!g_herd.empty() && _Now >= g_herdDespawnAt)
	{
		for (Actor actor : g_herd)
		{
			if (ENTITY::IS_ACTOR_VALID(actor)) { OBJECT::DESTROY_ACTOR(actor); }
		}

		Log("stampede: " + std::to_string(g_herd.size()) + " animals removed");

		g_herd.clear();
	}
}

static std::set<std::string> g_apGearGranted;                       // v5.20m: gear names given through Archipelago (never removed)
static std::vector<std::pair<ULONGLONG, std::string>> g_gearRemovals;   // v5.20m: pending removals of bought gear


// =============================================================================================
// v5.23 hideouts + minigames (from the decompiled scripts)
//   Hideout cleared: each hideout script writes its own best-time stat when the last outlaw dies (pikesbasin.c: STAT_SET_VALUE
//   on 462 right after "all squads eliminated"). 459 Twin Rocks, 461 Tumbleweed, 462 Pike's Basin, 463 Gaptooth Breach,
//   464 Fort Mercer, 465 Tesoro Azul, 466 Nosalida. Any change to a positive value = cleared.
//   Minigame win: every minigame adds the winnings to its own "money won" stat on a win and subtracts on a loss
//   (armwrestling.c win branch: STAT_INCREASE 441 + 450). 424 poker hands won, 445 blackjack (session profit, per-hand TBD), 441 arm wrestling, 437 five finger fillet,
//   433 horseshoes, 429 liar's dice; 451 duels won. An increase = one win, sent as "<Game>: Win N" (count saved per run).
// =============================================================================================
struct StatCheck { int id; const char* name; };

static const StatCheck HIDEOUT_STATS[] =
{
	{ 459, "Twin Rocks" }, { 461, "Tumbleweed" }, { 462, "Pike's Basin" }, { 463, "Gaptooth Breach" },
	{ 464, "Fort Mercer" }, { 465, "Tesoro Azul" }, { 466, "Nosalida" },
};

static const StatCheck MINIGAME_STATS[] =
{
	// v5.26: poker = hands won (424, +1 per pot won, tested); 411 was session profit.
	// v6.2 fix: a comment had swallowed Arm Wrestling and Five Finger Fillet on this line, so neither was tracked. Five Finger
	// Fillet is counted from its "round won" objective instead (see FilletWin), so it is not in this table.
	// Blackjack is counted per hand in BlackjackTick (445 is only the session profit, settled when you leave the table).
	{ 424, "Poker" }, { 441, "Arm Wrestling" },
	{ 433, "Horseshoes" }, { 429, "Liar's Dice" }, { 451, "Duels" },
};

static std::map<int, float> g_statPrev;
static ULONGLONG g_statChecksStableAt = 0;
static bool OutfitGive(const std::string& _Name);
static void ShopOutfitsCheck();
static ULONGLONG g_outfitTakeAt = 0;   // v6.4: take back a shop-bought outfit 1.5 s after the purchase

static void StatChecksTick(ULONGLONG _Now)
{
	static bool s_outfitsApplied = false;

	if (GAME::GET_GAME_STATE() != 3) { g_statChecksStableAt = _Now + 4000; g_statPrev.clear(); s_outfitsApplied = false; return; }

	bool stable = _Now >= g_statChecksStableAt;

	// v5.25: received outfits are given again after every load (an older save would not have them)
	if (stable && !s_outfitsApplied && g_apMode)
	{
		s_outfitsApplied = true;

		ProgressLoad();

		for (const auto& kv : g_progress)
		{
			if (kv.first.rfind("outfit:", 0) == 0 && kv.second > 0) { OutfitGive(kv.first.substr(7)); }
		}

		ShopOutfitsCheck();
	}

	if (g_outfitTakeAt != 0 && _Now >= g_outfitTakeAt && stable) { g_outfitTakeAt = 0; ShopOutfitsCheck(); }

	static ULONGLONG s_outfitScan = 0;

	if (stable && _Now >= s_outfitScan) { s_outfitScan = _Now + 10000; ShopOutfitsCheck(); }

	for (const StatCheck& h : HIDEOUT_STATS)
	{
		float v = StatGet(h.id);
		auto it = g_statPrev.find(h.id);

		if (stable && it != g_statPrev.end() && v != it->second && v > 0.0f)
		{
			Log(std::string("HIDEOUT CLEARED: ") + h.name + " (stat " + std::to_string(h.id) + " " + std::to_string(it->second) + " -> " + std::to_string(v) + ")");

			SendCheck(std::string(h.name) + " Hideout: Cleared");
		}

		g_statPrev[h.id] = v;
	}

	// Beta: fame / honor milestones every 500 points (honor counts either way, good or bad). Sent once each.
	// v6.1 beta 2: turned off (not reliable enough yet); kMilestones = true brings them back.
	static const bool kMilestones = false;
	if (stable && kMilestones)
	{
		float fame = StatGet(3);
		float honor = std::fabs(StatGet(1));

		static std::set<std::string> s_tried;   // SendCheck dedups too, this just keeps the log quiet

		for (int k = 1; k <= 10; k++)
		{
			std::string f = "Fame Milestone " + std::to_string(k);
			std::string h = "Honor Milestone " + std::to_string(k);

			if (fame >= 500.0f * k && !s_tried.count(f)) { s_tried.insert(f); SendCheck(f); }
			if (honor >= 500.0f * k && !s_tried.count(h)) { s_tried.insert(h); SendCheck(h); }
		}
	}

	// v7.0: arm wrestling losses. 441 is money won at arm wrestling, but a lost match moves it too (test 2026-11-05: a win and
	// then a loss sent Win 1 and Win 2). armwrestling.c adds 1 to stat 443 (matches lost) on a loss, so a 441 move in the same
	// second as a 443 move is a loss and is skipped.
	float awLost = StatGet(443);
	auto awPrev = g_statPrev.find(443);
	bool awLostNow = awPrev != g_statPrev.end() && awLost > awPrev->second + 0.01f;

	g_statPrev[443] = awLost;

	for (const StatCheck& m : MINIGAME_STATS)
	{
		float v = StatGet(m.id);
		auto it = g_statPrev.find(m.id);

		if (m.id == 441 && awLostNow && it != g_statPrev.end() && v > it->second + 0.01f)
		{
			Log("MINIGAME: Arm Wrestling match lost (stat 443 " + std::to_string((int)awLost) + "), not a win");
		}
		else if (stable && it != g_statPrev.end() && v > it->second + 0.01f)
		{
			// v6.2: send the first "<game>: Win N" not sent yet (a separate win counter could fall behind the sent checks after a
			// reload, and then a new win re-sent "Win 1": seen with Duels).
			Log(std::string("MINIGAME WIN: ") + m.name + " (stat " + std::to_string(m.id) + " " + std::to_string(it->second) + " -> " + std::to_string(v) + ")");

			SendNextWin(m.name);
		}

		g_statPrev[m.id] = v;
	}
}


// v5.25 outfits. Outfit table Global_42265: entry n starts at 4-byte index 42265 + 2 + 18*n; +0 = index, +2 = flags,
// +8..+15 = internal name ("social", "rancher", ...). Owning an outfit = flag bits 2 (discovered) and 4 (wearable): the
// Gentleman's Attire went from flags 9 to 15 when it was bought (tested). The pause menu shows it with
// SATCHEL_SET_OUTFIT_STATE(hash("out_" + name), 3), which we call too so it shows at once.
static int OutfitIndexByName(const std::string& _Name, uintptr_t _Base)
{
	for (int n = 0; n < 30; n++)
	{
		char label[33] = {};

		std::memcpy(label, (const void*)(_Base + (uintptr_t)(42265 + 2 + 18 * n + 8) * 4), 32);

		if (Lower(label) == Lower(_Name)) { return n; }
	}

	return -1;
}

// v6.4: outfits are items. Only outfits received from Archipelago may be owned: any other outfit from the item pool that shows
// up as owned (bought in a shop, given by the game, left from a test) is taken away again (user rule 2026-11-05). Not touched:
// John's own clothes (entry 0), Gentleman's Attire (every PC copy has it) and the three story uniforms (not in the pool).
// "Received" = any "Outfit: ..." line in the client's item list (also outfits received before the progress file kept them).
static bool g_outfitItems = false;   // option outfits on (from the client); off = vanilla, never taken
static const std::map<std::string, std::string> OUTFIT_INTERNAL = {
	{ "Gentleman's Attire", "social" }, { "Deadly Assassin Outfit", "gun" }, { "Elegant Suit", "suit" }, { "Walton's Gang Outfit", "dnd" },
	{ "Bollard Twins Outfit", "rustler" }, { "Treasure Hunter Outfit", "treasur" }, { "Bandito Outfit", "bandito" },
	{ "Reyes' Rebels Outfit", "rebel" }, { "U.S. Army Uniform", "military" }, { "U.S. Marshal Uniform", "uslaw" },
	{ "Legend of the West", "legend" }, { "Bureau Uniform", "fbi" }, { "Duster Coat", "duster" }, { "Mexican Poncho", "poncho" },
	{ "Rancher Outfit", "rancher" }, { "Expert Hunter Outfit", "mount" }, { "Savvy Merchant Outfit", "bruise" },
};
static const char* POOL_OUTFITS[] = { "gun", "suit", "dnd", "rustler", "treasur", "bandito", "rebel", "legend", "duster", "poncho",
	"rancher", "mount", "bruise" };   // not the law uniforms (Jack only, see below)
// v7.0 note: medium_update_thread (Function_68) gives the Duster Coat back, with a pop-up, whenever it isn't wearable and
// Global_21369.f_244 == 5 (reached around Mexico). The APWorld places the Duster early so it normally arrives before that.
static const std::set<std::string> SHOP_OUTFITS = { "Shop - Elegant Suit" };   // buying these hands the outfit over
static std::set<std::string> g_receivedOutfits;   // internal names
static bool g_outfitListRead = false;              // the client's item list was read at least once this session

static bool OutfitTake(const std::string& _Name)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { return false; }

	int n = OutfitIndexByName(Trim(_Name), base);

	if (n < 0) { Log("outfittake: no outfit named '" + _Name + "'"); return false; }

	int* flags = (int*)(base + (uintptr_t)(42265 + 2 + 18 * n + 2) * 4);
	int before = *flags;

	if ((before & 4) == 0) { return false; }

	*flags = before & ~(2 | 4);

	Invoke<0x0A87A573, void>(NameHash("out_" + Lower(Trim(_Name))), 0);   // SHOP::SATCHEL_SET_OUTFIT_STATE (0 = not owned)

	Log("outfittake: " + _Name + " (entry " + std::to_string(n) + ") flags " + std::to_string(before) + " -> " + std::to_string(*flags));

	return true;
}

// v7.0: the law uniforms (uslaw, military, fbi) are not items. The base game has no John models for them and its outfit
// script refuses the swap ("John cannot switch to US Marshal, Military, or Bureau outfits"); only a mod that replaces game
// files adds both. Tried in Beta 3.0 and dropped: re-unlocking them for the pause menu and swapping through Global_42826.

// owned but not received: take it back (after every load, 1.5 s after a shop purchase, and every 10 s in free roam)
static void ShopOutfitsCheck()
{
	if (!g_outfitItems || !g_apMode || !g_outfitListRead) { return; }

	bool taken = false;

	for (const char* name : POOL_OUTFITS)
	{
		if (g_receivedOutfits.count(name) || ProgressGet(std::string("outfit:") + name) > 0) { continue; }

		if (OutfitTake(name)) { taken = true; }
	}

	if (taken) { ApSay("That outfit isn't yours to keep."); }
}

static bool OutfitGive(const std::string& _Name)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { Log("outfitgive: no global pointer"); return false; }

	int n = OutfitIndexByName(Trim(_Name), base);

	if (n < 0) { Log("outfitgive: no outfit named '" + _Name + "'"); return false; }

	int* flags = (int*)(base + (uintptr_t)(42265 + 2 + 18 * n + 2) * 4);
	int before = *flags;

	*flags = before | 2 | 4;

	Invoke<0x0A87A573, void>(NameHash("out_" + Lower(Trim(_Name))), 3);   // SHOP::SATCHEL_SET_OUTFIT_STATE

	// v6.4: only log a change (it is re-applied after every load)
	if (*flags != before) { Log("outfitgive: " + _Name + " (entry " + std::to_string(n) + ") flags " + std::to_string(before) + " -> " + std::to_string(*flags)); }

	return true;
}

// v5.23 "outfitdump": raw dump of the outfit table (Global_42265, 30 outfits). Printable text runs are shown, so the layout
// (where each outfit's name and flags sit) can be found from the outfits you own.
static void OutfitDump()
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { Log("outfitdump: no global pointer"); return; }

	const int COUNT = 30 * 9 * 2 + 64;
	std::string line;

	for (int i = 0; i < COUNT; i++)
	{
		int v;

		std::memcpy(&v, (const void*)(base + (uintptr_t)(42265 + i) * 4), 4);

		std::string text;

		for (int b = 0; b < 4; b++)
		{
			char c = (char)((v >> (8 * b)) & 0xFF);

			text += (c >= 32 && c < 127) ? c : '.';
		}

		char buf[64];

		std::snprintf(buf, sizeof(buf), " %d:%08X'%s'", i, (unsigned int)v, text.c_str());

		line += buf;

		if (i % 8 == 7) { Log("outfitdump:" + line); line.clear(); }
	}

	if (!line.empty()) { Log("outfitdump:" + line); }

	ApSay("Outfit table written to the log");
}

// v5.20m: random encounters (sn_btin, "unique world events encountered"). Once per second, only in normal play.
// v6.2 blackjack, per hand (found with the tester, hand by hand): sn_bjh (448) = hands played, +1 the moment the cards are dealt;
// sn_hlab (447) = hands lost, +1 when a hand is lost. So when the next hand is dealt, or the table is left, the previous hand was a
// win if "hands lost" did not move while it was played. (A push is not a loss, so it counts as a win too; not tested yet.)

static void BlackjackTick()
{
	static ULONGLONG s_next = 0;
	static long long s_hands = -1, s_lostAtDeal = 0;
	static bool s_inHand = false;
	static ULONGLONG s_offTableSince = 0;

	ULONGLONG now = GetTickCount64();

	if (now < s_next) { return; }

	s_next = now + 250;

	if (GAME::GET_GAME_STATE() != 3) { s_hands = -1; s_inHand = false; return; }   // a load: start over, nothing is guessed

	long long hands = (long long)(StatGet(448) + 0.5f);
	long long lost = (long long)(StatGet(447) + 0.5f);

	if (s_hands < 0 || hands < s_hands) { s_hands = hands; s_lostAtDeal = lost; s_inHand = false; return; }

	if (hands > s_hands)                                    // new cards dealt: settle the hand before it
	{
		if (s_inHand)
		{
			if (lost == s_lostAtDeal) { SendNextWin("Blackjack"); }
			else { Log("blackjack: hand lost"); }
		}

		s_hands = hands;
		s_lostAtDeal = lost;
		s_inHand = true;
		s_offTableSince = 0;

		Log("blackjack: hand " + std::to_string(hands) + " dealt (hands lost so far " + std::to_string(lost) + ")");

		return;
	}

	// left the table: blackjack is not a "running minigame" to the game, so leaving is seen from the session stats it settles
	// when you get up (410 sessions played, 445/450 money won, 446 best session). If none of them moves (a session that broke even),
	// the last hand is simply settled when the next hand is dealt.
	{
		static float s_session[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
		static const int IDS[4] = { 410, 445, 446, 450 };
		bool changed = false;

		for (int k = 0; k < 4; k++)
		{
			float v = StatGet(IDS[k]);

			if (s_session[k] >= -0.5f && std::fabs(v - s_session[k]) > 0.01f) { changed = true; }

			s_session[k] = v;
		}

		if (changed && s_inHand)
		{
			if (lost == s_lostAtDeal) { SendNextWin("Blackjack"); }
			else { Log("blackjack: last hand lost"); }

			s_inHand = false;

			Log("blackjack: left the table");
		}
	}
	(void)s_offTableSince;
}

// v6.2 bounties: completed wanted-poster bounties (sn_bhd 358 = brought in dead, sn_bha 359 = alive; event_bountyhunter adds 1
// when a bounty is turned in). Sent as "Bounty 1", "Bounty 2", ... in the order you complete them. Baseline = the save's count
// when the seed starts, and a high-water mark so a reload never counts the same bounty twice.
static void BountyTick()
{
	static ULONGLONG s_next = 0;

	ULONGLONG now = GetTickCount64();

	if (now < s_next) { return; }

	s_next = now + 1000;

	if (GAME::GET_GAME_STATE() != 3 || now < g_syncQuietUntil) { return; }

	float dead = StatGet(358), alive = StatGet(359);

	if (dead < 0.0f || alive < 0.0f) { return; }

	long long value = (long long)(dead + alive + 0.5f);
	long long high = ProgressHas("bty_high") ? ProgressGet("bty_high") : -1;

	if (high < 0)
	{
		ProgressSet("bty_base", value);
		ProgressSet("bty_high", value);

		Log("bounties: baseline set to " + std::to_string(value));

		return;
	}

	// v8.3 Bounty License: without it a turned-in bounty is not sent. It is not lost either: the count is left where it was,
	// so every bounty finished in the meantime is sent the moment the license arrives.
	if (value > high && g_bountyLicenseOn && !g_bountyLicenseReceived)
	{
		static long long s_reminded = -1;

		if (s_reminded != value)
		{
			s_reminded = value;

			Log("bounties: " + std::to_string(value - high) + " turned in without the Bounty License, held until it arrives");

			ApBig("Bounty License needed", "This bounty's check is held until you receive it");
			ApSound("HUD_FAILED_DELAY_MASTER");
		}

		return;
	}

	if (value > high)
	{
		for (long long n = high + 1; n <= value; n++)
		{
			long long number = n - ProgressGet("bty_base");

			if (number <= g_bountyChecks) { SendCheck("Bounty " + std::to_string(number)); }
			else { Log("bounty " + std::to_string(number) + " turned in (past this seed's " + std::to_string(g_bountyChecks) + " checks)"); }
		}

		ProgressSet("bty_high", value);
	}
}

static void EncounterTick()
{
	// v6.1 beta 2: turned off. sn_btin counts every world event, not only unique encounters like rescues.
	static const bool kEncounters = false;
	if (!kEncounters) { return; }

	static ULONGLONG s_next = 0;

	ULONGLONG now = GetTickCount64();

	if (now < s_next) { return; }

	s_next = now + 1000;

	if (GAME::GET_GAME_STATE() != 3 || GetTickCount64() < g_syncQuietUntil) { return; }

	float raw = StatGet(408);

	if (raw < 0.0f) { return; }

	long long value = (long long)(raw + 0.5f);
	long long high = ProgressHas("enc_high") ? ProgressGet("enc_high") : -1;

	if (high < 0)
	{
		ProgressSet("enc_base", value);
		ProgressSet("enc_high", value);

		Log("encounters: baseline set to " + std::to_string(value) + " (existing encounters in this save do not count)");

		return;
	}

	if (value > high)
	{
		for (long long n = high + 1; n <= value; n++)
		{
			SendCheck("Random Encounter " + std::to_string(n - ProgressGet("enc_base")));
		}

		ProgressSet("enc_high", value);
	}
}

// "shopdump": logs handle, price, quantity and blocked flag of every shop slot (find the slot of each item).
static void ShopDump()
{
	for (int i = 0; i < SHOP_WATCH_HANDLES; i++)
	{
		Log("shopdump: handle " + std::to_string(i) + " price " + std::to_string(SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(i)) + " qty "
			+ std::to_string(SHOP::SHOP_GET_ITEM_QUANTITY(i)) + " blocked " + std::to_string(SHOP::SHOP_IS_ITEM_BLOCKED(i)));
	}
}

static void GearRemovalTick()
{
	for (size_t k = 0; k < g_gearRemovals.size();)
	{
		if (GetTickCount64() >= g_gearRemovals[k].first)
		{
			ItemDelete(g_gearRemovals[k].second);

			g_gearRemovals.erase(g_gearRemovals.begin() + k);
		}
		else
		{
			k++;
		}
	}
}


// =============================================================================================
// v5.23 shops, every town. Store stock and order from ireddead.com "shop items" (cross-checked: the Armadillo general store
// order there is exactly the slot-handle order our shopdump showed). A shop is recognised by its SHELF (the set of prices on
// sale), not by town name. Every non-consumable item is ONE location "Shop - <item>" that can be bought in any store that sells
// it (once you own a Rabbit's Foot no other store sells one, so per-store checks would be impossible to get).
// Horse deeds are blocked in every general store. Items already sent are blocked everywhere (no double buying).
// =============================================================================================
struct StoreItem { const char* name; int price; bool check; const char* weapon; const char* gear; };
struct StoreDef { const char* store; bool general; std::vector<StoreItem> items; };

#define CK(n, p) { n, p, true, nullptr, nullptr }
#define CW(n, p, w) { n, p, true, w, nullptr }
#define CG(n, p, g) { n, p, true, nullptr, g }
#define XX(n, p) { n, p, false, nullptr, nullptr }

static const std::vector<StoreDef> STORES =
{
	{ "Armadillo General Store", true, { CG("Rabbit's Foot", 25, "RABBITS_FOOT"), CK("Improved Campsite", 175), XX("Apple", 1), XX("Horse Pills", 20),
		CK("Survivalist Map", 25), CK("Cholla Springs Map", 30), CK("Gaptooth Ridge Map", 40) } },
	{ "Thieves' Landing General Store", true, { CG("Rabbit's Foot", 25, "RABBITS_FOOT"), CK("Improved Campsite", 175), XX("Apple", 1), XX("Horse Pills", 20),
		CK("Survivalist Map", 25), XX("Chewing Tobacco", 35), CK("Rio Bravo Map", 35) } },
	{ "Manzanita Post General Store", true, { CG("Rabbit's Foot", 25, "RABBITS_FOOT"), XX("Bait", 15), XX("Apple", 1), XX("Horse Pills", 20), CK("Survivalist Map", 25),
		XX("Medicine", 25), XX("Chewing Tobacco", 35), XX("Throwing Knife", 10), XX("Tomahawk", 10), XX("Fire Bottle", 25), XX("Dynamite", 45),
		XX("Moonshine", 60), CK("Tall Trees Map", 60), XX("Revolver Ammo", 12), XX("Pistol Ammo", 15), XX("Repeater Ammo", 25), XX("Rifle Ammo", 20),
		XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Blackwater General Store", true, { CG("Rabbit's Foot", 25, "RABBITS_FOOT"), XX("Apple", 1), XX("Horse Pills", 20), CK("Survivalist Map", 25),
		XX("Moonshine", 60), CK("Great Plains Map", 55) } },
	{ "Escalera General Store", true, { CK("Bandana", 20), CK("Survivalist Map", 25), XX("Bait", 15), XX("Apple", 1), XX("Snake Oil", 30), CK("Rebel Scrap", 50) } },
	{ "MacFarlane's Ranch General Store", true, { CK("Survivalist Map", 25), CK("Hennigan's Stead Map", 25), XX("Snake Oil", 30), XX("Revolver Ammo", 12),
		XX("Pistol Ammo", 15), XX("Repeater Ammo", 25), XX("Rifle Ammo", 20), XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Chuparosa General Store", true, { CK("Survivalist Map", 25), XX("Snake Oil", 30), XX("Chewing Tobacco", 35), XX("Fire Bottle", 25), CK("Perdido Map", 55),
		CK("Diez Coronas Map", 50), CK("Bandito Scrap", 50), XX("Revolver Ammo", 12), XX("Pistol Ammo", 15), XX("Repeater Ammo", 25), XX("Rifle Ammo", 20),
		XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Thieves' Landing Tailor", false, { CK("Bandana", 20), CK("Bollard Gang Scrap", 100), CK("Walton's Gang Scrap", 150),
		CK("Treasure Hunter Scrap", 250), CK("Elegant Suit", 70) } },
	{ "Blackwater Tailor", false, { CK("Bollard Gang Scrap", 100), CK("Walton's Gang Scrap", 150), XX("US Military Scrap", 200) } },
	{ "Armadillo Gunsmith", false, { CW("Volcanic Pistol", 100, "Volcanic Pistol"), CW("Double Barrel Shotgun", 150, "Double Barrel Shotgun"),
		CW("Winchester Repeater", 350, "Winchester Repeater"), CG("Bandolier", 125, "BANDOLIER"), XX("Bait", 15), XX("Buffalo Rifle", 475),
		XX("Revolver Ammo", 12), XX("Pistol Ammo", 15), XX("Repeater Ammo", 25), XX("Rifle Ammo", 20), XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Thieves' Landing Gunsmith", false, { CW("Sawed-Off Shotgun", 250, "Sawed-Off Shotgun"), CW("Springfield Rifle", 300, "Springfield Rifle"),
		CG("Bandolier", 125, "BANDOLIER"), XX("Bait", 15), XX("Buffalo Rifle", 475), XX("Revolver Ammo", 12), XX("Pistol Ammo", 15), XX("Repeater Ammo", 25),
		XX("Rifle Ammo", 20), XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Escalera Gunsmith", false, { CK("Survivalist Map", 25), XX("Bait", 15), CG("Bandolier", 125, "BANDOLIER"), XX("Fire Bottle", 25), XX("Dynamite", 45),
		CW("Semi-Auto Pistol", 300, "Semi-Auto Pistol"), CW("Bolt Action Rifle", 750, "Bolt Action Rifle"), CW("Semi-Auto Shotgun", 1000, "Semi-Auto Shotgun"),
		CW("LeMat Revolver", 1250, "LeMat Revolver"), CK("Punta Orgullo Map", 50), XX("Buffalo Rifle", 475), XX("Revolver Ammo", 12), XX("Pistol Ammo", 15),
		XX("Repeater Ammo", 25), XX("Rifle Ammo", 20), XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
	{ "Blackwater Gunsmith", false, { XX("Throwing Knife", 10), CG("Bandolier", 125, "BANDOLIER"), XX("Bait", 15), XX("Fire Bottle", 25), XX("Dynamite", 45),
		CW("Mauser Pistol", 800, "Mauser Pistol"), CW("Evans Repeater", 1000, "Evans Repeater"), CW("Carcano Rifle", 1100, "Carcano Rifle"),
		XX("Explosive Rifle", 10000), XX("Buffalo Rifle", 475), XX("Revolver Ammo", 12), XX("Pistol Ammo", 15), XX("Repeater Ammo", 25), XX("Rifle Ammo", 20),
		XX("Shotgun Ammo", 30), XX("Sniper Rifle Ammo", 40) } },
};

#undef CK
#undef CW
#undef CG
#undef XX

static int g_store = -1;                      // index into STORES, -1 = no shop open
static float g_storeScale = 1.0f;             // Beta: honor changes prices (x0.5 or x1.5), found together with the store

static int Scaled(int _Price, float _Scale) { return (int)std::lround(_Price * _Scale); }
static std::map<int, int> g_storeSlot;        // item index in the store -> shop handle
static std::map<int, int> g_storeMissing;     // item index -> ticks seen as sold
static std::set<int> g_storeSeen;             // item index -> was on offer this visit

static bool IsHorseDeedPrice(int _Price)
{
	for (int base : { 100, 500, 1500, 10000 })
	{
		for (float scale : { 1.0f, 0.5f, 1.5f }) { if (_Price == Scaled(base, scale)) { return true; } }
	}

	return false;
}

// Score every store against the prices on the shelf; the best match (most of its prices present) is the open shop.
static int IdentifyStore(const int* _Price, float& _ScaleOut)
{
	std::multiset<int> shelf;

	for (int i = 0; i < SHOP_WATCH_HANDLES; i++) { if (_Price[i] > 0) { shelf.insert(_Price[i]); } }

	if (shelf.empty()) { return -1; }

	int best = -1;
	double bestScore = 0.0;

	for (float scale : { 1.0f, 0.5f, 1.5f })
	for (int s = 0; s < (int)STORES.size(); s++)
	{
		std::multiset<int> left = shelf;
		int hit = 0;

		for (const StoreItem& item : STORES[s].items)
		{
			auto it = left.find(Scaled(item.price, scale));

			if (it != left.end()) { hit++; left.erase(it); }
		}

		// general stores also carry horse deeds, which are not in the lists: do not count them against the store
		int extra = 0;

		for (int price : left) { if (!(STORES[s].general && IsHorseDeedPrice(price))) { extra++; } }

		double score = (double)hit / (double)STORES[s].items.size() - 0.05 * extra;

		if (score > bestScore + 0.001) { bestScore = score; best = s; _ScaleOut = scale; }
	}

	return bestScore >= 0.5 ? best : -1;
}

// v7.3: the last drop in cash (a purchase). A gun only counts as bought in a shop if the cash fell by its price just before:
// a Volcanic Pistol picked up at Twin Rocks was taken as bought, because the Armadillo gunsmith's shelf was still the last one read.
static int g_lastSpend = 0;
static ULONGLONG g_lastSpendAt = 0;
static int g_shopGunPending = -1;          // a gun that showed up while a shop was open, waiting for the cash to match
static ULONGLONG g_shopGunPendingAt = 0;

static void MoneyWatch()
{
	static int s_prev = -1;
	int now = (int)std::lround(StatGet(0));

	if (s_prev >= 0 && now < s_prev)
	{
		g_lastSpend = s_prev - now;
		g_lastSpendAt = GetTickCount64();
	}

	s_prev = now;
}

static void ShopGunCheck(bool _Final);

// v8.0: a gun you already own shows "MAX" in the shop and can't be bought (tester: Springfield Rifle, received from Archipelago
// before its shop check was done), so that shop check could never be done. Receiving the gun from Archipelago now sends its
// shop check too (tester's call). Runs with the shop watch, so guns received before this version are covered as well.
static void ShopChecksForReceivedGuns()
{
	if (g_vanillaWeapons || g_apGranted.empty()) { return; }

	for (const StoreDef& store : STORES)
	{
		for (const StoreItem& item : store.items)
		{
			if (item.weapon == nullptr) { continue; }

			std::string location = std::string("Shop - ") + item.name;

			if (g_sentChecks.count(location)) { continue; }

			int index = FindWeaponIndex(item.weapon);

			if (index < 0 || !g_apGranted.count((int)TEST_WEAPONS[index].id)) { continue; }

			Log("shop: " + std::string(item.name) + " was received from Archipelago, so its shop check is sent (it can't be bought once owned)");

			SendCheck(location);
		}
	}
}

static void ShopTick()
{
	MoneyWatch();

	if (g_shopGunPending >= 0) { ShopGunCheck(GetTickCount64() > g_shopGunPendingAt + 4000); }

	int priceAt[SHOP_WATCH_HANDLES];
	int qtyAt[SHOP_WATCH_HANDLES];

	for (int i = 0; i < SHOP_WATCH_HANDLES; i++)
	{
		priceAt[i] = SHOP::SHOP_GET_ITEM_PURCHASE_PRICE(i);
		qtyAt[i] = SHOP::SHOP_GET_ITEM_QUANTITY(i);
	}

	float scale = 1.0f;
	int store = IdentifyStore(priceAt, scale);

	if (store != g_store)
	{
		g_store = store;
		g_storeScale = scale;
		g_storeSlot.clear();
		g_storeMissing.clear();
		g_storeSeen.clear();

		std::string shelf;

		for (int i = 0; i < SHOP_WATCH_HANDLES; i++) { if (priceAt[i] > 0) { shelf += " [" + std::to_string(i) + "]$" + std::to_string(priceAt[i]) + "x" + std::to_string(qtyAt[i]); } }

		const char* district = CORE::GET_DISTRICTS_NAME();

		Log(std::string("SHOP: ") + (store >= 0 ? STORES[store].store : "none") + " x" + std::to_string(scale) + " (district '" + (district ? district : "") + "') shelf:" + shelf);

		if (store >= 0)
		{
			// item -> handle: the k-th item of a price in the store list is the k-th slot of that price on the shelf
			const StoreDef& def = STORES[store];
			std::map<int, int> used;

			// v5.25: same-price items are told apart by stock: gear and maps are single items (quantity 1), consumables come in
			// stacks (x5, x10, x30). Thieves' Landing has a $35 map AND $35 chewing tobacco, and its shelf order is not the
			// guide's order (gear and maps come first), so the order alone picked the wrong slot.
			for (int k = 0; k < (int)def.items.size(); k++)
			{
				bool single = def.items[k].check;
				int price = Scaled(def.items[k].price, scale);
				int key = price * 2 + (single ? 1 : 0);
				int want = used[key]++;
				int seen = 0;

				for (int i = 0; i < SHOP_WATCH_HANDLES; i++)
				{
					if (priceAt[i] == price && ((qtyAt[i] <= 1) == single) && seen++ == want) { g_storeSlot[k] = i; break; }
				}
			}
		}
	}

	ShopChecksForReceivedGuns();

	if (store < 0) { return; }

	const StoreDef& def = STORES[store];

	// horses are not part of this randomizer
	if (def.general)
	{
		std::set<int> listed;

		for (const auto& kv : g_storeSlot) { listed.insert(kv.second); }

		for (int i = 0; i < SHOP_WATCH_HANDLES; i++)
		{
			if (!listed.count(i) && IsHorseDeedPrice(priceAt[i]) && !SHOP::SHOP_IS_ITEM_BLOCKED(i)) { SHOP::SHOP_SET_ITEM_BLOCKED(i, true); }
		}
	}

	for (const auto& kv : g_storeSlot)
	{
		const StoreItem& item = def.items[kv.first];
		int handle = kv.second;

		if (!item.check) { continue; }

		std::string location = std::string("Shop - ") + item.name;
		bool sent = g_sentChecks.count(location) != 0;

		if (sent)
		{
			if (!SHOP::SHOP_IS_ITEM_BLOCKED(handle)) { SHOP::SHOP_SET_ITEM_BLOCKED(handle, true); }   // already bought somewhere

			continue;
		}

		if (SHOP::SHOP_IS_ITEM_BLOCKED(handle)) { SHOP::SHOP_SET_ITEM_BLOCKED(handle, false); }

		if (qtyAt[handle] > 0 && priceAt[handle] == Scaled(item.price, g_storeScale))
		{
			g_storeSeen.insert(kv.first);
			g_storeMissing[kv.first] = 0;
		}
		else if (g_storeSeen.count(kv.first) && item.weapon == nullptr && ++g_storeMissing[kv.first] >= 2)
		{
			// a seen slot that went to quantity 0 while the shop is open: bought (weapons are detected when the gun appears)
			Log("SHOP BOUGHT: " + location + " in " + def.store);

			SendCheck(location);

			if (SHOP_OUTFITS.count(location)) { g_outfitTakeAt = GetTickCount64() + 1500; }

			if (item.gear != nullptr && !g_apGearGranted.count(item.gear))
			{
				g_gearRemovals.push_back({ GetTickCount64() + 1500, std::string(item.gear) });
			}
		}
	}
}

// called by the weapon watch when a gun shows up. v7.3: it only counts as bought when the cash fell by the gun's price within
// a few seconds of it showing up (before or after); otherwise it was picked up (or given) and is left to the stray-gun rule.
static void ShopGunCheck(bool _Final)
{
	if (g_shopGunPending < 0) { return; }

	if (g_store < 0) { g_shopGunPending = -1; return; }

	for (const StoreItem& item : STORES[g_store].items)
	{
		if (item.weapon == nullptr) { continue; }

		int index = FindWeaponIndex(item.weapon);

		if (index < 0 || (int)TEST_WEAPONS[index].id != g_shopGunPending) { continue; }

		int price = Scaled(item.price, g_storeScale);
		bool paid = g_lastSpendAt + 10000 >= g_shopGunPendingAt && std::abs(g_lastSpend - price) <= 2;

		if (!paid)
		{
			if (_Final)
			{
				Log(std::string("shop: ") + item.name + " showed up but no $" + std::to_string(price) + " was spent (last spend $"
					+ std::to_string(g_lastSpend) + "): picked up, not bought");

				g_shopGunPending = -1;
			}

			return;
		}

		Log(std::string("SHOP BOUGHT: Shop - ") + item.name + " in " + STORES[g_store].store);

		SendCheck(std::string("Shop - ") + item.name);

		if (!g_apGranted.count(g_shopGunPending) && !g_vanillaWeapons)
		{
			g_shopRemovals.push_back({ GetTickCount64() + 1500, index });
			g_shopRemovals.push_back({ GetTickCount64() + 4000, index });
		}

		g_shopGunPending = -1;

		return;
	}

	g_shopGunPending = -1;   // not a gun this shop sells
}

static void ShopWeaponBought(int _WeaponId)
{
	if (g_store < 0) { return; }

	MoneyWatch();

	g_shopGunPending = _WeaponId;
	g_shopGunPendingAt = GetTickCount64();

	ShopGunCheck(false);
}

// ---------------------------------------------------------------------------------------------
// Dead Eye progression (level 0 = Dead Eye disabled)
//   0 disabled   1 basic Dead Eye   2 + auto lock-on (multilock)   3 + manual target painting   4 + faster regeneration
// Level 4's regeneration bonus is an untested placeholder. -1 = not enforced (game decides).
// The plugin re-applies the level every 2 seconds in normal play (never while Dead Eye is active), because the game's scripts may change it.
// ---------------------------------------------------------------------------------------------

static int g_deadeyeLevel = -1;

// v6.5e: Landon Ricketts lock. The Gunslinger's Tragedy (gun01) teaches target painting and can't be finished without Dead Eye 3.
// The game's mission launcher (long_update_thread) only offers a mission while its start volume is valid:
//     if (!IS_VOLUME_VALID(entry + 80)) { entry.f_180 = 0; return; }   // f_180 = available: marker and blip off
// Gun01's start volume is "launch_Gun01" in "regions_layout". The plugin finds it, finds the one global slot of the mission list
// that holds its handle, and while the level is below 3 (and the mission was not done) writes 0 there: no marker, no blip, no
// start. At level 3 the handle is put back. The launcher writes the handle again after every load, so this runs every second.
// (v6.5d's fixed-point push did nothing in test: that point was Landon's camp spot, not the marker.)
// v7.1: the lock is shared by every gated mission (Landon: Dead Eye 3; Seth, New Austin Only goal: the Seth Missions Gate item).
struct MissionLock
{
	const char* volumeName;   // the mission's start volume in "regions_layout"
	const char* mission;      // its check: once sent, never locked again
	const char* tag;          // log prefix
	int volume = 0, slot = -1;
	bool hidden = false, scanned = false;
	ULONGLONG reminded = 0;
};

static void MissionLockTick(MissionLock& _L, bool _Locked, const char* _Reminder, ULONGLONG _Now)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { return; }

	if (_L.volume == 0 || !VOLUME::IS_VOLUME_VALID((Volume)_L.volume))
	{
		int found = Invoke<0xAC830865, int>(OBJECT::FIND_NAMED_LAYOUT("regions_layout"), _L.volumeName);   // OBJECT::FIND_VOLUME_IN_LAYOUT

		if (found == 0 || !VOLUME::IS_VOLUME_VALID((Volume)found)) { return; }

		if (found != _L.volume) { Log(std::string(_L.tag) + ": " + _L.volumeName + " volume " + std::to_string(found)); _L.scanned = false; }

		_L.volume = found;
	}

	int* g = (int*)base;

	if (!_L.scanned)
	{
		_L.scanned = true;
		_L.slot = -1;

		int matches = 0;
		std::string list;

		for (int i = 6667; i < 6667 + 40000; i++)
		{
			if (g[i] == _L.volume) { if (matches++ == 0) { _L.slot = i; } if (matches <= 5) { list += " " + std::to_string(i); } }
		}

		Log(std::string(_L.tag) + ": volume handle found in " + std::to_string(matches) + " global slot(s):" + list);

		if (matches != 1) { _L.slot = -1; }   // not sure which one: do not write anything
	}

	LoadSentChecks();

	bool locked = _Locked && !g_sentChecks.count(_L.mission);

	if (_L.slot >= 0)
	{
		if (locked && g[_L.slot] == _L.volume)
		{
			g[_L.slot] = 0;

			if (!_L.hidden) { Log(std::string(_L.tag) + ": marker hidden"); }

			_L.hidden = true;
		}
		else if (!locked && _L.hidden && g[_L.slot] == 0)
		{
			g[_L.slot] = _L.volume;
			_L.hidden = false;

			Log(std::string(_L.tag) + ": marker back");
		}
	}

	// a reminder while John is inside the start volume, at most every 70 s (no push-back: tester)
	if (locked && (_L.reminded == 0 || _Now > _L.reminded + 70000) && VOLUME::IS_ACTOR_IN_VOLUME(ACTOR::GET_PLAYER_ACTOR(-1), (Volume)_L.volume))
	{
		_L.reminded = _Now;

		ApBig(_Reminder, "");
		ApSound("HUD_FAILED_DELAY_MASTER");

		Log(std::string(_L.tag) + ": reminder shown");
	}
}

static bool g_sethGateOn = false;         // v7.1: "option seth_gate on|off" (New Austin Only goal)
static bool g_sethGateReceived = false;   // the "Seth Missions Gate" item is in the client's item list

static void StoryLocksTick(ULONGLONG _Now)
{
	static MissionLock landon = { "launch_Gun01", "The Gunslinger's Tragedy", "landon lock" };
	static MissionLock seth = { "launch_Grave01", "Exhuming and Other Fine Hobbies", "seth lock" };

	if (!g_apMode) { return; }

	if (g_deadeyeLevel >= 0) { MissionLockTick(landon, g_deadeyeLevel < 3, "You need Deadeye Level 3 to progress in Story", _Now); }

	if (g_sethGateOn) { MissionLockTick(seth, !g_sethGateReceived, "You need the Seth Missions Gate to progress in Story", _Now); }
}

static void ApplyDeadEyeLevel(bool _Log)
{
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	if (g_deadeyeLevel < 0)
	{
		ACTOR::SET_DISABLE_DEADEYE(player, false);
		ACTOR::SET_DEADEYE_MULTILOCK_ENABLE(player, true);
		ACTOR::SET_DEADEYE_TARGETPAINT_ENABLE(player, true);
		ACTOR::SET_DEADEYE_REGENERATION_RATE_MULTIPLIER(player, 1.0f);
	}
	else
	{
		int level = g_deadeyeLevel;

		ACTOR::SET_DISABLE_DEADEYE(player, level == 0);
		ACTOR::SET_DEADEYE_MULTILOCK_ENABLE(player, level >= 2);
		ACTOR::SET_DEADEYE_TARGETPAINT_ENABLE(player, level >= 3);
		ACTOR::SET_DEADEYE_REGENERATION_RATE_MULTIPLIER(player, level >= 4 ? 2.0f : 1.0f);
	}

	if (_Log)
	{
		Log("deadeye level applied: " + std::to_string(g_deadeyeLevel));
	}
}



// ---------------------------------------------------------------------------------------------
// DeathLink: cause detection + cowboy death messages
//   Sending side:   when John dies the log gets "player died: cause=<category> ..." and a matching message
//                   ("death message: ...") is picked. The future client sends that text with the DeathLink.
//   Receiving side: "deathlink <text>" in the input file shows <text> on screen, waits 2 seconds, then kills John.
//   Preview:        "deathmsg <category>" shows a random message (generic, shot, cougar, bear, wolf, snake, animal, lawman,
//                   explosion, environment).
// Faction 8 = lawmen was learned from the kill logs (kills of sheriffs raised the bounty). Faction 4 looked like civilians.
// ---------------------------------------------------------------------------------------------

struct DeathMessages
{
	const char* category;
	std::vector<const char*> lines;
};

static const std::vector<DeathMessages> DEATH_MESSAGES =
{
	{ "generic", { "bit the dust.", "met their maker at high noon.", "went out in a blaze of glory.", "got planted in Boot Hill.", "should have stayed in Blackwater.", "drew second and paid for it." } },
	{ "cougar", { "got chewed up by a cougar.", "mistook a cougar for a housecat." } },
	{ "bear", { "picked a fight with a bear and lost.", "became a bear's supper." } },
	{ "wolf", { "was dinner for the wolves.", "ran out of luck and out of road with a wolf pack." } },
	{ "snake", { "was outdrawn by a rattlesnake.", "stepped on the wrong snake." } },
	{ "animal", { "got mauled by the local wildlife.", "lost a fight with something furry." } },
	{ "shot", { "got shot over a misunderstanding.", "lost a quick-draw contest.", "was outgunned in the dirt.", "caught a bullet meant for somebody else." } },
	{ "lawman", { "met the business end of the law.", "got a bounty they could never pay." } },
	{ "explosion", { "found out dynamite doesn't care who throws it.", "went up in smoke." } },
	{ "environment", { "took a long fall off a short horse.", "met the ground a little too fast." } },
};

static std::string PickDeathMessage(const std::string& _Category)
{
	const DeathMessages* chosen = nullptr;

	for (const DeathMessages& group : DEATH_MESSAGES)
	{
		if (_Category == group.category)
		{
			chosen = &group;
		}
	}

	if (!chosen)
	{
		chosen = &DEATH_MESSAGES[0];
	}

	return chosen->lines[std::rand() % chosen->lines.size()];
}

static std::string DeathCategory(Actor _Player)
{
	Actor attacker = HEALTH::GET_LAST_ATTACKER(_Player);

	WeaponModel weapon = HEALTH::GET_LAST_HIT_WEAPON(_Player);

	if (weapon == WEAPON_THROWN_Dynamite || weapon == WEAPON_THROWN_FireBottle)
	{
		return "explosion";
	}

	if ((int)attacker > 0 && ENTITY::IS_ACTOR_VALID(attacker))
	{
		int species = AI_ANIMAL::ANIMAL_ACTOR_GET_SPECIES(attacker);

		if (species == SPECIES_COUGAR) { return "cougar"; }
		if (species == SPECIES_BEAR) { return "bear"; }
		if (species == SPECIES_WOLF) { return "wolf"; }
		if (species == SPECIES_SNAKE) { return "snake"; }
		if (species != -1 && species != SPECIES_HUMAN) { return "animal"; }

		if (FACTION::GET_ACTOR_FACTION(attacker) == 8)
		{
			return "lawman";
		}

		// v5.14: a non-lawman person who killed John with any gun (the rancher with the revolver case).
		if (IsGun(weapon))
		{
			return "shot";
		}

		return "generic";
	}

	return "environment";
}

static ULONGLONG g_deathFromLinkAt = 0;
static bool g_deathFromLink = false;   // v5.21: a death caused by a received DeathLink is not sent back out (echo suppression)

static void DeathWatch()
{
	static bool wasDead = false;

	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	bool dead = HEALTH::IS_ACTOR_DEAD(player);

	if (dead && !wasDead)
	{
		std::string category = DeathCategory(player);

		Log("player died: cause=" + category + " last_attacker=" + std::to_string((int)HEALTH::GET_LAST_ATTACKER(player))
			+ " last_weapon=" + std::to_string((int)HEALTH::GET_LAST_HIT_WEAPON(player)));

		std::string message = PickDeathMessage(category);

		Log("death message: " + message);

		// v5.21: the client sends every line of rdr1_ap_deaths.txt as a DeathLink (when DeathLink is on), then deletes the file.
		// v8.0: only a death within 15 s of the DeathLink is "from the link". A DeathLink that failed to kill (cutscene, load
		// screen) used to leave the flag set, and the next real death was then silently not sent (tester: a fall).
		if (g_deathFromLink && GetTickCount64() < g_deathFromLinkAt + 15000)
		{
			Log("death came from a DeathLink: not reported");
		}
		else
		{
			std::ofstream out("rdr1_ap_deaths.txt", std::ios::app);

			out << message << "\n";
		}

		g_deathFromLink = false;
	}

	wasDead = dead;
}

static void DeathLinkReceive(const std::string& _Text)
{
	Log("deathlink received: " + _Text);

	ApBig("DeathLink", _Text);

	g_deathFromLink = true;
	g_deathFromLinkAt = GetTickCount64();

	ULONGLONG until = GetTickCount64() + 2000;

	while (GetTickCount64() < until)
	{
		ScriptWait(0);
	}

	// v7.1 (tester): DeathLink blows John up: an explosion at his feet, then a kill in case he somehow survived it.
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);
	Vector3 feet = ACTOR::GET_POSITION(player);
	Vector3 sphere;
	sphere.x = 3.0f; sphere.y = 3.0f; sphere.z = 3.0f;

	EXPLOSION::_CREATE_EXPLOSION(&feet, "ExplosionMedium", (Actor)0, &sphere, false);
	Log("deathlink: explosion at John's feet");

	until = GetTickCount64() + 600;

	while (GetTickCount64() < until)
	{
		ScriptWait(0);
	}

	if (!HEALTH::IS_ACTOR_DEAD(player)) { HEALTH::KILL_ACTOR(player); }
}



// ---------------------------------------------------------------------------------------------
// Console probe. The F8 console is probably the game's own debug console, and these natives read what is typed
// into it. Nothing is dereferenced: tokens are only logged as raw numbers, so type a few words
// (for example "ap test 5") into the F8 console, press Enter, close it, and send me the "console command:" lines.
// Also: "consolelog <text>" in the input file prints <text> into the console, and "consolemirror 1" mirrors the whole log there.
// ---------------------------------------------------------------------------------------------

static void ConsoleProbe()
{
	int latest = BUILTIN::GET_LATEST_CONSOLE_COMMAND();
	int tokens = BUILTIN::GET_NUM_CONSOLE_COMMAND_TOKENS();

	// "latest" is a constant (2032490960) while nothing has been typed, so only tokens count.
	if (tokens <= 0)
	{
		return;
	}

	std::string line = "console command: latest=" + std::to_string(latest) + " tokens=" + std::to_string(tokens);

	for (int i = 0; i < tokens && i < 8; i++)
	{
		int value = BUILTIN::GET_CONSOLE_COMMAND_TOKEN(i);

		char hex[16];

		std::snprintf(hex, sizeof(hex), "%08X", (unsigned int)value);

		line += " [" + std::to_string(i) + "]=" + std::to_string(value) + "(0x" + hex + ")";
	}

	Log(line);

	BUILTIN::RESET_LATEST_CONSOLE_COMMAND();
}




// =============================================================================================
// v5.21 ALPHA: Archipelago core
//
// Files (game folder):
//   rdr1_ap_hashmap.txt    "hash script"  objective/label hash -> script that owns the string (generated from the decompiled
//                          scripts; only strings that exist in exactly one script). Tells us which mission/stranger is running.
//   rdr1_ap_scriptmap.txt  "script|kind|location|cluster or part|final|confidence"  script -> location name. Editable.
//   rdr1_ap_items.txt      written by the client, the WHOLE list every time:  "seed <id>", "option <key> <value>",
//                          then "<index>|<item name>|<sender>" for every received item. Read once a second; only items with
//                          an index above the last one applied are applied, so fillers and traps never repeat.
//   rdr1_ap_outbox.txt     one location name per line (SendCheck); "DEATH <text>" lines for DeathLink are written separately.
//
// Mission completion = the game's own "missions completed" stat (sn_miss) goes up (it does on a pass, also on a replay, never on a
// fail: tested). The mission is the one whose objectives were seen last. Stranger parts: sn_rcmc ("stranger missions completed")
// goes up; the arc's check is sent when its LAST part completes. Story missions: the check is sent the moment the mission is done
// (beta 2: no mission items, nothing is held back).
// =============================================================================================
struct ScriptInfo
{
	std::string kind;       // mission | stranger
	std::string location;   // Archipelago location name
	std::string group;      // mission: story chapter (unused), stranger: part number
	bool final = false;     // stranger: last part of the arc
};

static std::map<unsigned int, std::string> g_hashScript;
static std::map<std::string, ScriptInfo> g_scriptInfo;
static bool g_mapsLoaded = false;

static void LoadApMaps()
{
	g_mapsLoaded = true;

	{
		std::ifstream in("rdr1_ap_hashmap.txt");
		unsigned long long hash;
		std::string script;

		while (in >> hash >> script) { g_hashScript[(unsigned int)hash] = script; }
	}

	{
		std::ifstream in("rdr1_ap_scriptmap.txt");
		std::string line;

		while (std::getline(in, line))
		{
			line = Trim(line);

			if (line.empty() || line[0] == '#') { continue; }

			std::vector<std::string> f;
			size_t pos = 0;

			while (true)
			{
				size_t bar = line.find('|', pos);

				f.push_back(Trim(line.substr(pos, bar == std::string::npos ? std::string::npos : bar - pos)));

				if (bar == std::string::npos) { break; }

				pos = bar + 1;
			}

			if (!f.empty() && !f[0].empty() && f[0][0] == '@') { continue; }   // old "@cluster" lines (beta 1)

			if (f.size() < 5) { continue; }

			ScriptInfo info;
			info.kind = f[1];
			info.location = f[2];
			info.group = f[3];
			info.final = f[4] == "1";

			g_scriptInfo[f[0]] = info;
		}
	}

	Log("ap maps: " + std::to_string(g_hashScript.size()) + " hashes, " + std::to_string(g_scriptInfo.size()) + " scripts");

	if (g_hashScript.empty() || g_scriptInfo.empty())
	{
		ApSay(Tag("red", "Mission data missing") + "\nrdr1_ap_hashmap.txt / rdr1_ap_scriptmap.txt not found in the game folder.");
	}
}


// ---------- mission / stranger tracker ----------
static std::string g_lastStrangerScript;
static std::string g_lastOtherStranger;   // v7.3: the last stranger objective seen belongs to a story that is not a check
static int g_trackerObjective = 0;
static long long g_prevMiss = -1;
static long long g_prevRcmc = -1;
static ULONGLONG g_trackerStableAt = 0;
static bool g_trackerAfterLoad = false;
static std::string g_failedMissionScript;   // v7.3: the mission that failed last (a checkpoint retry shows no new objective)
static ULONGLONG g_failedMissionAt = 0;

static void MissionCompleted()
{
	// v6.3: 56 mission scripts for 57 story missions, so a story mission that ends without a known script is the one without a
	// script (once). v6.4: that one is "Spare the Rod, Spoil the Bandit" (test 2026-11-05: grave01 is Exhuming, the no-script
	// mission came between Old Swindler Blues and A Tempest Looms, and grave02 is A Gentle Drive with Friends).
	static const char* NO_SCRIPT_MISSION = "Spare the Rod, Spoil the Bandit";

	// v7.3: a mission retried from a checkpoint after failing shows no new objective, so nothing was tracked (You Shall Not Give
	// False Testimony, failed twice, then finished: "no mission objective was seen"). Fall back to the objective on screen when it
	// ended, then to the mission that failed in the last 10 minutes; either only if that mission was not sent yet.
	{
		// v8.0: a tracked mission that was already sent is a leftover (kept across a load of another save): nothing is tracked
		LoadSentChecks();

		auto tracked = g_scriptInfo.find(g_lastMissionScript);

		if (tracked != g_scriptInfo.end() && g_sentChecks.count(tracked->second.location))
		{
			Log("MISSION DONE: the tracked mission " + tracked->second.location + " was already sent, looking for the real one");

			g_lastMissionScript.clear();
		}
	}

	if (g_lastMissionScript.empty())
	{
		LoadSentChecks();

		auto usable = [](const std::string& _Script) {
			auto f = g_scriptInfo.find(_Script);
			return f != g_scriptInfo.end() && f->second.kind == "mission" && !g_sentChecks.count(f->second.location);
		};

		auto h = g_hashScript.find((unsigned int)JOURNAL::GET_LAST_NOTE_OBJECTIVE());

		if (h != g_hashScript.end() && usable(h->second))
		{
			Log("MISSION DONE: no objective was tracked, the objective on screen is " + h->second);

			g_lastMissionScript = h->second;
		}
		else if (!g_failedMissionScript.empty() && GetTickCount64() < g_failedMissionAt + 600000 && usable(g_failedMissionScript))
		{
			Log("MISSION DONE: no objective was tracked, taken as the mission that failed before (" + g_failedMissionScript + ")");

			g_lastMissionScript = g_failedMissionScript;
		}
	}

	g_failedMissionScript.clear();

	// Still unknown: two story missions show no objective the plugin knows, and each can only come at one point of the story.
	//   We Shall Be Together in Paradise (the raft): the only story mission open after The Assault on Fort Mercer.
	//   Spare the Rod, Spoil the Bandit (no script of its own): comes after Justice in Pike's Basin.
	// v8.0: each is only taken when the mission before it was sent (7.x took ANY unknown mission as Spare the Rod, once).
	if (g_lastMissionScript.empty() || g_scriptInfo.find(g_lastMissionScript) == g_scriptInfo.end())
	{
		LoadSentChecks();

		const char* guess = nullptr;

		if (g_sentChecks.count("The Assault on Fort Mercer") && !g_sentChecks.count("We Shall Be Together in Paradise")) { guess = "We Shall Be Together in Paradise"; }
		else if (g_sentChecks.count("Justice in Pike's Basin") && !g_sentChecks.count(NO_SCRIPT_MISSION)) { guess = NO_SCRIPT_MISSION; }

		if (guess != nullptr)
		{
			Log("MISSION DONE: unknown script '" + g_lastMissionScript + "', taken as " + guess + " (the next mission the plugin cannot see)");

			SendCheck(guess);

			g_lastMissionScript.clear();

			return;
		}
	}

	if (g_lastMissionScript.empty())
	{
		Log("MISSION DONE: no mission objective was seen (unmapped mission). Use /sendcheck <name> in the client if a check is missing.");

		ApSay(Tag("red", "Mission finished, but it could not be identified") + "\nType /sendcheck and the mission's name in the client.");

		return;
	}

	auto it = g_scriptInfo.find(g_lastMissionScript);

	if (it == g_scriptInfo.end() || it->second.kind != "mission")
	{
		Log("MISSION DONE: script " + g_lastMissionScript + " is not in rdr1_ap_scriptmap.txt");

		ApSay(Tag("red", "Mission finished, but it could not be identified") + "\nType /sendcheck and the mission's name in the client.");

		g_lastMissionScript.clear();

		return;
	}

	const ScriptInfo& info = it->second;

	Log("MISSION DONE: " + info.location + " (script " + g_lastMissionScript + ")");

	SendCheck(info.location);

	g_lastMissionScript.clear();
}

static void StrangerPartCompleted(int _Honor, int _Fame, int _Cash, int _HonorBefore, int _FameBefore)
{
	// v7.3: the count only goes up when a stranger's story ENDS (in the game's scripts only the last part of each story adds to
	// it), but that last part often shows no objective of its own, so "the stranger seen last" was the wrong one whenever John
	// met someone else in between (tester log: Let No Man Put Asunder ended and Water and Honesty was sent; Water and Honesty
	// ended and Flowers for a Lady was sent). Now every story that was started and not sent yet is scored against what the
	// ending paid out (each story's last part gives its own mix of honor, fame and cash), plus a bonus for the stranger seen
	// last, and the best one is sent.
	struct ArcPay { const char* location; const char* patterns; };   // honor, fame, cash: + - 0 or ? (any); cash can be S (under $100) or B; alternatives split by |

	static const ArcPay PAY[] = {
		{"American Appetites", "++?|-+?"}, {"Aztec Gold", "0+?"}, {"California", "++?"}, {"Deadalus and Son", "0+?"},
		{"Eva in Peril", "++?"}, {"Flowers for a Lady", "++S"}, {"Funny Man", "0+?"}, {"Jenny's Faith", "++0"},
		{"Let No Man Put Asunder", "+0?"}, {"Lights, Camera, Action", "++?"}, {"Love is the Opiate", "++?"},
		{"Poppycock", "++?|-+?"}, {"Remember My Family", "++?"}, {"The Wronged Woman", "0+?"}, {"Water and Honesty", "++B|0+S"},
		{"Who Are You to Judge?", "+0?"} };

	// v8.0: honor stops at +-5000 and fame at 10000, and a bandana blocks both, so a story can pay less than its script says.
	// A value that was at its limit before the ending counts as "any"; if nothing at all was paid, the payout says nothing.
	char got[3] = { _Honor >= 40 ? '+' : (_Honor <= -40 ? '-' : '0'), _Fame >= 20 ? '+' : '0', _Cash >= 100 ? 'B' : (_Cash >= 5 ? 'S' : '0') };

	if (_HonorBefore >= 4950 || _HonorBefore <= -4950) { got[0] = '?'; }
	if (_FameBefore >= 9950) { got[1] = '?'; }

	bool paidNothing = got[0] != '+' && got[0] != '-' && got[1] != '+' && got[2] == '0';

	auto last = g_scriptInfo.find(g_lastStrangerScript);
	std::string lastArc = last != g_scriptInfo.end() ? last->second.location : std::string();
	bool lastFinal = last != g_scriptInfo.end() && last->second.final;

	LoadSentChecks();
	ProgressLoad();

	std::string best;        // best story that was not sent yet
	int bestScore = -100;
	long long bestSeen = -1;
	int bestSentScore = -100;   // best story that WAS sent already (the ending of an older save played again)
	std::string bestSent;
	std::string detail;

	for (const auto& kv : g_progress)
	{
		if (kv.first.rfind("strangerseen:", 0) != 0) { continue; }

		std::string arc = kv.first.substr(13);
		int pay = 0;

		for (const ArcPay& entry : PAY)
		{
			if (arc != entry.location || paidNothing) { continue; }

			pay = -100;

			std::string patterns = entry.patterns;

			for (size_t at = 0; at < patterns.size(); at += 4)
			{
				int score = 0;

				for (int i = 0; i < 3; i++) { char want = patterns[at + i]; if (want != '?' && got[i] != '?') { score += (want == got[i] || (want == '+' && i == 2 && got[i] != '0')) ? 1 : -1; } }

				pay = (std::max)(pay, score);
			}
		}

		// the payout counts double; the stranger seen last only breaks ties, unless it was a last part's own objective
		int score = pay * 2 + (arc == lastArc ? (lastFinal ? 6 : 1) : 0);

		if (g_sentChecks.count(arc))
		{
			if (score > bestSentScore) { bestSentScore = score; bestSent = arc; }

			continue;
		}

		detail += " " + arc + "=" + std::to_string(score);

		if (score > bestScore || (score == bestScore && kv.second > bestSeen)) { best = arc; bestScore = score; bestSeen = kv.second; }
	}

	Log(std::string("tracker: a stranger story ended. Paid honor ") + std::to_string(_Honor) + " fame " + std::to_string(_Fame) + " cash " + std::to_string(_Cash)
		+ " (" + std::string(got, 3) + "), last seen '" + g_lastStrangerScript + "', started and not sent:" + (detail.empty() ? " none" : detail));

	// the epilogue is the goal: when its objectives were the last ones seen, it is the story that ended
	if (lastArc == "Remember My Family" && !g_sentChecks.count(lastArc)) { best = lastArc; bestScore = 100; }

	if (!bestSent.empty() && bestSentScore > bestScore && bestSentScore >= 2)
	{
		Log("STRANGER DONE: taken as " + bestSent + " again (already sent, score " + std::to_string(bestSentScore) + "): nothing sent");

		g_lastStrangerScript.clear();
		g_lastOtherStranger.clear();

		return;
	}

	// stories started before v7.3 are not on the list: fall back to the stranger seen last, as before
	if (best.empty() && !lastArc.empty() && !g_sentChecks.count(lastArc)) { best = lastArc; bestScore = 0; }

	g_lastStrangerScript.clear();

	if (!g_lastOtherStranger.empty() && bestScore < 3)
	{
		Log("STRANGER DONE: taken as the story that is not a check (" + g_lastOtherStranger + " was the last one seen): nothing sent");

		g_lastOtherStranger.clear();

		return;
	}

	g_lastOtherStranger.clear();

	if (best.empty() || bestScore < 0)
	{
		Log("STRANGER DONE: could not tell which story ended (a story that is not a check, or one this list does not know). Use /sendcheck <name> in the client if a check is missing.");

		return;
	}

	Log("STRANGER DONE: " + best + " (score " + std::to_string(bestScore) + ")");

	SendCheck(best);

	if (best == "Remember My Family") { std::ofstream out(OUTBOX_PATH, std::ios::app); out << "GOAL: Remember My Family\n"; }
}

// v8.0: the game's own stranger table. The scripts keep one entry per stranger part (77 parts, in story order) in
// Global_116927 and set an entry's state to 6 when that part is finished ("Global_116927[part] = 6" in every rcm_ script).
// A story is done when its LAST part reads 6, so the plugin reads that directly instead of guessing from the count.
// Checked against a tester's game (2026-11-13): the four finished stories read 6, the started-but-unfinished ones 1.
// Layout: 4-byte index 116927 is the header (200), part N's state is at 116929 + 12 * N.
struct StrangerStory { const char* location; int lastPart; };

static const StrangerStory STRANGER_STORIES[] = {
	{"Let No Man Put Asunder", 3}, {"Aztec Gold", 9}, {"California", 14}, {"American Appetites", 20}, {"Flowers for a Lady", 22},
	{"Poppycock", 27}, {"Funny Man", 31}, {"Who Are You to Judge?", 34}, {"Deadalus and Son", 37}, {"I Know You", 42},
	{"Jenny's Faith", 44}, {"Eva in Peril", 48}, {"Lights, Camera, Action", 53}, {"Love is the Opiate", 56},
	{"American Lobbyist", 59}, {"The Prohibitionist", 63}, {"Remember My Family", 67}, {"Water and Honesty", 71},
	{"The Wronged Woman", 76} };

static const int STRANGER_STORY_COUNT = (int)(sizeof(STRANGER_STORIES) / sizeof(STRANGER_STORIES[0]));

// state of a story's last part, or -1 when the table is not where it is expected (then the payout rule below is used)
static int StrangerStoryState(int _Story)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { return -1; }

	const int* table = (const int*)(base + (uintptr_t)116927 * 4);

	if (table[0] != 200) { return -1; }

	int state = table[2 + 12 * STRANGER_STORIES[_Story].lastPart];

	return (state < 0 || state > 20) ? -1 : state;
}

// Sends a story when its last part turns to "finished" while the plugin is watching. After a load the table is compared with
// what it was before: one newly finished story together with +1 on the game's count is a story that ended inside the load
// screen; anything else is another save, and is only taken as the new starting point.
// Returns false when the table can't be read.
static bool StrangerTableTick(bool _AfterLoad, bool _CountWentUpByOne)
{
	static int s_state[STRANGER_STORY_COUNT];
	static bool s_known = false;
	static bool s_said = false;

	int now[STRANGER_STORY_COUNT];

	for (int i = 0; i < STRANGER_STORY_COUNT; i++)
	{
		now[i] = StrangerStoryState(i);

		if (now[i] < 0)
		{
			if (!s_said) { Log("stranger table: not readable, using the payout rule instead"); s_said = true; }

			return false;
		}
	}

	if (!s_said) { Log("stranger table: readable, stranger checks come from the game's own table"); s_said = true; }

	std::vector<int> done;

	for (int i = 0; i < STRANGER_STORY_COUNT; i++) { if (s_known && now[i] == 6 && s_state[i] != 6) { done.push_back(i); } }

	bool send = !done.empty() && (!_AfterLoad || (done.size() == 1 && _CountWentUpByOne));

	if (!done.empty() && !send) { Log("stranger table: " + std::to_string(done.size()) + " stories finished across a load (another save): not counted"); }

	for (int i = 0; i < STRANGER_STORY_COUNT; i++) { s_state[i] = now[i]; }

	s_known = true;

	if (!send) { return true; }

	for (int i : done)
	{
		std::string location = STRANGER_STORIES[i].location;

		Log("STRANGER DONE: " + location + " (the game's stranger table)");

		SendCheck(location);

		if (location == "Remember My Family") { std::ofstream out(OUTBOX_PATH, std::ios::app); out << "GOAL: Remember My Family\n"; }
	}

	g_lastStrangerScript.clear();
	g_lastOtherStranger.clear();

	return true;
}

// v8.0: the game's own mission table, read the same way. The mission launcher (long_update_thread) registers the 57 story
// missions with ids 1..57 and keeps one entry per mission in Global_21684: the id sits in the first field (id << 12, the low
// bits are flags, story missions have 1 in the lowest four) and the next field is the state, 3 (or 4) once the mission is done.
// Checked against a tester's game (2026-11-13): the 21 story missions sent so far were exactly the 21 entries in state 3,
// including Spare the Rod, Spoil the Bandit (id 21, script marshal04), which the objective tracker could never see.
// Layout: 4-byte index 21684 is the header, entry N is at 21686 + 14 * N.
// v8.4: sixteen names were on the wrong id (pairs and one group of four that the old script map had guessed, all marked
// "low"): 15/16, 26/27, 31/32, 38/39, 43/44/47/48, 50/51/55/56. Checked against what each mission script does (race, train,
// duel, bank, crows...) and the game's own unlock order; the missions sent the right number of checks, under swapped names.
static const char* STORY_MISSION_BY_ID[58] = { "",
	"Exodus in America",
	"New Friends, Old Problems",
	"Obstacles in Our Path",
	"This is Armadillo, USA",
	"Women and Cattle",
	"Wild Horses, Tamed Passions",
	"A Tempest Looms",
	"Political Realities in Armadillo",
	"Justice in Pike's Basin",
	"Old Swindler Blues",
	"You Shall Not Give False Testimony, Except for Profit",
	"Exhuming and Other Fine Hobbies",
	"A Gentle Drive with Friends",
	"Let the Dead Bury Their Dead",
	"Liars, Cheats and Other Proud Americans",
	"Can a Swindler Change His Spots?",
	"The Sport of Kings, and Liars",
	"A Frenchman, a Welshman and an Irishman",
	"Man is Born Unto Trouble",
	"On Shaky's Ground",
	"Spare the Rod, Spoil the Bandit",
	"The Burning",
	"Hanging Bonnie MacFarlane",
	"The Assault on Fort Mercer",
	"We Shall Be Together in Paradise",
	"Civilization, At Any Price",
	"The Demon Drink",
	"Empty Promises",
	"Mexican Caesar",
	"The Gunslinger's Tragedy",
	"Lucky in Love",
	"Landon Ricketts Rides Again",
	"The Mexican Wagon Train",
	"My Sister's Keeper",
	"Must a Savior Die?",
	"Cowards Die Many Times",
	"The Great Mexican Train Robbery",
	"Father Abraham",
	"Captain De Santa's Downfall",
	"The Gates of El Presidio",
	"An Appointed Time",
	"Bear One Another's Burdens",
	"Great Men Are Not Always Wise",
	"At Home with Dutch",
	"For Purely Scientific Purposes",
	"The Prodigal Son Returns (to Yale)",
	"And You Will Know the Truth",
	"And the Truth Will Set You Free",
	"The Outlaw's Return",
	"Pestilence",
	"Old Friends, New Problems",
	"John Marston and Son",
	"Wolves, Dogs and Sons",
	"Spare the Love, Spoil the Child",
	"By Sweat and Toil",
	"A Continual Feast",
	"The Last Enemy That Shall Be Destroyed" };

// fills _State[1..57] (-1 = entry not found); false when the table is not where it is expected
static bool ReadMissionTable(int* _State)
{
	uintptr_t base = GetGlobalPtr();

	if (base == 0) { return false; }

	const int* table = (const int*)(base + (uintptr_t)21684 * 4);
	int count = table[0];

	if (count < 60 || count > 400) { return false; }

	for (int id = 0; id <= 57; id++) { _State[id] = -1; }

	int found = 0;

	for (int n = 0; n < count && n < 200; n++)
	{
		int head = table[2 + 14 * n];
		int state = table[2 + 14 * n + 1];
		int id = head >> 12;

		if ((head & 0xF) != 1 || id < 1 || id > 57 || state < 0 || state > 10 || _State[id] != -1) { continue; }

		_State[id] = state;
		found++;
	}

	return found == 57;
}

// Same rules as the stranger table: a mission is sent when its entry turns to "done" while the plugin is watching; after a
// load, one newly finished mission together with +1 on the game's count is a mission that ended inside the load screen.
static bool MissionTableTick(bool _AfterLoad, bool _CountWentUpByOne)
{
	static int s_state[58];
	static bool s_known = false;
	static bool s_said = false;

	int now[58];

	if (!ReadMissionTable(now))
	{
		if (!s_said) { Log("mission table: not readable, using the objective tracker instead"); s_said = true; }

		return false;
	}

	if (!s_said) { Log("mission table: readable, story mission checks come from the game's own table"); s_said = true; }

	std::vector<int> done;

	for (int id = 1; id <= 57; id++)
	{
		bool finished = now[id] == 3 || now[id] == 4;
		bool was = s_state[id] == 3 || s_state[id] == 4;

		if (s_known && finished && !was) { done.push_back(id); }
	}

	bool send = !done.empty() && (!_AfterLoad || (done.size() == 1 && _CountWentUpByOne));

	if (!done.empty() && !send) { Log("mission table: " + std::to_string(done.size()) + " missions finished across a load (another save): not counted"); }

	for (int id = 1; id <= 57; id++) { s_state[id] = now[id]; }

	s_known = true;

	if (!send) { return true; }

	for (int id : done)
	{
		Log(std::string("MISSION DONE: ") + STORY_MISSION_BY_ID[id] + " (the game's mission table, id " + std::to_string(id) + ")");

		SendCheck(STORY_MISSION_BY_ID[id]);
	}

	g_lastMissionScript.clear();
	g_failedMissionScript.clear();

	return true;
}

static void MissionTrackerTick(ULONGLONG _Now)
{
	if (!g_mapsLoaded) { LoadApMaps(); }

	if (GAME::GET_GAME_STATE() != 3)
	{
		g_trackerStableAt = _Now + 4000;   // stats are reloaded during a load: compare again once it settles
		g_trackerAfterLoad = true;

		return;
	}

	// failing again during a checkpoint retry (nothing tracked): the failed mission is still the one being played
	if (UI::UI_ISACTIVE("MissionFailedMenu") && g_lastMissionScript.empty() && !g_failedMissionScript.empty()) { g_failedMissionAt = _Now; }

	if (UI::UI_ISACTIVE("MissionFailedMenu") && !g_lastMissionScript.empty())
	{
		Log("tracker: mission failed, back to free roam (" + g_lastMissionScript + ")");

		g_failedMissionScript = g_lastMissionScript;
		g_failedMissionAt = _Now;
		g_lastMissionScript.clear();
	}

	int objective = JOURNAL::GET_LAST_NOTE_OBJECTIVE();

	if (objective != g_trackerObjective)
	{
		g_trackerObjective = objective;

		auto h = g_hashScript.find((unsigned int)objective);

		if (h != g_hashScript.end())
		{
			auto info = g_scriptInfo.find(h->second);

			if (info != g_scriptInfo.end() && info->second.kind == "stranger")
			{
				if (g_lastStrangerScript != h->second)
				{
					Log("tracker: stranger " + info->second.location + " part " + info->second.group + " (" + h->second + ")");

					// v7.3: remember (per multiworld) that this story was started, and in which order they were last seen
					long long seq = ProgressGet("strangerseq") + 1;

					ProgressSet("strangerseq", seq);
					ProgressSet("strangerseen:" + info->second.location, seq);
				}

				g_lastStrangerScript = h->second;
				g_lastOtherStranger.clear();
			}
			else if (info == g_scriptInfo.end() && h->second.rfind("rcm_", 0) == 0)
			{
				// v7.3: a stranger story that is not a check (Bonnie's jobs, the Sasquatch hunter, ...). It was taken for a story
				// mission before. When its story ends the count goes up too, and nothing must be sent for it.
				if (g_lastOtherStranger != h->second) { Log("tracker: stranger story that is not a check (" + h->second + ")"); }

				g_lastOtherStranger = h->second;
			}
			else
			{
				if (g_lastMissionScript != h->second)
				{
					Log("tracker: mission " + (info != g_scriptInfo.end() ? info->second.location : std::string("?")) + " (" + h->second + ")");
				}

				g_lastMissionScript = h->second;
			}
		}
	}

	long long miss = (long long)std::lround(StatGet(9));
	long long rcmc = (long long)std::lround(StatGet(407));

	if (g_prevMiss < 0)
	{
		if (_Now < g_trackerStableAt) { return; }

		g_prevMiss = miss;
		g_prevRcmc = rcmc;

		return;
	}

	// v6.1 beta 2: do not throw the old counts away across a load. A mission can end INSIDE a load screen (Exodus in America:
	// sn_miss went 0 -> 1 while the game state was 5), and starting over after the load lost that check. After a load the counts
	// are compared once it settles: exactly +1 with a tracked mission is that mission; any other jump is a different save.
	if (_Now < g_trackerStableAt) { return; }

	bool afterLoad = g_trackerAfterLoad;
	g_trackerAfterLoad = false;

	// the game's own mission table decides when it can be read; the objective tracker below is only the fallback
	bool missionTable = MissionTableTick(afterLoad, miss == g_prevMiss + 1);

	if (miss > g_prevMiss && !missionTable)
	{
		// across a load, +1 is a mission that ended inside the load screen if one was being played: tracked, failed and retried
		// from a checkpoint, or the raft to Mexico (which the plugin cannot see and which ends in a load)
		LoadSentChecks();

		bool raftNext = g_sentChecks.count("The Assault on Fort Mercer") && !g_sentChecks.count("We Shall Be Together in Paradise");

		if (!afterLoad || (miss == g_prevMiss + 1 && (!g_lastMissionScript.empty() || !g_failedMissionScript.empty() || raftNext))) { MissionCompleted(); }
		else
		{
			Log("tracker: missions completed went " + std::to_string(g_prevMiss) + " -> " + std::to_string(miss) + " across a load (another save): not counted");

			g_lastMissionScript.clear();   // v8.0: whatever was tracked belonged to the other save
			g_failedMissionScript.clear();
		}
	}

	// v7.3: honor / fame / cash a moment ago, to see what a stranger story's ending paid out
	struct PaySample { ULONGLONG at; int honor, fame, cash; };
	static std::deque<PaySample> s_pay;
	static ULONGLONG s_strangerDue = 0;
	static PaySample s_strangerBefore = {};

	PaySample sample = { _Now, (int)std::lround(StatGet(1)), (int)std::lround(StatGet(3)), (int)std::lround(StatGet(0)) };

	if (afterLoad) { s_pay.clear(); }

	if (s_pay.empty() || _Now >= s_pay.back().at + 250) { s_pay.push_back(sample); }

	while (s_pay.size() > 1 && s_pay[1].at + 2000 <= _Now) { s_pay.pop_front(); }   // the front is the value about 2 s ago

	// the game's own stranger table decides when it can be read; the payout rule below is only the fallback
	bool strangerTable = StrangerTableTick(afterLoad, rcmc == g_prevRcmc + 1);

	if (rcmc > g_prevRcmc && !strangerTable)
	{
		if (!afterLoad || (rcmc == g_prevRcmc + 1 && !g_lastStrangerScript.empty()))
		{
			// the payout can land a moment after the count: decide 1.5 s from now
			if (s_strangerDue == 0) { s_strangerBefore = s_pay.front(); }

			s_strangerDue = _Now + 1500;
		}
		else { Log("tracker: stranger parts went " + std::to_string(g_prevRcmc) + " -> " + std::to_string(rcmc) + " across a load (another save): not counted"); }
	}

	if (s_strangerDue != 0 && _Now >= s_strangerDue)
	{
		s_strangerDue = 0;

		StrangerPartCompleted(sample.honor - s_strangerBefore.honor, sample.fame - s_strangerBefore.fame, sample.cash - s_strangerBefore.cash,
			s_strangerBefore.honor, s_strangerBefore.fame);
	}

	g_prevMiss = miss;
	g_prevRcmc = rcmc;
}

// ---------- received items ----------
static const char* ITEMS_PATH = "rdr1_ap_items.txt";

static std::string AnimalKey(const std::string& _Animal)
{
	std::string a = Lower(_Animal);

	if (a == "grizzly bear") { return "grizzly"; }
	if (a == "black bear") { return "bear"; }

	return a;
}

// v5.22: a trap first shows a warning, then fires 2-4 s later so it can be dodged or fought.
struct PendingTrap
{
	std::string command;
	std::string title;     // big warning text
	std::string text;      // help line under it
};

static std::deque<PendingTrap> g_trapQueue2;
static int g_itemsThisTick = 0;   // flood control: a big batch (first connect) gets one summary line instead of 30 popups

static void QueueTrap(const std::string& _Command, const std::string& _Title, const std::string& _Text)
{
	g_trapQueue2.push_back({ _Command, _Title, _Text });
}

static void Announce(const std::string& _Title, const std::string& _Text, bool _Big)
{
	if (g_itemsThisTick > 3) { return; }

	ApBig(_Title, _Text);

	ApSound(_Big ? "HUD_MINIGAME_WIN_MASTER" : "ITEM_USE_SUCCESS_MASTER");   // v6.2: progression items get the bigger sound
}

// v6.1 beta 2: Fame / Honor / Cash fillers survive a checkpoint reload. The game restores the stats of its last checkpoint when a
// mission fails or the player reloads, which silently took back an Honor +20 that arrived after that checkpoint (seen in test:
// honor 0 -> 20 from the item, a failed mission, then 20 -> 0 on the reload). Every grant since the last load is remembered; when
// a load finishes, the grants are given again only if the stat is back EXACTLY where it was right before the first of them.
// v7.1 fix (tester: money handed out twice after a cab ride and a reload): the old rule "below the value right after the
// grant" also fired when the player had simply spent money (or lost honor) since, and the re-grant was remembered as a new
// grant, so every later load paid out again.
struct StatGrant { int id; float amount; float before; };
static std::vector<StatGrant> g_grantsSinceLoad;

static void GrantStat(int _Id, float _Amount, float _Before = -1.0e9f)
{
	float before = (_Before > -1.0e8f) ? _Before : StatGet(_Id);

	if (_Id == 0) { CashAddCommand((int)_Amount); }
	else { StatChangeCommand("add", std::string(_Id == 1 ? "honor " : "fame ") + std::to_string((int)_Amount)); }

	g_grantsSinceLoad.push_back({ _Id, _Amount, before });
}

// v8.2 (tester: Chewing Tobacco received, then a save loaded, and it was gone): consumables get the same treatment. The game
// only knows satchel items by a hash, so the hash is learned by counting the satchel before and after the item is added. After
// a load, an item whose count is back exactly where it was before the first grant is given again.
// v8.5: counted by NAME. v8.3/v8.4 walked the satchel with ACTOR_GET_ITEM_CRC_AT_INDEX(player, i) and GET_ITEM_COUNT(player, crc),
// but the game's scripts call them (index, actor) and GET_ITEM_COUNT(name, actor): the walk found nothing ("not found in the
// satchel afterwards" for every consumable in the Dec 19 playtest), so nothing was ever given back after a load.
struct ItemGrant { std::string name; std::string internal; int before; };
static std::vector<ItemGrant> g_itemGrantsSinceLoad;

static int ItemCountByName(const std::string& _Internal)
{
	return Invoke<0xD91ED898, int>(_Internal.c_str(), ACTOR::GET_PLAYER_ACTOR(-1));   // INVENTORY::GET_ITEM_COUNT(name, actor)
}

static void GiveConsumable(const std::string& _Name, const std::string& _Internal, int _Count, int _Before = -1)
{
	int had = ItemCountByName(_Internal);

	int result = INVENTORY::ADD_ITEM(_Internal.c_str(), ACTOR::GET_PLAYER_ACTOR(-1), _Count);

	int now = ItemCountByName(_Internal);

	Log("consumable: " + _Name + " (" + _Internal + ") x" + std::to_string(_Count) + " added, result " + std::to_string(result)
		+ ", count " + std::to_string(had) + " -> " + std::to_string(now));

	if (had >= 0 && had < 1000) { g_itemGrantsSinceLoad.push_back({ _Name, _Internal, _Before >= 0 ? _Before : had }); }
}

// v8.5: undo the weapon locks older builds set when they took a picked-up gun away (the lock seems to be kept in the save).
// A locked gun is given to no one: mission enemies who should carry it spawn unarmed. Unlocked again here, at the start and
// after every load: the Cattleman and the Carbine Repeater (the game unlocks both in the first missions, and they are the guns
// that were seen locked), and any gun the plugin took away this session. Unlocking gives John nothing; shops stay blocked.
static void RepairWeaponLocks(const char* _Reason)
{
	std::set<int> ids = g_strayLocked;
	ids.insert((int)WEAPON_REVOLVER_Cattleman);
	ids.insert((int)WEAPON_REPEATER_Carbine);

	std::string fixed;

	for (int id : ids)
	{
		if (WEAPON::IS_WEAPONENUM_LOCKED((WeaponModel)id))
		{
			WEAPON::SET_WEAPONENUM_LOCKED((WeaponModel)id, false);

			fixed += " " + WeaponLabel((WeaponModel)id);
		}
	}

	if (!fixed.empty()) { Log(std::string("weapon locks repaired (") + _Reason + "):" + fixed); }
}

static void ItemGrantReload()
{
	std::vector<ItemGrant> grants;
	grants.swap(g_itemGrantsSinceLoad);   // the list starts over at every load

	std::set<std::string> done;

	for (const ItemGrant& first : grants)
	{
		if (!done.insert(first.internal).second) { continue; }

		int total = 0;

		for (const ItemGrant& g : grants) { if (g.internal == first.internal) { total++; } }

		int now_count = ItemCountByName(first.internal);

		if (now_count == first.before)
		{
			Log("item grants: load took back " + std::to_string(total) + " x " + first.name + " (back to " + std::to_string(now_count) + "): giving again");

			for (int i = 0; i < total; i++) { GiveConsumable(first.name, first.internal, 1, first.before); }
		}
		else
		{
			Log("item grants: " + first.name + " count is " + std::to_string(now_count) + " after the load (was " + std::to_string(first.before)
				+ " before the grant): the save kept it, nothing given");
		}
	}
}

static void StatGrantReloadTick()
{
	static int s_prevState = -1;
	static ULONGLONG s_checkAt = 0;

	int state = GAME::GET_GAME_STATE();
	ULONGLONG now = GetTickCount64();

	if (s_prevState == 5 && state == 3) { s_checkAt = now + 4000; }

	s_prevState = state;

	if (s_checkAt == 0 || now < s_checkAt || state != 3) { return; }

	s_checkAt = 0;

	std::vector<StatGrant> grants;
	grants.swap(g_grantsSinceLoad);   // the list starts over at every load

	for (int id : { 0, 1, 3 })
	{
		float firstBefore = 0.0f, total = 0.0f;
		bool any = false;

		for (const StatGrant& g : grants) { if (g.id == id) { if (!any) { firstBefore = g.before; } total += g.amount; any = true; } }

		if (!any) { continue; }

		float now_value = StatGet(id);
		std::string what = id == 0 ? "cash" : (id == 1 ? "honor" : "fame");

		if (std::fabs(now_value - firstBefore) < 0.5f)
		{
			Log("stat grants: load took back AP " + what + " (back to " + std::to_string(now_value) + ", the value before the grant): giving "
				+ std::to_string(total) + " again");

			GrantStat(id, total, firstBefore);   // remembered with the same "before", so a second reload is handled the same way
		}
		else
		{
			Log("stat grants: " + what + " is " + std::to_string(now_value) + " after the load (was " + std::to_string(firstBefore)
				+ " before the grant): the save kept the grant, nothing given");
		}
	}

	ItemGrantReload();

	RepairWeaponLocks("load");
}

static void ApplyApItem(const std::string& _Item, const std::string& _Sender)
{
	std::string from = _Sender.empty() ? std::string() : "from " + _Sender;
	Actor player = ACTOR::GET_PLAYER_ACTOR(-1);

	g_itemsThisTick++;

	int weapon = -1;

	for (int i = 0; i < TEST_WEAPON_COUNT; i++) { if (_Item == TEST_WEAPONS[i].name) { weapon = i; } }

	if (weapon >= 0)
	{
		ReceivedCommand(std::string("add ") + TEST_WEAPONS[weapon].name);

		Announce(_Item, from, true);

		return;
	}

	if (_Item == "Progressive Dead Eye")
	{
		long long level = (std::min)(4LL, ProgressGet("deadeye") + 1);

		ProgressSet("deadeye", level);

		g_deadeyeLevel = (int)level;

		ApplyDeadEyeLevel(true);

		static const char* NAMES[] = { "", "Dead Eye", "Dead Eye: Auto Lock-On", "Dead Eye: Target Painting", "Dead Eye: Fast Recovery" };

		Announce(NAMES[level], from, true);

		return;
	}


	if (_Item.rfind("Outfit: ", 0) == 0)
	{
		const auto& OUTFITS = OUTFIT_INTERNAL;

		auto it = OUTFITS.find(_Item.substr(8));

		// outfits are saved by the game itself, and re-applied from the progress file after a load (see ApplySavedOutfits)
		if (it != OUTFITS.end()) { g_receivedOutfits.insert(it->second); OutfitGive(it->second); ProgressSet("outfit:" + it->second, 1); }

		Announce(_Item.substr(8), from, true);

		return;
	}

	if (_Item == "Max Ammo") { MaxAmmo(); Announce("Max Ammo", from, false); return; }

	if (_Item == "Dead Eye Refill")
	{
		// v6.4: a full meter is 100 points (the game's own refills use 100); 1000 overflowed and the meter wrapped around
		ACTOR::SET_PLAYER_DEADEYE_POINTS(player, 100.0f, true);

		Announce("Dead Eye Refill", from, false);

		return;
	}


	// v6.2: Fame / Honor +50 (GrantStat gives them again if a checkpoint reload takes them back)
	if (_Item == "Seth Missions Gate") { g_sethGateReceived = true; Announce(_Item, from, true); Log("seth gate received"); return; }   // v7.1
	if (_Item == "Bounty License") { g_bountyLicenseReceived = true; Announce(_Item, from, true); Log("bounty license received"); return; }   // v8.3
	if (_Item == "Fame +50") { GrantStat(3, 50.0f); ApBig("Fame +50", from); ApSound("HUD_NOTORIETY_MASTER"); return; }
	if (_Item == "Honor +50") { GrantStat(1, 50.0f); ApBig("Honor +50", from); ApSound("HUD_HONOR_MASTER"); return; }

	// v6.2: consumables go straight into the satchel (internal names tested with "additem")
	{
		static const std::map<std::string, std::string> CONSUMABLES = {
			{ "Snake Oil", "SNAKE_OIL" }, { "Tonic", "TONIC" }, { "Medicine", "MEDS_LVL1" }, { "Moonshine", "MOONSHINE" },
			{ "Chewing Tobacco", "CHEWING_TOBACCO" },
		};
		auto c = CONSUMABLES.find(_Item);

		if (c != CONSUMABLES.end())
		{
			GiveConsumable(_Item, c->second, 1);

			Announce(_Item, from, false);

			return;
		}
	}

	if (_Item.size() > 6 && _Item[0] == '$' && _Item.find(" Cash") != std::string::npos)
	{
		GrantStat(0, (float)std::atoi(_Item.c_str() + 1));   // the game's own cash popup

		return;
	}

	// traps
	if (_Item.size() > 12 && _Item.compare(_Item.size() - 12, 12, " Ambush Trap") == 0)
	{
		std::string animal = _Item.substr(0, _Item.size() - 12);

		QueueTrap(animal == "Random Animal" ? "spawn" : "spawn " + AnimalKey(animal), "Something Is Stalking You", "");

		return;
	}

	if (_Item == "Gang Attack Trap") { QueueTrap("gangattack", "Riders On The Horizon", ""); return; }
	if (_Item == "Lawmen Posse Trap") { QueueTrap("posse", "The Law Is Coming", ""); return; }
	if (_Item == "Dead Eye Drain Trap") { QueueTrap("deadeyedrain", "", ""); return; }   // one alert only ("Dead Eye Drained")
	if (_Item == "Drunk Trap") { QueueTrap("drunk 30", "Somebody Spiked Your Drink", ""); return; }
	if (_Item == "Slow Motion Trap") { QueueTrap("slowmo 10", "Time Slows Down", ""); return; }
	if (_Item == "Stampede Trap") { QueueTrap("stampede", "The Ground Is Shaking", ""); return; }
	if (_Item == "Out of Bullets Trap") { QueueTrap("outofbullets", "Your Gunbelt Feels Light", ""); return; }
	if (_Item == "Lightning Storm Trap") { QueueTrap("lightning", "Bolt From the Sky", ""); return; }
	if (_Item == "Duel Trap") { QueueTrap("duel", "A Challenger Approaches...", ""); return; }
	// v6.4: the Herbert Moon trap was taken out (his lines never played in game). Older seeds can still send it: it becomes the
	// drunk trap.
	if (_Item == "Herbert Moon Trap") { QueueTrap("drunk 30", "Somebody Spiked Your Drink", ""); return; }

	Log("ap item: unknown item '" + _Item + "'");

	Announce(_Item, from, false);
}

static void ApModeChanged()
{
	g_syncOn = g_apMode && !g_vanillaWeapons;
	g_shopRules = g_apMode;

	if (g_syncOn)
	{
		// first connection mid-game: take away the guns that were not received (and give the received ones) once it is safe
		g_syncAt = GetTickCount64() + 3000;
		g_syncGiveUp = g_syncAt + 90000;
	}

	if (g_apMode)
	{
		g_deadeyeLevel = (int)ProgressGet("deadeye");

		ApplyDeadEyeLevel(true);
	}

	Log(std::string("ap mode: ") + (g_apMode ? "on" : "off") + " sync=" + std::to_string(g_syncOn) + " shoprules=" + std::to_string(g_shopRules)
		+ " vanilla_weapons=" + std::to_string(g_vanillaWeapons) + " deadeye=" + std::to_string(g_deadeyeLevel));
}

// Switches all per-run files to rdr1_ap_seeds\<seed>\ and reloads them. Returns true when the seed changed.
static bool UseSeed(const std::string& _Seed)
{
	std::string clean;

	for (char c : _Seed) { clean += (std::isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_'; }

	if (clean.empty()) { return false; }

	std::string dir = std::string("rdr1_ap_seeds\\") + clean;

	if (dir == g_seedDir) { return false; }

	std::error_code ec;

	std::filesystem::create_directories(dir, ec);

	bool fresh = !std::filesystem::exists(dir + "\\rdr1_ap_progress.txt");

	g_seedDir = dir;

	{ std::ofstream last("rdr1_ap_lastseed.txt", std::ios::trunc); last << clean << "\n"; }

	// everything that belongs to a run is reloaded from the new folder
	g_progress.clear();
	g_progressLoaded = false;
	g_gangKillsLoaded = false;
	for (int g = 0; g < GANG_COUNT; g++) { g_gangKills[g] = 0; }
	g_sentChecks.clear();
	g_sentLoaded = false;
	g_received.clear();
	g_receivedLoaded = false;
	g_prevMiss = -1;
	g_prevRcmc = -1;

	Log("seed folder: " + dir + (fresh ? " (new run)" : " (continuing)") + ", error=" + std::to_string(ec.value()));

	if (fresh) { ApBig("Archipelago", "Connected to a new multiworld"); }
	else { ApSay("Archipelago run resumed"); }

	return true;
}

// v6.2 tally (F9): the client writes "tally <label>|<done>|<total>" lines into the items file (it knows every location of the
// seed); F9 shows them in one help box. Without a client it falls back to counting the checks this game has sent.
static std::vector<std::pair<std::string, std::string>> g_tally;   // label, "done/total"
static ULONGLONG g_tallyUntil = 0;   // the tally stays up 30 s, or until F9 is pressed again
static bool g_tallyColor = true;     // v6.4: coloured labels, white numbers ("tallycolor 0" turns it off)

// v6.4: the game's text takes a colour tag "<0xRRGGBB>" (the poker / liar's dice scripts colour the player's name this way);
// it holds until the next tag, so every label gets its colour and every number goes back to white.
static std::string TallyColor(const std::string& label)
{
	static const std::map<std::string, std::string> colors = {
		{"Archipelago", "0xE8C878"}, {"Story", "0xF0C040"}, {"Strangers", "0xF09A48"}, {"Hideouts", "0xE85050"},
		{"Gang Kills", "0xE85050"}, {"Hat Tricks", "0xE8E070"}, {"Minigames", "0x60D0B0"}, {"Bounties", "0xD0A070"},
		{"Shops", "0x78B8F0"}, {"All checks", "0xF0C040"}, {"Items received", "0xC098F0"}, {"Cash received", "0x70E070"},
		{"Traps survived", "0xF070C0"}, {"Checks sent", "0xF0C040"}, {"Dead Eye", "0xFF9A3C"}, {"Outfits", "0xF2A0A0"}};
	auto it = colors.find(label);
	return it == colors.end() ? std::string("0xF0C040") : it->second;
}

// v7.0: shorter names on screen (the client still sends the long ones)
static std::string TallyLabel(const std::string& label)
{
	if (label == "Items received") { return "Items"; }
	if (label == "Cash received") { return "Cash"; }
	if (label == "Traps survived") { return "Traps"; }
	return label;
}

static std::string TallyEntry(const std::string& label, const std::string& value)
{
	std::string shown = TallyLabel(label);

	if (!g_tallyColor) { return value.empty() ? shown : shown + " " + value; }
	return "<" + TallyColor(label) + ">" + shown + (value.empty() ? std::string() : " <0xFFFFFF>" + value);
}

static void HideTally()
{
	Invoke<0x0095B908, void>();   // HUD::HUD_CLEAR_HELP (hash of the name; used by the game's scripts, not in the SDK header)

	g_tallyUntil = 0;
}

static void ShowTally()
{
	if (g_tallyUntil != 0 && GetTickCount64() < g_tallyUntil) { HideTally(); return; }   // second press closes it

	// v7.0: the help text breaks (stray symbols after the last entry) once it gets long: ~680 characters / 44 colour tags in
	// v6.4, still at ~550 / 31. So: no "Archipelago" title and no Items / Cash / Traps lines (tester), separators without a tag
	// of their own (each number is already white), and past TALLY_MAX_LEN characters or TALLY_MAX_TAGS tags the rest is plain.
	static const size_t TALLY_MAX_LEN = 440;   // v7.0 test: 517 characters / 29 tags still broke
	static const int TALLY_MAX_TAGS = 24;
	static const std::set<std::string> SKIP = { "Items received", "Cash received", "Traps survived" };

	std::vector<std::pair<std::string, std::string>> entries;

	for (const auto& e : g_tally) { if (!SKIP.count(e.first) && e.first != "All checks") { entries.push_back(e); } }
	for (const auto& e : g_tally) { if (e.first == "All checks") { entries.push_back(e); } }   // v7.0: the total goes last (tester)

	if (entries.empty())
	{
		entries.push_back({ "Checks sent", std::to_string(g_sentChecks.size()) });
		entries.push_back({ "(connect the client for totals)", "" });
	}

	// v7.1 (tester): the title is back as "Archipelago NN%" (all checks done), and the All checks entry is gone.
	std::string percent;

	for (const auto& e : entries)
	{
		size_t slash = e.second.find('/');

		if (e.first == "All checks" && slash != std::string::npos)
		{
			int done = std::atoi(e.second.substr(0, slash).c_str()), total = std::atoi(e.second.substr(slash + 1).c_str());

			if (total > 0) { percent = std::to_string(done * 100 / total) + "%"; }
		}
	}

	entries.erase(std::remove_if(entries.begin(), entries.end(), [](const std::pair<std::string, std::string>& e) { return e.first == "All checks"; }), entries.end());

	std::string text;
	int tags = 0;
	bool colour = g_tallyColor;

	if (!percent.empty())
	{
		text = g_tallyColor ? "<0xE8C878>Archipelago <0xFFFFFF>" + percent : "Archipelago " + percent;
		tags = g_tallyColor ? 2 : 0;
	}

	for (const auto& entry : entries)
	{
		std::string sep = text.empty() ? std::string() : std::string(" | ");
		std::string plain = sep + TallyLabel(entry.first) + (entry.second.empty() ? std::string() : " " + entry.second);

		if (colour)
		{
			std::string coloured = sep + TallyEntry(entry.first, entry.second);
			int need = 2;   // label colour + white (for a label with no number, the white tag comes after it)

			if (tags + need <= TALLY_MAX_TAGS && text.size() + coloured.size() <= TALLY_MAX_LEN)
			{
				text += coloured;
				tags += need;

				if (entry.second.empty()) { text += "<0xFFFFFF>"; }   // back to white after a label with no number
				continue;
			}

			colour = false;   // over budget: plain from here on (the previous number left the text white)
		}

		text += plain;
	}

	HUD::PRINT_HELP_B(text.c_str(), 30.0f, true, 1, 0, 0, 0, 0);

	g_tallyUntil = GetTickCount64() + 30000;

	ApSound("HUD_MENU_JOURNAL_MASTER");

	Log("tally: " + text);
}

// v8.1: true when the player's normal saves were in place at game start. The items file then only counts while a client keeps
// it fresh (the client touches it every few seconds), so a file left behind by an earlier session can't switch the
// randomizer on over a normal save.
static bool g_normalSaves = false;

static void ApItemsTick()
{
	if (g_normalSaves)
	{
		std::error_code error;
		auto written = std::filesystem::last_write_time(ITEMS_PATH, error);

		if (error || std::filesystem::file_time_type::clock::now() - written > std::chrono::seconds(90)) { return; }

		Log("a client is connected: Archipelago is on");

		g_normalSaves = false;
	}

	std::ifstream in(ITEMS_PATH);

	if (!in) { return; }

	std::string line;
	std::vector<std::string> lines;

	while (std::getline(in, line)) { line = Trim(line); if (!line.empty()) { lines.push_back(line); } }

	in.close();

	{
		std::vector<std::pair<std::string, std::string>> tally;

		for (const std::string& l : lines)
		{
			if (l.rfind("tally ", 0) != 0) { continue; }

			std::string rest = l.substr(6);
			size_t a = rest.find('|'), b = rest.find('|', a == std::string::npos ? a : a + 1);

			if (a == std::string::npos) { continue; }

			std::string label = rest.substr(0, a);
			std::string done = b == std::string::npos ? rest.substr(a + 1) : rest.substr(a + 1, b - a - 1);
			std::string total = b == std::string::npos ? std::string() : rest.substr(b + 1);

			tally.push_back({label, done + (total.empty() ? std::string() : "/" + total)});
		}

		g_tally.swap(tally);
	}

	long long applied = ProgressGet("ap_index");
	long long appliedBefore = applied;
	bool modeBefore = g_apMode;

	// v8.2 (tester): items are only handed over inside a running game. At the main menu, on a loading screen or in a cutscene
	// they wait in the file: tonics, medicine and Max Ammo given there were lost (the game had no inventory to put them in),
	// which is what happened to everything that was waiting when a new game was started.
	static bool s_saidWaiting = false;
	bool canGive = GAME::GET_GAME_STATE() == 3 && !CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING()
		&& !HEALTH::IS_ACTOR_DEAD(ACTOR::GET_PLAYER_ACTOR(-1));

	g_itemsThisTick = 0;
	bool vanillaBefore = g_vanillaWeapons;

	for (const std::string& l : lines)
	{
		if (l.rfind("seed ", 0) == 0)
		{
			std::string seed = Trim(l.substr(5));

			if (UseSeed(seed)) { applied = ProgressGet("ap_index"); }

			g_apMode = true;

			continue;
		}

		if (l.rfind("option ", 0) == 0)
		{
			std::string rest = Trim(l.substr(7));

			if (rest == "sounds off") { g_sounds = false; } else if (rest == "sounds on") { g_sounds = true; }
			if (rest.rfind("gang_kill_checks ", 0) == 0) { g_gangKillChecks = std::atoi(rest.c_str() + 17); }
			if (rest.rfind("hat_tricks ", 0) == 0) { g_hatTrickChecks = std::atoi(rest.c_str() + 11); }
			if (rest.rfind("minigame_wins ", 0) == 0) { g_minigameWins = std::atoi(rest.c_str() + 14); }
			if (rest.rfind("bounty_checks ", 0) == 0) { g_bountyChecks = std::atoi(rest.c_str() + 14); }
			if (rest == "fame_ranks on") { g_fameRanks = true; } else if (rest == "fame_ranks off") { g_fameRanks = false; }
			if (rest == "honor_ranks good") { g_honorRanks = 1; } else if (rest == "honor_ranks bad") { g_honorRanks = 2; }
			else if (rest == "honor_ranks off") { g_honorRanks = 0; }
			if (rest == "found_popups off") { g_foundPopups = false; } else if (rest == "found_popups on") { g_foundPopups = true; }
			if (rest == "outfits on") { g_outfitItems = true; } else if (rest == "outfits off") { g_outfitItems = false; }
			if (rest == "seth_gate on") { g_sethGateOn = true; } else if (rest == "seth_gate off") { g_sethGateOn = false; }
			if (rest == "bounty_license on") { g_bountyLicenseOn = true; } else if (rest == "bounty_license off") { g_bountyLicenseOn = false; }

			if (rest == "weapon_mode vanilla") { g_vanillaWeapons = true; }
			else if (rest.rfind("weapon_mode ", 0) == 0) { g_vanillaWeapons = false; }

			if (ProgressGet("opt_vanilla") != (g_vanillaWeapons ? 1 : 0)) { ProgressSet("opt_vanilla", g_vanillaWeapons ? 1 : 0); }

			continue;
		}

		if (l.rfind("tally ", 0) == 0) { continue; }

		size_t a = l.find('|');

		if (a == std::string::npos) { continue; }

		long long index = std::atoll(l.substr(0, a).c_str());
		size_t b = l.find('|', a + 1);
		std::string item = Trim(l.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1));
		std::string sender = b == std::string::npos ? "" : Trim(l.substr(b + 1));

		if (item.rfind("Outfit: ", 0) == 0)
		{
			auto o = OUTFIT_INTERNAL.find(item.substr(8));

			if (o != OUTFIT_INTERNAL.end()) { g_receivedOutfits.insert(o->second); }
		}

		if (item == "Seth Missions Gate") { g_sethGateReceived = true; }
		if (item == "Bounty License") { g_bountyLicenseReceived = true; }

		if (index <= applied) { continue; }

		if (!canGive)
		{
			if (!s_saidWaiting) { Log("ap items: waiting for the game (menu, loading screen or cutscene) before giving item #" + std::to_string(index)); s_saidWaiting = true; }

			continue;
		}

		s_saidWaiting = false;

		Log("ap item #" + std::to_string(index) + ": " + item + (sender.empty() ? "" : " from " + sender));

		ApplyApItem(item, sender);

		applied = index;

		ProgressSet("ap_index", applied);
	}

	g_outfitListRead = true;

	if (g_itemsThisTick > 3) { ApBig("Archipelago", std::to_string(applied - appliedBefore) + " items received"); }

	if (g_apMode != modeBefore || g_vanillaWeapons != vanillaBefore) { ApModeChanged(); }
}

static void TrapQueueTick(ULONGLONG _Now)
{
	static ULONGLONG s_next = 0;

	if (g_trapQueue2.empty() || _Now < s_next) { return; }

	if (!SafeToDeliver() || !ACTOR::IS_PLAYER_CONTROLLABLE(-1)) { return; }

	// v6.5c: a duel needs John on foot; the duel trap waits (and holds the traps behind it) until he gets off his horse
	if (g_trapQueue2.front().command == "duel" && (!OnFoot() || g_duelState != 0 || g_duelWaitFoot)) { return; }

	PendingTrap trap = g_trapQueue2.front();

	g_trapQueue2.pop_front();

	ULONGLONG delay = 3000 + (ULONGLONG)(std::rand() % 2001);   // Beta: warning first, the trap 3-5 s later

	s_next = _Now + 10000;   // a burst of traps is spread out

	if (trap.title.empty()) { delay = 0; }   // traps that announce themselves (Dead Eye drain)

	Log("trap warning: " + trap.title + ", '" + trap.command + "' fires in " + std::to_string(delay) + " ms");

	if (!trap.title.empty()) { ApBig(trap.title, trap.text); ApSound("HUD_FAILED_DELAY_MASTER"); }

	if (trap.command == "duel") { DuelMusic(); }   // the music starts with the warning

	g_delayed.push_back({ _Now + delay, trap.command });
}


// ---------------------------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------------------------

void Application::Initialize(HMODULE _Module)
{
	ScriptRegister(_Module, []
	{
		Log("script v8.5 (after Beta 4.2) started");

		LoadApMaps();

		// v8.1: commands left over from an earlier session are thrown away (tester: a DeathLink that arrived after the game was
		// closed blew John up as soon as the next game started)
		std::remove(IN_PATH);

		// v8.1: the client records which saves are in place (rdr1_ap_saves\state.txt). With the player's NORMAL saves in place
		// and no client connected, the plugin stays out of the way: it used to resume the last multiworld on a normal save and
		// gave its guns and outfits, set its Dead Eye level and locked its missions there (tester). It still wakes up as soon
		// as a client writes the items file.
		bool& normalSaves = g_normalSaves;

		{
			std::ifstream state("rdr1_ap_saves\\state.txt");
			std::string line;

			normalSaves = std::getline(state, line) && Trim(line).rfind("ap ", 0) != 0;
		}

		if (normalSaves) { Log("normal saves are in place (rdr1_ap_saves\\state.txt): the last multiworld is not resumed"); }

		{
			// v5.22: resume the last multiworld (offline play still follows its rules and records its checks)
			std::ifstream last("rdr1_ap_lastseed.txt");
			std::string seed;

			if (!normalSaves && std::getline(last, seed) && !Trim(seed).empty())
			{
				UseSeed(Trim(seed));

				g_apMode = true;
				g_vanillaWeapons = ProgressGet("opt_vanilla") > 0;

				ApModeChanged();
			}
		}

		ApSay(Tag("red", "Red Dead Redemption") + " randomizer Beta 4.2 loaded");

		ULONGLONG nextBeat = 0;
		ULONGLONG nextPoll = 0;
		ULONGLONG nextWatch = 0;
		ULONGLONG nextActorScan = 0;
			ULONGLONG nextCleanup = 0;
			ULONGLONG nextDeadeye = 0;
			ULONGLONG nextPerfLog = 0;
			ULONGLONG nextWeaponWatch = 0;
			ULONGLONG nextShopWatch = 0;
		bool f7 = false, statKeyA = false, statKeyB = false, f9 = false;

		while (true)
		{
			ULONGLONG now = GetTickCount64();

			if (now >= nextBeat)
			{
				Log("heartbeat");

				nextBeat = now + 30000;
			}

			// Watch game state for anything that looks like mission start/end
			if (now >= nextWatch)
			{
				nextWatch = now + 250;

				WatchValue("game_state", GAME::GET_GAME_STATE());
				WatchValue("hud_showing_objective", HUD::HUD_IS_SHOWING_OBJECTIVE());
				WatchValue("minigame_running", MINIGAME::IS_MINIGAME_RUNNING() ? 1 : 0);
				WatchValue("stat_missions", (int)StatGet(9));   // v5.20m: sn_miss
				WatchValue("stat_failed", (int)StatGet(10));
				WatchValue("stat_money", (int)StatGet(0));
				WatchValue("stat_btin", (int)StatGet(408));
				EncounterTick();

				BountyTick();

				BlackjackTick();
				MissionTrackerTick(now);
				StatChecksTick(now);
				WatchValue("stat_btcm", (int)StatGet(409));
				WatchValue("stat_honor", (int)StatGet(1));
				WatchValue("stat_fame", (int)StatGet(3));
				WatchValue("stat_fame_rank", (int)StatGet(4));
				WatchValue("stat_honor_rank", (int)StatGet(2));
				WatchValue("stat_bounty", (int)StatGet(223));
				WatchValue("stat_kills_law", (int)StatGet(29));
				WatchValue("mission_failed_menu", UI::UI_ISACTIVE("MissionFailedMenu") ? 1 : 0);   // v5.20k: the scripts use this layer for "mission failed"

				// v5.20k: opt-in probe ("mgprobe 1") of the two unnamed MINIGAME natives and the duel score while a minigame runs.
				if (g_mgProbe && MINIGAME::IS_MINIGAME_RUNNING())
				{
					WatchValue("mg_6AAD0420", MINIGAME::_0x6AAD0420(0, 0, 0, 0));
					WatchValue("mg_655D350B", MINIGAME::_0x655D350B(0, 0, 0, 0));
					WatchValue("mg_duel_score", ENTITY::GET_CURRENT_DUEL_SCORE(0));
				}
				WatchValue("targeted_journal_entry", JOURNAL::GET_TARGETED_JOURNAL_ENTRY());
				WatchValue("stat_message_showing", HUD::IS_STAT_MESSAGE_SHOWING());
				WatchValue("cutscene_playing", CUTSCENE::CUTSCENE_MANAGER_IS_CUTSCENE_PLAYING() ? 1 : 0);
				WatchValue("player_controllable_0", ACTOR::IS_PLAYER_CONTROLLABLE(0));
				WatchValue("player_controllable_m1", ACTOR::IS_PLAYER_CONTROLLABLE(-1));
				WatchMissionSignals(now);
				ConsoleProbe();
				WatchValue("last_printed_objective", HUD::GET_LAST_PRINTED_OBJECTIVE());
				WatchValue("last_note_objective", JOURNAL::GET_LAST_NOTE_OBJECTIVE());
				{
					int targeted = JOURNAL::GET_TARGETED_JOURNAL_ENTRY();
					if (targeted != 0)
					{
						WatchValue("targeted_entry_progress", JOURNAL::GET_JOURNAL_ENTRY_PROGRESS(targeted));
						WatchValue("targeted_entry_updated", JOURNAL::IS_JOURNAL_ENTRY_UPDATED(targeted));
					}
				}
			}

			{
				// v5.14: remember when the player last fired (sampled every frame; logged at most once a second).
				static bool wasShooting = false;
				static ULONGLONG lastShotLog = 0;

				bool shooting = ENTITY::IS_ACTOR_SHOOTING(ACTOR::GET_PLAYER_ACTOR(-1));

				if (shooting)
				{
					g_lastShotMs = now;
				}

				if (shooting && !wasShooting && now - lastShotLog >= 1000)
				{
					lastShotLog = now;

					if (g_verbose) { Log("player fired"); }
				}

				wasShooting = shooting;
			}

			{
				// v5.14: five finger fillet. In the logs every won game showed the objective hash 1616807014 and the lost game
				// 1122126072 (1 loss, 4 wins seen). One win = one check. Prototype: logged only; the client will count them.
				static bool filletInit = false;
				static int lastNote = 0;
				static ULONGLONG filletPendingUntil = 0;   // v7.1: a round was won; the game win is the payout
				static int filletMoney = 0;

				int note = JOURNAL::GET_LAST_NOTE_OBJECTIVE();

				if (!filletInit)
				{
					filletInit = true;
					lastNote = note;
				}
				else if (note != lastNote)
				{
					lastNote = note;

					if (note == 1616807014)
					{
						// v7.1: this objective shows when a ROUND is won (and stays the same for the next round), so it only arms the
						// check. The game itself is won when the payout lands (tester: bet 5 -> +10 about 15 s after the last round).
						if (filletPendingUntil == 0)
						{
							filletMoney = (int)StatGet(0);
							Log("five finger fillet: round won, waiting for the payout (money " + std::to_string(filletMoney) + ")");
						}

						filletPendingUntil = GetTickCount64() + 120000;
					}
					else if (note == 1122126072)
					{
						Log("MINIGAME LOSS (five finger fillet)");
						filletPendingUntil = 0;
					}
				}

				if (filletPendingUntil != 0)
				{
					int money = (int)StatGet(0);

					if (money > filletMoney)
					{
						// every won game is a check: the first "Five Finger Fillet: Win N" (1-5) not sent yet
						filletPendingUntil = 0;
						LoadSentChecks();

						for (int n = 1; n <= (std::min)(5, g_minigameWins); n++   /* sweep 2026-12-17: only the win checks this seed has */)
						{
							std::string loc = "Five Finger Fillet: Win " + std::to_string(n);

							if (!g_sentChecks.count(loc))
							{
								Log("MINIGAME WIN: Five Finger Fillet -> " + loc + " (payout " + std::to_string(filletMoney) + " -> "
									+ std::to_string(money) + ")");
								SendCheck(loc);
								break;
							}
						}
					}
					else
					{
						if (money < filletMoney) { filletMoney = money; }   // a new bet: keep the lowest point

						if (GetTickCount64() > filletPendingUntil) { Log("five finger fillet: no payout, not a win"); filletPendingUntil = 0; }
					}
				}
			}

			if (g_shoveUntil != 0)
			{
				Actor shovePlayer = ACTOR::GET_PLAYER_ACTOR(-1);

				if (HEALTH::IS_ACTOR_RAGDOLL(shovePlayer))
				{
					g_shoveRagdoll = true;
				}

				if (now >= g_shoveUntil)
				{
					g_shoveUntil = 0;

					if (g_shoveSafe) { ACTOR::SET_ACTOR_INVULNERABILITY(shovePlayer, false); g_shoveSafe = false; }

					Log(std::string("shove result: ragdoll_seen=") + (g_shoveRagdoll ? "1" : "0") + " health " + std::to_string(g_shoveHealth0) + " -> "
						+ std::to_string(HEALTH::GET_ACTOR_HEALTH(shovePlayer)) + " dead=" + std::to_string(HEALTH::IS_ACTOR_DEAD(shovePlayer)));
				}
			}

			if (g_drunkUntil != 0)
			{
				static ULONGLONG nextDrunkTick = 0;

				if (now >= nextDrunkTick)
				{
					nextDrunkTick = now + 1000;

					Actor drunkPlayer = ACTOR::GET_PLAYER_ACTOR(-1);

					if (now >= g_drunkUntil || HEALTH::IS_ACTOR_DEAD(drunkPlayer))
					{
						g_drunkUntil = 0;

						HEALTH::SET_ACTOR_DRUNK(drunkPlayer, false);

						Log("drunk: ended");
					}
					else if (g_duelState != 0)
					{
						// v6.5c: a duel sobers John up (the dueling script does it); stay sober until it is over
						// (test: the drunk trap was re-applied a second into a duel)
					}
					else if (!HEALTH::IS_ACTOR_DRUNK(drunkPlayer))
					{
						HEALTH::SET_ACTOR_DRUNK(drunkPlayer, true);

						Log("drunk: re-applied");
					}
				}
			}

			if (now >= nextActorScan)
			{
				nextActorScan = now + 200;

				LARGE_INTEGER t0, t1, freq;

				QueryPerformanceFrequency(&freq);
				QueryPerformanceCounter(&t0);

				ScanActors();

				QueryPerformanceCounter(&t1);

				double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

				if (ms > g_scanMaxMs)
				{
					g_scanMaxMs = ms;
				}

				g_scanTotalMs += ms;
				g_scanCount++;

				if (now >= nextPerfLog)
				{
					nextPerfLog = now + 60000;

					Log("perf: actor scan avg=" + std::to_string(g_scanTotalMs / (double)g_scanCount) + "ms max=" + std::to_string(g_scanMaxMs) + "ms actors=" + std::to_string(g_lastActorCount) + " (last minute)");

					g_scanMaxMs = 0.0;
					g_scanTotalMs = 0.0;
					g_scanCount = 0;
				}
			}

			TrackAnimal(now);

			if (now >= nextCleanup)
			{
				nextCleanup = now + 2000;

				CleanupAnimals(now, false);
			}

			// Once a second: input file + optional named-script watcher
			if (now >= nextPoll)
			{
				nextPoll = now + 1000;

				ApItemsTick();

				StatGrantReloadTick();
				TrapQueueTick(now);

				for (size_t i = 0; i < g_delayed.size();)
				{
					if (now >= g_delayed[i].first)
					{
						std::ofstream append(IN_PATH, std::ios::app);

						append << g_delayed[i].second << "\n";

						g_delayed.erase(g_delayed.begin() + i);
					}
					else
					{
						i++;
					}
				}

				std::ifstream in(IN_PATH);

				if (in)
				{
					std::string line;
					std::string all;

					while (std::getline(in, line))
					{
						all += line + "\n";
					}

					in.close();

					std::remove(IN_PATH);

					std::vector<std::string> commandLines;

					{
						size_t pos = 0;

						while (pos <= all.size())
						{
							size_t nl = all.find('\n', pos);

							std::string one = Trim(all.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));

							if (!one.empty())
							{
								commandLines.push_back(one);
							}

							if (nl == std::string::npos)
							{
								break;
							}

							pos = nl + 1;
						}
					}

					// v5.10: every line of the file is its own command (the future client can queue several at once).
					for (const std::string& command : commandLines)
					{
					Log("received: " + command);

					if (command.rfind("after ", 0) == 0)
					{
						std::string rest = Trim(command.substr(6));
						size_t sp = rest.find(' ');
						std::string secondsText = sp == std::string::npos ? rest : rest.substr(0, sp);

						if (sp == std::string::npos || secondsText.find_first_not_of("0123456789") != std::string::npos)
						{
							Log("after: use  after <seconds> <command>");
						}
						else
						{
							g_delayed.push_back({ GetTickCount64() + (ULONGLONG)std::atoi(secondsText.c_str()) * 1000, Trim(rest.substr(sp + 1)) });

							Log("after: '" + Trim(rest.substr(sp + 1)) + "' scheduled in " + secondsText + " s");
						}

						continue;
					}

					if (command == "weapon" || command.rfind("weapon ", 0) == 0)
					{
						WeaponCommand(command.size() > 6 ? Trim(command.substr(7)) : std::string());
					}
					else if (command == "animalclear")
						{
							CleanupAnimals(GetTickCount64(), true);

							Say("Spawned animals removed");
						}
						else if (command.rfind("weaponlock ", 0) == 0)
						{
							WeaponLockCommand(Trim(command.substr(11)));
						}
						else if (command.rfind("removeweapon ", 0) == 0)
							{
								RemoveWeaponCommand(Trim(command.substr(13)));
							}
							else if (command == "removeall" || command.rfind("removeall ", 0) == 0)
							{
								RemoveAllCommand(command.size() > 9 ? command.substr(10) : std::string());
							}
							else if (command.rfind("equip ", 0) == 0)
						{
							int index = FindWeaponIndex(Trim(command.substr(6)));

							if (index >= 0) { EquipWeapon(index); } else { Log("equip: no weapon matches"); }
						}
						else if (command == "shove" || command.rfind("shove ", 0) == 0)
						{
							std::string name = "Dynamite";
							float distance = 3.0f;
							float size = 2.0f;

							{
								std::string rest = command.size() > 5 ? Trim(command.substr(6)) : std::string();
								std::vector<std::string> parts;
								size_t start = 0;

								while (start < rest.size())
								{
									size_t sp = rest.find(' ', start);
									std::string part = Trim(rest.substr(start, sp == std::string::npos ? std::string::npos : sp - start));

									if (!part.empty()) { parts.push_back(part); }

									if (sp == std::string::npos) { break; }

									start = sp + 1;
								}

								if (parts.size() > 0) { name = parts[0]; }
								if (parts.size() > 1) { distance = (float)std::atof(parts[1].c_str()); }
								if (parts.size() > 2) { size = (float)std::atof(parts[2].c_str()); }
							}

							Actor shovePlayer = ACTOR::GET_PLAYER_ACTOR(-1);

							Vector3 position = ACTOR::GET_POSITION(shovePlayer);

							float angle = (float)(std::rand() % 360) * 3.14159265f / 180.0f;

							Vector3 blast = position;

							blast.x += std::cos(angle) * distance;
							blast.z += std::sin(angle) * distance;

							Vector3 sphere;

							sphere.x = size;
							sphere.y = size;
							sphere.z = size;

							g_shoveHealth0 = HEALTH::GET_ACTOR_HEALTH(shovePlayer);
							g_shoveRagdoll = false;
							g_shoveUntil = GetTickCount64() + 4000;

							// v5.19: the first test (ManureExplosion, 3 m, size 2) killed John from full health. The player is now
							// invulnerable until the shove window ends so the blast only ragdolls (unless "shove <name> <m> <size> unsafe").
							g_shoveSafe = command.find("unsafe") == std::string::npos;

							if (g_shoveSafe) { ACTOR::SET_ACTOR_INVULNERABILITY(shovePlayer, true); }

							Log("shove: explosion '" + name + "' at " + std::to_string(distance) + " m (angle " + std::to_string((int)(angle * 180.0f / 3.14159265f))
								+ " deg), size " + std::to_string(size) + ", health before=" + std::to_string(g_shoveHealth0));

							EXPLOSION::_CREATE_EXPLOSION(&blast, name.c_str(), shovePlayer, &sphere, false);
						}
						else if (command == "drunk" || command.rfind("drunk ", 0) == 0)
						{
							int seconds = command.size() > 5 ? std::atoi(Trim(command.substr(6)).c_str()) : 30;

							Actor drunkPlayer = ACTOR::GET_PLAYER_ACTOR(-1);

							if (seconds > 0)
							{
								g_drunkUntil = GetTickCount64() + (ULONGLONG)seconds * 1000;

								HEALTH::SET_ACTOR_DRUNK(drunkPlayer, true);

								Log("drunk: on for " + std::to_string(seconds) + " s, is_drunk=" + std::to_string(HEALTH::IS_ACTOR_DRUNK(drunkPlayer)));

								// v6.2: no second message here, the trap warning already said it (tester: every trap showed two)
							}
							else
							{
								g_drunkUntil = 0;

								HEALTH::SET_ACTOR_DRUNK(drunkPlayer, false);

								Log("drunk: off, is_drunk=" + std::to_string(HEALTH::IS_ACTOR_DRUNK(drunkPlayer)));
							}
						}
						else if (command == "reclaim")
						{
							ReclaimWeapons("command");
						}
						else if (command.rfind("shopscan", 0) == 0)
						{
							ShopScan(command.size() > 8 ? std::atoi(Trim(command.substr(9)).c_str()) : 16);
						}
						else if (command.rfind("shopblock ", 0) == 0 || command.rfind("shopprice ", 0) == 0)
						{
							ShopSetCommand(command);
						}
						else if (command.rfind("shopwatch", 0) == 0)
						{
							g_shopWatch = command.size() > 9 && Trim(command.substr(9)) == "1";
							g_shopSnapshotValid = false;

							Log(std::string("shopwatch: ") + (g_shopWatch ? "on (open a shop first; overrides are re-applied 4x per second)" : "off"));
						}
						else if (command.rfind("shoprules", 0) == 0)
						{
							std::string arg = Trim(command.substr(9));

							g_shopRules = arg == "1";
							Log(std::string("shoprules: ") + (g_shopRules ? "on" : "off"));
						}
						else if (command == "shopclear")
						{
							g_shopOverrides.clear();

							Log("shopclear: all block/price overrides forgotten");
						}
						else if (command == "weapons")
					{
						DumpWeapons();
					}
					else if (command == "ammo")
					{
						MaxAmmo();
					}
					else if (command == "spawn" || command.rfind("spawn ", 0) == 0)
					{
						SpawnCommand(command.size() > 5 ? Trim(command.substr(6)) : std::string());
					}
					else if (command.rfind("notoriety ", 0) == 0 || command.rfind("wantedfx ", 0) == 0 || command.rfind("paybounty ", 0) == 0)
					{
						size_t sp = command.find(' ');
						BountyCommand(command.substr(0, sp), Trim(command.substr(sp + 1)));
					}
					else if (command == "itemdump" || command.rfind("itemdump ", 0) == 0)
					{
						int n = command.size() > 9 ? std::atoi(Trim(command.substr(9)).c_str()) : 64;

						ItemDump(n > 0 ? n : 64);
					}
					else if (command.rfind("received", 0) == 0)
					{
						ReceivedCommand(command.size() > 9 ? command.substr(9) : std::string("list"));
					}
					else if (command.rfind("sync", 0) == 0)
					{
						std::string arg = command.size() > 5 ? Trim(command.substr(5)) : std::string();

						if (arg == "now") { SyncNow("command"); }
						else
						{
							g_syncOn = arg == "1";

							if (g_syncOn) { SyncNow("sync on"); }

							Log(std::string("sync: ") + (g_syncOn ? "on" : "off"));
						}
					}
					else if (command.rfind("modelprobe ", 0) == 0)
					{
						ModelProbeCommand(command.substr(11));
					}
					else if (false && (command == "brawl" || command.rfind("brawl ", 0) == 0))   // v5.20k: brawl trap dropped
					{
						BrawlCommand(command.size() > 6 ? command.substr(6) : std::string());
					}
					else if (command == "slowmo" || command.rfind("slowmo ", 0) == 0)
					{
						SlowmoCommand(command.size() > 7 ? command.substr(7) : std::string());
					}
					else if (command == "storm" || command.rfind("storm ", 0) == 0)
					{
						StormCommand(command.size() > 6 ? command.substr(6) : std::string());
					}
					else if (command == "stampede" || command.rfind("stampede ", 0) == 0)
					{
						StampedeCommand(command.size() > 9 ? command.substr(9) : std::string());
					}
					else if (command == "outofbullets")
					{
						OutOfBulletsCommand();
					}
					else if (command.rfind("globalread ", 0) == 0)
					{
						GlobalReadCommand(command.substr(11));
					}
					else if (command.rfind("statadd ", 0) == 0) { StatChangeCommand("add", command.substr(8)); }
					else if (command.rfind("statsub ", 0) == 0) { StatChangeCommand("sub", command.substr(8)); }
					else if (command.rfind("statset ", 0) == 0) { StatChangeCommand("set", command.substr(8)); }
					else if (command.rfind("apmode ", 0) == 0)
					{
						g_apMode = Trim(command.substr(7)) == "1";
						ApModeChanged();
					}
					else if (command == "lightning") { LightningCommand(); }
					else if (command == "duel" || command == "duelprobe") { DuelCommand(); }
					else if (command.rfind("found ", 0) == 0) { FoundPopup(command.substr(6)); }
					else if (command == "sounds 1" || command == "sounds 0") { g_sounds = command == "sounds 1"; }
					else if (command == "tallycolor 1" || command == "tallycolor 0") { g_tallyColor = command == "tallycolor 1"; Log(std::string("tally colours ") + (g_tallyColor ? "on" : "off")); }
					else if (command == "verbose 1" || command == "verbose 0") { g_verbose = command == "verbose 1"; Log(std::string("verbose log ") + (g_verbose ? "on" : "off")); }
					else if (command == "outfitdump") { OutfitDump(); }
					else if (command.rfind("outfitgive ", 0) == 0) { OutfitGive(command.substr(11)); }
					else if (command.rfind("apitem ", 0) == 0) { std::string it = Trim(command.substr(7)); Log("apitem: " + it); ApplyApItem(it, "Test"); }   // v7.0 test: treat it as received from Archipelago
					else if (command.rfind("outfittake ", 0) == 0) { OutfitTake(command.substr(11)); }
					else if (command == "outfitcheck") { Log("outfitcheck: received " + std::to_string(g_receivedOutfits.size()) + ", option " + (g_outfitItems ? "on" : "off")); ShopOutfitsCheck(); }
					else if (command == "posse")
					{
						g_gangDistanceBase = 40.0f;
						GangAttack("lawmen 3");
						g_gangDistanceBase = 22.0f;
					}
					else if (command == "deadeyedrain")
					{
						ACTOR::SET_PLAYER_DEADEYE_POINTS(ACTOR::GET_PLAYER_ACTOR(-1), 0.0f, true);
						ApBig("Dead Eye Drained", "");
					}
					else if (command == "strangersync")
					{
						// sends every story mission and stranger story the game's tables show as finished and that was not sent
						LoadSentChecks();

						int missionState[58];

						if (ReadMissionTable(missionState))
						{
							for (int id = 1; id <= 57; id++)
							{
								if ((missionState[id] == 3 || missionState[id] == 4) && !g_sentChecks.count(STORY_MISSION_BY_ID[id]))
								{
									Log(std::string("strangersync: ") + STORY_MISSION_BY_ID[id] + " is finished in this save and was not sent");

									SendCheck(STORY_MISSION_BY_ID[id]);
								}
							}
						}

						for (int i = 0; i < STRANGER_STORY_COUNT; i++)
						{
							std::string location = STRANGER_STORIES[i].location;

							if (StrangerStoryState(i) == 6 && !g_sentChecks.count(location) && location != "Remember My Family")
							{
								Log("strangersync: " + location + " is finished in this save and was not sent");

								SendCheck(location);
							}
						}
					}
					else if (command.rfind("sendcheck ", 0) == 0)
					{
						// alpha safety valve: send a location by hand if the plugin missed it
						SendCheck(Trim(command.substr(10)));
					}
					else if (command.rfind("bigstyle ", 0) == 0) { g_bigStyle = std::atoi(command.c_str() + 9); ApBig("Big text style " + std::to_string(g_bigStyle), "sample line"); }
					else if (command.rfind("uitags ", 0) == 0) { g_uiTags = Trim(command.substr(7)) == "1"; }
					else if (command.rfind("statpopups ", 0) == 0) { g_statPopups = Trim(command.substr(11)) == "1"; }
					else if (command == "apstatus")
					{
						ProgressLoad();
						Log(std::string("apstatus: ap_mode=") + (g_apMode ? "1" : "0") + " vanilla_weapons=" + (g_vanillaWeapons ? "1" : "0") + " last_mission_script="
							+ g_lastMissionScript + " last_stranger_script=" + g_lastStrangerScript + " traps_waiting=" + std::to_string(g_trapQueue2.size()));
						for (const auto& kv : g_progress) { Log("apstatus: " + kv.first + " = " + std::to_string(kv.second)); }
					}
					else if (command == "progress" || command == "progress reset")
					{
						if (command == "progress reset")
						{
							g_progress.clear();
							g_progressLoaded = true;
							g_gangKillsLoaded = false;
							for (int g = 0; g < GANG_COUNT; g++) { g_gangKills[g] = 0; }
							ProgressSave();
							Log("progress: reset (encounters will baseline again, gang kills start at 0)");
						}
						else
						{
							ProgressLoad();
							for (const auto& kv : g_progress) { Log("progress: " + kv.first + " = " + std::to_string(kv.second)); }
						}
					}
					else if (command == "crimeprobe" || command.rfind("crimeprobe ", 0) == 0)
					{
						CrimeProbe(command.size() > 10 ? Trim(command.substr(11)) : std::string());
					}
					else if (command == "bountytrap")
					{
						// v5.20m: bounty trap = the bounty stat is the live amount (a later crime adds to it), lawmen come for it.
						StatChangeCommand("set", "bounty 666");
						g_gangDistanceBase = 40.0f;
						GangAttack("lawmen 3");
						g_gangDistanceBase = 22.0f;
						ApBig("Wanted: $666", "A bounty is on your head!");
					}
					else if (command == "hudmoney") { RefreshMoneyHud(); }
					else if (command == "shopdump")
					{
						ShopDump();
					}
					else if (command.rfind("cashadd", 0) == 0)
					{
						CashAddCommand(std::atoi(command.c_str() + 7));
					}
					else if (command == "stats")
					{
						StatsCommand();
					}
					else if (command.rfind("mgprobe", 0) == 0)
					{
						g_mgProbe = command.find('1') != std::string::npos;

						Log(std::string("mgprobe: ") + (g_mgProbe ? "on" : "off"));
					}
					else if (command == "heal")
					{
						Actor healPlayer = ACTOR::GET_PLAYER_ACTOR(-1);

						HEALTH::SET_ACTOR_HEALTH(healPlayer, HEALTH::GET_ACTOR_MAX_HEALTH(healPlayer));

						Log("heal: health now " + std::to_string(HEALTH::GET_ACTOR_HEALTH(healPlayer)));
					}
					else if (command.rfind("kopoints", 0) == 0)   // v5.20k: passout trap dropped (kopoints is log-only)
					{
						// v5.19 non-explosive shove tests: the knockout points / passed-out natives. Both reuse the shove result logger.
						Actor koPlayer = ACTOR::GET_PLAYER_ACTOR(-1);

						g_shoveHealth0 = HEALTH::GET_ACTOR_HEALTH(koPlayer);
						g_shoveRagdoll = false;
						g_shoveSafe = false;
						g_shoveUntil = GetTickCount64() + 5000;

						if (command.rfind("passout ", 0) == 0)
						{
							// v5.20k: "passout <seconds>" passes John out for that long (3 to 10 s, 0 = wake now). The old "passout 1" had no
							// timer and kept him out until woken by hand.
							int seconds = std::atoi(Trim(command.substr(8)).c_str());

							if (seconds > 10) { seconds = 10; }

							int value = seconds > 0 ? 1 : 0;

							if (seconds > 0 && seconds < 3) { seconds = 3; }

							g_passoutUntil = seconds > 0 ? GetTickCount64() + (ULONGLONG)seconds * 1000 : 0;

							HEALTH::SET_ACTOR_PASSED_OUT(koPlayer, value);

							Log("passout: set to " + std::to_string(value) + ", ragdoll=" + std::to_string(HEALTH::IS_ACTOR_RAGDOLL(koPlayer)));
						}
						else
						{
							Log("kopoints: ko=" + std::to_string(HEALTH::GET_ACTOR_KO_POINTS(koPlayer)) + " max=" + std::to_string(HEALTH::GET_ACTOR_MAX_KO_POINTS(koPlayer))
								+ " has_ko=" + std::to_string(HEALTH::_ACTOR_HAS_KO_POINTS(koPlayer)));

							if (command.size() > 9)
							{
								int value = std::atoi(Trim(command.substr(9)).c_str());

								HEALTH::SET_ACTOR_KO_POINTS(koPlayer, value);

								Log("kopoints: set to " + std::to_string(value) + ", now ko=" + std::to_string(HEALTH::GET_ACTOR_KO_POINTS(koPlayer)));
							}
						}
					}
					else if (command == "gangattack" || command.rfind("gangattack ", 0) == 0)
					{
						GangAttack(command.size() > 11 ? Trim(command.substr(11)) : std::string());
					}
					else if (command == "gangkills")
					{
						GangKillsLoad(); for (int g = 0; g < GANG_COUNT; g++) { Log(std::string("gangkills: ") + GANGS[g].name + " " + std::to_string(g_gangKills[g])); }
					}
					else if (command == "journaldump")
					{
						JournalDump();
					}
					else if (command.rfind("itemhas ", 0) == 0)
					{
						ItemHas(command.substr(8));
					}
					else if (command.rfind("itemdel ", 0) == 0)
					{
						ItemDelete(command.substr(8));
					}
					else if (command.rfind("additem ", 0) == 0)
					{
						std::string rest = Trim(command.substr(8));
						int count = 1;

						size_t lastSpace = rest.find_last_of(' ');

						if (lastSpace != std::string::npos)
						{
							std::string tail = Trim(rest.substr(lastSpace + 1));

							if (!tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos)
							{
								count = std::atoi(tail.c_str());

								rest = Trim(rest.substr(0, lastSpace));
							}
						}

						AddItem(rest, count);
					}
					else if (command.rfind("statmax ", 0) == 0)
					{
						int n = std::atoi(command.substr(8).c_str());

						if (n < 16)
						{
							n = 16;
						}

						if (n > 4096)
						{
							n = 4096;
						}

						g_statScanMax = n;
						g_hasSnapshot = false;

						Log("statmax set to " + std::to_string(n) + " (baseline reset, press End to recalibrate)");

						Say("Stat range " + std::to_string(n) + ", press End to recalibrate");
					}
					else if (command.rfind("missionend", 0) == 0 || command.rfind("mission ", 0) == 0)
						{
							MissionCommand(command);
						}
						else if (command == "quiet 1" || command == "quiet 0")
						{
							g_quiet = command == "quiet 1";

							Log(std::string("quiet mode ") + (g_quiet ? "on" : "off"));
						}
						else if (command.rfind("deadeyelevel ", 0) == 0)
						{
							g_deadeyeLevel = std::atoi(Trim(command.substr(13)).c_str());

							ApplyDeadEyeLevel(true);
						}
						else if (command == "consolemirror 1" || command == "consolemirror 0")
						{
							g_consoleMirror = command == "consolemirror 1";

							Log(std::string("console mirror ") + (g_consoleMirror ? "on" : "off"));
						}
						else if (command.rfind("deathlink ", 0) == 0)
						{
							DeathLinkReceive(Trim(command.substr(10)));
						}
						else if (command.rfind("deathmsg ", 0) == 0)
						{
							std::string text = PickDeathMessage(Trim(command.substr(9)));

							Log("death message preview: " + text);

							Say("John " + text);
						}
						else if (command.rfind("consolelog ", 0) == 0)
						{
							CORE::_LOG_MESSAGE(Trim(command.substr(11)).c_str());
						}
						else if (command == "die")
						{
							HEALTH::KILL_ACTOR(ACTOR::GET_PLAYER_ACTOR(-1));

							Log("die: KILL_ACTOR on player");
						}
						else if (command.rfind("deadeye", 0) == 0)
						{
							DeadEyeCommand(command.size() > 7 ? Trim(command.substr(8)) : std::string("status"));
						}
						else if (command.rfind("statfind ", 0) == 0)
						{
							StatFind(std::atof(Trim(command.substr(9)).c_str()));
						}
						else if (command == "statdump")
						{
							StatDump();
						}
						else if (command == "statreset")
					{
						g_hasSnapshot = false;

						Log("stat baseline reset (press End to recalibrate)");

						Say("Stat baseline reset, press End");
					}
					else
					{
						Say("Note logged:\n" + command);
					}
					}
				}

				std::ifstream scripts(SCRIPTS_PATH);

				if (scripts)
				{
					std::string name;

					while (std::getline(scripts, name))
					{
						name = Trim(name);

						if (!name.empty())
						{
							WatchValue("script " + name, CORE::_IS_ANY_NAMED_SCRIPT_RUNNING(name.c_str()) ? 1 : 0);
						}
					}
				}
			}

			if (KeyEdge(KEY_F7, f7))
			{
				Vector3 position = ACTOR::GET_POSITION(ACTOR::GET_PLAYER_ACTOR(-1));

				Log("player position: " + std::to_string(position.x) + ", " + std::to_string(position.y) + ", " + std::to_string(position.z));

				Say("Position logged");
			}

			// Evaluate both keys every frame so each keeps its own edge state, then combine.
			bool endPressed = KeyEdge(KEY_END, statKeyA);
			bool plusPressed = KeyEdge(KEY_NUMPAD_PLUS, statKeyB);

			if (endPressed || plusPressed)
			{
				StatSnapshot();
			}

			if (now >= nextWeaponWatch)
			{
				nextWeaponWatch = now + 1000;

				SyncTick(now);
				CrumbTick(now);
				BrawlTick(now);
				MoreTrapsTick(now);
				WeaponWatch();
			}


			DeathWatch();

			if (g_shopRules && now >= nextShopWatch)
			{
				nextShopWatch = now + 250;

				ShopTick();   // v5.23: every town

				// removals queued by the shop code (gear by name, weapons by index)
				GearRemovalTick();

				for (size_t k = 0; k < g_shopRemovals.size();)
				{
					if (GetTickCount64() >= g_shopRemovals[k].first)
					{
						int index = g_shopRemovals[k].second;

						if (!g_apGranted.count((int)TEST_WEAPONS[index].id)) { RemoveWeaponByIndex(index); }

						g_shopRemovals.erase(g_shopRemovals.begin() + k);
					}
					else { k++; }
				}
			}
			else if (g_shopWatch && now >= nextShopWatch)
			{
				nextShopWatch = now + 250;

				ShopWatchTick();
			}

			if (g_deadeyeLevel >= 0 && now >= nextDeadeye)
			{
				nextDeadeye = now + 2000;

				// Not while Dead Eye is active: changing its settings mid-use could cancel it.
				if (GAME::GET_GAME_STATE() == 3 && !ACTOR::IS_PLAYER_DEADEYE(ACTOR::GET_PLAYER_ACTOR(-1)))
				{
					ApplyDeadEyeLevel(false);
				}
			}

			// v6.2: F9 = Archipelago tally. (F9 give weapon, F10 max ammo and F11 spawn animal were test keys and are gone:
			// they let anyone skip the randomizer. The same tests are still available as commands in rdr1_ap_in.txt.)
			if (KeyEdge(KEY_F9, f9))
			{
				ShowTally();
			}


			ScriptWait(0);
		}
	});
}



void Application::Shutdown(HMODULE _Module)
{
	ScriptUnregister(_Module);
}
