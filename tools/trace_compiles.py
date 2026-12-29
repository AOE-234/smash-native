"""tools/trace_compiles.py <graphics-compiler-activity-intervals.xml>: counts the graphics compiling Apple's recorder saw, by kind and by length. Exit code 1 if any entry is over 1 ms,
2 if the file is missing, unreadable or holds no table of compiling: that is no proof of anything. A table without an entry is one: nothing was compiled."""

import collections
import sys
import xml.etree.ElementTree as ET


class NoTable(Exception):
    """The file holds no table of compiling."""


def rows(path: str) -> list[dict[str, tuple[str, str]]]:
    """Each row as {column: (raw text, shown text)}; repeated values are references to an earlier element's id."""
    seen: dict[str, ET.Element] = {}
    root = ET.parse(path).getroot()
    names = [c.findtext("mnemonic") or "" for c in root.iter("col")]
    if "duration" not in names or not any(s.get("name") == "graphics-compiler-activity-intervals" for s in root.iter("schema")):
        raise NoTable("there is no table of compiling in it")
    out = []
    for row in root.iter("row"):
        cells: dict[str, tuple[str, str]] = {}
        for el in row.iter():
            if "id" in el.attrib:
                seen[el.attrib["id"]] = el
        for name, cell in zip(names, row, strict=False):
            real = seen.get(cell.attrib["ref"], cell) if "ref" in cell.attrib else cell
            cells[name] = (real.text or "", real.attrib.get("fmt", ""))
        out.append(cells)
    return out


def main() -> int:
    """Prints the counts."""
    if len(sys.argv) != 2:
        print("FAIL: name one exported table")
        return 2
    try:
        found = rows(sys.argv[1])
    except (OSError, ET.ParseError, NoTable) as e:
        print(f"FAIL: nothing to judge in {sys.argv[1]}: {e}")
        return 2
    long = 0
    kinds: collections.Counter[str] = collections.Counter()
    for r in found:
        ms = int(r.get("duration", ("0", ""))[0] or 0) / 1e6
        long += ms > 1
        what = " / ".join(v[1] or v[0] for k, v in r.items() if k not in ("start", "duration") and (v[1] or v[0]))
        kinds[("over 1 ms: " if ms > 1 else "") + what[:140]] += 1
    print(f"{'FAIL' if long else 'PASS'}: {len(found)} entries, {long} over 1 ms")
    for k, n in kinds.most_common(12):
        print(f"    {n} x {k}")
    return 1 if long else 0


sys.exit(main())
