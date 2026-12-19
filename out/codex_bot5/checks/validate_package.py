"""Verify official ZIP shape, evaluated identity, and the workspace boundary.

Unknown outside-folder changes are reported as unattributed, never silently
called user changes. If the user uploads during a run, pass an explicitly
reviewed JSON containing added_by_user / changed_by_user path-to-hash mappings
and optionally deleted_by_user paths.
"""
import argparse
import ast
import hashlib
import json
from pathlib import Path
import sys
from zipfile import ZipFile

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT / "dev_tools/bots/dist/starter")]
from submission import inspect_zip


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, default=BOT / "codex_bot5.zip")
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--variant", default="full")
    parser.add_argument("--user-updates", type=Path)
    args = parser.parse_args()
    package = args.package.resolve()
    assert package.is_relative_to(BOT)
    from build import SOURCES
    report = inspect_zip(package)
    assert report["ok"], report
    with ZipFile(package) as archive:
        assert sorted(archive.namelist()) == sorted(SOURCES)
        for name in SOURCES:
            assert archive.read(name) == (BOT / name).read_bytes(), ("zip differs from current source", name)
            if name.endswith(".py"):
                ast.parse(archive.read(name), filename=name, feature_version=(3, 12))
        source_hashes = {n: hashlib.sha256(archive.read(n)).hexdigest() for n in archive.namelist()}
    report.update(zip_matches_sources=True, python_3_12_syntax=True, sha256=digest(package))
    if args.manifest:
        manifest = json.loads(args.manifest.read_text())
        frozen = manifest["variants"][args.variant]
        assert report["sha256"] == frozen["sha256"]
        assert source_hashes == frozen["sources"]
        report["matches_evaluated_package"] = True
        report["evaluation_stage"] = manifest["stage"]
    else:
        report["matches_evaluated_package"] = "not checked; pass --manifest"

    original = json.loads((BOT / "reports/original-files.json").read_text())
    updates = json.loads(args.user_updates.read_text()) if args.user_updates else {}
    expected = dict(original)
    added = updates.get("added_by_user", {})
    changed = updates.get("changed_by_user", {})
    deleted = updates.get("deleted_by_user", [])
    assert not (set(added) & set(original)), "Added paths already exist in original snapshot."
    assert set(changed) <= set(original), "Changed paths must exist in original snapshot."
    assert set(deleted) <= set(original), "Deleted paths must exist in original snapshot."
    expected.update(added); expected.update(changed)
    for path in deleted:
        del expected[path]
    current = {str(p.relative_to(ROOT)): digest(p) for p in ROOT.rglob("*")
               if p.is_file() and not p.is_relative_to(BOT)
               and "__pycache__" not in p.parts and p.name != ".DS_Store"}
    audit = {
        "modified_unattributed": sorted(p for p in expected if p in current and current[p] != expected[p]),
        "deleted_unattributed": sorted(set(expected) - set(current)),
        "added_unattributed": sorted(set(current) - set(expected)),
        "original_files_checked": len(original),
        "recognized_user_updates": updates,
        "excluded": ["__pycache__", ".DS_Store"],
    }
    (BOT / "reports/submission-check.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    (BOT / "reports/workspace-audit.json").write_text(json.dumps(audit, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps({"submission": report, "workspace": audit}, ensure_ascii=False, indent=2))
    assert not any(audit[k] for k in ("modified_unattributed", "deleted_unattributed", "added_unattributed")), audit


if __name__ == "__main__":
    main()
