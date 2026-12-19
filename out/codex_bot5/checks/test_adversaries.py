"""Adversarial public-rule fixtures independent of strategic opponent identities."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT / "dev_tools")]
from world import Board
from protocol import parse_init, parse_turn
from engine.config import load_config
from engine.state import Building, new_game
from engine.pipeline import run_turn, step_reveal
from runner.protocol import serialize_init, serialize_turn, parse_commands


def model(actual):
    init = parse_init(serialize_init(actual, "Y").splitlines()[:-1])
    board = Board(init)
    view = parse_turn(serialize_turn(actual, "Y", actual.turn + 1).splitlines()[:-1], init)
    return board, board.observe(view)


def fixture():
    # Rotation symmetric fixture, including a building visible from only the
    # intermediate MOVE2 cell (5,4), but neither endpoint (4,4) or (5,5).
    pairs = [(7, 2, "ENG", 4), (4, 6, "HALL", 1), (2, 10, "HOSPITAL", 2),
             (7, 6, "DEPOT", 4)]
    buildings = [Building(0, 7, 7, "PLAZA", 3)]
    for x, y, kind, score in pairs:
        buildings.extend([Building(len(buildings), x, y, kind, score),
                          Building(len(buildings) + 1, 14 - x, 14 - y, kind, score)])
    state = new_game(load_config(), buildings=buildings)
    # Standard map generation publicly reveals the fixed-value central plaza.
    for team in ("Y", "K"):
        state.revealed[team].add(0)
    return state


class AdversarialRuleTests(unittest.TestCase):
    def assert_transition(self, actual, commands_y=(), commands_k=()):
        board, state = model(actual)
        before = deepcopy((state, board.scores, board.known))
        actions = [board.decode(state, t, commands) for t, commands in enumerate((commands_y, commands_k))]
        predicted = board.step(state, *actions)
        result, _ = run_turn(actual, parse_commands(list(commands_y)), parse_commands(list(commands_k)))
        self.assertEqual((state, board.scores, board.known), before, "Simulation mutated observation knowledge.")
        self.assertEqual(predicted.resources, [result.resources[t] for t in ("Y", "K")])
        for i, b in enumerate(board.buildings):
            real = result.buildings[b["id"]]
            self.assertEqual(predicted.owner[i], -1 if real.owner == "N" else int(real.owner == "K"))
            self.assertEqual(predicted.stage[i], real.stage)
        for t, team in enumerate(("Y", "K")):
            for k, kind in enumerate(("W", "F", "S")):
                for p in board.cells:
                    self.assertEqual(predicted.units[t][k][p], result.get_unit(*board.xy[p], team, kind))
            disclosed = {board.pos[board.ids[i]] for i in result.revealed[team]}
            self.assertEqual(predicted.disclosed[t], disclosed)
            self.assertTrue(disclosed <= predicted.known[t])
        return board, predicted, result

    def test_scout_two_step_uses_endpoint_not_intermediate_combat_or_information(self):
        actual = fixture()
        actual.add_unit(4, 4, "Y", "S", 1)
        actual.add_unit(5, 4, "K", "W", 3)
        step_reveal(actual)
        board, state, official = self.assert_transition(actual, ["MOVE2 4 4 S 1 R D"])
        self.assertEqual(state.units[0][2][5 + 5 * 15], 1)
        self.assertNotIn(7 + 2 * 15, state.disclosed[0])
        self.assertIn(7 + 6 * 15, state.disclosed[0])
        self.assertNotIn(1, official.revealed["Y"])

    def test_scout_killed_at_endpoint_does_not_reveal(self):
        actual = fixture()
        actual.add_unit(4, 4, "Y", "S", 1)
        actual.add_unit(5, 5, "K", "W", 1)
        step_reveal(actual)
        board, state, official = self.assert_transition(actual, ["MOVE2 4 4 S 1 R D"])
        self.assertEqual(sum(state.units[0][2]), 0)
        self.assertNotIn(7 + 6 * 15, state.disclosed[0])

    def test_information_footprint_never_invents_unseen_score_values(self):
        actual = fixture()
        actual.add_unit(4, 4, "Y", "S", 1)
        step_reveal(actual)
        board, observed = model(actual)
        scores = board.scores[:]
        self.assertNotIn(7 + 2 * 15, board.known)
        state = board.step(observed, board.decode(observed, 0, ["MOVE2 4 4 S 1 R R"]),
                           board.decode(observed, 1, []))
        self.assertIn(7 + 2 * 15, state.known[0])
        self.assertEqual(board.scores, scores)
        self.assertNotIn(7 + 2 * 15, board.known)
        self.assertNotEqual(board.scores[board.ids[1]], actual.buildings[1].score)

    def test_move2_rejects_warriors_and_obstacle_midpoint_and_chaining(self):
        actual = fixture()
        actual.add_unit(4, 4, "Y", "W", 2)
        actual.add_unit(4, 4, "Y", "S", 1)
        actual.terrain[4][5] = "#"
        step_reveal(actual)
        _, state, _ = self.assert_transition(actual, ["MOVE2 4 4 W 2 D D", "MOVE2 4 4 S 1 R R"])
        self.assertEqual(state.units[0][0][4 + 4 * 15], 2)
        self.assertEqual(state.units[0][2][4 + 4 * 15], 1)
        actual.terrain[4][5] = "."
        _, state, _ = self.assert_transition(actual, ["MOVE2 4 4 S 1 R D", "MOVE 5 5 S 1 R"])
        self.assertEqual(state.units[0][2][5 + 5 * 15], 1)

    def test_empty_enemy_building_needs_flag_and_two_capture_steps(self):
        actual = fixture()
        b = actual.buildings[3]
        b.owner, b.stage = "K", 2
        actual.add_unit(b.x, b.y, "Y", "W", 3)
        step_reveal(actual)
        _, _, still_enemy = self.assert_transition(actual)
        self.assertEqual(still_enemy.buildings[b.id].owner, "K")
        actual.add_unit(b.x, b.y, "Y", "F", 1)
        _, _, neutralized = self.assert_transition(actual)
        self.assertEqual(neutralized.buildings[b.id].owner, "N")
        _, _, captured = self.assert_transition(neutralized)
        self.assertEqual(captured.buildings[b.id].owner, "Y")

    def test_killing_resident_enemy_flag_allows_same_turn_capture(self):
        actual = fixture()
        b = actual.buildings[3]
        b.owner, b.stage = "K", 2
        actual.add_unit(b.x, b.y, "K", "F", 1)
        actual.add_unit(b.x, b.y, "Y", "W", 2)
        actual.add_unit(b.x, b.y, "Y", "F", 1)
        step_reveal(actual)
        _, _, captured = self.assert_transition(actual)
        self.assertEqual(captured.buildings[b.id].owner, "Y")
        self.assertEqual(captured.get_unit(b.x, b.y, "K", "F"), 0)


if __name__ == "__main__":
    unittest.main()
