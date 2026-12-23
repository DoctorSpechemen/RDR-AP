# RDR-AP Beta 4.3

Archipelago randomizer for Red Dead Redemption (PC). **Beta: expect bugs.** Your normal saves are swapped out and backed
up automatically (`rdr1_ap_saves\_backups` in the game folder), but please keep your own backup too.

## Download
- `RDR-AP_Beta4.3.zip`: plugin v8.5, `rdr1.apworld` 0.6.7, YAML, tracker, `INSTALL.txt`.
- `RDR-AP_PopTracker.zip` 0.9.1 (optional).
- Updating: replace the game folder files and the apworld. Old seeds still work.

## New in Beta 4.3
**Fixed**
- 16 story missions sent the wrong mission's name.
- Unlock order now matches the game. Some checks were in logic too early.
- Enemies could spawn without guns.
- Received consumables are given back if a load takes them.
- Five Finger Fillet follows your minigame wins setting.

**New**
- Bounty License item (when bounties are on).
- Map tracker: type `/tracker` in the client.
- PopTracker 0.9.1 with game art and map.
- Simpler download with `INSTALL.txt`.

## Reporting bugs
Open an issue with what you did, what you expected, and attach `rdr1_ap_test.log` from the game folder.
If a check did not send, type `/resync` or `/sendcheck <name>` in the client.
Test commands in `rdr1_ap_in.txt` are still enabled in this beta; they will be hidden in Release 1.0.
