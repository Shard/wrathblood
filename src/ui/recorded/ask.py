#!/usr/bin/env python3
"""Asks a running WrathPlus where every widget of its interface is, and how large a few thousand texts
are, for recorded_tests.blood to compare with.

    ask.py PORT TOKEN_FILE WINDOW_HEIGHT OUT_FOLDER NAME [widgets|texts]

What it writes has texts of the game in it: keep it out of the repository. The folder also needs the
four fonts, FRIZQT__.ttf, ARIALN.ttf, MORPHEUS.ttf and SKURRI.ttf.
"""
import json, os, sys, urllib.request

here = os.path.dirname(os.path.abspath(__file__))
port, token, window, out, name = sys.argv[1], open(sys.argv[2]).read().strip(), float(sys.argv[3]), sys.argv[4], sys.argv[5]
what = sys.argv[6] if len(sys.argv) > 6 else "widgets"


def lua(code):
    ask = urllib.request.Request(f"http://127.0.0.1:{port}/lua?budget=2000000000", data=code.encode(), headers={"Authorization": "Bearer " + token})
    said = json.loads(urllib.request.urlopen(ask, timeout=50).read())
    if not said.get("ok"):
        raise SystemExit(said)
    return said["values"]


def pages(function, count, step):
    rows = []
    for a in range(1, count + 1, step):
        rows += lua(f"return {function}({a},{min(a + step - 1, count)})")[0].split("\n")
    assert len(rows) == count
    return rows


def widgets():
    count = int(lua(open(os.path.join(here, "widgets.lua")).read())[0])
    before = pages("LINES", count, 400)
    given = pages("GIVEN", count, 100)
    after = pages("LINES", count, 400)
    # What has moved meanwhile isn't to be compared: its line begins with a small letter.
    return [(a if a == c else a[0].lower() + a[1:]) + "\t" + b for a, b, c in zip(before, given, after)]


def texts():
    lua(open(os.path.join(here, "texts.lua")).read())
    return pages("ASK", 6000, 200)


rows = texts() if what == "texts" else widgets()
width, height = lua("return GetScreenWidth(), GetScreenHeight()")
with open(os.path.join(out, name + "." + what), "w") as f:
    f.write(f"S\t{width!r}\t{height!r}\t{window / height!r}\n" + "\n".join(rows) + "\n")
print(len(rows), what)
