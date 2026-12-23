"""Red Dead Redemption (PC) Archipelago client. BETA.

Bridges the Archipelago server and the RedHook plugin through plain files in the game folder:

  rdr1_ap_items.txt   written here (whole list every second): "seed <name>", "option <name> <value>" lines (weapon_mode,
                      sounds, found_popups, gang_kill_checks, hat_tricks, minigame_wins, bounty_checks, fame_ranks,
                      honor_ranks, outfits, seth_gate, bounty_license),
                      "tally <label>|<done>|<total>" lines for the F9 tally, then "<index>|<item name>|<sender>" for every
                      received item, in order.
  rdr1_ap_seeds/<seed>/rdr1_ap_outbox.txt  written by the plugin: one location name per line (and "GOAL: ..." lines).
                      Read here and sent as LocationChecks. Each multiworld has its own folder, so old runs never leak in.
  rdr1_ap_deaths.txt  written by the plugin when John dies; each line is sent as a DeathLink, then the file is deleted.
  rdr1_ap_in.txt      the plugin's command file. A received DeathLink is written here as "deathlink <text>".

Separate saves: /saves ap and /saves vanilla swap the game's save files (see SaveSwap.py). Game must be closed.

Start it from the Archipelago Launcher ("Red Dead Redemption Client") or run it directly. Set the game folder with
/gamedir <path> if the game is not in the default Steam folder.
"""
import asyncio
import os
import typing

import Utils
from CommonClient import CommonContext, ClientCommandProcessor, get_base_parser, gui_enabled, logger, server_loop
from MultiServer import mark_raw
from NetUtils import ClientStatus

from .Data import OUTFITS, STORY_LOCKED_OUTFITS, CLUSTERS, GAME_NAME, NEW_AUSTIN_CLUSTERS
from .Locations import location_name_to_id, location_table

DEFAULT_GAME_DIR = r"C:\Program Files (x86)\Steam\steamapps\common\Red Dead Redemption"
NO_WRITE_HELP = ("Windows will not let the client write to the game folder. Right-click the folder > Properties > Security > "
                 "Edit, pick your user and tick Full control. Game folder: ")


GAME_DIR_HELP = ("Game folder not found, so your saves were not touched. Type /gamedir followed by the Red Dead Redemption "
                 "folder (the one with RDR.exe and RDR-AP.red), for example: /gamedir D:\\SteamLibrary\\steamapps\\common\\Red Dead Redemption")


def game_folder_ok(folder: str) -> bool:
    """The game folder is set right when it has the game or the plugin in it."""
    return os.path.isfile(os.path.join(folder, "RDR.exe")) or os.path.isfile(os.path.join(folder, "RDR-AP.red"))
STORY_MISSIONS = [m for _, missions, _, _ in CLUSTERS for m in missions]
NEW_AUSTIN_MISSIONS = [m for c, missions, _, _ in CLUSTERS if c in NEW_AUSTIN_CLUSTERS for m in missions]
WEAPON_MODES = {0: "vanilla", 1: "cattleman_start", 2: "random_start"}
POOL_OUTFITS = [n for n in OUTFITS if n not in STORY_LOCKED_OUTFITS]

TALLY_LABELS = [("story", "Story"), ("stranger", "Strangers"), ("hideout", "Hideouts"), ("gang_kill", "Gang Kills"),
                ("hat_trick", "Hat Tricks"), ("minigame", "Minigames"), ("bounty", "Bounties"), ("rank", "Ranks"), ("shop", "Shops")]
LOCATION_CATEGORY = {data.code: data.category for data in location_table.values()}


def clean_seed(seed: object) -> str:
    """The folder name the plugin uses for a multiworld (rdr1_ap_seeds/<seed>/, same character rule as the plugin)."""
    return "".join(c if (c.isalnum() or c in "-_") else "_" for c in str(seed))


class RDRCommandProcessor(ClientCommandProcessor):
    @mark_raw
    def _cmd_gamedir(self, path: str = "") -> bool:
        """Show or set the game folder (the one with RDR.exe): /gamedir <path>"""
        # mark_raw: the whole rest of the line is the path, so folders with spaces and backslashes work with or without quotes
        path = path.strip().strip('"\'').strip()
        if path:
            if os.path.isfile(path):                                        # pasted the path to RDR.exe: use its folder
                path = os.path.dirname(path)
            old, new = self.ctx.game_dir, os.path.normpath(path)
            self.ctx.game_dir = new
            Utils.persistent_store("client", "rdr1_game_dir", new)
            if game_folder_ok(new) and os.path.normcase(old) != os.path.normcase(new):
                from .SaveSwap import carry_over
                moved = carry_over(old, new)    # a save swap made in the old (wrong) folder follows the game folder
                if moved:
                    logger.info(moved)
                # the items file and the outbox position belong to the old folder: start over in the new one
                self.ctx.last_items_text = ""
                self.ctx.sent_lines = 0
                self.ctx.wrote_once = False
                from .SaveSwap import SaveSwap
                if SaveSwap(old).state().startswith("ap "):
                    # could not be moved (game running, or the new folder has its own): swapping now would mix the two up
                    logger.warning(f"Your normal saves are still set aside in {os.path.join(old, 'rdr1_ap_saves')}. Close the "
                                   f"game, type /gamedir {old} and /saves vanilla to get them back, then set /gamedir again.")
                elif self.ctx.room_seed:
                    self.ctx.auto_saves_in()                                # connected: swap the saves in now
        folder = self.ctx.game_dir
        if not os.path.isdir(folder):
            state = "NOT FOUND"
        elif not os.path.isfile(os.path.join(folder, "RDR-AP.red")):
            state = "found, but RDR-AP.red is not in it"
        else:
            state = "found"
        logger.info(f"Game folder: {folder} ({state})")
        return True

    def _cmd_saves(self, *args: str) -> bool:
        """Separate saves (automatic by default): /saves ap, /saves vanilla, /saves auto on|off, /saves (status).
        Only while the game is closed. Every swap keeps a backup in rdr1_ap_saves/_backups."""
        from .SaveSwap import SaveSwap
        which = " ".join(args).strip().lower()
        swap = SaveSwap(self.ctx.game_dir)
        if which == "ap":
            if not self.ctx.room_seed:
                logger.info("Connect to the multiworld first.")
                return True
            if not game_folder_ok(self.ctx.game_dir):
                logger.warning(GAME_DIR_HELP)
                return True
            logger.info(swap.to_ap(clean_seed(self.ctx.room_seed)))
        elif which == "vanilla":
            logger.info(swap.to_vanilla())
        elif which in ("auto on", "auto off", "auto"):
            on = which != "auto off"
            Utils.persistent_store("client", "rdr1_auto_saves", on)
            logger.info(f"Automatic save swapping {'on' if on else 'off'}.")
        else:
            state = swap.state()
            logger.info("Saves in place: " + ("multiworld " + state[3:] if state.startswith("ap ") else "your normal saves"))
        return True

    def _cmd_clearsaves(self) -> bool:
        """Tidy up: move the saves of old multiworlds and old backups into rdr1_ap_saves/_cleared. Nothing is deleted,
        and your normal saves and the multiworld you are connected to are never touched. Only while the game is closed."""
        from .SaveSwap import clear_old_saves
        if not game_folder_ok(self.ctx.game_dir):
            logger.warning(GAME_DIR_HELP)
            return True
        logger.info(clear_old_saves(self.ctx.game_dir, clean_seed(self.ctx.room_seed) if self.ctx.room_seed else ""))
        return True

    @mark_raw
    def _cmd_sendcheck(self, name: str = "") -> bool:
        """Send a check the game missed. Part of the name is enough: /sendcheck tempest looms"""
        from .Locations import location_name_to_id
        name = name.strip().strip('"\'').strip()
        if not name:
            logger.info("Usage: /sendcheck <check name>, for example /sendcheck A Tempest Looms")
            return False
        if name.lower() in "remember my family" and len(name) >= 5:   # the epilogue is the Full Story goal, not a location
            self.ctx.game_command("sendcheck Remember My Family")
            self.ctx.epilogue_done = True
            asyncio.create_task(self.ctx.check_goal())
            logger.info("Epilogue marked as finished.")
            return True
        names = list(location_name_to_id)
        if self.ctx.slot is not None:   # connected: only the checks that exist in this multiworld
            here = set(self.ctx.checked_locations) | set(self.ctx.missing_locations)
            names = [n for n in names if location_name_to_id[n] in here]
        low = name.lower()
        found = [n for n in names if n.lower() == low] or [n for n in names if low in n.lower()]
        if not found:
            logger.info(f"No check matches '{name}'.")
            return False
        if len(found) > 1:
            logger.info(f"'{name}' matches {len(found)} checks. Be more exact: " + "; ".join(sorted(found)[:8]))
            return False
        loc = found[0]
        self.ctx.game_command("sendcheck " + loc)   # the plugin keeps it in its own list (tally, outbox)
        if self.ctx.slot is not None:
            asyncio.create_task(self.ctx.send_msgs([{"cmd": "LocationChecks", "locations": [location_name_to_id[loc]]}]))
            logger.info(f"Sent: {loc}")
        else:
            logger.info(f"{loc} will be sent once you connect and the game is running.")
        return True

    def _cmd_tracker(self) -> bool:
        """Open the map tracker in your browser, already connected to this multiworld."""
        self.ctx.open_tracker()
        return True

    def _cmd_resync(self) -> bool:
        """Send every check the game has found again, and give any received gun you are missing. Safe to use any time."""
        self.ctx.sent_lines = 0
        self.ctx.game_command("strangersync")   # also any finished mission or stranger story the game never reported
        self.ctx.game_command("sync now")       # hands over the guns received so far (they normally arrive after a load)
        logger.info("Sending every check the game has found again, and giving any received gun you are missing.")
        return True


class RDRContext(CommonContext):
    game = GAME_NAME
    items_handling = 0b111  # every item, including our own and the starting items
    command_processor = RDRCommandProcessor

    def __init__(self, server_address: typing.Optional[str], password: typing.Optional[str]):
        super().__init__(server_address, password)
        self.game_dir: str = Utils.persistent_load().get("client", {}).get("rdr1_game_dir", DEFAULT_GAME_DIR)
        self.slot_data: typing.Dict[str, typing.Any] = {}
        self.sent_lines = 0
        self.goal_sent = False
        self.epilogue_done = False   # the plugin reported "Remember My Family" (full-story goal)
        self.last_items_text = ""
        self.wrote_once = False

    def path(self, name: str) -> str:
        return os.path.join(self.game_dir, name)

    def seed_path(self, name: str) -> str:
        return os.path.join(self.game_dir, "rdr1_ap_seeds", clean_seed(self.room_seed), name)

    async def server_auth(self, password_requested: bool = False):
        if password_requested and not self.password:
            await super().server_auth(password_requested)
        await self.get_username()
        await self.send_connect()

    def on_package(self, cmd: str, args: dict):
        if cmd == "RoomInfo":
            self.rdr_seed_name = args.get("seed_name")
        if cmd == "Connected":
            self.slot_data = args.get("slot_data", {}) or {}
            self.sent_lines = 0
            self.goal_sent = False
            self.epilogue_done = False
            self.last_items_text = ""
            asyncio.create_task(self.update_death_link(bool(self.slot_data.get("death_link", False))))
            logger.info(f"Connected. Game folder: {self.game_dir}")
            if not self.room_seed:
                logger.error("The server did not report a seed name, so the game cannot be linked. Please report this.")
            elif game_folder_ok(self.game_dir):
                self.auto_saves_in()
            else:
                logger.warning(GAME_DIR_HELP)


    # ------------------------------------------------------------------ game commands and "found" pop-ups

    def game_command(self, line: str) -> None:
        line = line.replace("\n", " ").replace("\r", " ")
        try:
            with open(self.path("rdr1_ap_in.txt"), "a", encoding="utf-8") as f:
                f.write(line + "\n")
        except OSError as e:
            logger.error(f"Could not pass a message to the game: {e}")

    def on_print_json(self, args: dict) -> None:
        super().on_print_json(args)
        if args.get("type") != "ItemSend" or not self.slot_data.get("found_item_popups", True) or self.slot is None:
            return
        item = args.get("item")
        receiving = args.get("receiving")
        if item is None or receiving is None or getattr(item, "player", None) != self.slot or receiving == self.slot:
            return
        try:
            name = self.item_names.lookup_in_slot(item.item, receiving)
        except Exception:
            name = "an item"
        who = self.player_names.get(receiving, "someone")
        self.game_command(f"found Found {name} for {who}")

    # ------------------------------------------------------------------ map tracker (/tracker)

    def open_tracker(self) -> None:
        """Writes the tracker page (it ships inside the APWorld) with this session's server and slot filled in, and opens it
        in the default browser. The page keeps its own connection to the server as a tracker."""
        import json
        import pathlib
        import pkgutil
        import webbrowser
        try:
            page = pkgutil.get_data(__package__, "tracker.html").decode("utf-8")
        except Exception as e:
            logger.error(f"The tracker page is missing from this APWorld: {e}")
            return
        connected = self.server is not None and self.slot is not None
        auto = {"host": self.server_address or "", "slot": self.auth or "", "password": self.password or ""} if connected else {}
        page = page.replace("/*AUTOCONNECT*/", "window.RDRAP_AUTO=" + json.dumps(auto).replace("</", "<\\/") + ";", 1)
        path = Utils.user_path("RDR-AP_Tracker.html")
        try:
            with open(path, "w", encoding="utf-8") as f:
                f.write(page)
        except OSError as e:
            logger.error(f"Could not write the tracker page to {path}: {e}")
            return
        webbrowser.open(pathlib.Path(path).as_uri())
        logger.info("Tracker opened in your browser." if connected else
                    "Tracker opened without a connection. Connect first and type /tracker again to have it follow your game.")

    # ------------------------------------------------------------------ automatic save swap

    def auto_saves(self) -> bool:
        return bool(Utils.persistent_load().get("client", {}).get("rdr1_auto_saves", True))

    def auto_saves_in(self) -> None:
        """On connect: put this multiworld's saves in place, if the game is closed (it cannot be done safely while it runs)."""
        if not self.auto_saves() or not self.room_seed:
            return
        from .SaveSwap import SaveSwap, game_running
        swap = SaveSwap(self.game_dir)
        seed = clean_seed(self.room_seed)
        if swap.state() == f"ap {seed}":
            logger.info("Archipelago saves for this multiworld are in place.")
            return
        if game_running():
            logger.warning("The game is already running, so the Archipelago saves were NOT swapped in. "
                           "Next time start this client first, then the game (or close the game and type /saves ap).")
            return
        if swap.state().startswith("ap "):
            logger.info(swap.to_vanilla())
        logger.info(swap.to_ap(seed))

    def auto_saves_out(self) -> None:
        """On exit: give the normal saves back, if the game is closed."""
        if not self.auto_saves():
            return
        from .SaveSwap import SaveSwap, game_running
        swap = SaveSwap(self.game_dir)
        if swap.state().startswith("ap "):
            if game_running():
                logger.warning("Game still running: your normal saves come back next time the client starts with the game closed.")
            else:
                logger.info(swap.to_vanilla())

    def leave_game_folder(self) -> None:
        """On exit, once the normal saves are back: remove the items and command files, so the plugin does not treat a
        normal save as this multiworld the next time the game starts."""
        from .SaveSwap import SaveSwap
        if SaveSwap(self.game_dir).state().startswith("ap "):
            return   # the game is still running on the multiworld's saves: leave everything for offline play
        for name in ("rdr1_ap_items.txt", "rdr1_ap_in.txt"):
            try:
                os.remove(self.path(name))
            except OSError:
                pass

    def on_deathlink(self, data: typing.Dict[str, typing.Any]) -> None:
        super().on_deathlink(data)
        self.game_command("deathlink " + (data.get("cause") or f"{data.get('source', 'Someone')} died."))

    # ------------------------------------------------------------------ file bridge

    @property
    def room_seed(self) -> typing.Optional[str]:
        # The multiworld's seed name. Released Archipelago (0.6.7 and older) never stores it for a client without a patch
        # file, and the client then never linked to the game at all (no items, no checks, no save swap). It is taken from
        # the server's RoomInfo in on_package; newer Archipelago also keeps it in server_seed_name.
        return getattr(self, "rdr_seed_name", None) or getattr(self, "server_seed_name", None) or self.seed_name

    def write_items(self) -> None:
        if not self.wrote_once:
            logger.info(f"Linked to the game in {self.game_dir}")
            self.wrote_once = True
        lines = [f"seed {self.room_seed}"]
        mode = WEAPON_MODES.get(self.slot_data.get("weapon_mode", 1), "cattleman_start")
        lines.append(f"option weapon_mode {mode}")
        # pop-ups, their sounds and outfit items are always on since Beta 3.1 (seeds from older versions may turn them off)
        lines.append(f"option sounds {'on' if self.slot_data.get('popup_sounds', True) else 'off'}")
        lines.append(f"option found_popups {'on' if self.slot_data.get('found_item_popups', True) else 'off'}")
        lines.append(f"option gang_kill_checks {self.slot_data.get('gang_kill_checks', 10)}")
        lines.append(f"option hat_tricks {self.slot_data.get('hat_tricks', 15)}")
        lines.append(f"option minigame_wins {self.slot_data.get('minigame_wins', 5)}")
        lines.append(f"option bounty_checks {self.slot_data.get('bounty_checks', 20)}")
        lines.append(f"option fame_ranks {'on' if self.slot_data.get('fame_ranks', False) else 'off'}")
        lines.append(f"option honor_ranks {self.slot_data.get('honor_ranks', 'off')}")
        lines.append(f"option outfits {'on' if self.slot_data.get('include_outfits', True) else 'off'}")
        lines.append(f"option seth_gate {'on' if self.slot_data.get('goal', 0) == 2 else 'off'}")   # New Austin Only
        lines.append(f"option bounty_license {'on' if self.slot_data.get('bounty_license', False) else 'off'}")   # 0.6.6
        lines += self.tally_lines()
        for index, item in enumerate(self.items_received, start=1):
            name = self.item_names.lookup_in_game(item.item)
            sender = self.player_names.get(item.player, "") if item.player != self.slot else ""
            lines.append(f"{index}|{name}|{sender}")
        text = "\n".join(lines) + "\n"
        if text == self.last_items_text:
            return
        tmp = self.path("rdr1_ap_items.tmp")
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(text)
        os.replace(tmp, self.path("rdr1_ap_items.txt"))  # atomic: the plugin never sees half a file
        self.last_items_text = text

    def tally_lines(self) -> typing.List[str]:
        """F9 in game: checks done / total for each category of this seed, all checks (shown as a percentage), Dead Eye level
        and outfits."""
        done = set(self.checked_locations)
        every = done | set(self.missing_locations)
        lines = []
        for category, label in TALLY_LABELS:
            ids = [i for i in every if LOCATION_CATEGORY.get(i) == category]
            if ids:
                lines.append(f"tally {label}|{sum(1 for i in ids if i in done)}|{len(ids)}")
        if every:
            lines.append(f"tally All checks|{len(done & every)}|{len(every)}")
        names = [self.item_names.lookup_in_game(item.item) for item in self.items_received]
        lines.append(f"tally Dead Eye|{min(4, names.count('Progressive Dead Eye'))}|4")
        if self.slot_data.get("include_outfits", True):
            outfits = len({n for n in names if n.startswith("Outfit: ")})
            lines.append(f"tally Outfits|{outfits}|{len(POOL_OUTFITS)}")
        return lines

    async def read_outbox(self) -> None:
        try:
            with open(self.seed_path("rdr1_ap_outbox.txt"), encoding="utf-8") as f:
                lines = [line.strip() for line in f if line.strip()]
        except FileNotFoundError:
            return
        if len(lines) < self.sent_lines:
            self.sent_lines = 0  # the file was replaced: send everything again (the server ignores repeats)
        new = lines[self.sent_lines:]
        self.sent_lines = len(lines)
        ids = []
        for line in new:
            if line.startswith("GOAL:") or line == "Remember My Family":   # the epilogue (also "sendcheck Remember My Family")
                self.epilogue_done = True
                continue
            loc = location_name_to_id.get(line)
            if loc is None:
                logger.info(f"Game reported '{line}', which is not a location in this seed (ignored).")
            elif loc in self.missing_locations:
                ids.append(loc)
        if ids:
            await self.send_msgs([{"cmd": "LocationChecks", "locations": ids}])
        await self.check_goal()

    async def check_goal(self) -> None:
        """Goal 0 John Story, 1 Full Story (also the epilogue), 2 New Austin Only (story up to the last Irish mission).
        The outbox is read from the top after every connect, so an epilogue line from an earlier session counts too."""
        if self.goal_sent or not self.slot_data:
            return
        goal = self.slot_data.get("goal", 0)
        missions = NEW_AUSTIN_MISSIONS if goal == 2 else STORY_MISSIONS
        story_done = all(location_name_to_id[m] in self.checked_locations for m in missions)
        if story_done and (goal != 1 or self.epilogue_done):
            self.goal_sent = True
            await self.send_msgs([{"cmd": "StatusUpdate", "status": ClientStatus.CLIENT_GOAL}])
            logger.info("Goal complete!")

    async def send_deaths(self) -> None:
        path = self.path("rdr1_ap_deaths.txt")
        if not os.path.exists(path):
            return
        try:
            with open(path, encoding="utf-8") as f:
                messages = [line.strip() for line in f if line.strip()]
            os.remove(path)
        except OSError:
            return
        if "DeathLink" in self.tags:
            for message in messages:
                await self.send_death(f"{self.player_names.get(self.slot, 'John')} {message}")


async def game_loop(ctx: RDRContext) -> None:
    while not ctx.exit_event.is_set():
        try:
            if ctx.server and ctx.slot is not None and ctx.room_seed and os.path.isdir(ctx.game_dir):
                ctx.write_items()
                try:   # keep the items file fresh: the plugin only trusts it on a normal save while a client is alive
                    os.utime(ctx.path("rdr1_ap_items.txt"))
                except OSError:
                    pass
                await ctx.read_outbox()
                await ctx.send_deaths()
                ctx.no_write_warned = False
        except PermissionError:   # game folder is read-only for this user (seen with Rockstar Games Launcher installs)
            if not getattr(ctx, "no_write_warned", False):
                logger.error(NO_WRITE_HELP + ctx.game_dir)
                ctx.no_write_warned = True
        except Exception as e:  # keep the bridge alive whatever happens
            logger.exception(f"Bridge error: {e}")
        await asyncio.sleep(1.0)


def launch(*args: str) -> None:
    async def main(args) -> None:
        ctx = RDRContext(args.connect, args.password)
        ctx.server_task = asyncio.create_task(server_loop(ctx), name="server loop")
        loop = asyncio.create_task(game_loop(ctx), name="RDR1 game loop")
        if gui_enabled:
            ctx.run_gui()
        ctx.run_cli()
        await ctx.exit_event.wait()
        loop.cancel()
        try:
            ctx.auto_saves_out()
            ctx.leave_game_folder()
        except Exception as e:
            logger.error(f"Could not restore your normal saves automatically: {e}. Use /saves vanilla.")
        await ctx.shutdown()

    import colorama

    parser = get_base_parser(description="Red Dead Redemption Archipelago client (beta).")
    parsed = parser.parse_args(args)
    colorama.just_fix_windows_console()
    asyncio.run(main(parsed))
    colorama.deinit()
