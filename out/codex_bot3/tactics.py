"""Model-based online planning; no trained weights or external state access.

alpha_policy is adapted from the user-supplied test_submission_a1.zip.
legacy_tactics is the previous Codex Bot 2, used as a public-state hypothesis.
"""
from collections import defaultdict
from math import exp
from time import perf_counter

import alpha_policy
from baseline import BattleBot
from legacy_tactics import PlannerBot
from protocol import BALANCE, Init, View, move, priority
from simulation import advance, evaluate


class AlphaPolicy:
    """Separate game histories for our strategic planner and the opponent model."""
    def __init__(self, init, params=None):
        self.init = init
        self.state = {}
        self.params = dict(alpha_policy.PARAMS)
        if params:
            self.params.update(params)

    def decide(self, view):
        old_state, old_params = alpha_policy.G, alpha_policy.P
        alpha_policy.G, alpha_policy.P = self.state, self.params
        try:
            return alpha_policy.decide(view, self.init)
        finally:
            alpha_policy.G, alpha_policy.P = old_state, old_params

    def fork(self):
        result = AlphaPolicy(self.init, self.params)
        result.state = dict(self.state)
        for key in ("known", "claimed", "prev_warr", "prev_ef"):
            if key in result.state:
                result.state[key] = result.state[key].copy()
        return result


class AdaptiveBot(BattleBot):
    decode = PlannerBot.decode

    def __init__(self, init):
        super().__init__(init)
        self.mirrored = Init(init.width, init.height, init.opp, init.terrain,
                             init.buildings, init.bases)
        self.strategy = AlphaPolicy(init)
        self.models = [AlphaPolicy(self.mirrored), PlannerBot(self.mirrored)]
        self.index = {p: i for i, p in enumerate(self.cells)}
        self.neighbors = [[self.index[q] for q in self.adj[p]] for p in self.cells]
        self.size = len(self.cells)
        self.losses = [0.0, 0.0]
        self.last_predictions = None
        self.last_own = None
        self.model_weights = [0.8, 0.2]
        self.claimed = {init.team: set(), init.opp: set()}

    def select_rollout(self, view, candidates, enemy_commands, started):
        best, best_value = candidates[0], -1e100
        for commands in candidates:
            own_policy, enemy_policy = self.strategy.fork(), self.models[0].fork()
            sim, claimed = view, self.claimed
            mine, theirs = commands, enemy_commands
            value = 0.0
            for depth in range(min(4, self.remaining)):
                sim, claimed = advance(sim, mine, theirs, self, claimed)
                value = 0.15 * value + evaluate(sim, self)
                if depth < 3 and sim.turn <= BALANCE["total_turns"]:
                    mirrored = View(sim.turn, self.mirrored, sim.opp_resource,
                                    sim.my_resource, sim.units, sim.buildings)
                    theirs = enemy_policy.decide(mirrored)
                    forecast = self.arrivals(self.decode(sim, theirs, self.opp)[0])
                    own_policy.state["forecast"] = ({p[1] * 15 + p[0]: forecast[i][0]
                                                       for i, p in enumerate(self.cells)}, 0.05)
                    mine = own_policy.decide(sim)
            if value > best_value + 1e-8:
                best, best_value = commands, value
            if perf_counter() - started > 0.22:
                break
        return best

    def arrivals(self, groups, stationary=False):
        a = [[0, 0, 0] for _ in self.cells]
        for source, target, kind, n, _ in groups:
            a[self.index[source if stationary else target]][{"W": 0, "F": 1, "S": 2}[kind]] += n
        return a

    def update_models(self, view):
        if self.last_predictions is None:
            return
        actual = [[0, 0, 0] for _ in self.cells]
        for u in view.units:
            if u["team"] == self.opp:
                actual[self.index[u["x"], u["y"]]][{"W": 0, "F": 1, "S": 2}[u["kind"]]] += u["count"]
        for j, prediction in enumerate(self.last_predictions):
            error, total = 0, 1
            for i, (ew, ef, es) in enumerate(prediction):
                w = self.last_own[i][0]
                expected = (max(0, ew - w), ef if ew >= w else 0, es if ew >= w else 0)
                for k, importance in enumerate((1, 3, 1)):
                    error += importance * abs(expected[k] - actual[i][k])
                    total += importance * (expected[k] + actual[i][k])
            self.losses[j] = 0.65 * self.losses[j] + 0.35 * error / total
        likelihood = [exp(-16 * v) for v in self.losses]
        z = sum(likelihood)
        self.model_weights = [0.02 + 0.96 * v / z for v in likelihood]

    def decide(self, view):
        started = perf_counter()
        self.turn = view.turn
        self.remaining = BALANCE["total_turns"] - view.turn + 1
        self.buildings = {(b["x"], b["y"]): b for b in view.buildings}
        for p, b in self.buildings.items():
            if b["type"] == "DEPOT" and b["owner"] in self.claimed:
                self.claimed[b["owner"]].add(p)
        self.update_models(view)
        enemy_view = View(view.turn, self.mirrored, view.opp_resource,
                          view.my_resource, view.units, view.buildings)
        predictions, enemy_groups, predicted_commands = [], [], []
        for model in self.models:
            commands = model.decide(enemy_view)
            predicted_commands.append(commands)
            groups, _, _ = self.decode(view, commands, self.opp)
            enemy_groups.append(groups)
            predictions.append(self.arrivals(groups))
        likely = max(range(2), key=lambda j: self.model_weights[j])
        if self.strategy.state and self.model_weights[likely] > 0.85:
            uncertainty = min(0.4, 0.03 + 2 * self.losses[likely])
            self.strategy.state["forecast"] = ({p[1] * 15 + p[0]: predictions[likely][i][0]
                                                 for i, p in enumerate(self.cells)}, uncertainty)
        else:
            self.strategy.state.pop("forecast", None)
        seed = self.strategy.decide(view)
        plan = self.strategy.state["plan"]
        own, fixed, _ = self.decode(view, seed, self.team)
        fixed = [c for c in fixed if not c.startswith("PRIORITY")]
        groups = []
        for source, target, kind, n, locked in own:
            chunk = n if locked else (1 if kind == "F" else max(1, (n + 5) // 6))
            while n:
                take = min(n, chunk)
                groups.append([source, target, kind, take, locked])
                n -= take
        mine = self.arrivals(groups)
        most_likely = max(range(2), key=lambda j: self.model_weights[j])
        scenarios = predictions + [self.arrivals(enemy_groups[most_likely], stationary=True)]
        weights = [0.94 * w for w in self.model_weights] + [0.06]
        owned_value = [0.0] * self.size
        owners = ["N"] * self.size
        for p, b in self.buildings.items():
            i = self.index[p]
            flat = p[1] * 15 + p[0]
            owned_value[i] = 1.2 * max(plan["values"][flat], plan["keep"][flat])
            owners[i] = b["owner"]
        future = min(1.0, (self.remaining - 1) / 5.0)
        enemy_reach = [[a[i][0] + sum(a[j][0] for j in self.neighbors[i])
                        for i in range(self.size)] for a in scenarios]

        def local(i):
            w, f, s = mine[i]
            value = 0.0
            for si, enemy in enumerate(scenarios):
                ew, ef, es = enemy[i]
                alive_f = f if w >= ew else 0
                alive_ef = ef if ew >= w else 0
                v = future * (25 * (alive_f - alive_ef)
                              + 2 * ((s if w >= ew else 0) - (es if ew >= w else 0)))
                owner = old = owners[i]
                if (old == self.team and f and not alive_f) or (old == self.opp and ef and not alive_ef):
                    owner = "N"
                if alive_f and not alive_ef:
                    owner = self.team if owner == "N" else ("N" if owner == self.opp else owner)
                elif alive_ef and not alive_f:
                    owner = self.opp if owner == "N" else ("N" if owner == self.team else owner)
                sign = 1 if owner == self.team else -1 if owner == self.opp else 0
                v += owned_value[i] * sign
                if alive_f and enemy_reach[si][i] > w + sum(mine[j][0] for j in self.neighbors[i]):
                    v -= 8.0 * future
                value += weights[si] * v
            return value

        goals_by_source = defaultdict(list)
        for source, target in plan["flags"]:
            goals_by_source[(source % 15, source // 15)].append(
                None if target is None else (target % 15, target // 15))
        goals = []
        for source, target, kind, n, locked in groups:
            goal = None
            if kind == "F" and goals_by_source[source]:
                goal = goals_by_source[source].pop(0)
            goals.append(goal)
        seed_targets = [g[1] for g in groups]
        order = sorted(range(len(groups)), key=lambda j: (groups[j][2] != "W", -groups[j][3]))
        for sweep in range(3):
            for j in order:
                if perf_counter() - started > 0.20:
                    break
                source, old, kind, n, locked = groups[j]
                if locked or kind == "S":
                    continue
                k = 0 if kind == "W" else 1
                mine[self.index[old]][k] -= n
                best, best_gain = old, -1e100
                for p in [old] + [p for p in [source] + self.adj[source] if p != old]:
                    i = self.index[p]
                    before = local(i)
                    mine[i][k] += n
                    gain = local(i) - before
                    mine[i][k] -= n
                    if kind == "F" and goals[j] is not None:
                        gain += 14.0 / (self.distance(p, goals[j]) + 2.0)
                    else:
                        gain -= 1.5 * n * self.distance(p, seed_targets[j])
                    if gain > best_gain + 1e-8:
                        best, best_gain = p, gain
                mine[self.index[best]][k] += n
                groups[j][1] = best
        movements = defaultdict(int)
        for source, target, kind, n, locked in groups:
            if not locked and source != target:
                movements[source, target, kind] += n
        commands = fixed[:]
        for (source, target, kind), n in movements.items():
            commands.append(move(*source, kind, n, self.direction[source, target]))
        pr = [p for p, b in self.buildings.items() if b["owner"] != self.team and mine[self.index[p]][1]]
        pr.sort(key=lambda p: -owned_value[self.index[p]])
        if pr:
            commands.append(priority(pr))
        if self.model_weights[0] > 0.85 and commands != seed:
            commands = self.select_rollout(view, [commands, seed], predicted_commands[0], started)
        self.last_predictions = predictions
        self.last_own = self.arrivals(self.decode(view, commands, self.team)[0])
        return commands
