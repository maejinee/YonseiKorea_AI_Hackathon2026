"""Action abstraction tests: production alternatives and observation-only scouting."""
from pathlib import Path
from collections import defaultdict
import sys
import unittest

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT / "dev_tools")]
from actions import Generator, PROFILES
from scouting import information_gain, spawn_site, route, threat_map
from world import Board
from protocol import parse_init, parse_turn
from engine.config import load_config
from mapgen import generate, to_state
from runner.protocol import serialize_init, serialize_turn, parse_commands
from engine.pipeline import run_turn, step_spawn, unit_cost
from engine.commands import Spawn, Move, Move2, Tele, DIRECTIONS


def fixture(seed=1000):
    official = to_state(generate(seed, load_config()))
    init = parse_init(serialize_init(official, "Y").splitlines()[:-1])
    board = Board(init)
    state = board.observe(parse_turn(serialize_turn(official, "Y", 1).splitlines()[:-1], init))
    return official, board, state


class ActionTests(unittest.TestCase):
    def test_all_profiles_legal_over_developed_official_positions(self):
        names = list(PROFILES)
        for seed in (1000, 1001):
            official, first_board, _ = fixture(seed)
            boards = [first_board, Board(parse_init(serialize_init(official, "K").splitlines()[:-1]))]
            generators = [Generator(board) for board in boards]
            for turn in range(1, 66):
                orders = []
                for t, team in enumerate(("Y", "K")):
                    board = boards[t]
                    view = parse_turn(serialize_turn(official, team, turn).splitlines()[:-1], board.inits[t])
                    state = board.observe(view)
                    action = generators[t].get(state, t, names[(turn + t * 4) % len(names)])
                    commands = parse_commands(action.commands)
                    self.assertEqual(len(commands), len(action.commands))
                    budget = official.resources[team]
                    spawns = [c for c in commands if isinstance(c, Spawn)]
                    for c in spawns:
                        self.assertGreater(c.count, 0)
                        budget -= c.count * unit_cost(official, team, c.kind)
                        self.assertGreaterEqual(budget, 0)
                        if c.x is not None:
                            building = official.building_at(c.x, c.y)
                            self.assertIsNotNone(building)
                            self.assertEqual((building.btype, building.owner), ("HOSPITAL", team))
                    spawned = official.clone()
                    step_spawn(spawned, {team: spawns, ("K" if team == "Y" else "Y"): []})
                    pool = defaultdict(int, spawned.units)
                    teleports = 0
                    for c in commands:
                        if not isinstance(c, (Move, Move2, Tele)):
                            continue
                        key = c.x, c.y, team, c.kind
                        self.assertGreater(c.count, 0)
                        self.assertLessEqual(c.count, pool[key])
                        pool[key] -= c.count
                        if isinstance(c, Tele):
                            teleports += 1
                            self.assertEqual(teleports, 1)
                            self.assertLessEqual(c.count, 5)
                            for p in ((c.x, c.y), (c.tx, c.ty)):
                                building = official.building_at(*p)
                                self.assertIsNotNone(building)
                                self.assertEqual((building.btype, building.owner), ("STATION", team))
                        else:
                            p = c.x, c.y
                            if isinstance(c, Move2):
                                self.assertEqual(c.kind, "S")
                            for d in ((c.dir1, c.dir2) if isinstance(c, Move2) else (c.direction,)):
                                dx, dy = DIRECTIONS[d]
                                p = p[0] + dx, p[1] + dy
                                self.assertTrue(official.is_passable(*p))
                    orders.append(commands)
                official, result = run_turn(official, *orders)
                if result:
                    break

    def test_opening_production_choices_apply_in_official_engine(self):
        official, board, state = fixture()
        generator = Generator(board)
        expected = {"balanced": {"F": 2}, "opening_fw": {"F": 1, "W": 1},
                    "opening_scout": {"F": 1, "W": 1, "S": 1}}
        for name, want in expected.items():
            action = generator.get(state, 0, name)
            spawns = {c.split()[1]: int(c.split()[2]) for c in action.commands if c.startswith("SPAWN")}
            self.assertEqual(spawns, want)
            actual, _ = run_turn(official, parse_commands(action.commands), [])
            for kind, count in want.items():
                self.assertEqual(sum(n for (_, _, team, k), n in actual.units.items()
                                     if team == "Y" and k == kind), count)
            self.assertGreaterEqual(action.resource, 0)

    def test_scout_not_bought_when_all_score_pairs_known(self):
        _, board, state = fixture()
        board.known.update({p: 2 for p in board.pos})
        if hasattr(state, "known"):
            state.known[0].update(board.pos)
        self.assertIsNone(spawn_site(board, state, 0))
        action = Generator(board).get(state, 0, "opening_scout")
        self.assertFalse(any(c.startswith("SPAWN S") for c in action.commands))
        self.assertEqual(action.info_gain, 0)

    def test_scout_endpoint_avoids_possible_enemy_warrior_arrival(self):
        _, board, state = fixture()
        source = board.base[0]
        state.units[0][2][source] = 1
        # Put an enemy warrior on a nearby legal cell; a safe alternative exists.
        enemy = next(p for p in board.cells if board.dist[source][p] == 3)
        state.units[1][0][enemy] = 1
        state.resources[1] = 0
        action = board.decode(state, 0, [])
        commands, gain = route(board, state, 0, action)
        routed = board.decode(state, 0, commands)
        threats = threat_map(board, state, 0)
        endpoint = next(p for p in board.cells if routed.units[2][p])
        self.assertEqual(threats[endpoint], 0)
        self.assertGreaterEqual(gain, 0)

    def test_score_mirror_counted_once_and_mission_expiry(self):
        _, board, state = fixture()
        target = next(p for i, p in enumerate(board.pos) if board.types[i] != "PLAZA")
        mirror = board.n - 1 - target
        one = information_gain(board, state, 0, [target])
        both = information_gain(board, state, 0, [target, mirror])
        self.assertAlmostEqual(one, both)
        generator = Generator(board)
        focus = {"kind": "capture", "target": target, "until": state.turn + 3}
        action = generator.get(state, 0, "balanced", focus)
        self.assertEqual(action.mission, focus)
        focus["until"] = state.turn - 1
        action = generator.get(state, 0, "balanced", focus)
        self.assertNotEqual(action.mission, focus)


if __name__ == "__main__":
    unittest.main()
