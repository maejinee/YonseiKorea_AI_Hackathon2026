# Claude Series Log (submission → problems seen in replays → fixes)

Submission order: a7 → claude5 → a8 → claude6 → claude7+ → claude8
All evaluation used server-speed emulation (emulating, by workload, a server about 11× slower than local). The numbers are win rates measured at the time.

---

## 1. a7 submitted (9/29, 5th place)
**Problems seen in replays**
- Lost to ACE, tAIger and 붉은산호초. All three used few flag carriers (3–5) and massed combat units (+7 combat units by turn 10).
- Many of our flag carriers died (2.4 by turn 40). We lost our Engineering Hall around turns 13–16.
- Late reversals: in the last 5 turns, plazas were lost 35 times and captured 22 times (600 games).

**Fixes → claude4, claude5**
- Flag carrier cap 4/4/4; send flag carriers into danger less often (danger_mult 0.3).
- Revived the first-turn plan search: a7 picked only the default plan in 17 of 20 games. Added 10 plans per map type and relaxed the selection rule.
- Endgame guards: guard buildings worth 2 or more points in the last 6 turns.

## 2. claude5 submitted (9/30 morning, 2nd place; 1st was tAIger)
**Problems seen in replays and measurements**
- Beat the all-in teams but lost to tAIger.
- At the same time, a8 beat claude5 77% of the time; a8 was the stronger base.

**Fixes → claude6 (first pass)**
- Ported claude5's improvements onto a8: map route planning (on the first turn, build candidates for "which buildings in which order" and evaluate them over 45 turns) and endgame guards.
- Merged the a8_perf speed optimization (same decisions, but more search on the server).
- A flag carrier cap of 4 had no effect on a8: a8 already keeps its flag carriers alive well (1.2 lost).

## 3. a8 submitted (9/30 afternoon, 7th place)
**Problems seen in replays**
- tAIger killed 9.3 of our flag carriers per game while losing only 2.5 of its own.
- Of our 101 flag carriers that died, 96 already had no cell to escape to one turn before dying.
- tAIger's method: chase a moving flag carrier from behind with 2.7× the force within a 3-cell radius and pin it against the edge.
- tAIger keeps combat units right behind its flag carriers. The escort rate of top teams in real games was 69–70%; ours was 58%.

**Fixes → claude6 (final)**
- Pack hunting (hn): when nearby forces are at least double, block an enemy flag carrier's next cell, current cell and escape routes to catch it. Against a8: 53% → 63.5%.
- Flag carrier escorts (ec): attach combat units to flag carriers that have enemies nearby. Escort rate 58% → 71%; 76% against a8.
- Built an imitation bot, simt (team/sim_tiger_hunt*.zip), to test against tAIger's play.

## 4. claude6 submitted (10/1 morning, 3rd place)
**Problems seen in replays**
- Close games with tAIger, but losses to newer teams (연세대학교인공지능학과, 야르렁파티, 하면해).
- Turns holding the Student Union in turns 0–60: 12–35 for us, 65–77 for opponents. Our Student Union was taken by a single flag carrier (plus 0–2 combat units).
- Our economic buildings sat empty on 28–42% of turns, versus 1–11% for the newer teams. The a8-family guard logic left corner buildings not exposed to the enemy completely empty.

**Fixes → claude7, claude7+**
- On the team's a11 (the version with claude6's improvements), added a minimum guard on the Student Union (ef=1): always one combat unit there. Empty turns 61% → 34%.
- Losses to a10 came from compute time (0.15 s). Between identical bots, the 0.18 s side had about a 6-point edge, so claude7+ was submitted with 0.165 s.
- The submission ZIP is built so that it does not read environment variables (out/make_noenv.py).

## 5. claude7+ submitted (10/1 afternoon, 4th place)
**Problems seen in replays**
- Lost all 5 games. Income was even, but we trailed in turns holding the Engineering Hall (뉴비입니다 8 vs 27, tAIger 17 vs 30). Without the Engineering Hall, a combat unit costs 3 instead of 2.
- More broadly, 73% of the 232 buildings we lost were empty at the time, spread across every type: supply depots, broadcasting stations, libraries and more.

**Fixes → claude8**
- Tested a general guard on all buildings (gf), which cost a lot (forces tied up guarding). Low-value buildings are better left unguarded and retaken.
- Principle: guard only the economic buildings that set income and unit cost (Student Union, Engineering Hall).
- claude8 = the team's a12 (reactive Engineering Hall guard) + minimum Student Union guard + 0.165 s.

## 6. claude8 (final candidate)
- Against 16 opponents, about 1,480 games excluding forfeits: claude8 69.8%, a12 66.9%. Equal or better against 12 opponents, with no opponent it loses to badly.
- Head to head: 52% against claude7+ (200 games); 51 wins, 3 draws, 46 losses against a12 (100 games).
- Submission file: out/claude8/claude8_noenv.zip

---

### Lessons learned
- Results vary a lot, so differences over 100–200 games are hard to trust. Recheck with 500+ games on different seeds.
- Map-type weaknesses found in one data set are mostly chance. Use different seeds for finding and for verifying.
- Running too many matches at once mixes in timeout forfeits. Run 8 games or fewer at a time, and leave forfeited games out of comparisons.
- Detailed reasoning for each bot: out/claude6/NOTES.md, out/claude7/NOTES.md, out/claude8/NOTES.md
