# Red Dead Redemption (PC) - Archipelago Randomizer 
<img width="586" height="322" alt="image" src="https://github.com/user-attachments/assets/ed496406-511e-4a3a-85d8-578699d2ce7b" />


APWorld + RedHook plugin (v8.5) + client for Red Dead Redemption 1 on PC. The Undead Nightmare DLC is not part of it for now, this will most likely change in the future.

> [!CAUTION]
> This is a beta. The client swaps your save files while you play and backs up your normal saves automatically
> (`rdr1_ap_saves\_backups` in the game folder), but **make your own backup of your saves before the first run**.
> Your saves are the `RDR2SAVE*.SAV` files in `Documents\Rockstar Games\Red Dead Redemption\Profiles\<your id>\`.

## Disclaimer
> [!IMPORTANT]
> This project was made with AI assistance (Claude, by Anthropic):
> - **Project work overall:** about 75% Claude, 25% me.
> - **Code:** about 90% Claude (the plugin, APWorld, client and PopTracker pack). The rest, plus the design, all of the
>   in-game testing and the game knowledge behind the fixes, is mine.
>
> AI is close to being very impressive but still overlooks very simple things and issues, so please report anything that
> looks wrong.

## What you need
- Red Dead Redemption (PC, Steam) and [Archipelago](https://github.com/ArchipelagoMW/Archipelago/releases) 0.6.0 or newer.
- [RedHook](https://www.nexusmods.com/reddeadredemption/mods/192) installed in the game folder.
- The [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe). Most PCs already have it.
- The release download. It has two folders:
  - **1 - Game folder:** copy the three files into the game folder, next to `RDR.exe`.
  - **2 - Archipelago:** install `rdr1.apworld` (Archipelago Launcher > **Install APWorld**) and edit the YAML.

## Turn off cloud saves (do this once)
> [!WARNING]
> **Boot game once to generate any files it will need before continuing.**
> Leaving cloud saves on can put your normal saves back over the Archipelago ones (or the other way around).
> The Steam version of Red Dead Redemption has no Steam Cloud; its cloud saves go through the **Rockstar Games Launcher**.
> Turn them off:
> 1. Start the game and wait for the Rockstar Games Launcher overlay to finish loading.
> 2. Press **Home** (on a controller: **Back/View + RB**) to open the overlay.
> 3. Click the **gear icon** next to your username (top right), then **Settings > Game Settings**, and turn **Cloud Saves** off.
> 4. If the game ever asks whether to turn cloud saves on, choose **Not Right Now**.

The setting has been reported to switch itself back on for some players, so check it again if your saves ever look wrong.

## How to play
1. Generate a multiworld with a YAML.
2. Start **Red Dead Redemption Client** from the Archipelago Launcher and connect. The client can hang for a second or two
   after you enter your slot name while it moves your save files into place.
3. If the game is not in the default Steam folder, type `/gamedir <path to the game folder>` once.
   - "Windows will not let the client write to the game folder" (Rockstar Games Launcher installs): right-click the game
     folder > Properties > Security > Edit, pick your user and tick **Full control**.
4. Start the game **after** connecting, and play.

If the game ever misses a check, type `/sendcheck <name>` in the client. Part of the name is enough (`/sendcheck tempest looms`).

> [!WARNING]
> When you finish a session, **close the game first, then the client**: your normal saves come back automatically. Close the
> game before replacing `RDR-AP.red` with a new version too.

## Features
- **Story missions play in the vanilla order.** Nothing is locked: every story mission you finish sends a check.
- **Three goals:**
    - **John Story:** all 57 John missions.
    - **Full Story:** plus Jack's "Remember My Family".
    - **New Austin Only:** a shorter run (about 3-4.5 hours) that ends with the raft to Mexico ("We Shall Be Together in
      Paradise"). Only New Austin has checks, and Seth's first mission is locked until someone finds the
      **Seth Missions Gate** item.
- **Progressive Dead Eye** (4 levels: Dead Eye, auto lock-on, target painting, fast recovery). Dead Eye is off until the
  first one is sent. Landon Ricketts' first mission can't be finished without target painting, so it stays locked until
  level 3.
- **Weapons are items.**
    - **Cattleman Start:** you start with the Cattleman Revolver; every other weapon is sent to you.
    - **Random Start:** you start with one random weapon; every other weapon is sent to you.
    - **Vanilla:** find and buy weapons as normal.
- **Outfits are items** (13, cosmetic). Not included: the US Marshal, US Army and Bureau uniforms (the game only lets Jack
  wear them) and Gentleman's Attire (every PC copy already has it).
- **Filler:** Max Ammo, Dead Eye Refill, $35 / $55 / $75 cash, Fame +50, Honor +50, and consumables for your satchel
  (Snake Oil, Tonic, Medicine, Moonshine, Chewing Tobacco).
- **Traps:** animal ambush, gang attack, drunk, slow motion, out of bullets (half your ammo comes back after 20 seconds), lightning,
  Dead Eye drain and the **duel trap** (a gunman calls you out; win and it counts as a duel win, lose and you die).
  Every trap shows a warning first and fires 3-5 seconds later.
- **DeathLink** with themed cowboy death messages. Like some high noon references and other fun things. An incoming
  DeathLink blows John up with an explosion at his feet.
- **Bounty License** (when bounties are on): bounties need it before they count.
- **Two trackers:** type `/tracker` in the client for a map tracker in your browser that connects by itself, or use the
  **PopTracker pack** (`RDR-AP_PopTracker.zip`, a separate download).
- **A separate save per multiworld**, and the mod's own progress per multiworld (`rdr1_ap_seeds\<seed>\`).

## What sends a check
| Category | Check | Count |
|---|---|---|
| Story missions | finishing the mission | 57 |
| Stranger missions | finishing a stranger's whole story | 18 |
| Gang kills | every 5 kills of a gang, up to 50 (Walton's Gang, Banditos, Reyes' Rebels, Mexican Soldiers, Treasure Hunters, Cattle Rustlers, Indian Raiders, Smugglers, Bounty Hunters). Hideout outlaws count; story mission enemies do not | up to 90 |
| Gang hideouts | clearing Pike's Basin, Twin Rocks, Fort Mercer, Tumbleweed, Gaptooth Breach, Nosalida, Tesoro Azul | 7 |
| Hat tricks | shooting a hat off someone without killing them | up to 15 |
| Minigames | wins in poker and blackjack (each hand won), arm wrestling, five finger fillet, horseshoes, liar's dice, duels | up to 5 each |
| Bounties | turning in wanted-poster bounties, dead or alive | up to 20 |
| Fame ranks | reaching Greenhorn, Buckaroo, Mercenary, Gunslinger and Legend | 5 |
| Honor ranks | reaching Honest Joe, Peacemaker and Hero, or (your choice in the YAML) Rustler, Road Agent and Desperado | 3 |
| Shops | gear, maps, guns and outfits, once per item in any shop that sells it. A gun you receive from Archipelago sends its shop check too, since the shop won't sell a gun you own | 32 |

Checks are placed where the game opens them. A few that open later than you might expect:
- **Reyes' Rebels kills:** after "An Appointed Time" (they are allies before it).
- **Liar's Dice wins:** once Seth's missions open. **Arm Wrestling wins:** once Mexico opens.
- **Fort Mercer hideout:** after the raft to Mexico. **Gaptooth Breach hideout:** after the Irish missions.

## What is not allowed / not counted
- Guns and gear you pick up or buy without having received them from Archipelago are taken away after 5 seconds
  ("That weapon isn't yours to keep."). Thrown weapons, the knife and the lasso are never taken. (Not in vanilla weapon mode.)
- Outfits work the same way: an outfit you own without receiving it from Archipelago is taken away again ("That outfit isn't yours to keep."). 
  John's own clothes and Gentleman's Attire are never taken. 
- Horse deeds are blocked in every store. Horses are not part of the randomizer as of this moment since everyone has War Horse.
- Things you already found are blocked in every shop, so nothing is bought twice.
- Consumables (food, medicine, ammo, tonics) are left alone and are vanilla purchases, no checks tied to them
- Not tracked (yet): random encounters, ambient challenges, treasure map treasure, challenges

## In-game keys
- **F9**: Archipelago tally of your checks, by category (stays up 30 seconds; press F9 again to close it).

## Trackers
- **Map tracker:** type `/tracker` in the client. It opens in your browser and connects by itself.
- **PopTracker:** install [PopTracker](https://github.com/black-sliver/PopTracker/releases) 0.18 or newer, put
  `RDR-AP_PopTracker.zip` in its `packs` folder, open it and click the **AP** button to connect with your slot name.

## Known beta issues
- The rank cut-offs for Gunslinger, Legend, Peacemaker, Hero and the bad honor ranks are best guesses from the ranks seen in play; the
  check may send a little before or after the game's own rank pop-up.
- Not seen in play yet: West Elizabeth (story, strangers, hideouts, shops) and the full-story goal ("Remember My Family").

## Credits
This randomizer is built on the work of these projects and their authors. Thank you!

- **[Archipelago](https://github.com/ArchipelagoMW/Archipelago)** (ArchipelagoMW and contributors): the multiworld
  framework, generator, server and the CommonClient this client is built on.
- **[RedHook](https://www.nexusmods.com/reddeadredemption/mods/192)** and the
  **[RedHook SDK](https://github.com/K3rhos/RedHookSDK)** by **K3rhos**: the script hook that loads the plugin, and the
  native, enum and struct headers (`Natives.h`, `Enums.h`, `Structs.h`) it is written against.
- **[RDR-PC-Natives-DB](https://github.com/K3rhos/RDR-PC-Natives-DB)** by **K3rhos**: the native function database for
  RDR1 on PC.
- **RDR2 Decompiled Scripts** (decompiled scripts of Red Dead Redemption 1, codename "RDR2", PC and Xbox 360): the source
  of the mission objective hashes (`rdr1_ap_hashmap.txt`), mission script names, stat ids, the outfit table and the
  hideout and minigame stats. Made with a modified [Magic RDR](https://github.com/K3rhos/Magic-RDR).
- **[Magic RDR](https://github.com/Foxxyyy/Magic-RDR)** by **Foxxyyy**: the original RDR1 file and script tool behind
  those decompiled scripts.
- **[RDR-Strings-and-Enums](https://github.com/EvilBlunt/RDR-Strings-and-Enums)** by **EvilBlunt**: the faction, weapon
  and other game enums used for gang kill tracking and weapon handling.
- **Claude** (Anthropic's AI): helped write the plugin, APWorld and client code, alongside the in-game testing, design and
  direction of the project's author.

Red Dead Redemption is a trademark of Rockstar Games / Take-Two Interactive. This is an unofficial fan project, not
affiliated with or endorsed by Rockstar Games, and it contains no game files.
