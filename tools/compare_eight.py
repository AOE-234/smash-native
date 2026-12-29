"""Are two eight-player runs the same fight, so that their timings may be compared?

tools/compare_eight.py <old run> <new run> [fighter,fighter,...]
tools/compare_eight.py --picks <run>

A run is a name in build/runs or a folder, with host.log (the app's "last run.log"), fight.tsv (DM_FIGHT) and shots/eight-picked.png, the picture of the fighters' screen from just before the fight.
The timed fight is from GO to the last step in fight.tsv. NOT COMPARABLE, with every reason, when
  - a player's fighter differs: the eight portraits of the two pictures are compared, and the fighters' code the game loaded for the fight (each fighter has a module of its own), in its order
  - the fighters cannot be shown to be the same: no such picture, not eight fighters at GO, or not eight people (the computer's fighters are picked at random, and the picture only says "Random")
  - a picture was taken during the timed fight of either run: that holds the game up for a quarter of a second. Every one counts by itself, also when a later one was written to the same file
  - the stage or the dice (DM_FIGHT_STAGE, DM_FIGHT_SEED) or the screen differ, or a fight is under 20 s
  - a log does not say which stage, dice, screen or fighters' code it was: two logs that both say nothing are not the same fight
  - a list of fighters is given (the game's own names, mario,donkey,...) and one of them was not loaded
With --picks: does each player of one run have the fighter that tools/compare_eight.sh picks? Its picture is held against tools/eight_picks.txt, before the fight starts; the script starts the game again when not.
Exit code: 0 the same fight (the right fighters), 1 NOT COMPARABLE (WRONG FIGHTERS), 2 a wrong call."""
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

from PIL import Image, ImageChops, ImageStat

ROOT = Path(__file__).resolve().parents[1]
RUNS = ROOT / 'build/runs'
MODULES = ROOT / 'build/step1/nro_v2031616'
PLAYERS = 8
SHORTEST = 20 * 60   # steps
SAME = 2.0   # of 255, the mean difference of two portraits: 0.0 for the same fighter in the same costume in every pair seen, 60 to 113 for another one
NEAR = 6.0   # the same for the coarse numbers of tools/eight_picks.txt: 0 for the right fighter in each of the good runs of 24 Dec 2026, 27 at the least for a wrong one in the other nine
PICKS = ROOT / 'tools/eight_picks.txt'

GO = re.compile(r'DM_FIGHT: GO at frame (\d+), (\d+) fighters')
LOAD = re.compile(r'ro::LoadModule (\w+) \(SHA-256 (\w+)')
ASKED = re.compile(r'DM_CTL: (?:screenshot of the next frame|the next \d+ frames) → (.*)|(?:album::Save\w*Screenshot\w*|front end: screenshot) \(?\d+x\d+')
TAKEN = re.compile(r'\] picture [\w-]+: (.*) of game frame (\d+)')


@dataclass
class Run:
    name: str
    folder: Path
    gos: list[tuple[int, int]] = field(default_factory=list)   # frame, fighters
    loads: list[tuple[str, str]] = field(default_factory=list)   # module, its hash: what came after the first press and before GO
    people: set[int] = field(default_factory=lambda: {1})
    stages: set[str] = field(default_factory=set)
    dice: set[str] = field(default_factory=set)
    screens: set[str] = field(default_factory=set)
    taken: list[tuple[int, str]] = field(default_factory=list)   # every picture, one entry each time: the game frame it was taken of, its file
    owed: list[tuple[bool, str]] = field(default_factory=list)   # asked for and not in the log as taken (yet): after GO?, its file
    first: int = -1   # the fight's first and last frame, and its steps
    last: int = -1
    steps: int = 0


def read(name: str) -> Run:
    folder = Path(name) if '/' in name else RUNS / name
    r = Run(name, folder)
    pressed = False
    with (folder / 'host.log').open(encoding='utf-8', errors='replace') as f:
        for line in f:
            if m := GO.search(line):
                r.gos.append((int(m[1]), int(m[2])))
            elif m := LOAD.search(line):
                if pressed and not r.gos:
                    r.loads.append((m[1], m[2]))
            elif m := ASKED.search(line):
                r.owed.append((bool(r.gos), (m[1] or m[0]).strip()))
            elif m := TAKEN.search(line):
                r.taken.append((int(m[2]), m[1]))
                if asked := next((x for x in r.owed if x[1] == m[1]), None):
                    r.owed.remove(asked)
            elif m := re.search(r"player (\d)'s scripted controller connected", line):
                if not r.gos:
                    r.people.add(int(m[1]))
            elif 'DM_CTL: press' in line:
                pressed = True
            elif m := re.search(r'DM_FIGHT_STAGE: (\w+) instead', line):
                r.stages.add(m[1])
            elif m := re.search(r'DM_FIGHT_SEED: the dice start from (\d+)', line):
                r.dice.add(m[1])
            elif m := re.search(r'\] latency: ([^;]+);', line):
                r.screens.add(m[1])
    with (folder / 'fight.tsv').open() as f:
        frames = [int(c[1]) for c in (line.split('\t') for line in f) if len(c) > 3 and c[2] == '1']
    if frames:
        r.first, r.last, r.steps = frames[0], frames[-1], len(frames)
    return r


def fighter(module: str) -> str:
    """The game's own name of the fighter a module belongs to."""
    path = MODULES / f'{module}.nro'
    m = re.search(rb'lua2cpp_([a-z0-9_]+)', path.read_bytes()) if path.is_file() else None
    return m[1].decode() if m else module


def portraits(picture: Path) -> list[Image.Image]:
    with Image.open(picture) as whole:
        im = whole.convert('RGB')
    s = im.width / 1600
    boxes = [tuple(round(x * s) for x in (40 + 190 * i, 600, 180 + 190 * i, 775)) for i in range(PLAYERS)]
    return [im.crop((b[0], b[1], b[2], b[3])).resize((70, 88)) for b in boxes]


def picks_differ(a: Path, b: Path) -> list[str]:
    shots = [p / 'shots/eight-picked.png' for p in (a, b)]
    if none := [str(p) for p in shots if not p.is_file()]:
        return [f'who was picked cannot be shown: there is no {" and no ".join(none)}']
    far = [sum(ImageStat.Stat(ImageChops.difference(x, y)).mean) / 3 for x, y in zip(*map(portraits, shots), strict=True)]
    return [f'player {i + 1} has another fighter (their portraits differ by {d:.0f} of 255; the same one: under {SAME:.0f})' for i, d in enumerate(far) if d >= SAME]


def coarse(portrait: Image.Image) -> bytes:
    return portrait.resize((7, 8), Image.Resampling.BOX).tobytes()


def wrong_picks(folder: Path) -> list[str]:
    """The players who do not have the fighter that tools/eight_picks.txt names for them."""
    if not PICKS.is_file():
        return [f'{PICKS.name} is not there: it is made from pictures of your own game, one line for each player: the fighter and coarse(portrait).hex()']
    lines = [line.split() for line in PICKS.read_text().splitlines() if line and line[0] != '#']
    if len(lines) != PLAYERS:
        return [f'{PICKS.name} does not name {PLAYERS} fighters']
    why = []
    for i, ((name, numbers), portrait) in enumerate(zip(lines, portraits(folder / 'shots/eight-picked.png'), strict=True)):
        far = [abs(x - y) for x, y in zip(bytes.fromhex(numbers), coarse(portrait), strict=True)]
        if (d := sum(far) / len(far)) >= NEAR:
            why.append(f'player {i + 1} does not have {name} (their portraits differ by {d:.0f} of 255; the right one: under {NEAR:.0f})')
    return why


def alone(r: Run, wanted: list[str]) -> list[str]:
    """What is wrong with one run by itself."""
    why = []
    if len(r.gos) != 1 or r.gos[0][1] != PLAYERS:
        why.append(f'not one fight of {PLAYERS} fighters: {r.gos or "there was no GO"}')
    if computer := sorted(set(range(1, PLAYERS + 1)) - r.people):
        why.append(f'players {", ".join(map(str, computer))} were not people: the computer\'s fighters are random')
    if r.steps < SHORTEST:
        why.append(f'the fight has {r.steps} steps, under {SHORTEST // 60} s')
    # Those of a frame of the fight, whenever they were asked for, and those asked for after GO that the log gives no frame for
    if inside := [p for frame, p in r.taken if r.first <= frame <= r.last] + [p for after, p in r.owed if after]:
        why.append(f'{len(inside)} picture(s) taken during the timed fight: {", ".join(Path(p).name for p in inside[:3])}')
    for what, said in (('screen it was on', r.screens), ('stage it was (DM_FIGHT_STAGE)', r.stages), ('dice it had (DM_FIGHT_SEED)', r.dice), ('fighters\' code was loaded for the fight', r.loads)):
        if not said:
            why.append(f'the log does not say which {what}')
    if not wanted and 0 < len(r.loads) < PLAYERS:
        why.append(f'only {len(r.loads)} of {PLAYERS} fighters\' code loaded (pass the fighter list if fighters intentionally repeat)')
    return [f'{r.name}: {w}' for w in why]


def judge(a: Run, b: Run, wanted: list[str]) -> list[str]:
    why = picks_differ(a.folder, b.folder)
    names = [[fighter(m) for m, _ in r.loads] for r in (a, b)]
    if [h for _, h in a.loads] != [h for _, h in b.loads]:
        only = [f'only {r.name}: {", ".join(sorted(set(mine) - set(other))) or "none"}' for r, mine, other in ((a, *names), (b, *reversed(names)))]
        why.append(f'other fighters\' code was loaded ({"; ".join(only)})')
    for r, mine in zip((a, b), names, strict=True):
        if lacks := [w for w in wanted if w not in mine]:
            why.append(f'{r.name}: not the fighters the script picks, {", ".join(lacks)} did not come')
    for what, x, y in (('stage', a.stages, b.stages), ('dice', a.dice, b.dice), ('screen', a.screens, b.screens)):
        if x != y:
            why.append(f'the {what} differs: {", ".join(sorted(x)) or "none"} against {", ".join(sorted(y)) or "none"}')
    return why + alone(a, wanted) + alone(b, wanted)


def main() -> int:
    args = sys.argv[1:]
    picks = args[:1] == ['--picks']
    args = args[picks:]
    if len(args) != 1 if picks else len(args) not in (2, 3):
        print(__doc__)
        return 2
    try:
        if picks:
            why = wrong_picks(Path(args[0]) if '/' in args[0] else RUNS / args[0])
        else:
            a, b = read(args[0]), read(args[1])
            why = judge(a, b, args[2].split(',') if len(args) == 3 else [])
            for r in (a, b):
                print(f'{r.name}: {r.steps} steps from GO at frame {r.first}, {len(r.people)} people; code loaded for the fight: {", ".join(fighter(m) for m, _ in r.loads)}')
    except (OSError, ValueError) as e:
        why = [f'{type(e).__name__}: {e}']
    for w in why:
        print(f'  {w}')
    if picks:
        print('WRONG FIGHTERS' if why else 'THE RIGHT FIGHTERS')
    else:
        print('NOT COMPARABLE' if why else 'COMPARABLE: the same fighters, no picture during either fight')
    return 1 if why else 0


if __name__ == '__main__':
    sys.exit(main())
