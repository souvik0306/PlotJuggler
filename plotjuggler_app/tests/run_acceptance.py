#!/usr/bin/env python3
"""Execute offline integration cases in independent persistent test profiles."""
import json
import os
import pathlib
import subprocess
import tempfile
import xml.etree.ElementTree as ET

root = pathlib.Path(os.environ["PJ_SESSION_TEST_ROOT"]).resolve()
results = []
(root / "profiles").mkdir(exist_ok=True)
run_root = pathlib.Path(tempfile.mkdtemp(prefix="acceptance-", dir=root / "profiles"))

def profile(name):
    base = run_root / name
    env = os.environ.copy()
    for key, suffix in [("HOME", "home"), ("XDG_CONFIG_HOME", "config"),
                        ("XDG_DATA_HOME", "data"), ("XDG_CACHE_HOME", "cache"),
                        ("XDG_STATE_HOME", "state"), ("XDG_RUNTIME_DIR", "runtime")]:
        path = base / suffix
        path.mkdir(parents=True, exist_ok=True)
        path.chmod(0o700)
        env[key] = str(path)
    env["ROS_HOME"] = str(base / "home/.ros")
    return env, base / "config/PlotJuggler/PlotJuggler-3/session/last_session.xml"

def run(name, mode):
    env, snapshot = profile(name)
    log = root / "evidence" / f"{name}-{mode}.log"
    with log.open("w") as output:
        try:
            result = subprocess.run([str(root / "session_driver"), mode], cwd=root,
                                    env=env, stdout=output, stderr=subprocess.STDOUT, timeout=45)
            code = result.returncode
        except subprocess.TimeoutExpired:
            code = 124
    results.append(dict(profile=name, profile_path=str(run_root / name), mode=mode,
                        command=[str(root / "session_driver"), mode],
                        exit_code=code, log=str(log.relative_to(root))))
    print(f"{name}/{mode}: {'PASS' if code == 0 else 'FAIL'} ({code})", flush=True)
    return snapshot

run("roundtrip", "seed")
run("roundtrip", "verify")
run("roundtrip", "reload")
run("roundtrip", "manual-flags")
run("roundtrip", "live")
run("roundtrip", "stopped-live")
run("roundtrip", "concurrent")
run("roundtrip", "close-release")
run("roundtrip", "remove-bag")
run("roundtrip", "verify-removed")
run("roundtrip", "empty")
run("roundtrip", "verify-empty")
run("crash", "crash")
run("crash", "verify")
run("periodic", "periodic")
run("periodic", "verify")
for mode in ("disabled", "explicit-layout", "explicit-data", "start-empty", "clear"):
    run(mode, "seed")
    run(mode, mode)
for variant in ("invalid", "missing-file", "missing-loader", "empty-topics", "unavailable-topic", "bad-script"):
    snapshot = run(variant, "seed")
    if variant == "invalid":
        snapshot.write_bytes(b"<root>")
    else:
        tree = ET.parse(snapshot)
        file = tree.find("./previouslyLoaded_Datafiles/fileInfo")
        if variant == "missing-file": file.set("filename", str(root / "fixtures/does-not-exist.bag"))
        if variant == "missing-loader": file.find("plugin").set("ID", "Unavailable loader")
        if variant == "empty-topics": file.find("plugin/selected_topics").set("value", "")
        if variant == "unavailable-topic": file.find("plugin/selected_topics").set("value", "/does/not/exist")
        if variant == "bad-script": tree.find("./customMathEquations/snippet/function").text = "invalid lua !!!"
        tree.write(snapshot, encoding="utf-8", xml_declaration=True)
    run(variant, "failure")
    run(variant, "protected")
(root / "evidence/acceptance-results.json").write_text(json.dumps(results, indent=2) + "\n")
raise SystemExit(any(result["exit_code"] for result in results))
