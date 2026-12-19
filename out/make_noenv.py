"""제출용 ZIP을 환경변수·인자 없이 빌드한다(대회 규정: 코드에 고정된 spec만 쓴다).

사용: python3 out/make_noenv.py out/claude6 out/claude6/claude6_noenv.zip
- 소스를 임시 폴더에 복사해 entry.hpp / search.hpp 의 getenv·argv 읽기를 제거한다(로컬 소스는 그대로 둔다).
- 그 뒤 cpp 트리와 main.cpp 에 getenv 가 남아 있으면 실패한다.
- dev_tools/bots/dist/starter/make_submission.py 로 ZIP을 만들고 run_tests.py 로 검사한다.
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
STARTER = ROOT / "dev_tools" / "bots" / "dist" / "starter"


def patch_entry(p: pathlib.Path) -> None:
    s = p.read_text()
    s = s.replace("// the compiled default spec, the A4_SPEC environment variable, argv[1].",
                  "// the compiled default spec, (submission build: the baked spec only).")
    s = re.sub(r'    if \(const char\* e = std::getenv\("A4_SPEC"\)\) bot\.apply\(e\);\n'
               r'    if \(argc > 1\) bot\.apply\(argv\[1\]\);\n',
               "    (void)argc; (void)argv;   // submission build: no environment variables or arguments are read (baked spec only)\n", s)
    s = s.replace('const bool timing = std::getenv("A4_TIMING") != nullptr;', "const bool timing = false;")
    s = s.replace('if (std::getenv("A4_STATS"))', "if (false)")
    # claude4 계열의 진단용 stderr 리디렉션
    s = re.sub(r'    if \(const char\* ef = std::getenv\("A4_ERRFILE"\)\) \{[^\n]*\}\n', "", s)
    # mikki 계열: 정찰병 미끼 spec 도 고정 spec 만
    s = re.sub(r'    if \(const char\* e = std::getenv\("A4_SPEC"\)\) mk\.apply\(e\);\n    if \(argc > 1\) mk\.apply\(argv\[1\]\);\n', "", s)
    p.write_text(s)


def main() -> int:
    src, out = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory() as td:
        dst = pathlib.Path(td) / src.name
        shutil.copytree(src, dst, ignore=shutil.ignore_patterns("*.zip", "*.orig", "NOTES.md"))
        a4 = dst / "cpp" / "bots" / "a4"
        patch_entry(a4 / "entry.hpp")
        for f in a4.glob("*.hpp"):
            s = f.read_text()
            s2 = s.replace('if (std::getenv("A4_ERRFILE"))', "if (false)   // submission build: no environment variables are read")
            if s2 != s:
                f.write_text(s2)
        left = [str(f.relative_to(dst)) for f in list(dst.rglob("*.hpp")) + [dst / "main.cpp"] if "getenv" in f.read_text()]
        if left:
            print("getenv 가 남아 있습니다:", left)
            return 1
        if out.exists():
            out.unlink()
        subprocess.run([sys.executable, str(STARTER / "make_submission.py"), "--source", str(dst), "--output", str(out)], check=True)
    r = subprocess.run([sys.executable, str(STARTER / "run_tests.py"), "--zip", str(out)], capture_output=True, text=True)
    ok = '"ok": true' in r.stdout
    print("검사:", "통과" if ok else "실패")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
