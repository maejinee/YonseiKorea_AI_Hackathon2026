"""Package integrity and workspace-boundary audit; no files outside bot3 written."""
import ast
import hashlib
import json
from pathlib import Path
import sys
from zipfile import ZipFile

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT / "dev_tools/bots/dist/starter")]
from build import SOURCES
from submission import inspect_zip

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

report = inspect_zip(BOT / "codex_bot3.zip")
with ZipFile(BOT / "codex_bot3.zip") as archive:
    assert sorted(archive.namelist()) == sorted(SOURCES)
    for name in SOURCES:
        assert archive.read(name) == (BOT / name).read_bytes()
        if name.endswith(".py"):
            ast.parse(archive.read(name), filename=name, feature_version=(3, 12))
report["zip_matches_sources"] = True
report["python_3_12_syntax"] = True
report["sha256"] = digest(BOT / "codex_bot3.zip")
(BOT / "reports/submission-check.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
original = json.loads((BOT / "reports/original-files.json").read_text())
current = {str(p.relative_to(ROOT)): digest(p) for p in ROOT.rglob("*")
           if p.is_file() and not p.is_relative_to(BOT)
           and "__pycache__" not in p.parts and p.name != ".DS_Store"}
audit = {"modified": [p for p in original if p in current and current[p] != original[p]],
         "deleted": sorted(set(original) - set(current)),
         "added_outside_bot3": sorted(set(current) - set(original)),
         "original_files_checked": len(original)}
(BOT / "reports/workspace-audit.json").write_text(json.dumps(audit, ensure_ascii=False, indent=2) + "\n")
assert report["ok"], report
assert not any(audit[k] for k in ("modified", "deleted", "added_outside_bot3")), audit
print(json.dumps({"submission": report, "workspace": audit}, ensure_ascii=False, indent=2))
