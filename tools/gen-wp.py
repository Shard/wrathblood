#!/usr/bin/env python3
"""Writes src/wp from WrathPlus's Lua library for agents, one file for each module, word for word but for FIXES.

Usage: tools/gen-wp.py WRATHPLUS/crates/wrathplus-agent

The order and the globals come from BUILT_IN in its src/env.rs.
"""
import os
import re
import sys

# Where the library itself is wrong: the module, its text, and ours. Each also has a line in docs/WRATHPLUS-ISSUES.md. When
# WrathPlus has changed such a place, this stops, and somebody looks whether it is still needed.
FIXES = [
    # A shaman below level 4 has only Lightning Bolt, which his rotation keeps for mobs farther than 8 yards. He counts as one
    # who fights from range and so never swung: with a mob on him he stood there until he was dead or somebody else killed it.
    ("combat", '(u.distance < 5 and select(2, UnitClass("player")) == "HUNTER")', '(u.distance < 5 and (select(2, UnitClass("player")) == "HUNTER" or select(2, UnitClass("player")) == "SHAMAN"))'),
    # A spell refused for want of a line of sight was left alone for 4 seconds, then 8, up to 60. `Combat` waits for three such
    # refusals before it leaves the target, so a caster with one spell stood before a wall for minutes.
    ("rotation", '"not enough", "moving" }', '"not enough", "moving", "line of sight" }'),
    # And then he only left it for the next mob behind the same wall: three of a hundred stood in one building for an hour. Now
    # he walks towards it, half the way each time, and gives up when he stands beside it.
    ("combat", 'if lower:find("line of sight") then still.blind = still.blind + 1 end', """if lower:find("line of sight") then
        still.blind = still.blind + 1
        local u = C.ranged and C.auto_reach and C.active and find(C.active)
        if u then C.reach = math.max(3, math.min(C.reach, u.distance or C.reach) / 2) end
      end"""),
    # Who flies over hostile mobs was asked whether to go round them or fight through, and then sent off anew.
    ("avoid", 'if walk.status ~= "walking" or not walk.route or not me then return end', 'if walk.status ~= "walking" or not walk.route or not me or IsFlying() then return end'),
]

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "wp")


def main():
    agent = sys.argv[1]
    rust = open(os.path.join(agent, "src", "env.rs"), encoding="utf-8").read()
    table = re.search(r"const BUILT_IN: .*?= &\[(.*?)\n\];", rust, re.S).group(1)
    modules = re.findall(r'wp!\("(\w+)"(?:, "(\w+)")?\)', table)
    names = {name for name, _ in modules}
    files = {f[:-4] for f in os.listdir(os.path.join(agent, "lua", "wp")) if f.endswith(".lua")}
    if names != files:
        sys.exit(f"env.rs and the folder differ: {sorted(names ^ files)}")
    for old in os.listdir(HERE):
        if old.endswith("_lua.blood"):
            os.remove(os.path.join(HERE, old))
    for name, _ in modules:
        text = open(os.path.join(agent, "lua", "wp", name + ".lua"), encoding="utf-8").read()
        fixed = [f for f in FIXES if f[0] == name]
        for _, theirs, ours in fixed:
            if text.count(theirs) != 1:
                sys.exit(f"{name}.lua has changed where we fix it: {theirs}")
            text = text.replace(theirs, ours)
        if '"##' in text or "\r" in text:
            sys.exit(f"{name}.lua doesn't fit into a raw string")
        with open(os.path.join(HERE, name + "_lua.blood"), "w", encoding="utf-8") as out:
            but = " but for FIXES in tools/gen-wp.py," if fixed else ""
            out.write(f"/// `wp.{name}`, word for word{but} from WrathPlus's crates/wrathplus-agent/lua/wp/{name}.lua, MIT or\n")
            out.write("/// Apache-2.0. Written by tools/gen-wp.py: don't change it here.\n")
            out.write(f'namespace wp\n\nconst {name.upper()}_LUA: str = r##"{text}"##\n')
    rows = "".join(f'        .{{ name: "{n}", global: "{g}", text: {n.upper()}_LUA }},\n' for n, g in modules)
    print(f"the list for src/wp/wp.blood:\n{rows}", end="")


main()
