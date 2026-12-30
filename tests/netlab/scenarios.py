#!/usr/bin/env python3
"""Reads tests/netlab/scenarios.yml for lab.sh, and judges its cases.

    scenarios.py list                   the scenario names, in file order
    scenarios.py about                  one line per scenario: name and what it is
    scenarios.py setup NAME             the shell commands that set the scenario up on the fw
    scenarios.py phases NAME            the shell commands that run its phases on the fw
    scenarios.py hosts NAME             the shell commands for the sender and the receiver
    scenarios.py get NAME FIELD         seconds, flows or sender_args, or the default
    scenarios.py judge NAME FAM LABEL STATUS LINE STDERR
                                        print the row of one case over FAM (ipv4, ipv6), and exit 1
                                        if it counts. STATUS is utp-bench's exit status, or "phase"
                                        when a phase failed; LINE and STDERR are the files with its
                                        output.

Every command checks the whole file first: an unknown key or value stops it.
"""
import shlex
import sys
from pathlib import Path

import yaml

HOOKS = {  # nft hook: chain declaration
    "forward": "type filter hook forward priority 0; policy accept;",
    "output": "type filter hook output priority 0; policy accept;",
    "postrouting": "type nat hook postrouting priority 100;",
}
FIELDS = {"about", "fw", "nft", "hosts", "phases", "seconds", "min_mib", "flows", "max_dgm_le",
          "sender_args", "expect"}
FAMILIES = {"ipv4", "ipv6"}
# what expect takes; a case that did not run as set up is never expected
OUTCOMES = {"pass", "fail", "crash"}


def only(where: str, keys, known: set) -> None:
    unknown = set(keys) - known
    if unknown:
        sys.exit(f"scenarios.yml: {where}: unknown {', '.join(sorted(map(str, unknown)))}")


def load() -> dict:
    with open(Path(__file__).with_name("scenarios.yml")) as f:
        doc = yaml.safe_load(f)
    only("top level", doc, {"defaults", "vars", "scenarios"})
    only("defaults", doc.get("defaults") or {}, FIELDS)
    for name, s in doc["scenarios"].items():
        s = doc["scenarios"][name] = s or {}
        only(name, s, FIELDS)
        for step in [s, *(s.get("phases") or [])]:
            only(f"{name} nft", step.get("nft") or {}, set(HOOKS))
        for p in s.get("phases") or []:
            only(f"{name} phase", p, {"at", "fw", "nft"})
        for field in ("max_dgm_le", "expect"):
            if isinstance(s.get(field), dict):
                only(f"{name} {field}", s[field], FAMILIES)
        expect = s.get("expect") or "pass"
        only(f"{name} expect", expect.values() if isinstance(expect, dict) else [expect], OUTCOMES)
        if not isinstance(s.get("sender_args", []), list):
            sys.exit(f"scenarios.yml: {name}: sender_args takes a list")
    return doc


def scenario(doc: dict, name: str) -> dict:
    try:
        return doc["scenarios"][name]
    except KeyError:
        sys.exit(f"scenarios.yml has no scenario {name!r}")


def field(doc: dict, name: str, key: str):
    return scenario(doc, name).get(key, (doc.get("defaults") or {}).get(key))


def per_family(value, family: str):
    """A field's value for FAMILY: the value itself, or its FAMILY key when it is a mapping."""
    return value.get(family) if isinstance(value, dict) else value


def commands(step: dict) -> list:
    """A step's fw commands, then its nft rules as one table that replaces the netlab table."""
    lines = list(step.get("fw") or [])
    nft = step.get("nft") or {}
    if nft:
        chains = "\n".join(f"\tchain {hook} {{ {HOOKS[hook]} {nft[hook]} }}"
                           for hook in HOOKS if hook in nft)
        # one transaction: no moment without rules
        table = f"table inet netlab\ndelete table inet netlab\ntable inet netlab {{\n{chains}\n}}"
        lines.append(f"nft -f - << EOF\n{table}\nEOF")
    return lines


def variables(doc: dict) -> list:
    return [f"{k}={shlex.quote(str(v))}" for k, v in (doc.get("vars") or {}).items()]


def setup(doc: dict, name: str) -> str:
    return "\n".join(variables(doc) + commands(scenario(doc, name))) + "\n"


def phases(doc: dict, name: str) -> str:
    steps = sorted(scenario(doc, name).get("phases") or [], key=lambda p: float(p["at"]))
    if not steps:
        return ""
    lines = variables(doc)
    at = 0.0
    for p in steps:
        lines.append(f"sleep {float(p['at']) - at:.3f}")
        at = float(p["at"])
        lines += commands(p)
    return "\n".join(lines) + "\n"


def outcome(doc: dict, name: str, family: str, status: str, got: dict, stderr: str) -> tuple:
    """pass, fail, crash or error, and why."""
    if status == "phase":
        return "error", "a phase failed, see out/phases.log"
    if status == "134":  # SIGABRT
        return "crash", "assert"
    if status == "1" and "utp error" in stderr:
        return "fail", "utp error"
    if status != "0" or not got:
        return "error", f"utp-bench exit {status}"
    why = []
    min_mib = field(doc, name, "min_mib")
    if int(got["received_bytes"]) < min_mib * 2**20:
        why.append(f"under {min_mib} MiB")
    for key in ("missing_bytes", "verify_errors"):
        if int(got[key]):
            why.append(f"{key} {got[key]}")
    most = per_family(field(doc, name, "max_dgm_le"), family)
    if most and int(got["max_datagram"]) > most:
        why.append(f"datagram over {most}")
    return ("fail" if why else "pass"), ", ".join(why)


def judge(doc: dict, name: str, family: str, label: str, status: str, line_file: str,
          stderr_file: str) -> int:
    words = Path(line_file).read_text().split()
    # "utp-bench link NAME", then name/value pairs
    got = dict(zip(words[3::2], words[4::2])) if words[:2] == ["utp-bench", "link"] else {}
    stderr = Path(stderr_file).read_text(errors="replace")
    result, why = outcome(doc, name, family, status, got, stderr)
    want = per_family(scenario(doc, name).get("expect"), family) or "pass"
    if result == "error":
        verdict = "ERROR"
    elif result == want:
        verdict = "pass" if want == "pass" else "xfail"
    else:
        verdict = "XPASS" if result == "pass" else result.upper()
    mib = f"{int(got['received_bytes']) / 2**20:.1f}" if "received_bytes" in got else "-"
    cells = [got.get(k, "") for k in ("MiB/s", "max_datagram", "mtu_floor", "icmp")]
    print(f"{label:16} {family:4} {mib:>8} {cells[0]:>8} {cells[1]:>6} {cells[2]:>6} {cells[3]:>5}"
          f"  {verdict}" + (f" ({why})" if why else ""))
    return 0 if verdict in ("pass", "xfail") else 1


def main() -> None:
    doc = load()
    cmd, args = sys.argv[1] if len(sys.argv) > 1 else "", sys.argv[2:]
    if cmd == "list":
        print(" ".join(doc["scenarios"]))
    elif cmd == "about":
        for name, s in doc["scenarios"].items():
            print(f"{name:16} {s.get('about', '')}")
    elif cmd == "setup" and len(args) == 1:
        sys.stdout.write(setup(doc, args[0]))
    elif cmd == "phases" and len(args) == 1:
        sys.stdout.write(phases(doc, args[0]))
    elif cmd == "hosts" and len(args) == 1:
        sys.stdout.write("\n".join(scenario(doc, args[0]).get("hosts") or []))
    elif cmd == "get" and len(args) == 2:
        value = field(doc, *args)
        value = "" if value is None else value
        print(" ".join(map(str, value)) if isinstance(value, list) else value)
    elif cmd == "judge" and len(args) == 6:
        sys.exit(judge(doc, *args))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
