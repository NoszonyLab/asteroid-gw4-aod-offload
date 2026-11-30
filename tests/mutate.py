#!/usr/bin/env python3
"""
Every limit has to be missed: each one of picture.c and check.c is taken out, and each
comparison in one moved by one, each call in offload.c on which safety hangs is taken
out or changed, and tests/unit has to fail every time.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
MOVED = {"<=": "<", ">=": ">", "<": "<=", ">": ">="}
WRAP = ["-Wl,--wrap=ioctl", "-Wl,--wrap=open", "-Wl,--wrap=mmap", "-Wl,--wrap=lpd_check"]
OFFLOAD = [line.split(" => ") for line in """\
m.n = 0; => m.n = 2;
struct marker m = { MAX_UNCLEAN, 0 } => struct marker m = { 0, 0 }
text[19] != text[0] || => 0 ||
|| text[20] != '\\n' => || 0
n == MARKER_SIZE && => 1 &&
strspn(text, "0123456789abcdef") != 16 => 0
text[16] != end => 0
t[17] < '0' => 0
t[17] > '9' => 0
t[18] < '0' => 0
t[18] > '9' => 0
t[19] != '\\n') => 0)
n <= 0 || => n < 0 ||
n % ENTRY_SIZE) => 0)
	l->n = MAX_LIST; => 	l->n = 0;
l->of[i].hash == hash => 0
l->of[i].hash == hash => 1
l.n >= MAX_LIST || list_find(&l, hash) >= 0 => list_find(&l, hash) >= 0
l.n >= MAX_LIST || list_find(&l, hash) >= 0 => l.n >= MAX_LIST
if (i < 0 && suspects.n < MAX_LIST) => if (0)
if (i < 0 && suspects.n < MAX_LIST) => if (suspects.n < MAX_LIST)
if (i < 0 && suspects.n < MAX_LIST) => if (i < 0 && suspects.n < MAX_LIST - 1)
!known && out.n < MAX_LIST => !known
e = list_write("refused", &out); => list_write("refused", &out);
return list_write("suspects", &suspects); => list_write("suspects", &suspects); return 0;
if (!e && i >= 0) => if (0)
>= FORGIVEN => >= FORGIVEN + 1
>= FORGIVEN => >= FORGIVEN - 1
	if (i < 0)\\n		return;\\n	if (++ => 	if (++
#define FORGIVEN 50 => #define FORGIVEN 49
#define MAX_LIST 4 => #define MAX_LIST 5
#define MAX_UNCLEAN 2 => #define MAX_UNCLEAN 3
if (refused)\\n		return -refused;\\n	if (marked) => if (marked)
	if (marked)\\n		return 0;\\n	marker = => 	marker =
if (marker.n && marker.hash) => if (0)
if (marker.n && marker.hash) => if (marker.hash)
int e = blame(marker.hash); => int e = 0;
marker_write(marker.n - 1, 0); => 0;
marker_write(marker.n - 1, 0); => marker_write(0, 0);
		marker.n--; => 		marker.n = 0;
marker.n >= MAX_UNCLEAN) => 0)
refused = EPERM; => 
marked && marker.hash == hash => marked
marker_write(marker.n + !marked, hash) => marker_write(marker.n + 1, hash)
marker_write(marker.n + !marked, hash) => marker_write(marker.n + !marked, 0)
	marker.n += !marked;\\n => 
	marker.hash = hash;\\n	marked => 	marked
	marked = 1; => 
		marker_write(0, 0);\\n	marked = 0; => 	marked = 0;
(*height & 1) => 0
end != '\\n' => 0
!= 3 || end => < 2 || end
*height /= 2; => *height = *width;
w == PANEL && => 1 &&
&& h == PANEL => && 1
return e ? e : w == PANEL => return e ? 0 : w == PANEL
panel_unknown() == -ENOTSUP => 0
panel_unknown() == -ENOTSUP => panel_unknown()
if (panel_unknown() || => if (
p->picture.width != PANEL || => 0 ||
|| p->picture.height != PANEL => || 0
picture_refused(*hash) ? => 0 ?
e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);\\n	if (!e)\\n		e = aod_draw => e = 0;\\n	if (!e)\\n		e = aod_draw
e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);\\n	if (!e)\\n		e = aod_picture_draw => e = 0;\\n	if (!e)\\n		e = aod_picture_draw
e = lpd_check(&meta, PANEL, PANEL, MAP_SIZE);\\n	if (e)\\n		return e;\\n	*hash => e = 0;\\n	if (e)\\n		return e;\\n	*hash
aod_offload_running() ? -EBUSY : 0 => 0
e = marker_set(hash); => marker_set(hash); e = 0;
		aod_offload_disarm();\\n		return e; => 		return e;
picture_armed = hash != 0; => 
picture_armed = hash != 0; => picture_armed = 1;
e && e != -EBUSY && picture_armed => 0
e && e != -EBUSY && picture_armed => e && picture_armed
e && e != -EBUSY) => 0)
e && e != -EBUSY) => e)
e = offset(&place.offset); => e = 0, place.offset = 0;
place.shift_x = shift(p.picture.shift); => place.shift_x = 0;
place.shift_y = shift(p.picture.shift); => place.shift_y = 0;
int e = marker_load();\\n\\n	return e ? e : picture => int e = 0;\\n\\n	return e ? e : picture
if (marked && marker.hash && drew) => if (0)
if (marked && marker.hash && drew) => if (marker.hash && drew)
if (marked && marker.hash && drew) => if (marked && marker.hash)
	drew = 0; => 
		return e;\\n	drew = 0; => 		return e;
	drew = 1; => 
if (i < 0 && known) => if (0)
if (!known && out.n => if (out.n
suspects.of[i] = suspects.of[--suspects.n]; => suspects.n--;
l.of[i] = l.of[--l.n]; => l.n--;
e = list_write("refused", &out); => e = list_write("refused", &out) * 0;
if (marked)\\n		marker_write(0, 0); => marker_write(0, 0);
if (!state_path("suspects", path, sizeof(path), 0))\\n		unlink(path); => 
if (!state_path("refused", path, sizeof(path), 0))\\n		unlink(path); => 
		unlink(path);\\n	marked = 0; => 		unlink(path);
size, O_TRUNC); => size, 0);
refused = EIO;\\n	marker_clear => refused = EIO;\\n	good_cycle(marker.hash);\\n	marker_clear
return e ? e : rename(from, to) => return rename(from, to)
""".splitlines()]


def limits(text):
    """Start and end of the conditions, without the macros themselves"""
    for m in re.finditer(r"\b(LIMIT|MUST)\((?!condition)", text):
        depth, i = 1, m.end()
        while depth:
            depth += {"(": 1, ")": -1}.get(text[i], 0)
            if m[1] == "LIMIT" and depth == 1 and text[i] == ",":
                break
            i += 1
        yield m.end(), i if text[i] == "," else i - 1


def mutants():
    for name in ("picture.c", "check.c"):
        text = open(os.path.join(ROOT, "src", name)).read()
        for start, end in limits(text):
            condition = text[start:end]
            line = text.count("\n", 0, start) + 1
            yield name, line, f"{condition} taken out", text[:start] + "1 || (" + condition + ")" + text[end:]
            for op in re.finditer(r"(?<![<>=!-])(<=|>=|<|>)(?![<>=])", condition):
                new = condition[:op.start()] + MOVED[op[1]] + condition[op.end():]
                yield name, line, f"{condition} as {new}", text[:start] + new + text[end:]


    text = open(os.path.join(ROOT, "src", "offload.c")).read()
    for old, new in OFFLOAD:
        old, new = (re.sub(r"(?<!')\\n", "\n", part) for part in (old, new))
        if old not in text:
            sys.exit(f"offload.c has no more: {old}")
        at = text.index(old)
        yield "offload.c", text.count("\n", 0, at) + 1, f"{old} as {new}", text[:at] + new + text[at + len(old):]


def survives(directory, mutant):
    name, line, what, text = mutant
    work = tempfile.mkdtemp(dir=directory)
    shutil.copytree(os.path.join(ROOT, "src"), os.path.join(work, "src"))
    shutil.copytree(os.path.join(ROOT, "tests"), os.path.join(work, "tests"))
    if text:
        open(os.path.join(work, "src", name), "w").write(text)
    sources = [f"src/{n}.c" for n in ("face", "picture", "check", "offload")]
    subprocess.run(["cc", "-std=gnu11", "-w", "-O1", "-o", "unit", "tests/unit.c", *sources, *WRAP], cwd=work, check=True)
    try:
        return subprocess.run(["./unit"], cwd=work, capture_output=True, timeout=120).returncode == 0
    except subprocess.TimeoutExpired:
        print(f"src/{name}:{line}: {what}: no end")
        return False


with tempfile.TemporaryDirectory() as directory, ThreadPoolExecutor(os.cpu_count()) as pool:
    if not survives(directory, ("", 0, "", "")):
        sys.exit("the tests fail without a change")
    every = list(mutants())
    left = [m for m, alive in zip(every, pool.map(lambda m: survives(directory, m), every)) if alive]
    for name, line, what, _ in left:
        print(f"src/{name}:{line}: {what}: no test fails")
    print(f"{len(every) - len(left)} of {len(every)} changes are found")
    sys.exit(bool(left) or not every)
