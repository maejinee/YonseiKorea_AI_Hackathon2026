# 2026 연고전 AI 해커톤: 깃발 대항전

15×15 격자에서 유닛 명령을 내려 건물을 점령하는 1대1 전략 게임의 봇입니다. 고려대 AIKU 팀이 만들었습니다 (순위전 2026-09-27 ~ 10-01).

- **결과:** 최종 6위
- **최종 제출:** `final/` (팀 a12, C++20)
- **전체 전략과 개발 과정:** `docs/2026 연고전 AI 해커톤 보고서_AIKU.pdf`
- **Claude 시리즈 기록:** `docs/claude_series_history.md` (제출 → 리플레이에서 본 문제 → 해결)

## 핵심 전략

1. 전투병은 같은 수끼리 함께 사라지므로, 승부는 생산량에서 갈린다. 그래서 전투병 비용을 3에서 2로 낮추는 공학관과 턴당 자원 +2를 주는 학생회관을 먼저 차지하고 지킨다.
2. 매 턴 규칙으로 기본 명령을 만들고, 이를 바꾼 후보 최대 42개를 상대의 예상 행동 2가지에 대해 8턴 앞까지 시뮬레이션한다. 나쁜 쪽 결과가 가장 좋은 후보를 고른다.
3. 건물 가치나 깃발병 상한 같은 수치는 자동 탐색(CEM + PSRO)으로 정했다.

## 발전 과정

| 버전 | 바뀐 점 | 결과 |
|---|---|---|
| a1 | 적이 어떻게 움직여도 안전한 칸으로만 깃발병 이동 | 첫 순위전 7전 7승 (104팀 중 5위) |
| a2, a3 | 수치 자동 탐색, 갇힐 칸 회피 | 승점률 +14.0%p, +5.4%p |
| a4, a5 | 몇 턴 앞을 미리 진행해 보는 탐색, C++ 전환 | +13.4%p, +6.0%p |
| a7 | 탐색 가지치기, 상대 모델 8종 중 2개 선택 | +15.8%p |
| claude5 | 깃발병 수 축소, 맵별 첫 턴 경로 계획, 막판 경비 | 순위전 2위 |
| a8 | 수비병을 기동 병력으로 전환 | claude5에게 77% 승, 순위전 7위 |
| claude6 | 깃발병 호위, 적 깃발병 포위 | 순위전 3위 |
| claude7+ | a11 + 학생회관 상시 경비, 계산 시간 0.165초 | 순위전 4위 |
| **a12 (최종)** | a11 + 본진 공학관 경계, 계산 시간 0.15초 | 시간 초과 여유가 커서 최종 선택 |
| claude8 | a12 + 학생회관 상시 경비 | a12와 거의 동률, 미채택 |

a11은 a10에 claude5의 첫 턴 경로 계획을 더한 버전이다. a10에는 claude6의 호위와 포위가 들어 있다. `codex_bot` ~ `codex_bot5`는 초반에 따로 시도한 Python 봇이다.

## 폴더 구조

```text
├── final/              최종 제출 코드 (team/test_submission_a12.zip을 푼 것)
├── docs/               보고서, Claude 시리즈 기록
├── out/                직접 만든 봇: claude1~8, codex_bot~5, mikki1(미끼 실험), 대회 샘플
│   └── make_noenv.py   제출용 ZIP 빌드
├── team/               팀 제출본 a1~a12, 연습 상대 봇(sim_*, allin/), 분석 메모
├── real_replay/        실제 순위전 리플레이 (상대팀_월일_오전·오후.json)
├── dev_tools/          대회 제공 엔진·스타터 킷 + 자체 대전 도구 battle.py
└── site/               규칙·전략 설명 페이지 (index.html)
```

게임 규칙은 `dev_tools/docs/rulebook.md`에 있습니다. 규칙 원본 캡처(`rules/`)에는 로그인 정보가 찍혀 있어 레포에 올리지 않습니다.

## 대전 CLI

이 폴더에서 실행합니다. 연세(Y) 봇, 고려(K) 봇 순서로 적습니다.

```bash
python3 dev_tools/battle.py final claude8                  # 최종 봇 vs claude8 한 판
python3 dev_tools/battle.py codex lv2                      # 시드 0 맵에서 한 판
python3 dev_tools/battle.py codex lv2 --seeds 0-9 --swap   # 맵 10개 × 진영 교체 = 20판
python3 dev_tools/battle.py out/codex_bot/koyeon-bot.zip cpp --replay out/replays
python3 dev_tools/battle.py --list                         # 봇 별칭 목록
```

봇은 별칭이나 경로로 지정합니다. 아래는 주요 별칭이고, 전체 목록은 `--list`로 봅니다.

| 별칭 | 대상 |
| --- | --- |
| `codex` | `out/codex_bot` (Codex 봇) |
| `codex2` ~ `codex5` | `out/codex_bot2` ~ `out/codex_bot5` |
| `claude1` ~ `claude8` | `out/claude1` ~ `out/claude8` (claude2 이후는 C++) |
| `mikki1` | `out/mikki1` (claude4 + 정찰병 미끼, 실험용) |
| `a1` ~ `a6`, `a8` ~ `a12` | `team/test_submission_a1.zip` ~ `a12.zip` (a5부터 C++) |
| `a7` | `team/test_submission_a7_safe.zip` |
| `a7s` | `team/test_submission_a7.zip` (실제 제출본) |
| `simb`, `simc`, `simg`, `simh` | `team/sim_wrush_b.zip`, `_c.zip`, `_g.zip`, `_h.zip` (흉내 봇) |
| `eonho` | `team/v2_squads_20260927_160201.zip` |
| `eonho8` | `team/v8_garrison_20260928_004948.zip` |
| `py` | `out/py_sample/main.py` |
| `cpp` | `out/cpp_sample` (자동 컴파일) |
| `lv1`, `lv2` | 공식 Python 예제 |
| `lv1-cpp`, `lv2-cpp` | 공식 C++ 예제 |

경로는 `.py` 파일, `.cpp` 파일, `submission.json`이 있는 폴더, 제출 `.zip`을 받습니다. ZIP은 공식 규격 검사를 거친 뒤 풀어서 실행합니다. C++는 C++20으로 컴파일해 `dev_tools/.build/`에 캐시합니다.

| 옵션 | 뜻 |
| --- | --- |
| `--seeds 0 7 42`, `--seeds 0-9` | 맵 시드. 기본 0 |
| `--swap` | 시드마다 진영을 바꾼 경기도 추가 |
| `--replay DIR` | 리플레이 JSON 저장 |
| `--json FILE` | 전체 결과 저장 |
| `--max-turns N` | 테스트용 턴 상한 |
| `-j N` | N경기 동시 실행. 빠르지만 응답 시간 측정이 부풀 수 있음 |
| `--server` | 서버 속도 흉내. 봇을 CPU 제한으로 10.9배 느리게 돌리고 제한 시간을 283ms / 2983ms로 줄임 |
| `--server-factor F` | `--server`의 배수 변경 (기본 10.9) |
| `--a4-emulate` | a7 계열 C++ 봇(`a7`, `a7s`, `claude3`~`5`, `mikki1`, `sim*`)은 봇 내장 서버 흉내로 실행. 결정적 |

서버 속도 값은 `a7`의 `budget.hpp`에 적힌 9/29 서버 리플레이 보정(서버 응답 ms ≈ 17 + 10.9 × 로컬 ms, M4 Max 기준)에서 가져왔습니다. `--server`는 봇이 실제로 쓴 CPU 시간을 읽어 멈추는 시간을 맞추므로 다른 작업이 CPU를 많이 쓰면 더 느려질 수 있습니다. 서버의 메모리 격리는 재현하지 않습니다.

대회와 같은 시간 제한(첫 턴 3000ms, 이후 300ms)과 몰수 규칙을 적용합니다. 엔진이 조용히 무시하는 잘못된 명령 줄과 출력량 초과도 공식 검사 도구로 찾아 경기마다 표시합니다. 서버의 메모리·CPU 격리는 재현하지 않습니다. 대회 사이트의 하·중·상 봇은 배포되지 않아 로컬에서는 쓸 수 없습니다.

## 그 밖의 명령

```bash
# Codex 봇 전략 테스트 (11개)
python3 -m unittest discover -s dev_tools/tests -v

# 제출 ZIP 만들기와 검사
python3 dev_tools/bots/dist/starter/make_submission.py --source out/codex_bot --output out/codex_bot/koyeon-bot.zip
python3 dev_tools/bots/dist/starter/run_tests.py --zip out/codex_bot/koyeon-bot.zip
```
