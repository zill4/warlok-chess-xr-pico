#!/usr/bin/env python3
"""Extract .wreplay fixtures from Unreal WarlokChess.log files (WARLOK_DUEL lines).

Allows cross-engine replay verification against real Unreal duel logs with zero edits to Source/.
Usage:
    python3 engine/tools/replay_parity/extract_unreal_log.py <WarlokChess.log> <out_dir>
"""
import os
import re
import sys


def extract(log_path: str, out_dir: str) -> int:
    os.makedirs(out_dir, exist_ok=True)
    re_start = re.compile(r"WARLOK_DUEL\s+start\b.*?map=([^\s]+).*?seed=(\d+)")
    re_action = re.compile(
        r"WARLOK_DUEL\s+a=\d+\s+t=(\d+)\s+p=\d+\s+([^\s]+)\s+lp=(-?\d+)/(-?\d+)"
    )
    re_result = re.compile(
        r"WARLOK_DUEL_RESULT\s+winner=(-?\d+)\s+reason=([^\s]+)\s+turn=(\d+)\s+lp0=(-?\d+)\s+lp1=(-?\d+)\s+actions=(\d+)\s+fusions=\d+\s+hash=(0x[0-9a-fA-F]+)"
    )

    duels = []
    cur = None
    with open(log_path, encoding="utf-8", errors="ignore") as f:
        for line in f:
            m = re_start.search(line)
            if m:
                if cur and cur["steps"]:
                    duels.append(cur)
                cur = {"map": m.group(1), "seed": int(m.group(2)), "steps": [], "result": None}
                continue
            if cur is not None:
                a = re_action.search(line)
                if a:
                    cur["steps"].append({
                        "turn_before": int(a.group(1)),
                        "a": a.group(2),
                        "lp0": a.group(3),
                        "lp1": a.group(4),
                    })
                    continue
                res = re_result.search(line)
                if res:
                    cur["result"] = {
                        "winner": res.group(1),
                        "turn": res.group(3),
                        "lp0": res.group(4),
                        "lp1": res.group(5),
                        "steps": res.group(6),
                        "trace": res.group(7),
                    }
    if cur and cur["steps"]:
        duels.append(cur)

    for idx, d in enumerate(duels, 1):
        out_path = os.path.join(out_dir, f"duel_{idx:02d}_seed{d['seed']}_{d['map']}.wreplay")
        with open(out_path, "w", encoding="utf-8") as out:
            out.write("version=1\nruleset=today\n")
            out.write(f"seed={d['seed']}\nmap={d['map']}\n")
            for s_idx, st in enumerate(d["steps"], 1):
                parts = [
                    f"step {s_idx}",
                    f"a={st['a']}",
                    f"lp0={st['lp0']}",
                    f"lp1={st['lp1']}",
                ]
                if st["a"] != "end":
                    parts.append(f"turn={st['turn_before']}")
                out.write(" ".join(parts) + "\n")
            if d["result"]:
                r = d["result"]
                out.write(
                    f"final steps={r['steps']} trace={r['trace']} winner={r['winner']} "
                    f"lp0={r['lp0']} lp1={r['lp1']} turn={r['turn']}\n"
                )
        print(f"Wrote {out_path} ({len(d['steps'])} steps)")
    return len(duels)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print("Usage: extract_unreal_log.py <WarlokChess.log> <out_dir>", file=sys.stderr)
        sys.exit(2)
    count = extract(sys.argv[1], sys.argv[2])
    print(f"Extracted {count} duel replay(s).")
