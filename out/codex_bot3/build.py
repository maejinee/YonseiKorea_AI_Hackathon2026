"""Build a submission containing only runtime sources and the manifest."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent
SOURCES = ("main.py", "tactics.py", "simulation.py", "alpha_policy.py",
           "legacy_tactics.py", "baseline.py", "protocol.py", "campus_bot.py",
           "_generated.py", "submission.json")

if __name__ == "__main__":
    target = ROOT / "codex_bot3.zip"
    with ZipFile(target, "w", ZIP_DEFLATED) as archive:
        for name in SOURCES:
            archive.write(ROOT / name, name)
    print(target)
