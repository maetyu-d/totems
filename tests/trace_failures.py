"""totems_trace must refuse malformed cases with a nonzero exit, nothing on stdout and a reason on stderr."""
import copy, json, pathlib, subprocess, sys, tempfile
exe = sys.argv[1]
base = {"id": "x", "file": "f.scm", "lastTickInclusive": 2, "control": "freq", "labels": {}, "commands": []}
src = "(run (when true (play sine)) (when true))"

def run(cases, text=src, raw=None):
    with tempfile.TemporaryDirectory() as d:
        p = pathlib.Path(d)
        (p / "f.scm").write_text(text)
        (p / "cases.json").write_text(raw if raw is not None else json.dumps(cases))
        return subprocess.run([exe, str(p / "cases.json")], capture_output=True, text=True, timeout=20)

def case(**k):
    c = copy.deepcopy(base); c.update(k); return [c]

ok = run([base])
assert ok.returncode == 0 and json.loads(ok.stdout) == {"x": [[0, 440], [1, 440], [2, 440]]}, ok
bad = {
    "unknown op": (case(commands=[{"tick": 0, "op": "explode"}]),),
    "bad path": (case(commands=[{"tick": 0, "op": "move", "source": [9], "destination": [1]}]),),
    "illegal move": (case(commands=[{"tick": 0, "op": "move", "source": [0], "destination": [0]}]),),
    "undo of nothing": (case(commands=[{"tick": 0, "op": "undo"}]),),
    "command after end": (case(commands=[{"tick": 7, "op": "freeze"}]),),
    "label path": (case(labels={"a": [4, 4]}),),
    "missing file": (case(file="none.scm"),),
    "no such control": (case(control="wobble"),),
    "unknown field": (case(extra=1),),
    "duplicate case": ([base, base],),
    "unbound label": ([base], "(run (rotate (target q) 1))"),
    "syntax": ([base], "(run (play sine)"),
    "invalid program": ([base], "(run (when 3))"),
}
for name, args in bad.items():
    r = run(*args)
    assert r.returncode != 0 and not r.stdout and r.stderr, (name, r)
r = run(None, raw="{")
assert r.returncode != 0 and not r.stdout
print(f"{len(bad) + 1} malformed inputs refused")
