# Yonsei–Korea AI Hackathon 2026: Flag Battle

A bot for a one-on-one strategy game in which players command units on a 15×15 grid to capture buildings. Built by the AIKU team from Korea University (ranked matches held 2026-09-27 to 10-01).

- **Result:** 6th of 104 teams
- **Final submission:** `final/` (team version a12, C++20)
- **Full strategy and development process:** `docs/2026 연고전 AI 해커톤 보고서_AIKU.pdf` (report, in Korean)
- **Claude series log:** [`docs/claude_series_history.md`](docs/claude_series_history.md) (submission → problems seen in replays → fixes)

## Core strategy

1. Combat units of equal number eliminate each other, so the game is decided by production. The bot therefore takes and holds the Engineering Hall first, which cuts the cost of a combat unit from 3 to 2, and the Student Union, which gives +2 resources per turn.
2. Each turn, rules produce a base set of commands. Up to 42 candidate variations of it are simulated eight turns ahead against two predicted opponent behaviors, and the candidate with the best worst-case outcome is chosen.
3. Values such as building weights and the cap on flag carriers were set by automated search (CEM + PSRO).

## Development

| Version | Change | Result |
|---|---|---|
| a1 | Flag carriers move only to cells that are safe whatever the opponent does | 7–0 in the first ranked round (5th of 104 teams) |
| a2, a3 | Automated parameter search; avoid cells where units get trapped | Win-point rate +14.0 and +5.4 points |
| a4, a5 | Search that plays a few turns ahead; switch to C++ | +13.4 and +6.0 points |
| a7 | Search pruning; choose 2 of 8 opponent models | +15.8 points |
| claude5 | Fewer flag carriers, per-map first-turn route planning, late-game guards | 2nd in ranked round |
| a8 | Defenders turned into mobile forces | Beat claude5 77% of the time; 7th in ranked round |
| claude6 | Escorts for flag carriers; encircling enemy flag carriers | 3rd in ranked round |
| claude7+ | a11 + a permanent guard on the Student Union, 0.165 s compute per turn | 4th in ranked round |
| **a12 (final)** | a11 + watch on the home Engineering Hall, 0.15 s compute per turn | Chosen as final for its larger timeout margin |
| claude8 | a12 + a permanent guard on the Student Union | About even with a12; not adopted |

a11 is a10 plus claude5's first-turn route planning; a10 includes claude6's escorts and encirclement. `codex_bot` to `codex_bot5` are Python bots tried separately early on.

## Folder structure

```text
├── final/              Final submitted code (unzipped team/test_submission_a12.zip)
├── docs/               Report, Claude series log
├── out/                Our own bots: claude1–8, codex_bot–5, mikki1 (decoy experiment), competition samples
│   └── make_noenv.py   Builds the submission ZIP
├── team/               Team submissions a1–a12, practice opponent bots (sim_*, allin/), analysis notes
├── real_replay/        Replays from actual ranked matches (opponent_monthday_am/pm.json)
├── dev_tools/          Engine and starter kit provided by the organizers + our match tool battle.py
└── site/               Page explaining the rules and strategy (index.html, in Korean)
```

The game rules are in `dev_tools/docs/rulebook.md` (in Korean, as provided by the organizers). The original captures of the rules (`rules/`) show login information, so they are not in this repository.

## Match CLI

Run from this folder. Bots are given in the order Yonsei (Y) bot, then Korea (K) bot.

```bash
python3 dev_tools/battle.py final claude8                  # final bot vs claude8, one game
python3 dev_tools/battle.py codex lv2                      # one game on the seed-0 map
python3 dev_tools/battle.py codex lv2 --seeds 0-9 --swap   # 10 maps × swapped sides = 20 games
python3 dev_tools/battle.py out/codex_bot/koyeon-bot.zip cpp --replay out/replays
python3 dev_tools/battle.py --list                         # list bot aliases
```

Bots are given by alias or path. The main aliases are below; `--list` shows them all.

| Alias | Target |
| --- | --- |
| `codex` | `out/codex_bot` (Codex bot) |
| `codex2` – `codex5` | `out/codex_bot2` – `out/codex_bot5` |
| `claude1` – `claude8` | `out/claude1` – `out/claude8` (C++ from claude2 on) |
| `mikki1` | `out/mikki1` (claude4 + scout decoy, experimental) |
| `a1` – `a6`, `a8` – `a12` | `team/test_submission_a1.zip` – `a12.zip` (C++ from a5 on) |
| `a7` | `team/test_submission_a7_safe.zip` |
| `a7s` | `team/test_submission_a7.zip` (the version actually submitted) |
| `simb`, `simc`, `simg`, `simh` | `team/sim_wrush_b.zip`, `_c.zip`, `_g.zip`, `_h.zip` (imitation bots) |
| `eonho` | `team/v2_squads_20260927_160201.zip` |
| `eonho8` | `team/v8_garrison_20260928_004948.zip` |
| `py` | `out/py_sample/main.py` |
| `cpp` | `out/cpp_sample` (compiled automatically) |
| `lv1`, `lv2` | Official Python examples |
| `lv1-cpp`, `lv2-cpp` | Official C++ examples |

A path can be a `.py` file, a `.cpp` file, a folder with `submission.json`, or a submission `.zip`. ZIPs pass the official format check, then are unpacked and run. C++ is compiled as C++20 and cached in `dev_tools/.build/`.

| Option | Meaning |
| --- | --- |
| `--seeds 0 7 42`, `--seeds 0-9` | Map seeds; default 0 |
| `--swap` | Also play each seed with sides swapped |
| `--replay DIR` | Save replay JSON |
| `--json FILE` | Save all results |
| `--max-turns N` | Turn cap, for testing |
| `-j N` | Run N games at once; faster, but response-time measurements may be inflated |
| `--server` | Emulate server speed: slows bots 10.9× with a CPU limit and lowers the time limits to 283 ms / 2983 ms |
| `--server-factor F` | Change the `--server` multiplier (default 10.9) |
| `--a4-emulate` | Run a7-family C++ bots (`a7`, `a7s`, `claude3`–`5`, `mikki1`, `sim*`) with their built-in server emulation; deterministic |

The server speed values come from the 9/29 server-replay calibration written in `a7`'s `budget.hpp` (server response ms ≈ 17 + 10.9 × local ms, on an M4 Max). `--server` reads the CPU time each bot actually used to set the pause time, so it can slow down further if other work is using a lot of CPU. The server's memory isolation is not reproduced.

The same time limits as the competition (3000 ms on the first turn, 300 ms after) and the forfeit rules apply. Malformed command lines that the engine silently ignores, and output over the size limit, are found with the official checking tool and flagged for each game. The server's memory and CPU isolation are not reproduced. The easy, medium and hard bots on the competition site were not released, so they cannot be used locally.

## Other commands

```bash
# Codex bot strategy tests (11)
python3 -m unittest discover -s dev_tools/tests -v

# Build and check a submission ZIP
python3 dev_tools/bots/dist/starter/make_submission.py --source out/codex_bot --output out/codex_bot/koyeon-bot.zip
python3 dev_tools/bots/dist/starter/run_tests.py --zip out/codex_bot/koyeon-bot.zip
```

Code comments, notes and logs inside `team/`, `out/` and `dev_tools/`, and the submitted code in `final/`, are kept as they were during the competition, so some are in Korean.
