#!/usr/bin/env python3
"""공식 엔진으로 연세(Y) 봇과 고려(K) 봇을 대전시킨다.

    python3 dev_tools/battle.py codex lv2
    python3 dev_tools/battle.py codex lv2 --seeds 0-9 --swap
    python3 dev_tools/battle.py out/py_sample out/codex_bot/koyeon-bot.zip --replay out/replays
    python3 dev_tools/battle.py --list

봇은 별칭(--list 참고), .py 파일, .cpp 파일, submission.json이 있는 폴더,
제출 ZIP 중 하나로 지정한다. C++는 C++20으로 컴파일해 dev_tools/.build에 캐시한다.
대회와 같은 시간 제한(첫 턴 3000ms, 이후 300ms)과 몰수 규칙을 적용하고,
엔진이 조용히 무시하는 잘못된 명령 줄도 공식 검사 도구(run_tests.CheckedBot)로 찾아 보여준다.

서버 속도 흉내 (서버의 메모리 격리는 재현하지 않는다):
    --server       봇 프로세스를 CPU 제한으로 10.9배 느리게 돌리고 제한 시간에서 17ms를 뺀다.
                   시간 예산으로 탐색하는 봇은 서버처럼 덜 계산하고, 시간 초과도 서버처럼 난다.
    --a4-emulate   a7 계열 C++ 봇(srv_work 지원)은 CPU 제한 대신 봇에 내장된 서버 흉내 설정으로
                   돌린다. 결정적이라 같은 입력이면 늘 같은 결과가 나오고 빠르다.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass, replace
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import threading
import time

DEV_TOOLS = Path(__file__).resolve().parent
ROOT = DEV_TOOLS.parent
STARTER = DEV_TOOLS / "bots" / "dist" / "starter"
BUILD = DEV_TOOLS / ".build"
sys.path[:0] = [str(STARTER), str(DEV_TOOLS)]

from _support import first_turn_timeout_ms, turn_timeout_ms  # noqa: E402
from engine.config import load_config  # noqa: E402
from run_tests import CheckedBot  # noqa: E402
from runner.match import run_match  # noqa: E402
from submission import extract_zip, inspect_zip  # noqa: E402

ALIASES = {
    "codex": (ROOT / "out" / "codex_bot", "Codex 봇 (제출본)"),
    "codex2": (ROOT / "out" / "codex_bot2", "Codex 봇 2"),
    "codex3": (ROOT / "out" / "codex_bot3", "Codex 봇 3"),
    "codex4": (ROOT / "out" / "codex_bot4", "Codex 봇 4"),
    "codex5": (ROOT / "out" / "codex_bot5", "Codex 봇 5"),
    "claude1": (ROOT / "out" / "claude1", "Claude 봇 1"),
    "claude2": (ROOT / "out" / "claude2", "Claude 봇 2 (a6 + sc_rho=0.7, 서버에서는 약함)"),
    "claude3": (ROOT / "out" / "claude3", "Claude 봇 3 (a7 + roll_opp=3, roll_h=8)"),
    "claude4": (ROOT / "out" / "claude4", "Claude 봇 4 (제출 a7 + 깃발병 상한 4 + 위험 감쇠 0.3)"),
    "claude5": (ROOT / "out" / "claude5", "Claude 봇 5 (claude4 + 맵 맞춤 오프닝 계획 + 종반 경비)"),
    "claude6": (ROOT / "out" / "claude6", "Claude 봇 6 (a8 + 맵 경로 계획 + 종반 경비 + 무리 사냥 + 깃발병 호위)"),
    "claude6_f4": (ROOT / "out" / "claude6_f4", "claude6 + 깃발병 상한 4 (실전 확인용)"),
    "claude7": (ROOT / "out" / "claude7", "Claude 봇 7 (a11 + 학생회관 바닥 경비)"),
    "claude8": (ROOT / "out" / "claude8", "Claude 봇 8 (a12 + 학생회관 바닥 경비, 0.165초)"),
    "mikki1": (ROOT / "out" / "mikki1", "미끼 봇 1 (claude4 + 정찰병 미끼, 실험용)"),
    "a1": (ROOT / "team" / "test_submission_a1.zip", "팀 제출 ZIP a1"),
    "a2": (ROOT / "team" / "test_submission_a2.zip", "팀 제출 ZIP a2"),
    "a3": (ROOT / "team" / "test_submission_a3.zip", "팀 제출 ZIP a3"),
    "a4": (ROOT / "team" / "test_submission_a4.zip", "팀 제출 ZIP a4"),
    "a5": (ROOT / "team" / "test_submission_a5.zip", "팀 제출 ZIP a5 (C++)"),
    "a6": (ROOT / "team" / "test_submission_a6.zip", "팀 제출 ZIP a6 (C++)"),
    "a7": (ROOT / "team" / "test_submission_a7_safe.zip", "팀 제출 ZIP a7_safe"),
    "a7s": (ROOT / "team" / "test_submission_a7.zip", "팀 제출 ZIP a7 (실제 제출본)"),
    "a8": (ROOT / "team" / "test_submission_a8.zip", "팀 제출 ZIP a8"),
    "a9": (ROOT / "team" / "test_submission_a9.zip", "팀 제출 ZIP a9"),
    "a12": (ROOT / "team" / "test_submission_a12.zip", "팀 제출 ZIP a12"),
    "a11plus": (ROOT / "team" / "test_submission_a11plus.zip", "팀 제출 ZIP a11plus"),
    "a10": (ROOT / "team" / "test_submission_a10.zip", "팀 제출 ZIP a10"),
    "a11": (ROOT / "team" / "test_submission_a11_cand3.zip", "팀 제출 ZIP a11 (cand3)"),
    "a8p": (ROOT / "team" / "test_submission_a8_perf.zip", "a8 (C++ 최적화판)"),
    "v31": (ROOT / "team" / "v31_relay_20260930_170542.zip", "팀원 봇 v31_relay"),
    "za_mass": (ROOT / "team" / "allin" / "bot_za_mass.zip", "몰빵 상대: 전투병 몰빵"),
    "za_raid": (ROOT / "team" / "allin" / "bot_za_raid.zip", "몰빵 상대: 습격형"),
    "za_hunt": (ROOT / "team" / "allin" / "bot_za_hunt.zip", "몰빵 상대: 깃발병 사냥"),
    "za_late": (ROOT / "team" / "allin" / "bot_za_late.zip", "몰빵 상대: 후반 총공세"),
    "za_flag": (ROOT / "team" / "allin" / "bot_za_flag.zip", "몰빵 상대: 깃발병 물량"),
    "za_tiger": (ROOT / "team" / "allin" / "bot_za_tiger.zip", "tAIger 흉내봇"),
    "simt": (ROOT / "team" / "sim_tiger_hunt.zip", "tAIger 흉내 3차: 무리 사냥 (Claude 작성)"),
    "simt2": (ROOT / "team" / "sim_tiger_hunt2.zip", "tAIger 흉내 4차: 0턴부터 사냥 + 초반 깃발병 4 (Claude 작성)"),
    "simt3": (ROOT / "team" / "sim_tiger_hunt3.zip", "tAIger 흉내 5차: 4차 + 깃발병 호위 (Claude 작성)"),
    "simt4": (ROOT / "team" / "sim_tiger_hunt4.zip", "tAIger 흉내 6차: 5차 + 압도적 투입 (Claude 작성)"),
    "simb": (ROOT / "team" / "sim_wrush_b.zip", "흉내 봇: 깃발병 4 + 공격형 (Claude 작성)"),
    "simc": (ROOT / "team" / "sim_wrush_c.zip", "흉내 봇: 깃발병 4 + 공격형 + 공학관 집중 (Claude 작성)"),
    "simg": (ROOT / "team" / "sim_wrush_g.zip", "흉내 봇: simc + 경제 거점 가치 상향 (Claude 작성)"),
    "simh": (ROOT / "team" / "sim_wrush_h.zip", "흉내 봇: simg + 롤아웃 확대 (후보 58, 12턴)"),
    "eonho": (ROOT / "team" / "v2_squads_20260927_160201.zip", "팀 제출 ZIP v2_squads"),
    "eonho8": (ROOT / "team" / "v8_garrison_20260928_004948.zip", "팀 제출 ZIP v8_garrison"),
    "py": (ROOT / "out" / "py_sample" / "main.py", "Python 샘플 main.py"),
    "cpp": (ROOT / "out" / "cpp_sample", "C++ 샘플 main.cpp"),
    "lv1": (STARTER / "python" / "example_lv1.py", "공식 예제 lv1 (Python)"),
    "lv2": (STARTER / "python" / "example_lv2.py", "공식 예제 lv2 (Python)"),
    "lv1-cpp": (STARTER / "cpp" / "example_lv1.cpp", "공식 예제 lv1 (C++)"),
    "lv2-cpp": (STARTER / "cpp" / "example_lv2.cpp", "공식 예제 lv2 (C++)"),
}
TEAM_KO = {"Y": "연세", "K": "고려"}
# 9/29 서버 리플레이 보정(a7 budget.hpp): 서버 응답 ms ≈ 17 + 10.9 × 보정 기기(M4 Max) 로컬 ms.
SERVER_FACTOR = 10.9
SERVER_OVERHEAD_MS = 17


class BotError(Exception):
    pass


@dataclass(frozen=True)
class Bot:
    label: str
    command: str
    a4_emu: str = ""          # a7 계열 봇의 내장 서버 흉내 설정. 지원하지 않으면 빈 문자열
    emulated: bool = False    # --a4-emulate로 내장 흉내를 켰는지


def cpu_time_reader():
    """pid의 누적 CPU 시간(초)을 읽는 함수. 읽을 수 없는 OS면 None."""
    if sys.platform == "darwin":
        import ctypes
        import struct
        lib = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
        base = (ctypes.c_uint32 * 2)()
        lib.mach_timebase_info(base)
        scale = base[0] / base[1] / 1e9   # Apple Silicon은 ns가 아니라 mach 틱 단위로 준다
        buf = ctypes.create_string_buffer(512)

        def read(pid):
            if lib.proc_pid_rusage(pid, 0, buf) != 0:
                return None
            user, system = struct.unpack_from("<QQ", buf, 16)
            return (user + system) * scale
        return read
    if os.path.exists("/proc/self/schedstat"):
        def read(pid):
            try:
                with open(f"/proc/{pid}/schedstat") as f:
                    return int(f.read().split()[0]) / 1e9
            except (OSError, ValueError, IndexError):
                return None
        return read
    return None


class Throttle:
    """SIGSTOP/SIGCONT를 번갈아 보내 봇이 쓴 CPU 시간의 factor배만큼 걸리게 한다.

    봇이 생각하는 동안(start ~ pause)에만 켠다. 입력을 기다리는 동안 멈춰 두면
    입력이 도착해도 바로 깨어나지 못해 서버에 없는 지연이 생긴다.
    SIGSTOP은 도착까지 1ms 가까이 늦을 수 있어, 허락한 시간이 아니라 실제 CPU 시간으로 맞춘다.
    """

    SLICE_S = 0.001
    read_cpu = staticmethod(cpu_time_reader() or (lambda pid: None))

    def __init__(self, pid, factor):
        self.pid, self.factor = pid, factor
        self.cond = threading.Condition()
        self.active = self.closed = False
        self.ran = self.began = 0.0
        self.cpu0 = None
        self.thread = threading.Thread(target=self._loop, daemon=True)
        self.thread.start()

    def _signal(self, sig):
        try:
            os.kill(self.pid, sig)
        except ProcessLookupError:
            pass

    def start(self):
        with self.cond:
            self.active, self.ran, self.began = True, 0.0, time.perf_counter()
            self.cpu0 = self.read_cpu(self.pid)
            self.cond.notify_all()

    def _used(self):
        """이번 start 이후 봇이 쓴 시간. CPU 시간을 못 읽으면 실행을 허락한 시간으로 대신한다."""
        now = self.read_cpu(self.pid) if self.cpu0 is not None else None
        return self.ran if now is None else now - self.cpu0

    def pause(self):
        with self.cond:
            self.active = False
            self._signal(signal.SIGCONT)
            self.cond.notify_all()

    def close(self):
        with self.cond:
            self.closed, self.active = True, False
            self._signal(signal.SIGCONT)
            self.cond.notify_all()
        self.thread.join(timeout=1)

    def _loop(self):
        with self.cond:
            while not self.closed:
                if not self.active:
                    self.cond.wait()
                    continue
                t0 = time.perf_counter()
                self.cond.wait(self.SLICE_S)
                if not self.active or self.closed:
                    continue
                self.ran += time.perf_counter() - t0
                self._signal(signal.SIGSTOP)
                # 누적값으로 계산하므로 늦게 멈춘 만큼 다음에 더 오래 멈춰 오차가 쌓이지 않는다.
                rest = self._used() * self.factor - (time.perf_counter() - self.began)
                if rest > 0:
                    self.cond.wait(rest)
                if self.active and not self.closed:
                    self._signal(signal.SIGCONT)


class TimedBot(CheckedBot):
    """첫 턴(기동 포함, 3000ms)과 이후 턴(300ms)의 최대 응답 시간을 따로 잰다."""

    first_turn_ms = 0.0

    def __init__(self, command, config, slow=None):
        super().__init__(command, config)
        self.throttle = Throttle(self.proc.pid, slow) if slow else None
        if self.throttle:
            self.throttle.start()   # 첫 턴은 프로세스 기동부터 잰다

    def send_turn(self, text, timeout_s):
        if self.throttle and self.turn > 0:
            self.throttle.start()
        return super().send_turn(text, timeout_s)

    def collect_turn(self):
        result = super().collect_turn()
        if self.throttle:
            self.throttle.pause()
        if self.turn == 1:
            self.first_turn_ms, self.max_turn_ms = self.max_turn_ms, 0.0
        return result

    def close(self):
        if getattr(self, "throttle", None):
            self.throttle.close()
        super().close()


def a4_server_spec(folder):
    """a7 계열(srv_work 지원) 봇이면 내장 서버 흉내 설정을 만든다. 아니면 빈 문자열.

    서버 가드 흉내 값은 봇의 탐색 예산에 비례한다(budget.hpp: 0.15s→200/70, 1.5s→1100).
    srv_work가 없는 a5·a6에 roll_budget=100을 주면 가드만 풀려 서버보다 빨라지므로 제외한다.
    """
    if not any("srv_work" in p.read_text(errors="ignore") for p in folder.rglob("*.hpp")):
        return ""
    main_cpp = folder / "main.cpp"
    match = re.search(r'#define\s+A4_DEFAULT_SPEC\s+"([^"]*)"',
                      main_cpp.read_text(errors="ignore")) if main_cpp.exists() else None
    spec = dict(kv.split("=", 1) for kv in match.group(1).split("&") if "=" in kv) if match else {}
    roll, opening = float(spec.get("roll_budget", 0.15)), float(spec.get("op_budget", 1.5))
    return (f"roll_budget=100&op_budget=100&pguard=0&srv_work={200 * roll / 0.15:.0f}"
            f"&srv_jit={70 * roll / 0.15:.0f}&srv_opw={1100 * opening / 1.5:.0f}")


def compile_cpp(sources, include_dir, compiler):
    include_dir = Path(include_dir).resolve()
    sources = sorted(Path(s).resolve() for s in sources)
    headers = sorted(p for p in include_dir.rglob("*") if p.suffix in (".h", ".hh", ".hpp"))
    # ZIP은 매번 다른 임시 폴더에 풀리므로 절대 경로가 아니라 상대 경로와 내용으로 캐시한다.
    digest = hashlib.sha256(compiler.encode())
    for path in sources + headers:
        digest.update(str(path.relative_to(include_dir)).encode())
        digest.update(path.read_bytes())
    binary = BUILD / digest.hexdigest()[:16] / "bot"
    if not binary.exists():
        binary.parent.mkdir(parents=True, exist_ok=True)
        argv = [compiler, "-std=c++20", "-O2", "-I", str(include_dir),
                *map(str, sources), "-o", str(binary)]
        done = subprocess.run(argv, capture_output=True, text=True)
        if done.returncode:
            raise BotError("C++ 컴파일 실패:\n" + done.stderr.strip())
    return binary


def folder_bot(folder, label, compiler):
    meta = folder / "submission.json"
    language = json.loads(meta.read_text(encoding="utf-8")).get("language") if meta.exists() else None
    if language == "cpp" or (language is None and (folder / "main.cpp").exists()):
        sources = sorted(folder.rglob("*.cpp"))
        if not sources:
            raise BotError(f"{folder}: .cpp 파일이 없습니다")
        return Bot(label, "exec " + shlex.quote(str(compile_cpp(sources, folder, compiler))),
                   a4_server_spec(folder))
    if (folder / "main.py").exists():
        return Bot(label, "exec " + shlex.join([sys.executable, str(folder / "main.py")]))
    raise BotError(f"{folder}: main.py 또는 main.cpp가 없습니다")


def resolve(spec, compiler, workdir):
    """별칭·경로를 실행 명령으로 바꾼다."""
    if spec in ALIASES:
        path, label = ALIASES[spec][0], spec
    else:
        path = Path(spec).expanduser()
        if not path.exists():
            raise BotError(f"'{spec}'을(를) 찾을 수 없습니다. 별칭은 --list로 확인하세요")
        path = path.resolve()
        label = path.name if path.is_dir() else f"{path.parent.name}/{path.name}"
    path = path.resolve()
    if path.is_dir():
        return folder_bot(path, label, compiler)
    if path.suffix == ".zip":
        report = inspect_zip(path)
        if not report["ok"]:
            raise BotError(f"{path.name}: 제출 ZIP 검사 실패\n  " + "\n  ".join(report["issues"]))
        target = Path(tempfile.mkdtemp(prefix="zip-", dir=workdir))
        extract_zip(path, target)
        return folder_bot(target, label, compiler)
    if path.suffix == ".py":
        return Bot(label, "exec " + shlex.join([sys.executable, str(path)]))
    if path.suffix == ".cpp":
        return Bot(label, "exec " + shlex.quote(str(compile_cpp([path], path.parent, compiler))))
    raise BotError(f"{spec}: .py, .cpp, 폴더, .zip 중 하나로 지정하세요")


def parse_seeds(tokens):
    seeds = []
    for token in tokens:
        if "-" in token.strip("-"):
            start, end = token.split("-", 1)
            seeds.extend(range(int(start), int(end) + 1))
        else:
            seeds.append(int(token))
    return list(dict.fromkeys(seeds))


def play(job):
    """경기 한 판. 병렬 실행을 위해 직렬화 가능한 값만 주고받는다."""
    seed, bot_y, bot_k, max_turns, replay_path, speed = job
    first_ms, turn_ms = limits(speed)
    config = load_config()
    config["first_turn_timeout_ms"] = first_ms
    specs = {"Y": bot_y, "K": bot_k}
    bots = {}
    try:
        for team, spec in specs.items():
            slow = speed["factor"] if speed["server"] and not spec.emulated else None
            bots[team] = TimedBot(spec.command, config, slow)
        replay, result = run_match(seed, config, bots["Y"], bots["K"],
                                   turn_timeout_ms=turn_ms, max_turns=max_turns,
                                   names={"Y": bot_y.label, "K": bot_k.label})
    finally:
        for bot in bots.values():
            bot.close()
    if replay_path:
        replay_path.parent.mkdir(parents=True, exist_ok=True)
        replay_path.write_text(json.dumps(replay, ensure_ascii=False), encoding="utf-8")
    diagnostics = {}
    for team, bot in bots.items():
        usage = bot.usage.snapshot()
        diagnostics[team] = {"issues": bot.issues, "warnings": usage["warnings"],
                             "first_turn_ms": round(bot.first_turn_ms, 2),
                             "max_response_ms": round(bot.max_turn_ms, 2)}
    return {"seed": seed, "Y": bot_y.label, "K": bot_k.label, "result": result,
            "diagnostics": diagnostics, "replay": str(replay_path) if replay_path else None}


def limits(speed):
    """(첫 턴, 이후 턴) 제한 ms. --server면 서버 고정 지연만큼 줄인다."""
    cut = SERVER_OVERHEAD_MS if speed["server"] else 0
    return first_turn_timeout_ms() - cut, turn_timeout_ms() - cut


def describe(record):
    r = record["result"]
    y, k = r["score"]["Y"], r["score"]["K"]
    if r["winner"] == "DRAW":
        head = "무승부"
    else:
        head = f"{TEAM_KO[r['winner']]}({record[r['winner']]}) 승"
    how = {"instant": f"{r['turns']}턴 즉시 승리", "score": "160턴 점수 판정",
           "occupation_turns": "160턴 점수 동점, 누적 점령-턴 판정",
           "units": "160턴 점수·점령-턴 동점, 생존 병력 판정",
           "draw": "160턴 완전 동률"}.get(r["reason"], r["reason"])
    if r["reason"] == "forfeit":
        loser = r["forfeit"]["team"]
        how = f"{r['turns']}턴 {TEAM_KO.get(loser, loser)} 몰수패 ({r['forfeit']['cause']})"
    elif r["reason"] == "score" and r["turns"] != 160:
        how = f"{r['turns']}턴 점수 판정"
    d = record["diagnostics"]
    timing = (f"응답 최대 Y {d['Y']['max_response_ms']:.0f}ms / K {d['K']['max_response_ms']:.0f}ms"
              f" (첫 턴 {d['Y']['first_turn_ms']:.0f} / {d['K']['first_turn_ms']:.0f}ms)")
    return f"{head:<16} {y:>2}:{k:<2}  {how}  · {timing}"


def print_issues(record, limit=3):
    for team in ("Y", "K"):
        d = record["diagnostics"][team]
        for issue in d["issues"][:limit]:
            print(f"      ! {TEAM_KO[team]}({record[team]}) {issue['turn']}턴 "
                  f"'{issue['line']}': {issue['issue']}")
        if len(d["issues"]) > limit:
            print(f"      ! {TEAM_KO[team]}({record[team]}) 외 {len(d['issues']) - limit}건")
        for warning in d["warnings"]:
            print(f"      ! {TEAM_KO[team]}({record[team]}) 출력 경고: {warning}")


def summarize(records, first, second):
    """진영과 관계없이 명령줄에 적은 두 봇 기준으로 합산한다."""
    table = {first: {"W": 0, "D": 0, "L": 0, "margin": 0}, second: {"W": 0, "D": 0, "L": 0, "margin": 0}}
    if first == second:
        return None
    for rec in records:
        r = rec["result"]
        for team, other in (("Y", "K"), ("K", "Y")):
            row = table[rec[team]]
            row["margin"] += r["score"][team] - r["score"][other]
            row["W" if r["winner"] == team else "D" if r["winner"] == "DRAW" else "L"] += 1
    return table


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("bot_y", nargs="?", help="연세(Y) 봇: 별칭 또는 경로")
    parser.add_argument("bot_k", nargs="?", help="고려(K) 봇: 별칭 또는 경로")
    parser.add_argument("--seeds", nargs="+", default=["0"], metavar="S",
                        help="맵 시드. 여러 개나 범위 가능 (예: 0 7 42, 0-9). 기본 0")
    parser.add_argument("--swap", action="store_true",
                        help="시드마다 진영을 바꾼 경기도 추가 (공정한 비교용)")
    parser.add_argument("--replay", type=Path, metavar="DIR",
                        help="리플레이 JSON을 저장할 폴더")
    parser.add_argument("--json", type=Path, metavar="FILE", help="전체 결과를 JSON으로 저장")
    parser.add_argument("--max-turns", type=int, help="테스트용 턴 상한 (기본: 공식 160턴)")
    parser.add_argument("-j", "--jobs", type=int, default=1,
                        help="동시에 돌릴 경기 수. 늘리면 빠르지만 응답 시간이 부풀 수 있음 (기본 1)")
    parser.add_argument("--server", action="store_true",
                        help=f"서버 속도 흉내: 봇을 CPU 제한으로 {SERVER_FACTOR}배 느리게, "
                             f"제한 시간에서 {SERVER_OVERHEAD_MS}ms를 뺌")
    parser.add_argument("--server-factor", type=float, metavar="F",
                        help=f"--server의 느리게 할 배수 (기본 {SERVER_FACTOR}). 지정하면 --server도 켜짐")
    parser.add_argument("--a4-emulate", action="store_true",
                        help="a7 계열 C++ 봇은 CPU 제한 대신 봇 내장 서버 흉내(srv_work)로 실행. 결정적")
    parser.add_argument("--compiler", default="c++", help="C++20 컴파일러 (기본 c++)")
    parser.add_argument("--list", action="store_true", help="봇 별칭 목록")
    args = parser.parse_args(argv)

    if args.list:
        print("봇 별칭 (경로 대신 쓸 수 있음)")
        for name, (path, label) in ALIASES.items():
            print(f"  {name:<8} {label:<20} {path.relative_to(ROOT)}")
        print("\n그 외: .py 파일, .cpp 파일, submission.json이 있는 폴더, 제출 .zip")
        return 0
    if not (args.bot_y and args.bot_k):
        parser.error("연세 봇과 고려 봇을 순서대로 지정하세요. 예: battle.py codex lv2")
    if args.max_turns is not None and args.max_turns <= 0:
        parser.error("--max-turns는 양의 정수여야 합니다")
    try:
        seeds = parse_seeds(args.seeds)
    except ValueError:
        parser.error("--seeds는 정수 또는 '시작-끝' 범위로 적으세요")
    if args.server_factor is not None and args.server_factor < 1:
        parser.error("--server-factor는 1 이상이어야 합니다")
    speed = {"server": args.server or args.server_factor is not None,
             "factor": args.server_factor or SERVER_FACTOR}
    if speed["server"] and not hasattr(signal, "SIGSTOP"):
        parser.error("--server는 macOS·Linux에서만 쓸 수 있습니다 (SIGSTOP 필요)")

    with tempfile.TemporaryDirectory(prefix="battle-") as workdir:
        try:
            first = resolve(args.bot_y, args.compiler, workdir)
            second = resolve(args.bot_k, args.compiler, workdir)
        except BotError as exc:
            print(f"오류: {exc}", file=sys.stderr)
            return 2
        if first.label == second.label and args.bot_y != args.bot_k:
            second = replace(second, label=second.label + "#2")
        if args.a4_emulate:
            first, second = (
                replace(b, command=f"A4_SPEC={shlex.quote(b.a4_emu)} {b.command}", emulated=True)
                if b.a4_emu else b for b in (first, second))
        jobs = []
        for seed in seeds:
            pairs = [(first, second)] + ([(second, first)] if args.swap else [])
            for y, k in pairs:
                path = None
                if args.replay:
                    safe = lambda s: "".join(c if c.isalnum() or c in "-_" else "_" for c in s)
                    path = args.replay / f"s{seed}_{safe(y.label)}-vs-{safe(k.label)}.json"
                jobs.append((seed, y, k, args.max_turns, path, speed))

        first_ms, turn_ms = limits(speed)
        print(f"공식 엔진 대전 {len(jobs)}경기 · 시간 제한 첫 턴 {first_ms}ms, 이후 {turn_ms}ms")
        for bot in dict.fromkeys((first, second)):
            if bot.emulated:
                print(f"  {bot.label}: 봇 내장 서버 흉내 ({bot.a4_emu.split('&', 3)[3]})")
            elif speed["server"]:
                print(f"  {bot.label}: CPU 제한으로 {speed['factor']:g}배 느리게")
            elif args.a4_emulate:
                print(f"  {bot.label}: 내장 서버 흉내 미지원, 로컬 속도로 실행")
        if speed["server"]:
            print(f"  제한 시간에서 서버 고정 지연 {SERVER_OVERHEAD_MS}ms를 뺐습니다")
        records = []
        width = len(str(len(jobs)))

        def report(i, record):
            print(f"[{i:>{width}}/{len(jobs)}] 시드 {record['seed']:<4} "
                  f"연세 {record['Y']} vs 고려 {record['K']}")
            print(f"    → {describe(record)}", flush=True)
            print_issues(record)

        if args.jobs > 1:
            with ProcessPoolExecutor(max_workers=args.jobs) as pool:
                for i, record in enumerate(pool.map(play, jobs), 1):
                    records.append(record)
                    report(i, record)
        else:
            for i, job in enumerate(jobs, 1):
                record = play(job)
                records.append(record)
                report(i, record)

    table = summarize(records, first.label, second.label)
    if len(records) > 1 and table:
        print(f"\n요약 ({len(records)}경기, 진영 합산)")
        for label, row in table.items():
            print(f"  {label:<14} {row['W']}승 {row['D']}무 {row['L']}패 · "
                  f"평균 점수차 {row['margin'] / len(records):+.1f}")
    problems = sum(len(r["diagnostics"][t]["issues"]) + len(r["diagnostics"][t]["warnings"])
                   for r in records for t in ("Y", "K"))
    forfeits = sum(r["result"]["reason"] == "forfeit" for r in records)
    slowest = max(r["diagnostics"][t]["max_response_ms"] for r in records for t in ("Y", "K"))
    slowest_first = max(r["diagnostics"][t]["first_turn_ms"] for r in records for t in ("Y", "K"))
    print(f"\n진단: 몰수 {forfeits}경기 · 명령/출력 문제 {problems}건 · "
          f"최대 응답 {slowest:.0f}ms (제한 {turn_ms}) · "
          f"첫 턴 최대 {slowest_first:.0f}ms (제한 {first_ms})")
    if any(b.emulated for b in (first, second)):
        print("  내장 흉내 봇은 결정만 서버처럼 하고 로컬 속도로 돌아서, 응답 시간은 서버 값이 아닙니다. "
              "시간 초과 확인은 --server로 하세요")
    if args.replay:
        print(f"리플레이: {args.replay.resolve()}")
        print("  → site/index.html 리플레이 섹션의 '폴더 열기'로 이 폴더를 고르면 재생할 수 있습니다")
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        settings = {"server": speed["server"], "server_factor": speed["factor"],
                    "a4_emulate": args.a4_emulate, "first_turn_limit_ms": first_ms,
                    "turn_limit_ms": turn_ms}
        args.json.write_text(json.dumps({"settings": settings, "summary": table, "matches": records},
                                        ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"JSON: {args.json.resolve()}")
    return 1 if forfeits else 0


if __name__ == "__main__":
    raise SystemExit(main())
