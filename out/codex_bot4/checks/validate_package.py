"""Official ZIP check, frozen evaluation identity, and workspace boundary audit."""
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


report = inspect_zip(BOT / "codex_bot4.zip")
with ZipFile(BOT / "codex_bot4.zip") as archive:
    assert sorted(archive.namelist()) == sorted(SOURCES)
    for name in SOURCES:
        assert archive.read(name) == (BOT / name).read_bytes(), name
        if name.endswith(".py"):
            ast.parse(archive.read(name), filename=name, feature_version=(3, 12))
manifest = json.loads((BOT / "reports/final-manifest.json").read_text())
assert digest(BOT / "codex_bot4.zip") == manifest["package_sha256"]
assert all(digest(BOT / name) == value for name, value in manifest["sources"].items())
report.update(zip_matches_sources=True, python_3_12_syntax=True,
              matches_evaluated_package=True, sha256=digest(BOT / "codex_bot4.zip"))
(BOT / "reports/submission-check.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")

original = json.loads((BOT / "reports/original-files.json").read_text())
updates = json.loads((BOT / "reports/user-updates.json").read_text())
expected = dict(original, **updates["added_by_user"])
assert not updates["changed_since_start"]
current = {str(p.relative_to(ROOT)): digest(p) for p in ROOT.rglob("*")
           if p.is_file() and not p.is_relative_to(BOT)
           and "__pycache__" not in p.parts and p.name != ".DS_Store"}
audit = {"modified": sorted(p for p in expected if p in current and current[p] != expected[p]),
         "deleted": sorted(set(expected) - set(current)),
         "unexpected_additions_outside_bot4": sorted(set(current) - set(expected)),
         "original_files_checked": len(original),
         "user_uploaded_files_checked": sorted(updates["added_by_user"]),
         "excluded": ["__pycache__", ".DS_Store"]}
(BOT / "reports/workspace-audit.json").write_text(json.dumps(audit, ensure_ascii=False, indent=2) + "\n")
assert report["ok"], report
assert not any(audit[k] for k in ("modified", "deleted", "unexpected_additions_outside_bot4")), audit
print(json.dumps({"submission": report, "workspace": audit}, ensure_ascii=False, indent=2))
