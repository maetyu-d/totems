"""Compare a Totems trace executable with the release 1.1 event contract."""
from pathlib import Path
import json, math, subprocess, sys
base = Path(__file__).resolve().parent

def compare(actual, expected):
    if not isinstance(actual, dict) or actual.keys() != expected.keys():
        raise ValueError("Unexpected case set")
    for key, rows in expected.items():
        values = actual[key]
        if not isinstance(values, list) or len(values) != len(rows):
            raise ValueError(f"{key} event count differs")
        for i, (pair, (tick, value)) in enumerate(zip(values, rows)):
            if not (isinstance(pair, list) and len(pair) == 2 and
                    type(pair[0]) is int and pair[0] == tick and
                    type(pair[1]) in (int, float) and
                    math.isclose(pair[1], value, rel_tol=0, abs_tol=1e-8)):
                raise ValueError(f"{key} event {i}: expected {[tick,value]}, got {pair}")

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: python check.py PATH_TO_TOTEMS_TRACE")
    run = subprocess.run([str(Path(sys.argv[1]).resolve()), str(base/"cases.json")],
                         stdout=subprocess.PIPE, check=True, timeout=30)
    compare(json.loads(run.stdout), json.loads((base/"expected.json").read_bytes()))
    print("All four event traces passed")
