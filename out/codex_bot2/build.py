"""제출에 필요한 소스만 ZIP에 넣는다. 결과·검사 코드는 포함하지 않는다."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent
SOURCES = ("main.py", "tactics.py", "baseline.py", "protocol.py",
           "campus_bot.py", "_generated.py", "submission.json")

if __name__ == "__main__":
    target = ROOT / "codex_bot2.zip"
    with ZipFile(target, "w", ZIP_DEFLATED) as archive:
        for name in SOURCES:
            archive.write(ROOT / name, name)
    print(target)
