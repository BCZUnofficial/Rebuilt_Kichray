"""Compare CPU_RESULT lines and the exact binary outputs in the runs' directories."""
import argparse
import hashlib
import json
from pathlib import Path
import re


CASES = {"skin1W": 7, "skin2W": 7, "transfer": 48, "m44": 128, "copy": 120, "fill32": 96}


def read_run(log):
    results = {}
    for name, count, checksum in re.findall(
        r"^CPU_RESULT (\w+) (\d+) ([0-9a-f]{8})\s*$",
        log.read_text(encoding="utf-8", errors="replace"), re.MULTILINE,
    ):
        row = (int(count), checksum)
        if name in results and results[name] != row:
            raise ValueError(f"{log}: inconsistent repeated run for {name}")
        results[name] = row
    if {name: row[0] for name, row in results.items()} != CASES:
        raise ValueError(f"{log}: incomplete CPU checks: {results}")
    raw = (log.parent / "cpu-results.bin").read_bytes()
    if not raw:
        raise ValueError(f"{log}: no CPU output bytes")
    return results, raw


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidates", type=Path, nargs="+")
    args = parser.parse_args()
    reference, expected = read_run(args.reference)
    for log in args.candidates:
        actual, raw = read_run(log)
        if actual != reference or raw != expected:
            raise ValueError(f"{log}: CPU results differ from {args.reference}")
    print(json.dumps({"reference": str(args.reference), "compared": [str(p) for p in args.candidates],
                      "results": reference, "bytes": len(expected), "sha256": hashlib.sha256(expected).hexdigest(),
                      "byte_equal": True}, indent=2))


if __name__ == "__main__":
    main()
