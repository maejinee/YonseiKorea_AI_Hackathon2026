"""Summarize the frozen 140-game league without selecting favorable games."""
from collections import Counter
import json
from pathlib import Path

BOT = Path(__file__).resolve().parents[1]
REPORTS = BOT / "reports"
manifest = json.loads((REPORTS / "final-manifest.json").read_text())
summary = {"seeds": list(range(400, 410)), "both_sides": True,
           "package_sha256": manifest["package_sha256"], "rivals": {}, "overall": {}}
total = Counter()
for name in manifest["rivals"]:
    matches = json.loads((REPORTS / f"final-{name}.json").read_text())["matches"]
    assert len(matches) == 20
    assert sorted((m["seed"], "Y" if "codex_bot4" in m["Y"] else "K") for m in matches) == [
        (seed, team) for seed in range(400, 410) for team in ("K", "Y")]
    counts = Counter(); sides = {t: Counter() for t in ("Y", "K")}
    first = []; normal = []; all_issues = []; all_warnings = []; forfeits = []
    margin = 0
    for match in matches:
        team = "Y" if "codex_bot4" in match["Y"] else "K"
        enemy = "K" if team == "Y" else "Y"
        winner = match["result"]["winner"]
        result = "W" if winner == team else ("L" if winner == enemy else "D")
        counts[result] += 1; sides[team][result] += 1
        margin += match["result"]["score"][team] - match["result"]["score"][enemy]
        first.append(match["diagnostics"][team]["first_turn_ms"])
        normal.append(match["diagnostics"][team]["max_response_ms"])
        for t, diagnostics in match["diagnostics"].items():
            all_issues.extend(diagnostics["issues"])
            all_warnings.extend(diagnostics["warnings"])
        if "forfeit" in match["result"]["reason"].lower():
            forfeits.append(match["seed"])
    for key in ("W", "D", "L"):
        counts.setdefault(key, 0)
        for side in sides.values(): side.setdefault(key, 0)
    total.update(counts)
    row = dict(counts, games=len(matches), mean_score_margin=margin / len(matches),
               sides=sides, max_first_turn_ms=max(first), max_regular_turn_ms=max(normal),
               issues=all_issues, warnings=all_warnings, forfeits=forfeits)
    summary["rivals"][name] = row
    print(name, json.dumps(row, ensure_ascii=False))
summary["overall"] = dict(total, games=sum(total.values()),
                          max_first_turn_ms=max(x["max_first_turn_ms"] for x in summary["rivals"].values()),
                          max_regular_turn_ms=max(x["max_regular_turn_ms"] for x in summary["rivals"].values()))
summary["caveats"] = ["Ten maps with sides swapped, not twenty independent maps.",
                       "Two matches ran concurrently; competition CPU/memory isolation is not reproduced.",
                       "Win explanations are replay observations, not component ablation results."]
(REPORTS / "final-summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n")
print("TOTAL", summary["overall"])
