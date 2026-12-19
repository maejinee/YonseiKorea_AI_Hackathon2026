"""공식 엔진으로 생산 비용, 이동 풀, 자체 예측기의 상태 해석을 검증한다."""
from collections import defaultdict
from copy import deepcopy
from pathlib import Path
import sys
import unittest

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT / "dev_tools")]
from main import decide
from tactics import AdaptiveBot as PlannerBot, AlphaPolicy
from simulation import advance
from protocol import parse_init, parse_turn
from engine.config import load_config
from engine.commands import Move, Move2, Spawn, Tele, DIRECTIONS
from engine.pipeline import run_turn, step_spawn, step_move, unit_cost
from engine.state import Building, new_game
from mapgen import generate, to_state
from runner.protocol import parse_commands, serialize_init, serialize_turn


def init_for(state, team):
    return parse_init(serialize_init(state, team).splitlines()[:-1])


def view_for(state, init):
    return parse_turn(serialize_turn(state, init.team, state.turn + 1).splitlines()[:-1], init)


class TestBot(unittest.TestCase):
    def validate(self, state, init, lines):
        cmds = parse_commands(lines)
        self.assertEqual(len(cmds), len(lines), "무효한 명령 형식")
        spawns = [c for c in cmds if isinstance(c, Spawn)]
        moves = [c for c in cmds if isinstance(c, (Move, Move2, Tele))]
        budget = state.resources[init.team]
        for c in spawns:
            budget -= c.count * unit_cost(state, init.team, c.kind)
            self.assertGreaterEqual(budget, 0, "생산 자원 초과")
            if c.x is not None:
                b = state.building_at(c.x, c.y)
                self.assertIsNotNone(b)
                self.assertEqual((b.btype, b.owner), ("HOSPITAL", init.team))
        after = state.clone()
        step_spawn(after, {t: spawns if t == init.team else [] for t in ("Y", "K")})
        available = defaultdict(int, after.units)
        teleports = 0
        for c in moves:
            key = c.x, c.y, init.team, c.kind
            self.assertGreater(c.count, 0)
            self.assertLessEqual(c.count, available[key], "같은 병력을 두 번 이동")
            available[key] -= c.count
            if isinstance(c, Tele):
                teleports += 1
                self.assertLessEqual(c.count, 5)
                self.assertLessEqual(teleports, 1)
                for p in ((c.x, c.y), (c.tx, c.ty)):
                    b = state.building_at(*p)
                    self.assertIsNotNone(b)
                    self.assertEqual((b.btype, b.owner), ("STATION", init.team))
            else:
                p = c.x, c.y
                dirs = (c.dir1, c.dir2) if isinstance(c, Move2) else (c.direction,)
                for d in dirs:
                    dx, dy = DIRECTIONS[d]
                    p = p[0] + dx, p[1] + dy
                    self.assertTrue(state.is_passable(*p))
        step_move(after, {t: moves if t == init.team else [] for t in ("Y", "K")})
        groups, _, left = init.planner.decode(view_for(state, init), lines, init.team)
        decoded = defaultdict(int)
        for _, p, kind, n, _ in groups:
            decoded[p[0], p[1], init.team, kind] += n
        actual = {k: n for k, n in after.units.items() if k[2] == init.team}
        self.assertEqual(dict(decoded), actual)
        self.assertEqual(left, after.resources[init.team])
        return cmds

    def test_both_sides_full_match_legality_and_prediction(self):
        for seed in (7, 2026):
            with self.subTest(seed=seed):
                state = to_state(generate(seed, load_config()))
                inits = {t: init_for(state, t) for t in ("Y", "K")}
                for _ in range(160):
                    cmds = {}
                    for team, init in inits.items():
                        lines = decide(view_for(state, init), init)
                        cmds[team] = self.validate(state, init, lines)
                    state, result = run_turn(state, cmds["Y"], cmds["K"])
                    if result is not None:
                        break

    def test_input_is_not_mutated(self):
        state = to_state(generate(19, load_config()))
        init = init_for(state, "Y")
        view = view_for(state, init)
        before = deepcopy((view.units, view.buildings, init.terrain, init.buildings))
        decide(view, init)
        self.assertEqual(before, (view.units, view.buildings, init.terrain, init.buildings))

    def test_forward_model_matches_official_engine(self):
        state = to_state(generate(14, load_config()))
        inits = {t: init_for(state, t) for t in ("Y", "K")}
        bot = PlannerBot(inits["Y"])
        policies = {t: AlphaPolicy(inits[t]) for t in inits}
        for _ in range(160):
            views = {t: view_for(state, init) for t, init in inits.items()}
            commands = {t: policies[t].decide(views[t]) for t in inits}
            claimed = {t: {(b.x, b.y) for b in state.sorted_buildings()
                           if t in state.depot_claimed.get(b.id, set())} for t in inits}
            simulated, _ = advance(views["Y"], commands["Y"], commands["K"], bot, claimed)
            state, result = run_turn(state, parse_commands(commands["Y"]), parse_commands(commands["K"]))
            actual = view_for(state, inits["Y"])
            self.assertEqual(simulated.units, actual.units)
            self.assertEqual((simulated.my_resource, simulated.opp_resource),
                             (actual.my_resource, actual.opp_resource))
            self.assertEqual([(b["owner"], b["stage"]) for b in simulated.buildings],
                             [(b["owner"], b["stage"]) for b in actual.buildings])
            if result:
                break

    def test_model_history_and_rollout_forks_are_isolated(self):
        state = to_state(generate(17, load_config()))
        init_y, init_k = init_for(state, "Y"), init_for(state, "K")
        a, b = AlphaPolicy(init_y), AlphaPolicy(init_k)
        a.decide(view_for(state, init_y))
        before = deepcopy(a.state)
        b.decide(view_for(state, init_k))
        fork = a.fork()
        fork.state["known"][999] = 10
        fork.state["claimed"].add(999)
        fork.decide(view_for(state, init_y))
        self.assertEqual(before, a.state)

    def test_unrevealed_scores_do_not_affect_output(self):
        state = to_state(generate(31, load_config()))
        altered = state.clone()
        for b in altered.buildings.values():
            if b.btype != "PLAZA":
                b.score = 4 if b.score != 4 else 1
        a, b = init_for(state, "Y"), init_for(altered, "Y")
        self.assertEqual(decide(view_for(state, a), a), decide(view_for(altered, b), b))

    def test_teleport_remainder_and_new_production_decode(self):
        state = new_game(load_config(), buildings=[
            Building(0, 2, 7, "STATION", 2, "Y", 2),
            Building(1, 8, 7, "STATION", 2, "Y", 2),
            Building(2, 0, 6, "HOSPITAL", 2, "Y", 2)],
            resources={"Y": 10, "K": 10})
        state.units = {(2, 7, "Y", "W"): 9}
        init = init_for(state, "Y")
        init.planner = PlannerBot(init)
        lines = ["SPAWN F 1 0 6", "SPAWN W 1", "TELE 2 7 W 5 8 7",
                 "MOVE 2 7 W 4 R", "MOVE 0 6 F 1 R", "MOVE 0 7 W 1 R"]
        self.validate(state, init, lines)


if __name__ == "__main__":
    unittest.main()
