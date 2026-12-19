"""Paired official-engine evaluation with immutable packages and reserved holdouts.

Example (only run after packaging):
  python3 out/codex_bot5/checks/benchmark.py --round phase1 --stage development --tag dev-v1 \
      --variant full=out/codex_bot5/codex_bot5.zip --workers 1 --replay
  python3 out/codex_bot5/checks/benchmark.py --round phase2 --stage ablation --tag ablation-v1 \
      --variant full=out/codex_bot5/codex_bot5.zip \
      --variant no_economy=out/codex_bot5/reports/no_economy.zip
  python3 out/codex_bot5/checks/benchmark.py --round phase2 --stage diagnostic --tag diagnostic-v1 \
      --variant full=out/codex_bot5/codex_bot5.zip --workers 1 --replay
  python3 out/codex_bot5/checks/benchmark.py --round phase3 --stage final --tag final-v1 \
      --variant full=out/codex_bot5/codex_bot5.zip --workers 2 --replay

Each variant faces identical seeds/sides. Generic opponents are fixed bot4
policies, deliberately unrelated to candidate-package settings. They are stress
tests, not evidence of independent opponent-family generalization.
"""
from concurrent.futures import ThreadPoolExecutor, as_completed
from collections import Counter
from datetime import datetime, timezone
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
from zipfile import ZipFile, ZIP_DEFLATED

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
RIVALS = {
    "a1": "team/test_submission_a1.zip",
    "a2": "team/test_submission_a2.zip",
    "a3": "team/test_submission_a3.zip",
    "a4": "team/test_submission_a4.zip",
    "v2": "team/v2_squads_20260927_160201.zip",
    "v8": "team/v8_garrison_20260928_004948.zip",
    "bot3": "out/codex_bot3/codex_bot3.zip",
    "bot4": "out/codex_bot4/codex_bot4.zip",
    "bot2": "out/codex_bot2/codex_bot2.zip",
}
GENERIC = {"rush": "pressure", "hold": "hold", "expand": "expand", "deny": "raid"}
DEV_RIVALS = ["rush", "hold", "expand", "deny", "a1", "bot4"]
FINAL_RIVALS = ["a1", "a2", "a3", "a4", "v2", "v8", "bot3", "bot4"]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def write_json(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n")


def identity(path):
    path = Path(path).resolve()
    with ZipFile(path) as z:
        sources = {n: hashlib.sha256(z.read(n)).hexdigest() for n in sorted(z.namelist())}
    return {"path": str(path.relative_to(ROOT)), "sha256": sha(path), "sources": sources}


def official_label(path):
    return f"{path.parent.name}/{path.name}"


def generic_package(name, target):
    """Copy frozen bot4's standalone generator; replace only the protocol wrapper."""
    profile = GENERIC[name]
    wrapper = f'''from protocol import run
from world import Board
from actions import Generator
def decide(view, init):
    if not hasattr(init, "board"):
        init.board = Board(init)
        init.generator = Generator(init.board)
    state = init.board.observe(view)
    return list(init.generator.get(state, int(view.team == "K"), {profile!r}).commands)
if __name__ == "__main__":
    run(decide)
'''
    with ZipFile(ROOT / RIVALS["bot4"]) as source, ZipFile(target, "w", ZIP_DEFLATED) as out:
        for item in source.infolist():
            out.writestr(item, wrapper.encode() if item.filename == "main.py" else source.read(item))


def summarize(data, label, seeds):
    records = data["matches"]
    assert len(records) == 2 * len(seeds), (label, len(records), seeds)
    games = {}; sides = {t: Counter() for t in ("Y", "K")}; counts = Counter()
    issues = []; warnings = []; forfeits = []; first = []; regular = []
    for record in records:
        assert (record["Y"] == label) != (record["K"] == label), record
        team = "Y" if record["Y"] == label else "K"
        enemy = "K" if team == "Y" else "Y"
        result = record["result"]
        outcome = "W" if result["winner"] == team else "L" if result["winner"] == enemy else "D"
        key = f"{record['seed']}:{team}"
        assert key not in games, key
        margin = result["score"][team] - result["score"][enemy]
        games[key] = {"result": outcome, "margin": margin, "turns": result["turns"],
                      "reason": result["reason"], "replay": record.get("replay")}
        counts[outcome] += 1; sides[team][outcome] += 1
        for t, diag in record["diagnostics"].items():
            issues.extend({"seed": record["seed"], "team": t, "candidate": t == team, "issue": v}
                          for v in diag["issues"])
            warnings.extend({"seed": record["seed"], "team": t, "candidate": t == team, "warning": v}
                            for v in diag["warnings"])
        if result["reason"] == "forfeit":
            forfeits.append({"seed": record["seed"], "candidate_team": team, **result["forfeit"]})
        first.append(record["diagnostics"][team]["first_turn_ms"])
        regular.append(record["diagnostics"][team]["max_response_ms"])
    assert set(games) == {f"{s}:{t}" for s in seeds for t in ("Y", "K")}
    return {"games": len(records), **{k: counts[k] for k in ("W", "D", "L")},
            "mean_score_margin": sum(g["margin"] for g in games.values()) / len(records),
            "sides": {t: {k: sides[t][k] for k in ("W", "D", "L")} for t in sides},
            "max_first_turn_ms": max(first), "max_regular_turn_ms": max(regular),
            "issues": issues, "warnings": warnings, "forfeits": forfeits, "paired_games": games}


def paired_comparison(base, other):
    """Compare paired seed/side outcomes; aggregate signs at the independent map level."""
    rows = {}
    for rival in base.keys() & other.keys():
        a, b = base[rival]["paired_games"], other[rival]["paired_games"]
        assert a.keys() == b.keys()
        deltas = {key: b[key]["margin"] - a[key]["margin"] for key in a}
        maps = {}
        for key, delta in deltas.items():
            seed = key.split(":")[0]
            maps[seed] = maps.get(seed, 0) + delta / 2
        rows[rival] = {"wins_delta": other[rival]["W"] - base[rival]["W"],
                       "mean_score_margin_delta": sum(deltas.values()) / len(deltas),
                       "maps_improved": sum(d > 0 for d in maps.values()),
                       "maps_equal": sum(d == 0 for d in maps.values()),
                       "maps_worse": sum(d < 0 for d in maps.values()),
                       "map_mean_margin_deltas": maps}
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--round", required=True, choices=("phase1", "phase2", "phase3"),
                        help="phase1 initial development; phase2 a3/a4 diagnosis and revision; phase3 fresh-map final")
    parser.add_argument("--stage", required=True, choices=("development", "ablation", "diagnostic", "final"))
    parser.add_argument("--tag", required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=ZIP")
    parser.add_argument("--rivals", nargs="+")
    parser.add_argument("--seeds", nargs="+", type=int,
                        help="Development subset: phase1 1000..1003; phase2 also 1100..1103")
    parser.add_argument("--workers", type=int, choices=(1, 2), default=1)
    parser.add_argument("--replay", action="store_true")
    parser.add_argument("--resume", action="store_true")
    args = parser.parse_args()
    assert re.fullmatch(r"[A-Za-z0-9_-]+", args.tag), "Use a plain tag."
    variants = {}
    for arg in args.variant:
        name, path = arg.split("=", 1)
        assert re.fullmatch(r"[A-Za-z0-9_-]+", name) and name not in variants
        variants[name] = Path(path).resolve()
        assert variants[name].is_relative_to(BOT), "Candidate packages must stay under bot5."
    assert (args.round == "phase3") == (args.stage == "final"), "Phase3 is the frozen final evaluation."
    assert args.stage != "diagnostic" or args.round == "phase2"
    default_seeds = list(range(1200, 1210)) if args.stage == "final" else (
        list(range(1100, 1104)) if args.stage == "diagnostic" else list(range(1000, 1004)))
    seeds = args.seeds or default_seeds
    assert len(set(seeds)) == len(seeds)
    if args.stage == "final":
        assert args.seeds is None, "Final maps are pre-registered and cannot be selected."
    else:
        allowed_seeds = set(range(1000, 1004))
        if args.round == "phase2":
            allowed_seeds.update(range(1100, 1104))
        assert set(seeds) <= allowed_seeds, "Reserve final seeds from development."
    rivals = args.rivals or (FINAL_RIVALS if args.stage == "final" else (
        ["a3", "a4"] if args.stage == "diagnostic" else DEV_RIVALS))
    assert len(set(rivals)) == len(rivals)
    allowed_rivals = FINAL_RIVALS + ["bot2"] if args.stage == "final" else (
        DEV_RIVALS + ["a3", "a4"] if args.round == "phase2" else DEV_RIVALS)
    assert set(rivals) <= set(allowed_rivals), "Requested rival is reserved for a later round."
    run_dir = BOT / "reports/runs" / args.tag
    manifest_path = run_dir / "manifest.json"
    assert args.resume or not manifest_path.exists(), "Use a new tag, or --resume identical frozen packages."
    run_dir.mkdir(parents=True, exist_ok=True)
    paths = {}
    for name in rivals:
        if name in GENERIC:
            target = run_dir / f"generic_{name}.zip"
            if not args.resume or not target.exists():
                generic_package(name, target)
            paths[name] = target
        else:
            paths[name] = ROOT / RIVALS[name]
    engine_paths = [ROOT / "dev_tools/battle.py", ROOT / "dev_tools/config/balance.json"]
    for folder in ("engine", "runner", "mapgen", "bots/dist/starter"):
        engine_paths.extend((ROOT / "dev_tools" / folder).rglob("*.py"))
    manifest = {"round": args.round, "stage": args.stage, "tag": args.tag, "seeds": seeds, "swap": True,
                "workers": args.workers, "replays": args.replay,
                "python": sys.version, "platform": platform.platform(),
                "variants": {n: identity(p) for n, p in variants.items()},
                "rivals": {n: identity(p) for n, p in paths.items()},
                "engine": {str(p.relative_to(ROOT)): sha(p) for p in sorted(engine_paths)}}
    if args.resume:
        previous = json.loads(manifest_path.read_text())
        assert {k: previous[k] for k in manifest} == manifest, "Resume inputs differ from frozen manifest."
        manifest = previous
    else:
        manifest["created_utc"] = datetime.now(timezone.utc).isoformat()
        write_json(manifest_path, manifest)
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")

    def check_frozen():
        for group in ("variants", "rivals"):
            for row in manifest[group].values():
                assert sha(ROOT / row["path"]) == row["sha256"], row["path"]
        for path, digest in manifest["engine"].items():
            assert sha(ROOT / path) == digest, path

    def run(variant, rival):
        check_frozen()
        prefix = run_dir / f"{variant}-vs-{rival}"
        report_path = prefix.with_suffix(".json")
        if not (args.resume and report_path.exists()):
            command = [sys.executable, "dev_tools/battle.py", str(variants[variant].relative_to(ROOT)),
                       str(paths[rival].relative_to(ROOT)), "--seeds", *map(str, seeds), "--swap",
                       "--json", str(report_path.relative_to(ROOT))]
            if args.replay:
                command += ["--replay", str((BOT / "replays" / args.tag / f"{variant}-vs-{rival}").relative_to(ROOT))]
            with prefix.with_suffix(".log").open("w") as log:
                result = subprocess.run(command, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
            assert result.returncode in (0, 1) and report_path.exists(), (command, result.returncode)
        data = json.loads(report_path.read_text())
        result = summarize(data, official_label(variants[variant]), seeds)
        check_frozen()
        return variant, rival, result

    summaries = {name: {} for name in variants}
    with ThreadPoolExecutor(max_workers=args.workers) as executor:
        futures = [executor.submit(run, variant, rival) for rival in rivals for variant in variants]
        for future in as_completed(futures):
            variant, rival, result = future.result()
            summaries[variant][rival] = result
            print(json.dumps({"variant": variant, "rival": rival,
                              **{k: result[k] for k in ("W", "D", "L", "mean_score_margin",
                                                       "max_regular_turn_ms", "forfeits")}}, ensure_ascii=False), flush=True)
            write_json(run_dir / "progress.json", summaries)
    check_frozen()
    base = next(iter(variants))
    summary = {"manifest": str(manifest_path.relative_to(BOT)), "variants": summaries,
               "paired_vs_first_variant": {n: paired_comparison(summaries[base], rows)
                                           for n, rows in summaries.items() if n != base},
               "caveats": ["Each seed with both sides is one map, not two independent maps.",
                           "Generic opponents share bot4 action-generator code.",
                           "After phase2 diagnosis, a3/a4 are known opponents; phase3 reserves fresh maps, not their strategies.",
                           "CPU/memory server isolation is not reproduced; worker count affects timings.",
                           "Final results must not be used to retune this frozen submission."]}
    write_json(run_dir / "summary.json", summary)
    print("Frozen packages and engine unchanged throughout evaluation.", flush=True)


if __name__ == "__main__":
    main()
