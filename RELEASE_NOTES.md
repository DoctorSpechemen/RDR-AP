# RDR-AP Beta 4.1

Archipelago randomizer for Red Dead Redemption (PC). **Beta: expect bugs.** Your normal saves are swapped out and backed
up automatically (`rdr1_ap_saves\_backups` in the game folder), but please keep your own backup too.

## Download
`RDR-AP_Beta4.1.zip`: `rdr1.apworld` (0.6.2), `RDR-AP.red` (plugin v8.1), `rdr1_ap_hashmap.txt`, `rdr1_ap_scriptmap.txt`,
the README, a template YAML and `RDR-AP_PopTracker.zip` (0.5.3). Setup steps are in the README (needs RedHook and
Archipelago 0.5.0+).
Updating from 3.1, 3.2 or 4.0: replace all files (the two `rdr1_ap_*map.txt` files too); a seed you already started keeps working.
Updating from 2.x or 3.0: replace all files and generate a new seed.

## New in Beta 4.1
- **Re-uploaded Nov 15 with APWorld 0.6.2: the client never linked to the game on released Archipelago** (0.6.7 and
  older). You connected, but got no starting weapon, no items and no checks. If the client shows nothing after
  "Connected. Game folder: ...", you have the old APWorld: install this one. The plugin is unchanged.
- **Playing your normal saves with the mod installed** no longer applies the last multiworld to them. With the client
  closed and your normal saves back in place, the plugin now stays out of the way. Before, it gave that multiworld's guns
  and outfits, set its Dead Eye level and locked its missions on your normal save (nothing was written to the save unless
  you saved the game in that state).
- A DeathLink or trap that arrived after the game was closed no longer fires when the next game starts.
- **`/clearsaves`** in the client tidies up: the saves of old multiworlds and all but the three newest backups are moved to
  `rdr1_ap_saves\_cleared`. Nothing is deleted, and your normal saves and current multiworld are never touched.
- Update both the plugin and the APWorld.
- **Template YAML fixed (re-uploaded Nov 15):** it asked for Archipelago 0.6.9, which is not released, so generation
  failed with "requires Archipelago 0.6.9". It now asks for 0.5.0. In a YAML you already have, change the line under
  `requires:` to `version: 0.5.0`.

## New in Beta 4.0
Fixes from the first group playthroughs. Seeds from 3.1 and later keep working.

**Fixed**
- **Story and stranger checks now come from the game's own lists** of finished missions and stranger stories, instead of
  being worked out from what was on screen. This fixes stranger checks going to the wrong stranger, missions finished
  from a checkpoint not sending (A Tempest Looms, You Shall Not Give False Testimony), and "Who Are You to Judge?" never
  sending. `/resync` in the client also sends anything finished that was missed.
- **DeathLink:** a death could fail to send after an incoming DeathLink that had not killed you (in a cutscene or load).
- **Shop checks for guns you already own** could not be done (the shop shows MAX). Receiving a gun from Archipelago now
  sends its shop check too.
- **Hat tricks** send 0.85 seconds after the hat comes off (was 1.5).
- **Picking up a gun** could count as buying it. A gun is only bought when you paid for it.
- The log files no longer grow forever.

**New**
- **`/sendcheck <name>`** in the client sends a check the game missed. Part of the name is enough
  (`/sendcheck tempest looms`).
- **Cash filler** is worth $20 more: $35 / $55 / $75.
- **Traps:** stampede and lawmen posse are removed (older YAMLs still work), and the default trap percentage is 25 (was 20).
- **Shorter YAML descriptions.**
- **PopTracker 0.5.3:** redrawn guns, outfits and story tiles (see below).

## New in Beta 3.2
A cleanup release: nothing changes in how seeds are generated (same items, checks and logic).
- **PopTracker map redrawn** to follow the game's own map: New Austin in the west, West Elizabeth to the north-east and
  Mexico along the south, with sandstone mesas, pines, cacti and adobe houses on aged parchment.
- **PopTracker item tiles** are on parchment and leather now, in the game's sepia look, instead of blue, yellow and pink.
  The rifles and shotguns are easier to tell apart (length, lever, bolt, hammer, full-length military stock, scope).
- **Under the hood:** the plugin, APWorld, client and PopTracker scripts were cleaned up. Leftover code from features
  that were dropped earlier (the old shop rules, the Herbert Moon trap) is gone, and duplicated code was merged.
- **Fixed:** `/gamedir` gave an error for any game folder with spaces in its path (see Bug fixes).

## New in Beta 3.1
- **New Austin Only goal** for shorter runs: finish the story up to the last Irish mission ("We Shall Be Together in
  Paradise"). Nothing in Mexico or West Elizabeth, or anything that opens after that mission, is a check (story,
  strangers, gangs, hideouts, shops, bounties, ranks). PopTracker hides those checks too. Seth's first mission is locked
  until you receive the **Seth Missions Gate** item, like Landon's mission waits for Dead Eye 3. The gate can be in anyone's
  world and always comes early. A run takes about 3-4.5 hours.
- **Treasure Hunters and Cattle Rustlers (the Bollard Twins gang)** are New Austin gangs now (they were filed under West
  Elizabeth), so their kill checks come earlier in logic and count for the New Austin Only goal.
- **DeathLink** now blows John up: an explosion goes off at his feet.
- **F9 tally** starts with "Archipelago NN%" (all checks done); the separate all-checks line is gone.
- **Stampede** starts about 20 m away (was about 40 m). **Slow motion** lasts 10 seconds (was 8).
- **Liar's Dice** opens together with Seth's missions (logic and PopTracker; 3.0 said after the first Irish mission).
- **YAML cleanup**: goal and weapon mode sit in Game Options; the pop-up options are gone (found-item pop-ups and sounds
  are always on) and so is the outfits option (outfits are always items). New trap defaults: trap percentage 20, animal 6,
  gang 8, stampede 6, drunk 8, slow motion 5, out of bullets 6, lightning 5, duel 6 (posse 8 and Dead Eye drain 3 stay).
- **Honor ranks** fixed: Honest Joe sends at 1000 honor (was 1500). Honor now uses 1000 / 2000 / 4000 (outlaw mirrored).
- **Five Finger Fillet**: a win is now the whole game won (when the payout lands), not the first round won.
- **Cash / Fame / Honor items** were sometimes given again after loading a save (you could gain money out of nowhere). They
  are now only given again when the load really took them back.

## New since Beta 2.2
- **Fame and honor rank checks.** Fame: Greenhorn, Buckaroo, Mercenary, Gunslinger, Legend. Honor: Honest Joe, Peacemaker,
  Hero, or the outlaw path (Rustler, Road Agent, Desperado)
- **Duel trap** (on by default, weight 5): "A Challenger Approaches...", a gunman calls you out and the game's own duel
  starts, with the duel music. Win it and it counts as a duel win; lose it and you die (DeathLink included). It waits until
  you are on foot to avoid issue
- **Landon Ricketts' first mission is locked until Dead Eye 3**: the mission marker only appears once you have target
  painting. A reminder ("You need Deadeye Level 3 to progress in Story") pops up at most every 70 seconds when in the town
- Bandito Scrap and Rebel Scrap (Chuparosa and Escalera general stores) are shop checks (32 shop checks).
- Reyes' Rebels kills are expected after "An Appointed Time" in logic (before that they are John's allies).
- Liar's Dice wins are expected after the first Irish mission and Arm Wrestling wins once Mexico is open
- Outfits are items: an outfit you own without receiving it (bought, given by the game) is taken away again.
- F9 tally: coloured titles with white numbers, plus your Dead Eye level and outfits collected.
- **TrapLink removed.** DeathLink stays (tested with another game).

## PopTracker pack changes

### 0.5.3 (Beta 4.0)
- **Guns redrawn after the real guns the game's weapons are modelled on**, so each one reads at a glance: the
  single-action Cattleman, the nickel top-break Schofield, the LeMat with its second barrel, the brass Volcanic, the
  Semi-Auto with its long housing behind the grip, the long-slide High Power, the Mauser with its magazine ahead of the
  trigger, the Carbine without a tube under the barrel, the short Springfield and the hammerless Sawed-Off.
- **Outfits redrawn as John wearing what each outfit changes**: the Deadly Assassin's eyepatch, the Bollard Twins' red
  bandana, the Rebels' headband and poncho, the Merchant's flat cap and blue coat, the Rancher's greys, the Treasure
  Hunter's pink shirt, and so on.
- **Story Progress tiles are pictures** now instead of letters: dice (Liar's Dice), a sombrero (Mexico), pines and peaks
  (West Elizabeth) and a grave (Seth Missions Gate).
- Every tile is drawn at twice the size, for sharp high-dpi screens.

### 0.5.2 (Beta 3.2)
- **Map** laid out like the game's own map (New Austin west, West Elizabeth north-east, Mexico along the south), with
  mesas along New Austin, mountains over West Elizabeth and adobe houses in Mexico. The Anywhere labels no longer overlap.
- **Item tiles** in parchment and leather colours; more distinct rifle and shotgun drawings.
- The tracker scripts were merged into one set (same behaviour).

### 0.5.1 (Beta 3.1)
- **New Austin Only goal:** everything outside New Austin is hidden, and Seth's missions and everything after them stay
  grey until the **Seth Missions Gate** (new, in the Story Progress row) is found.
- **Liar's Dice Open** now switches on with The Burning's last mission (Liar's Dice opens with Seth's missions).
- Treasure Hunters and the Bollard Twins (Cattle Rustlers) kills are on the New Austin Gang Kills pin.

### 0.5.0
- **Automatic tracking** of checks and items through the **AP** button (fixed).
- **Map:** one pin per category in each territory (Story, Strangers, Gang Kills, Shops) and one pin per gang hideout. All
  icons and the map are original drawings. The rivers are gone and the scenery stays clear of the pins.
- **Anywhere panel** for checks not tied to a place: hat tricks, minigame wins, bounties and the new **Ranks** pin. Each pin
  has its own little drawing (hat, cards, wanted poster, star).
- **Ranks:** the 5 fame ranks and 3 honor ranks, following your YAML. The pin is hidden when rank checks are off, and it
  shows the good or bad honor path you picked.
- **Story-aware logic:** Mexico and West Elizabeth checks only show as available once the story opens them ("Mexico Open" /
  "West Elizabeth Open" in the Story Progress row). Landon Ricketts' missions and the story after them show grey until Dead
  Eye level 3. Reyes' Rebels kills count only after "An Appointed Time". Liar's Dice wins need the first Irish mission
  ("Liar's Dice Open"), Arm Wrestling wins need Mexico Open. Bounties 9-16 need Mexico Open, 17-20 West Elizabeth Open.
- **New checks:** Bandito Scrap and Rebel Scrap in the shops.
- **Hinted checks** are highlighted (needs a PopTracker version with highlight support).
- **Items:** Dead Eye levels shown one by one, guns, throwables and 13 outfits.

## Trap changes
- Every trap shows one bold warning, then fires 3-5 seconds later.
- Stampede: buffalo only, starts about 40 m away and charges at you.
- Animal ambush: cougars, bears, bobcats, snakes and the odd rabbit (no wolves, coyotes or boars). Gang attack: no zombies or lawmen.
- Lightning ("Bolt From the Sky"): three strikes close to you, no slow storm. 
- Out of bullets: "You've recovered some of your bullets..." when half comes back.
- Trap spawns spread around you on the ground (they used to line up in the air on hilly ground).
- The Herbert Moon trap is gone (his lines never played); older seeds get the drunk trap instead.

## Bug fixes
The big problems found and fixed during testing:
- **Stranger checks** went to the wrong stranger (or nowhere) when you met someone else in between. They are now sent when the
  game itself marks the story complete.
- **Progress counters** (gang kills, hat tricks, minigame wins) reset when the game restarted. They are now saved per multiworld.
- **Minigames**: Five Finger Fillet and Arm Wrestling wins were not tracked, a reload could repeat an old "Win N", and a lost
  arm wrestling match counted as a win.
- **Story missions** with no known objectives (We Shall Be Together in Paradise, the raft mission) never sent. They are now
  found by their running script. Seth's missions sent under the wrong names, and the mission with no script of its own is
  "Spare the Rod, Spoil the Bandit" (2.2 said "A Gentle Drive with Friends").
- **Trap spawns** lined up along one axis and could spawn in the air on hilly ground (the floating gang member): the game is
  Y-up and spawns were offset in height instead of sideways. They now circle you on the ground.
- **Traps** showed two messages, the gang attack could send zombies, and the lightning storm arrived too slowly. One warning
  per trap now; zombies and lawmen are out of the gang pick; lightning is three quick strikes.
- **Duel trap**: the challenger could be shot by town guards, spawn off a cliff, or break the duel by starting while you were on
  a wagon. It now uses a gunslinger, picks level ground and waits until you are on foot.
- **Landon Ricketts' first mission** could be started without target painting, which it can't be finished without. Its marker
  now stays hidden until Dead Eye level 3.
- **Dead Eye Refill** filled the meter ten times over and wrapped around. It fills it once.
- **Shops**: the Perdido map price was wrong (no check sent), and the Bandito / Rebel scraps were not checks.
- **Outfits** bought or given by the game stayed, even if Archipelago never sent them. They are taken away now.
- **Duster Coat** pop-up kept coming back: from around Mexico the game hands the Duster out again every time it is taken.
  The Duster is now placed early in the multiworld, so it has normally arrived by then.
- **F9 tally**: stray symbols showed after the last entry once the tally got long. It is shorter now (no title, items, cash
  or traps lines) and stays clean.
- **Herbert Moon trap** removed: his voice lines never played in game.
- **End of the run**: `sendcheck Remember My Family` now completes the full-story goal if the epilogue check ever misses.
- **`/gamedir`** failed with an error ("takes from 1 to 2 positional arguments") for any folder with spaces in its path, which
  every Steam path has, and lost the backslashes. The whole path now works, with or without quotes, and pasting the path to
  RDR.exe works too. The client no longer swaps your saves while the game folder is set wrong: it asks for `/gamedir`
  first. If an older client already swapped them using the wrong folder, `/gamedir` moves that swap to the real game folder
  so your normal saves still come back.
- Checks past your YAML's limits (gang kills, minigames, bounties) are no longer sent, and pop-ups are shorter (counters 3 s,
  other messages 4 s).

## Still to confirm
West Elizabeth, the "Remember My Family" goal, and the guessed rank cut-offs (Gunslinger, Legend, Peacemaker, Hero, outlaw ranks).
Reports welcome.

## Reporting bugs
Open an issue with what you did, what you expected, and attach `rdr1_ap_test.log` from the game folder.
If a check did not send: `/resync` in the client, or `sendcheck <location name>` in `rdr1_ap_in.txt` (see README).
Test commands in `rdr1_ap_in.txt` are still enabled in this beta; they will be hidden in Release 1.0.
