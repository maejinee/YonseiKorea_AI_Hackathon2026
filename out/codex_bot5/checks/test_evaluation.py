"""Meaningful invariants for economic/terminal evaluation (official map fixtures)."""
from copy import copy, deepcopy
from pathlib import Path
import sys
from time import perf_counter
import unittest

BOT = Path(__file__).resolve().parents[1]
ROOT = BOT.parents[1]
sys.path[:0] = [str(BOT), str(ROOT/'dev_tools')]
from evaluation import evaluate, building_metrics, terminal_value
from world import Board
from protocol import parse_init, parse_turn
from engine.config import load_config
from mapgen import generate, to_state
from runner.protocol import serialize_init, serialize_turn


def fixture(seed=21):
    actual = to_state(generate(seed, load_config()))
    init = parse_init(serialize_init(actual, 'Y').splitlines()[:-1])
    board = Board(init)
    view = parse_turn(serialize_turn(actual, 'Y', 1).splitlines()[:-1], init)
    return board, board.observe(view)


class EvaluationTests(unittest.TestCase):
    def test_team_exchange_negates_utility(self):
        board, state = fixture()
        state.turn = 53
        state.owner = [i % 3-1 for i in range(len(board.pos))]
        state.resources = [17, 9]
        state.occupation = [300, 420]
        for t in (0, 1):
            for k in range(3):
                for i, p in enumerate(board.cells[::13]):
                    state.units[t][k][p] = (i+2*t+k) % 5
        exchanged_board = copy(board)
        exchanged_board.base = board.base[::-1]
        exchanged = deepcopy(state)
        exchanged.owner = [1-o if o >= 0 else -1 for o in state.owner]
        exchanged.resources = state.resources[::-1]
        exchanged.units = state.units[::-1]
        exchanged.occupation = state.occupation[::-1]
        exchanged.claimed = state.claimed[::-1]
        self.assertAlmostEqual(evaluate(board, state), -evaluate(exchanged_board, exchanged))

    def test_imminent_overrun_reduces_hold_and_economic_value(self):
        board, safe = fixture()
        i = board.types.index('ENG')
        p = board.pos[i]
        safe.turn = 40
        safe.owner[i] = 0
        safe.units[0][1][p] = 1
        threatened = deepcopy(safe)
        threatened.units[1][0][board.adj[p][0]] = 40
        a = building_metrics(board, safe, 0)[i]
        b = building_metrics(board, threatened, 0)[i]
        self.assertGreater(a['hold_turns'], b['hold_turns']+4)
        self.assertGreater(a['economy_value'], b['economy_value'])
        defended = deepcopy(threatened)
        defended.units[0][0][p] = 50
        self.assertGreater(building_metrics(board, defended, 0)[i]['hold_turns'], b['hold_turns'])

    def test_second_eng_does_not_double_discount(self):
        board, one = fixture()
        indexes = [i for i, kind in enumerate(board.types) if kind == 'ENG']
        one.turn = 50
        one.owner[indexes[0]] = 0
        for i in indexes:
            one.units[0][0][board.pos[i]] = 100
        two = deepcopy(one)
        two.owner[indexes[1]] = 0
        a = building_metrics(board, one, 0)[indexes[0]]['economy_value']
        b = sum(building_metrics(board, two, 0)[i]['economy_value'] for i in indexes)
        self.assertAlmostEqual(a, b)

    def test_economy_fades_and_flags_have_diminishing_value(self):
        board, early = fixture()
        i = board.types.index('HALL')
        early.owner[i] = 0
        late = deepcopy(early)
        late.turn = 159
        self.assertGreater(building_metrics(board, early, 0)[i]['economy_value'],
                           3*building_metrics(board, late, 0)[i]['economy_value'])
        one, two, seven, eight = [deepcopy(early) for _ in range(4)]
        for n, state in ((1, one), (2, two), (7, seven), (8, eight)):
            state.units[0][1][board.base[0]] = n
        self.assertGreater(evaluate(board, two)-evaluate(board, one),
                           evaluate(board, eight)-evaluate(board, seven))

    def test_terminal_is_lexicographic_and_excludes_resources(self):
        board, state = fixture()
        state.turn = 161
        state.resources = [40, 0]
        self.assertEqual(terminal_value(board, state), 0)
        unit_win = deepcopy(state)
        unit_win.units[0][2][board.base[0]] = 1
        occupation_win = deepcopy(state)
        occupation_win.occupation = [0.5, 0]
        occupation_win.units[1][0][board.base[1]] = 3000
        score_win = deepcopy(state)
        score_win.owner[0] = 0
        score_win.occupation = [0, 10000]
        score_win.units[1][0][board.base[1]] = 3000
        self.assertGreater(terminal_value(board, occupation_win), terminal_value(board, unit_win))
        self.assertGreater(terminal_value(board, score_win), terminal_value(board, occupation_win))
        self.assertGreater(terminal_value(board, unit_win), 10000)
        instant = deepcopy(score_win)
        instant.winner = 0
        self.assertGreater(terminal_value(board, instant), terminal_value(board, score_win))

    def test_evaluation_does_not_mutate_state(self):
        board, state = fixture()
        before = deepcopy(state)
        evaluate(board, state)
        building_metrics(board, state, 0)
        self.assertEqual(before, state)


def benchmark():
    board, base = fixture()
    base.turn = 70
    base.owner = [i % 3-1 for i in range(len(board.pos))]
    for t in (0, 1):
        for i, p in enumerate(board.cells[::5]):
            base.units[t][0][p] = (i+2*t) % 10
        for p in board.cells[::35]:
            base.units[t][1][p] = 1
    states = [deepcopy(base) for _ in range(200)]
    start = perf_counter()
    for state in states:
        evaluate(board, state)
    elapsed = 1000*(perf_counter()-start)/len(states)
    print('uncached dense-state evaluate mean: %.3f ms' % elapsed)


if __name__ == '__main__':
    if '--benchmark' in sys.argv:
        benchmark()
    else:
        unittest.main()
