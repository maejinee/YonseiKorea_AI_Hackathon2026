"""Source-only submission; optional named feature-ablation packages."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent
SOURCES = ("main.py", "search.py", "tree_search.py", "matrix.py", "evaluation.py", "legacy_eval.py",
           "world.py", "actions.py", "tactical.py", "policy_core.py", "scouting.py",
           "settings.py", "protocol.py", "campus_bot.py", "_generated.py", "submission.json")

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT / "codex_bot5.zip")
    parser.add_argument("--options", default="{}")
    args = parser.parse_args()
    overrides = json.loads(args.options)
    if overrides:
        assert args.output.resolve() != (ROOT / "codex_bot5.zip").resolve()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(args.output, "w", ZIP_DEFLATED) as archive:
        for name in SOURCES:
            if name == "settings.py" and overrides:
                from settings import OPTIONS
                archive.writestr(name, "OPTIONS = " + repr(dict(OPTIONS, **overrides)) + "\n")
            else:
                archive.write(ROOT / name, name)
    print(args.output)
