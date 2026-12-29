#!/usr/bin/env python3
"""Plays every fighter (84, all but the Miis) on every stage (116) in eight-player matches, and proves for each match what was played and that nothing went wrong.

    tools/sweep_roster_stages.py --canary            three launches, four matches: is the hook right, and does a second match of a list start by itself?
    tools/sweep_roster_stages.py                     the whole sweep, 116 matches; all 84 fighters are in the first 11
    tools/sweep_roster_stages.py --batch 1 11        only these matches
    tools/sweep_roster_stages.py --resume            what has no PASS yet (also with --batch)
    tools/sweep_roster_stages.py --only 15 901 41    these, in this order (201 on: the battlefield and omega forms, 901 on: the canary's)
    tools/sweep_roster_stages.py --plan              prints the matches and checks the lists; starts nothing

Plays build/sweep/Smash-Sweep.app (tools/make_sweep.sh), never the app that is played, with a folder of its own for progress. A launch plays up to 11 matches (--per-launch) from a list the app reads
(DM_FIGHT_LIST); when a next match does not start, the rest goes on in a new launch, and after two such launches in a row every match gets its own. Nothing else may be timed meanwhile: it takes build/GAME-LOCK.

A match FAILs when the stage or a fighter is not the one asked for, the fight stops or is too short, the log has a [RED] line (a missing pipeline, a wide line without one, a freeze), a draw missed its
pipeline, the app ends or macOS wrote a crash report. It is ROUGH when all that is well and refreshes were missed or the graphics chip needed more than 16.6 ms (Cove's share of the processor is noted, for it
may be why). A match that was cut short before the judges were through is UNJUDGED, never a PASS. Results: build/sweep/results/results.tsv, one line a try, the last one counts; a small picture of each match, and for one that is not a PASS its part of the logs. The large logs go at once."""

from __future__ import annotations

# ruff: noqa: SIM905  (the lists of names are easier to read and compare as lines of words)
import argparse
import contextlib
import functools
import gzip
import hashlib
import json
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import zlib
from collections.abc import Generator, Sequence
from dataclasses import dataclass, field
from pathlib import Path
from typing import NoReturn

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
SWEEP = ROOT / "build" / "sweep"
APP = SWEEP / "Smash-Sweep.app"
RESULTS = SWEEP / "results"
TABLE = RESULTS / "results.tsv"
RUNS = ROOT / "build" / "runs"
LOCK = (ROOT.parents[1] if ROOT.parent.name == "build" and (ROOT.parents[1] / "app").is_dir() else ROOT) / "build" / "GAME-LOCK"  # one for the project and its working copies
LOCK_NOTE = SWEEP / "lock-owner.json"
REPORTS = Path.home() / "Library" / "Logs" / "DiagnosticReports"
MIN_FREE_GB = 10.0
BUILDERS = {"rustc", "cargo", "sccache", "clang", "ld", "clippy-driver", "rust-lld"}
LOW_DISK = "the disk is too full to go on"
BUSY = 50.0  # % of one core: from here on Cove may be why refreshes were missed
VERSUS = 0x178F3B8  # where a versus match asks for its players' records from (hle_smash.c SWEEP_VERSUS)
STOPS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
FIRST_FIGHTERS = 11  # the matches that show every fighter once

# Both lists as the game's own database has them (ui_chara_db, ui_stage_db of 13.0.5), in the order of its select screens. The numbers are the game's own: a fighter's kind (the table at main+0x453c1c0) and a
# stage's row in the table at main+0x454a7e8 (form 0; the next two are its omega, "end_...", and its battlefield, "battle_...")
FIGHTERS: dict[str, int] = {
    name: int(kind)
    for name, kind in (
        item.split(":")
        for item in """
mario:0 donkey:1 link:2 samus:3 samusd:4 yoshi:5 kirby:6 fox:7 pikachu:8 luigi:9 ness:10 captain:11 purin:12 peach:13 daisy:14 koopa:15 ice_climber:75 sheik:16 zelda:17 mariod:18 pichu:19 falco:20
marth:21 lucina:22 younglink:23 ganon:24 mewtwo:25 roy:26 chrom:27 gamewatch:28 metaknight:29 pit:30 pitb:31 szerosuit:32 wario:33 snake:34 ike:35 ptrainer:36 diddy:39 lucas:40 sonic:41 dedede:42
pikmin:43 lucario:44 robot:45 toonlink:46 wolf:47 murabito:48 rockman:49 wiifit:50 rosetta:51 littlemac:52 gekkouga:53 palutena:54 pacman:55 reflet:56 shulk:57 koopajr:58 duckhunt:59 ryu:60 ken:61
cloud:62 kamui:63 bayonetta:64 inkling:65 ridley:66 simon:67 richter:68 krool:69 shizue:70 gaogaen:71 packun:81 jack:82 brave:83 buddy:84 dolly:85 master:86 tantan:87 pickel:88 edge:89 flame_first:90
light_first:91 demon:92 trail:93""".split()
    )
}
# The menus' choice says 1 for battlefield and 2 for omega, the table has them the other way round
ROW_OF_FORM = (0, 2, 1)
# Two climbers, three Pokémon, and Pyra and Mythra in turn: any of these is the fighter asked for
ALSO = {"ice_climber": {75, 76}, "ptrainer": {36, 37, 38}, "flame_first": {90, 91}, "light_first": {90, 91}}
# The trainer's own name is only the portrait: a record holds the Pokémon that comes first (asked for by the trainer's name the game makes a Mario). The three take turns by the match's number
FIRST_POKEMON = ("pzenigame", "pfushigisou", "plizardon")
STAGES: dict[str, int] = {
    name: int(row)
    for name, row in (
        item.split(":")
        for item in """
battle_field:0 battle_field_s:347 battle_field_l:2 end:3 mario_castle64:5 dk_jungle:8 zelda_hyrule:11 yoshi_story:14 kirby_pupupu64:17 poke_yamabuki:20 mario_past64:23 mario_castledx:26
mario_rainbow:29 dk_waterfall:32 dk_lodge:35 zelda_greatbay:38 zelda_temple:41 metroid_zebesdx:62 yoshi_yoster:47 yoshi_cartboard:44 kirby_fountain:50 kirby_greens:53 fox_corneria:56 fox_venom:59
poke_stadium:68 mother_onett:65 mario_pastusa:80 metroid_kraid:71 fzero_bigblue:77 mother_fourside:74 mario_dolpic:83 mario_pastx:134 kart_circuitx:125 wario_madein:104 zelda_oldin:92
metroid_norfair:122 metroid_orpheon:128 yoshi_island:86 kirby_halberd:110 fox_lylatcruise:89 poke_stadium2:107 fzero_porttown:137 fe_siege:101 pikmin_planet:131 animal_village:95 mother_newpork:116
ice_top:119 icarus_skyworld:98 mg_shadowmoses:113 luigimansion:140 zelda_pirates:143 poke_tengam:146 75m:149 mariobros:152 plankton:155 sonic_greenhill:158 mario_3dland:161 mario_newbros2:164
mario_paper:167 zelda_gerudo:170 zelda_train:173 kirby_gameboy:218 poke_unova:176 poke_tower:179 fzero_mutecity3ds:224 mother_magicant:215 fe_arena:182 icarus_uprising:185 animal_island:188
balloonfight:221 nintendogs:200 streetpass:203 tomodachi:206 pictochat2:209 mario_uworld:227 mario_galaxy:230 kart_circuitfor:233 zelda_skyward:236 kirby_cave:239 poke_kalos:242 fe_colloseum:245
flatzonex:278 icarus_angeland:248 wario_gamer:251 pikmin_garden:254 animal_city:257 wiifit:260 punchoutsb:191 xeno_gaur:197 duckhunt:281 wreckingcrew:263 pilotwings:266 wufuisland:269
sonic_windyhill:272 rock_wily:212 pac_land:275 mario_maker:287 sf_suzaku:284 ff_midgar:290 bayo_clock:293 mario_odyssey:305 zelda_tower:302 spla_parking:296 dracula_castle:299 jack_mementoes:328
brave_altar:332 buddy_spiral:335 dolly_stadium:338 fe_shrine:341 tantan_spring:344 pickel_world:348 ff_cave:351 xeno_alst:355 demon_dojo:358 trail_castle:361 punchoutw:194""".split()
    )
}
MOVES = "LRight~0.35 LLeft~0.35 X A B LRight~0.15 LLeft~0.15 LUp+B LDown+A LRight+A LLeft+A X R LUp+A LDown~0.1 Y".split()  # as tools/busy_match.sh
# From the title to eight places taken, as tools/eight_match.sh (all but its last +)
TO_SELECT = "A 2.5 A 3.5 A 1.8 A 1.8 A 2.8 LRight~0.12 .6 A 5.5".split()
PLACES = """LRight~0.9 .3 LDown~0.4 .4 LRight~0.3 .3 LUp~0.17 .4 LRight~0.14 .3 LUp~0.12 .4 LUp~0.12 .3 LRight~0.05 .4 LUp~0.16 .3 LRight~0.08 .4 LRight~0.13 .4 A .6 A .6 A .6 A .6 A .6 A .6
LDown~0.33 .3 LLeft~0.2 .4 A .8 LLeft~0.32 .5 A .6 LLeft~0.35 .4 A .6 LLeft~0.36 .4 A .6 LLeft~0.36 .4 A .6 LLeft~0.36 .4 A .6 LUp~0.6 .5 A .8""".split()
QUIT = "L+R+A+Plus~0.4 .8 LRight~0.15 .3 A 1.2".split()  # in the pause menu: "End the game?", Yes
AFTER = "2.5 A 1.8 A 5 A 4.5".split()  # No Contest, the results, the stages, the fighters: the computer's seven are still there
PICK = "LUp~0.6 .5 A 1 Plus".split()  # any fighter for player 1, and off
ACTUAL = re.compile(r"DM_FIGHT_ACTUAL: match (\d+) stage (\S+) form (\d+) asked (-?\d+) loaded (-?\d+) place (\S+) own form (-?\d+)(.*)")
PLAYER = re.compile(r"\| (\d) (\S+) who (\d+) kind (-?\d+)")
RECORD = re.compile(r"DM_FIGHT_FIGHTERS: player (\d) \(.*?\) from main\+(0x[0-9a-f]+)")
GO = re.compile(r"DM_FIGHT: GO at frame (\d+), (\d+) fighters")
MISSING = re.compile(r"missing at a draw: (\d+) .*?; (\d+) compiles refused")


class StopSweep(Exception):
    """Nothing more is started; what is done stays."""


class NotNow(StopSweep):
    """The disk is too full or the game is in use: the same again later (exit code 4)."""


class LaunchEnded(Exception):
    """This launch plays no further match; `failed`: the match under way has gone wrong, else only the way to the next one did."""

    def __init__(self, why: str, failed: bool) -> None:
        super().__init__(why)
        self.why, self.failed = why, failed


@dataclass
class Match:
    number: int  # 1 to 116; the canary's are 901 on
    stage: str
    fighters: Sequence[str]
    form: int = 0

    def names(self) -> list[str]:
        """The fighters as the game's records name them."""
        return [FIRST_POKEMON[self.number % 3] if f == "ptrainer" else f for f in self.fighters]

    def line(self) -> str:
        return f"{self.stage}\t{self.form}\t{','.join(self.names())}"


@dataclass
class Result:
    match: Match
    status: str = "UNJUDGED"  # until every judge is through: play() alone makes it a PASS
    why: list[str] = field(default_factory=list)
    refreshes: str = "-"
    graphics: str = "-"
    cove: float = 0.0
    steps: int = 0
    memory: str = "-"
    place: int = 0  # in the launch's log: where the match begins

    def fail(self, why: str) -> None:
        self.status = "FAIL"
        self.why.append(why)

    def rough(self, why: str) -> None:
        if self.status != "FAIL":
            self.status = "ROUGH"
        self.why.append(why)


def say(text: str) -> None:
    print(f"{time.strftime('%H:%M:%S')} {text}", flush=True)


def hash40(text: str) -> int:
    return len(text) << 32 | zlib.crc32(text.encode())


def free_gb() -> float:
    return shutil.disk_usage("/System/Volumes/Data").free / 2**30


def plan() -> list[Match]:
    """Match n is on stage n. The first eleven take the fighters in order (the four places left over go to the first four); the others in rounds of all 84, shuffled the same way every time."""
    names, dice = list(FIGHTERS), random.Random(13)
    line = names + names[: FIRST_FIGHTERS * 8 - len(names)]
    out: list[Match] = []
    for i, stage in enumerate(STAGES):
        if i >= FIRST_FIGHTERS:
            if i == FIRST_FIGHTERS:
                line = []
            while len(line) < 8:
                more = [n for n in names if n not in line]
                dice.shuffle(more)
                line += more
        out.append(Match(i + 1, stage, line[:8]))
        line = line[8:]
    return out


def check_plan(matches: list[Match]) -> None:
    assert len(FIGHTERS) == 84 and len(set(FIGHTERS.values())) == 84 and {"flame_first", "light_first"} <= FIGHTERS.keys()
    assert len(STAGES) == 116 and len(set(STAGES.values())) == 116 and "punchoutw" in STAGES
    assert [m.stage for m in matches] == list(STAGES) and all(len(set(m.fighters)) == 8 for m in matches)
    assert {f for m in matches[:FIRST_FIGHTERS] for f in m.fighters} == FIGHTERS.keys()


def forms() -> list[Match]:
    """Six stages as battlefield (form 1) and as omega (form 2): 201 on."""
    names, dice = list(FIGHTERS), random.Random(29)
    stages = "ff_cave trail_castle pickel_world xeno_alst mario_odyssey dracula_castle".split()
    return [Match(201 + i, stage, dice.sample(names, 8), form) for i, (stage, form) in enumerate((s, f) for f in (1, 2) for s in stages)]


def canary() -> list[tuple[bool, list[Match]]]:
    """Launches: whether the list is used (else DM_FIGHT_FIGHTERS and DM_FIGHT_STAGE), and their matches."""
    first = "ice_climber ptrainer flame_first light_first koopajr kirby pikmin rosetta".split()  # the ones made of several
    dlc = "packun jack brave buddy pickel edge demon trail".split()
    return [
        (False, [Match(901, "battle_field", first)]),
        (False, [Match(902, "ff_cave", dlc)]),
        (True, [Match(903, "end", "mario donkey link samus dolly master tantan yoshi".split()), Match(904, "punchoutw", "fox falco wolf marth lucina roy chrom ike".split())]),
    ]


class Launch:
    """The test app, once started: its log, its presses, its matches."""

    def __init__(self, name: str, matches: list[Match], use_list: bool, boot: float) -> None:
        self.name, self.matches, self.use_list, self.boot = name, matches, use_list, boot
        self.dir = Path(tempfile.gettempdir()) / "smash-sweep" / name  # not on the Desktop: macOS asks before an app may read there
        self.pid, self.seen, self.text, self.half = 0, 0, "", ""
        self.began, self.sample, self.cove = time.time(), 0.0, 0.0
        self.awake: subprocess.Popen[bytes] | None = None

    # ---- what the app writes ----
    def log(self) -> str:
        """All of the log so far."""
        path = self.dir / "last run.log"
        if path.exists():
            with path.open("rb") as f:
                f.seek(self.seen)
                new = f.read()
            self.seen += len(new)
            self.text += new.decode(errors="replace")
        return self.text

    def alive(self) -> bool:
        with contextlib.suppress(OSError):
            os.kill(self.pid, 0)
            return True
        return False

    def wait(self, pattern: re.Pattern[str], start: int, seconds: float, why: str, failed: bool) -> re.Match[str]:
        end = time.time() + seconds
        while time.time() < end:
            if (m := pattern.search(self.log(), start)) and "\n" in self.text[m.end() :]:
                return m
            if not self.alive():
                raise LaunchEnded("the app ended by itself", True)
            self.look()
            time.sleep(0.25)
        raise LaunchEnded(why, failed)

    def last_step(self) -> tuple[int, bool]:
        """The fight's last step in the log of the fight, and whether the match is on."""
        path = self.dir / "fight.tsv"
        if not path.exists():
            return -1, False
        with path.open("rb") as f:
            f.seek(max(0, path.stat().st_size - 8192))
            rows = f.read().decode(errors="replace").split("\n")[1:-1]  # the first and the last may be cut
        p = rows[-1].split("\t") if rows else []
        return (int(p[0]), p[2] == "1") if len(p) > 3 else (-1, False)

    # ---- presses ----
    def press(self, *lines: str) -> None:
        with (self.dir / "ctl").open("a") as f:
            f.writelines(x + "\n" for x in lines)

    def picture(self) -> Path | None:
        to = self.dir / "shots" / "now.png"
        to.unlink(missing_ok=True)
        self.press(f"shot {to}")
        for _ in range(40):
            time.sleep(0.1)
            if to.exists() and to.stat().st_size:
                time.sleep(0.3)
                return to
        return None

    # ---- its life ----
    def start(self) -> None:
        shutil.rmtree(self.dir, ignore_errors=True)
        self.dir.mkdir(parents=True)
        d, e = self.dir, [f"DM_FIGHT={self.dir}/fight.tsv", f"DM_PRESENT_LOG={self.dir}/presents.tsv", f"DM_NVN_TSV={self.dir}/frames.tsv"]
        if self.use_list:
            (d / "matches.tsv").write_text("".join(m.line() + "\n" for m in self.matches))
            e.append(f"DM_FIGHT_LIST={d}/matches.tsv")
        else:
            e += [f"DM_FIGHT_FIGHTERS={','.join(self.matches[0].names())}", f"DM_FIGHT_STAGE={self.matches[0].stage},{self.matches[0].form}"]
        for kind in ("presents", "frames"):  # where every_refresh.py and gpu_time.py look
            link = RUNS / f"{self.name}-{kind}.tsv"
            link.unlink(missing_ok=True)
            link.symlink_to(d / f"{kind}.tsv")
        self.began = time.time()
        opener = subprocess.Popen([TOOLS / "app_run.sh", APP, d, *e], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, start_new_session=True)  # (Ctrl-C reaches this script alone, not that one too)
        try:
            out = opener.communicate(timeout=60)[0]
        except BaseException:  # app_run.sh ends the game it has just asked for, however late it comes: it is asked to, never killed
            say("stopped while its game opens: that is waited for and ended, up to half a minute")
            opener.terminate()
            opener.communicate(timeout=60)
            raise
        with contextlib.suppress(OSError, ValueError):
            self.pid = int((d / "pid").read_text())
        if not self.pid or not self.alive():
            raise LaunchEnded(f"the app did not start: {out.strip()[:200]}", False)
        self.awake = subprocess.Popen(["/usr/bin/caffeinate", "-dimsu", "-w", str(self.pid)])

    def look(self) -> None:
        """Every three seconds: has the player opened his game, a film or another game? Then this one ends at once."""
        if time.time() >= self.sample:
            self.cove, self.sample = max(self.cove, cove()), time.time() + 3
            elis_first()

    def to_first_fight(self) -> int:
        """Through the menus to an eight-player fight; the place in the log where its players' records begin."""
        self.wait(re.compile(r"DM_FIGHT_FIGHTERS: ready"), 0, 120, "the app did not come as far as its first picture", False)
        time.sleep(self.boot)
        self.walk(TO_SELECT + PLACES + ["Plus"], "in the menus")
        return self.wait(RECORD, 0, 30, "the menus did not lead to a fight", False).start()

    def walk(self, steps: Sequence[str], where: str) -> None:
        """Presses, and between them waits in seconds (".6", "2.5")."""
        for x in steps:
            if x[0] in ".0123456789":
                time.sleep(float(x))
            else:
                self.press(x)
                time.sleep(0.35)
            if not self.alive():
                raise LaunchEnded(f"the app ended by itself {where}", True)
            self.look()

    def check_places(self, start: int) -> None:
        """All eight places taken? A press the menus missed leaves one empty: that is no match, and says nothing about the game."""
        self.wait(re.compile(r"DM_FIGHT_FIGHTERS: player 8 "), start, 20, "the eighth player's record was not made", False)
        if empty := re.findall(r"player (\d) \(NOBODY", self.text[start:]):
            raise LaunchEnded(f"the menus left place {', '.join(empty)} empty", False)

    def end_fight(self) -> bool:
        """Pause and quit: the match is over without a result. When the buttons come while it is not paused they pause it, so the next try is right."""
        self.walk(["Plus", ".9"], "in the pause menu")
        for _ in range(4):
            self.walk(QUIT, "in the pause menu")
            for _ in range(5):
                if not self.last_step()[1]:
                    return True
                time.sleep(0.4)
        return False

    def to_next_fight(self) -> int:
        """Through what comes after a match, the stages and the fighters until the game makes the next match's records."""
        start = len(self.log())
        self.walk(AFTER, "after the match")
        for _ in range(4):
            self.walk(PICK, "on the way to the next match")
            for _ in range(24):
                time.sleep(0.25)
                self.look()
                if m := RECORD.search(self.log(), start):
                    return m.start()
            self.walk(["A", "2.5"], "on the way to the next match")
        raise LaunchEnded("the next match did not start", False)

    def stop(self) -> None:
        with contextlib.suppress(OSError, ValueError):  # cut off between the start and the line that notes it
            self.pid = self.pid or int((self.dir / "pid").read_text())
        if self.pid and self.alive():
            os.kill(self.pid, signal.SIGTERM)
            for _ in range(100):
                time.sleep(0.2)
                if not self.alive():
                    break
            else:
                os.kill(self.pid, signal.SIGKILL)
        self.log()
        if self.awake:
            self.awake.terminate()

    def clean(self) -> None:
        for kind in ("presents", "frames"):
            (RUNS / f"{self.name}-{kind}.tsv").unlink(missing_ok=True)
        shutil.rmtree(self.dir, ignore_errors=True)


# ---- the judges ----
def judge_actual(r: Result, text: str, nth: int) -> None:
    """The records and the line written at GO against what was asked for."""
    m = r.match
    records = RECORD.findall(text)
    if records != [(str(i), hex(VERSUS)) for i in range(1, 9)]:
        r.fail(f"MISMATCH: the players' records were asked for as {records}, not once each from main+{VERSUS:#x}")
    a = ACTUAL.search(text)
    if not a:
        r.fail("MISMATCH: nothing says what was played")
        return
    if int(a[1]) != nth:
        r.fail(f"MISMATCH: the game has taken {a[1]} matches of the list, not {nth}")
    row = STAGES[m.stage] + ROW_OF_FORM[m.form]
    if int(a[2], 16) != 0x69 << 56 | hash40(f"ui_stage_{m.stage}") or int(a[3]) != m.form or (int(a[5]) and int(a[7]) != ROW_OF_FORM[m.form]):
        r.fail(f"MISMATCH: the stage chosen is {a[2]} form {a[3]} ({a[7]}), not {m.stage} form {m.form}")
    # The hook's "loaded" number (StageManager +0x17c) is 0 on every stage: seen on ff_cave, whose picture shows ff_cave. So it proves nothing when 0; what the game made of the choice ("asked") has to be
    # right, and the picture of every match has to be looked at
    if int(a[4]) != row or int(a[5]) not in (0, row):
        r.fail(f"MISMATCH: the stage asked for is number {a[4]} (loaded, as far as it can be read: {a[5]}), and {m.stage} is {row}")
    players = PLAYER.findall(a[8])
    if len(players) != 8:
        r.fail(f"MISMATCH: {len(players)} players")
    for (_, chara, who, kind), want, name in zip(players, m.fighters, m.names(), strict=False):
        if int(chara, 16) != 0xC1 << 56 | hash40(f"ui_chara_{name}") or int(kind) not in ALSO.get(want, {FIGHTERS[want]}) or int(who) > 1:
            r.fail(f"MISMATCH: instead of {want} there is {chara}, kind {kind} (who: {who})")


def window(launch: Launch, frame: int, seconds: float) -> tuple[float, float] | None:
    """The fight from a second after GO, in seconds as every_refresh.py counts them."""
    first = begin = None
    with (launch.dir / "presents.tsv").open() as f:
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) != 9 or not p[0].isdigit() or not all(p) or p[2] == "2":
                continue
            shown = float(p[6]) or float(p[4])
            if first is None:
                first = float(p[6]) or float(p[3])
            if int(p[1]) >= frame:
                begin = shown
                break
    return None if first is None or begin is None else (begin - first + 1, begin - first + seconds - 0.5)


def judge_pictures(launch: Launch, r: Result, frame: int, seconds: float) -> None:
    at = window(launch, frame, seconds)
    if not at:
        r.fail("no picture of the fight is in the log")
        return
    a, b = f"{at[0]:.2f}", f"{at[1]:.2f}"
    out = subprocess.run([sys.executable, TOOLS / "every_refresh.py", launch.name, a, b], check=False, capture_output=True, text=True)
    m = re.search(r"(\d+) refreshes, (\d+) pictures shown", out.stdout)
    miss = re.search(r"refreshes without a new picture: (\d+) where something moved", out.stdout)
    r.refreshes = f"{miss[1]} of {m[1]} missed" if m and miss else "?"
    if not m or not miss:
        r.fail("every_refresh.py could not judge: " + (out.stdout + out.stderr).strip()[-160:].replace("\n", " "))
    elif (lost := re.search(r"; (\d+) thrown away", out.stdout)) and int(lost[1]):  # (every_refresh.py itself counts them only for a whole fight)
        r.rough(f"refreshes: {r.refreshes}, {lost[1]} pictures thrown away")
    elif out.returncode:
        r.rough(f"refreshes: {r.refreshes}" + (", not measured whole" if "NOT MEASURED WHOLE" in out.stdout else ""))
    out = subprocess.run([sys.executable, TOOLS / "gpu_time.py", launch.name, a, b], check=False, capture_output=True, text=True)
    g = re.search(r"middle ([\d.]+) ms, 99% ([\d.]+), most ([\d.]+); (\d+) of (\d+) over", out.stdout)
    r.graphics = f"{g[1]} / {g[2]} / {g[3]} ms" if g else "?"
    if not g:
        r.fail("gpu_time.py found nothing")
    elif int(g[4]):
        r.rough(f"graphics chip: {g[4]} of {g[5]} frames over 16.6 ms")


def memory(launch: Launch, start: int) -> str:
    """The most of its memory the game had in use in this match, as far as the log says it: a line for every quarter of a GB crossed. The first number is what it held when the match was made."""
    before, now = ([float(x) for x in re.findall(r"alias region mapped ([\d.]+) GB", part)] for part in (launch.log()[:start], launch.log()[start:]))
    held, most = before[-1] if before else 0.0, max(before[-1:] + now, default=0.0)
    pool = re.search(r"application pool ([\d.]+) GB", launch.log())
    refused = len(re.findall(r"MapPhysicalMemory .*refused", launch.log()[start:]))
    return f"{held:.2f} -> {most:.2f} of {pool[1] if pool else '?'} GB, refused {refused} times"


def red_lines(text: str) -> list[str]:
    return sorted({line.split("[RED]", 1)[1].strip()[:200] for line in text.splitlines() if "[RED]" in line})


def elis_first() -> None:
    """What every test asks before it starts (guard_free in tools/run_guard.sh); the game this sweep opened is written down there and does not count."""
    out = subprocess.run(["/bin/zsh", "-c", 'source "$1"; guard_free', "-", TOOLS / "run_guard.sh"], check=False, capture_output=True, text=True)
    if out.returncode:
        raise NotNow((out.stdout + out.stderr).strip()[:300] or "nobody can say what is open")


def cove() -> float:
    """What Cove and the compilers that build it take of the processor, in % of one core."""
    out = subprocess.run(["/bin/ps", "-Ao", "%cpu=,comm="], check=False, capture_output=True, text=True).stdout
    return sum(float(p[0]) for p in (line.split(None, 1) for line in out.splitlines()) if len(p) == 2 and ("/Cove.app/" in p[1] or "cove-target" in p[1] or p[1].rsplit("/", 1)[-1].strip() in BUILDERS))


def crash_reports(since: float) -> list[Path]:
    return [p for p in REPORTS.glob("Smash-Sweep*") if p.stat().st_mtime >= since - 1] if REPORTS.is_dir() else []


# ---- results ----
def keep(r: Result, launch: Launch, text: str, shot: Path | None) -> None:
    """One line for the table; a small picture; of a match that is no PASS also its part of the log."""
    RESULTS.mkdir(parents=True, exist_ok=True)
    new = not TABLE.exists()
    why = "; ".join(r.why).replace("\t", " ").replace("\n", " ")
    row = [time.strftime("%Y-%m-%d %H:%M:%S"), r.match.number, r.status, r.match.stage, r.match.form, ",".join(r.match.fighters), r.refreshes, r.graphics, f"{r.cove:.0f}", r.steps, why or "-", r.memory, program()]
    with TABLE.open("a") as f:
        if new:
            f.write("when\tmatch\tstatus\tstage\tform\tfighters\trefreshes\tgraphics (middle / 99% / most)\tCove %\tsteps\twhy\tmemory\tprogram\n")
        f.write("\t".join(map(str, row)) + "\n")
    say(f"{r.status:5} {r.match.number:3} {r.match.stage:18} {r.refreshes}, {r.graphics}, Cove {r.cove:.0f}%, memory {r.memory}{'  <- ' + why[:300] if why else ''}")
    stem = RESULTS / f"{r.match.number:03}-{time.strftime('%d-%H%M%S')}-{r.status}"
    if shot and shot.exists():
        subprocess.run(["/usr/bin/sips", "-Z", "960", "-s", "format", "jpeg", str(shot), "--out", f"{stem}.jpg"], check=False, capture_output=True)
    if r.status == "PASS":
        return
    with gzip.open(f"{stem}.log.gz", "wt") as z:
        z.write(text[:1_000_000] + ("\n...\n" + text[-1_000_000:] if len(text) > 2_000_000 else text[1_000_000:]))
    if r.status == "FAIL":
        for p in crash_reports(launch.began):
            shutil.copy(p, RESULTS)


@functools.cache
def program() -> str:
    """The SHA-1 of the test app's program as it is now: a result counts only for the build it was played on."""
    path = APP / "Contents/MacOS/Smash-Sweep"
    if not path.exists():
        return ""
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha1").hexdigest()


def rows() -> list[list[str]]:
    """The table's rows of this build. Those of 22 and 23 Dec 2026 name none, and belong to none."""
    lines = TABLE.read_text().splitlines()[1:] if TABLE.exists() else []
    return [p for p in (line.split("\t") for line in lines) if len(p) > 12 and p[12] and p[12] == program()]


def passed() -> set[int]:
    last = {int(p[1]): p[2] for p in rows()}
    return {n for n, status in last.items() if status == "PASS"}


# ---- playing ----
def play(launch: Launch, m: Match, nth: int, start: int, seconds: float) -> Result:
    """A match from its players' records on: the proof at GO, `seconds` of fighting, the judges."""
    r = Result(m, place=start)
    shot = None
    try:
        launch.wait(ACTUAL, start, 90, "the match was made and never came to GO", True)
        go = GO.search(launch.log(), start)
        assert go  # its line comes before ACTUAL's
        judge_actual(r, launch.log()[start:], nth if launch.use_list else 0)
        if int(go[2]) != 8:
            r.fail(f"{go[2]} fighters at GO")
        end, dice, launch.cove = time.time() + seconds, random.Random(m.number), 0.0
        while (left := end - time.time()) > 0:
            if left > 1:
                launch.press(dice.choice(MOVES))
            launch.look()
            if not launch.alive():
                raise LaunchEnded("the app ended by itself in the fight", True)
            time.sleep(0.45)
        r.cove = launch.cove
        r.steps, on = launch.last_step()
        if not on or r.steps < seconds * 60 * 0.9:
            r.fail(f"the fight {'ran slowly' if on else 'was over early'}: {r.steps} steps in {seconds:.0f} s")
        shot = launch.picture()
        judge_pictures(launch, r, int(go[1]), seconds)
        if r.status == "ROUGH" and r.cove >= BUSY:
            r.rough("Cove-disturbed")
        if r.status == "UNJUDGED":
            r.status = "PASS"
    except LaunchEnded as e:
        r.fail(e.why)
        time.sleep(2 if launch.alive() else 6)  # macOS writes its report
        raise
    finally:
        if r.status == "UNJUDGED":
            r.why.append("cut short before it was judged")
        text = launch.log()[start:]
        for line in red_lines(text):
            r.fail("[RED] " + line)
        for p in crash_reports(launch.began):
            r.fail(f"crash report {p.name}")
        r.memory = memory(launch, start)
        keep(r, launch, text, shot)
    return r


def judge_end(launch: Launch, played: list[Result]) -> bool:
    """The app's closing count, after it has ended: a draw without its pipeline that no [RED] line named belongs to all matches of the launch."""
    counts = MISSING.findall(launch.log())
    bad = [f"missing at a draw: {a}, compiles refused: {b}" for a, b in counts[-1:] if int(a) or int(b)]
    if not counts and played:
        bad = ["the app ended without its closing count"]
    late = [f"crash report {p.name}" for p in crash_reports(launch.began)]
    # red lines between two matches or after the last: no match has counted them, so the one before them does. ("NOBODY" is a menu that missed a press: that launch is no match anyway)
    text, known = launch.log(), {w for r in played for w in r.why}
    loose = [(m.start(), "[RED] " + m[1].strip()[:200]) for m in re.finditer(r"\[RED\](.*)", text) if "NOBODY" not in m[1]]
    for i, r in enumerate(played):
        upto = played[i + 1].place if i + 1 < len(played) else len(text)
        own = sorted({x for at, x in loose if x not in known and (r.place <= at or i == 0) and at < upto})
        if own or (r.status != "FAIL" and (bad or late)):
            r.fail("in this launch: " + "; ".join(bad + late + own))
            keep(r, launch, launch.log()[-200_000:], None)
    return not bad and not late


def run_launch(name: str, matches: list[Match], use_list: bool, a: argparse.Namespace) -> tuple[list[Result], str]:
    """Plays as many of these matches as one launch gets to; and why it stopped early ("" when it did not)."""
    if free_gb() < MIN_FREE_GB:
        raise NotNow(f"only {free_gb():.1f} GB are free, {MIN_FREE_GB:.0f} are needed")
    say(f"launch {name}: {len(matches)} match{'es' if len(matches) > 1 else ''}; {free_gb():.1f} GB free, Cove {cove():.0f}%")
    elis_first()
    launch, played, why = Launch(name, matches, use_list, a.boot), [], ""
    try:
        launch.start()
        start = launch.to_first_fight()
        for i, m in enumerate(matches):
            launch.check_places(start)
            try:
                played.append(play(launch, m, i + 1, start, a.seconds))
            except LaunchEnded as e:
                played.append(Result(m, "FAIL", [e.why]))  # already kept
                raise
            if any("MISMATCH" in w for w in played[-1].why):
                raise LaunchEnded("not the match that was asked for: this launch ends here", True)
            if i + 1 < len(matches) and free_gb() < MIN_FREE_GB:
                why = f"{LOW_DISK}: {free_gb():.1f} GB free"
                say(f"launch {name}: {why}")
                break
            if i + 1 < len(matches):
                if not launch.end_fight():
                    raise LaunchEnded("the match could not be ended", False)
                start = launch.to_next_fight()
    except LaunchEnded as e:
        why = e.why
        say(f"launch {name}: {why}")
        RESULTS.mkdir(parents=True, exist_ok=True)
        if not e.failed:
            with gzip.open(RESULTS / f"stuck-{name}.log.gz", "wt") as z:
                z.write(launch.log()[-2_000_000:])
        if not e.failed and launch.alive() and (shot := launch.picture()):
            subprocess.run(["/usr/bin/sips", "-Z", "960", "-s", "format", "jpeg", str(shot), "--out", str(RESULTS / f"stuck-{name}.jpg")], check=False, capture_output=True)
    finally:
        for s in STOPS:  # a second Ctrl-C must not leave a PASS standing that the app's closing count would have taken back
            signal.signal(s, signal.SIG_IGN)
        launch.stop()
        judge_end(launch, played)
        proof = RESULTS / "proof"  # what each match was, in the game's own words, and its memory: small, kept for every launch
        proof.mkdir(parents=True, exist_ok=True)
        (proof / f"{name}.txt").write_text("".join(x + "\n" for x in launch.log().splitlines() if re.search(r"DM_FIGHT|\[mem\]|Break#|missing at a draw|\[RED\]", x)))
        launch.clean()
        for s in STOPS:
            signal.signal(s, stop_signal)
    return played, why


def sweep(todo: list[Match], a: argparse.Namespace) -> list[Result]:
    done: list[Result] = []
    size, stuck, empty = 1 if a.per_match else a.per_launch, 0, 0
    while todo:
        name = f"sweep-{todo[0].number:03}-{time.strftime('%H%M%S')}-{os.getpid()}"
        played, why = run_launch(name, todo[:size], True, a)
        done += played
        todo = todo[len(played) :]
        if len(done) >= 2 and all(any("MISMATCH" in w for w in r.why) for r in done[-2:]):
            raise StopSweep("twice in a row not the match that was asked for: the hook is wrong")
        empty = 0 if played else empty + 1
        if empty >= 5:
            raise StopSweep("five launches in a row came to no fight")
        stuck = stuck + 1 if why and not why.startswith(LOW_DISK) and played and all(r.status != "FAIL" for r in played) else 0
        if stuck >= 2 and size > 1:
            size = 1
            say("twice a next match did not start: from here on every match has a launch of its own")
    return done


def run_canary(a: argparse.Namespace) -> list[Result]:
    done: list[Result] = []
    for i, (use_list, matches) in enumerate(canary(), 1):
        for _ in range(3):  # a launch whose menus missed a press proves nothing: again
            played, why = run_launch(f"canary-{i}-{time.strftime('%H%M%S')}-{os.getpid()}", matches, use_list, a)
            if played or not why:
                break
        done += played
        if why or len(played) < len(matches) or any(r.status in ("FAIL", "UNJUDGED") for r in played):
            say(f"CANARY FAILED in launch {i}: {why or 'see above'}")
            break
    else:
        say("CANARY PASSED: every stage and fighter was the one asked for, and a second match of a list starts by itself")
        return done
    raise StopSweep("the sweep should not be started before this is mended")


# ---- the lock ----
def our_dead_lock() -> bool:
    """Whether the lock that is there is one of an earlier run of this script that was cut off."""
    try:
        note = json.loads(LOCK_NOTE.read_text())
        if LOCK.stat().st_ino != note["inode"]:
            return False
        os.kill(note["pid"], 0)
    except ProcessLookupError:
        return True
    except (OSError, ValueError, KeyError):
        return False
    return False


@contextlib.contextmanager
def lock() -> Generator[None]:
    if LOCK.exists() and our_dead_lock():
        say("an earlier sweep was cut off: its lock is taken over")
        LOCK.rmdir()
    try:
        LOCK.mkdir()
    except FileExistsError:
        raise NotNow("build/GAME-LOCK is there: another test has the game. Nothing was started") from None
    LOCK_NOTE.write_text(json.dumps({"pid": os.getpid(), "inode": LOCK.stat().st_ino}))
    try:
        # by the program itself, not by a command line that only names it
        rows = subprocess.run(["/bin/ps", "-Ao", "pid=,comm="], check=False, capture_output=True, text=True).stdout.splitlines()
        busy = [row.split()[0] for row in rows if re.search(r"Smash[^/]*\.app/Contents/MacOS/|(^|[/ ])dmhost$", row)]
        if busy:
            raise NotNow(f"a game is running already (process {', '.join(busy)}). Nothing was started")
        yield
    finally:
        LOCK_NOTE.unlink(missing_ok=True)
        with contextlib.suppress(OSError):
            LOCK.rmdir()


def stop_signal(*_: object) -> NoReturn:
    raise KeyboardInterrupt


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--canary", action="store_true", help="the short trial that has to pass first")
    p.add_argument("--batch", nargs=2, type=int, metavar=("START", "END"), help="only the matches START to END (1 to 116)")
    p.add_argument("--forms", action="store_true", help="instead of the 116: six stages as battlefield and as omega")
    p.add_argument("--only", nargs="+", type=int, metavar="NUMBER", help="only these matches, in this order")
    p.add_argument("--resume", action="store_true", help="leave out what has a PASS")
    p.add_argument("--plan", action="store_true", help="print the matches, start nothing")
    p.add_argument("--per-match", action="store_true", help="a launch for every match")
    p.add_argument("--per-launch", type=int, default=11, help="matches a launch (11)")
    p.add_argument("--seconds", type=float, default=33, help="of fighting in a match (33)")
    p.add_argument("--boot", type=float, default=11, help="from the game's first step to the opening movie (11)")
    a = p.parse_args()
    matches = plan()
    check_plan(matches)
    if a.only:
        every = {m.number: m for m in [*matches, *forms(), *(m for _, ms in canary() for m in ms)]}
        if unknown := [n for n in a.only if n not in every]:
            p.error(f"no such match: {unknown}")
        matches = [every[n] for n in a.only]
    elif a.forms:
        matches = forms()
    elif a.batch:
        first, last = a.batch
        if not 1 <= first <= last <= len(matches):
            p.error(f"--batch takes two numbers from 1 to {len(matches)}, the smaller one first")
        matches = matches[first - 1 : last]
    if a.per_launch < 1 or a.seconds < 5:
        p.error("--per-launch takes at least 1, --seconds at least 5")
    if a.resume:
        have = passed()
        matches = [m for m in matches if m.number not in have]
    if a.plan:
        for m in matches:
            print(f"{m.number:3} {m.line()}")
        print(f"{len(matches)} matches, {len({m.stage for m in matches})} stages, {len({f for m in matches for f in m.fighters})} fighters")
        return 0
    if not (APP / "Contents" / "MacOS" / "Smash-Sweep").exists():
        print("build/sweep/Smash-Sweep.app is not there: tools/make_sweep.sh makes it")
        return 2
    if subprocess.run(["/bin/zsh", "-c", 'source "$1"; guard_program "$2"', "-", ROOT / "tools/run_guard.sh", APP / "Contents/MacOS/Smash-Sweep"], check=False).returncode:  # older than the engine's sources (OLD=1 sweeps with it)
        return 2
    for s in STOPS:
        signal.signal(s, stop_signal)
    done: list[Result] = []
    code = 0
    before = free_gb()
    try:
        with lock():
            done = run_canary(a) if a.canary else sweep(matches, a)
    except StopSweep as e:
        say(f"STOPPED: {e}")
        code = 4 if isinstance(e, NotNow) else 3
    except KeyboardInterrupt:
        say("stopped by hand; --resume goes on from here")
        code = 130
    have = passed()
    say(f"{len([n for n in have if n <= len(STAGES)])} of {len(STAGES)} matches have a PASS on this build; {free_gb():.1f} GB free ({free_gb() - before:+.1f}); {TABLE.relative_to(ROOT)}")
    return code or int(any(r.status != "PASS" for r in done))


if __name__ == "__main__":
    sys.exit(main())
