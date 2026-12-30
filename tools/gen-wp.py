#!/usr/bin/env python3
"""Writes src/wp from WrathPlus's Lua library for agents, one file for each module, word for word.

Usage: tools/gen-wp.py WRATHPLUS/crates/wrathplus-agent

The order and the globals come from BUILT_IN in its src/env.rs.
"""
import os
import re
import sys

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
        if '"##' in text or "\r" in text:
            sys.exit(f"{name}.lua doesn't fit into a raw string")
        with open(os.path.join(HERE, name + "_lua.blood"), "w", encoding="utf-8") as out:
            out.write(f"/// `wp.{name}`, word for word from WrathPlus's crates/wrathplus-agent/lua/wp/{name}.lua, MIT or\n")
            out.write("/// Apache-2.0. Written by tools/gen-wp.py: don't change it here.\n")
            out.write(f'namespace wp\n\nconst {name.upper()}_LUA: str = r##"{text}"##\n')
    rows = "".join(f'        .{{ name: "{n}", global: "{g}", text: {n.upper()}_LUA }},\n' for n, g in modules)
    print(f"the list for src/wp/wp.blood:\n{rows}", end="")


main()
