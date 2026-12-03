#!/usr/bin/env python3
"""Link an integration driver against the actual application's built objects.

The driver has access to private methods only in its own translation unit;
production compilation and the executable entry point are unchanged.
"""
import pathlib
import shlex
import subprocess
import sys

if len(sys.argv) != 4:
    raise SystemExit("usage: build_driver.py BUILD_DIRECTORY DRIVER_SOURCE OUTPUT")
build = pathlib.Path(sys.argv[1]).resolve() / "plotjuggler_app"
flags = {}
for line in (build / "CMakeFiles/plotjuggler.dir/flags.make").read_text().splitlines():
    if " = " in line:
        key, value = line.split(" = ", 1)
        flags[key] = shlex.split(value)
source = pathlib.Path(sys.argv[2]).resolve()
output = pathlib.Path(sys.argv[3]).resolve()
obj = str(output) + ".o"
subprocess.run(["c++", *flags["CXX_FLAGS"], *flags["CXX_DEFINES"],
                *flags["CXX_INCLUDES"], "-fno-access-control", "-c", str(source), "-o", obj], check=True)
link = shlex.split((build / "CMakeFiles/plotjuggler.dir/link.txt").read_text())
link = [arg for arg in link if arg != "CMakeFiles/plotjuggler.dir/main.cpp.o"]
link[link.index("-o") + 1] = str(output)
link.insert(1, obj)
subprocess.run(link, cwd=build, check=True)
