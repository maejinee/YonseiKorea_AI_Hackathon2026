"""전략 후보를 만든 뒤 상대의 이동/대기 가정에 대한 전술 결과를 비교한다.

사전학습 가중치, 외부 호출, 런타임 파일 접근을 사용하지 않는다.
baseline은 이전 Codex 봇의 휴리스틱이며 상대 행동의 한 가설로도 사용한다.
"""
from collections import defaultdict
from time import perf_counter

from baseline import BattleBot
from protocol import BALANCE, DIRS, Init, View, move


class PlannerBot(BattleBot):
    def __init__(self, init):
        super().__init__(init)
        self.flag_limit = 6
        mirrored = Init(init.width, init.height, init.opp, init.terrain,
                        init.buildings, init.bases)
        self.predictor = BattleBot(mirrored)
        self.mirrored = mirrored
        self.index = {p: i for i, p in enumerate(self.cells)}
        self.neighbors = [[self.index[q] for q in self.adj[p]] for p in self.cells]
        self.size = len(self.cells)

    def decode(self, view, commands, team):
        """생산/출발 풀/도착을 분리해 같은 턴 중복 이동을 방지한다."""
        pool = defaultdict(int)
        for u in view.units:
            if u["team"] == team:
                pool[((u["x"], u["y"]), u["kind"])] += u["count"]
        fixed, groups = [], []
        budget = view.my_resource if team == view.team else view.opp_resource
        engineering = any(b["owner"] == team and b["type"] == "ENG" for b in view.buildings)
        for line in commands:
            t = line.split()
            if t[0] == "SPAWN":
                kind, count = t[1], int(t[2])
                source = (int(t[3]), int(t[4])) if len(t) == 5 else self.init.bases[team]
                cost = 2 if kind == "W" and engineering else BALANCE["units"][kind]["cost"]
                n = min(count, budget // cost)
                budget -= n * cost
                pool[source, kind] += n
                fixed.append(line)
            elif t[0] == "PRIORITY":
                fixed.append(line)
        for line in commands:
            t = line.split()
            if t[0] not in ("MOVE", "TELE", "MOVE2"):
                continue
            source = int(t[1]), int(t[2])
            kind, n = t[3], min(int(t[4]), pool[source, t[3]])
            if not n:
                continue
            pool[source, kind] -= n
            if t[0] == "TELE":
                target = int(t[5]), int(t[6])
                fixed.append(line)
                groups.append([source, target, kind, n, True])
            else:
                dx, dy = DIRS[t[5]]
                target = source[0] + dx, source[1] + dy
                if t[0] == "MOVE2":
                    dx, dy = DIRS[t[6]]
                    target = target[0] + dx, target[1] + dy
                    fixed.append(line)
                groups.append([source, target, kind, n, t[0] == "MOVE2"])
        for (source, kind), n in pool.items():
            if n:
                groups.append([source, source, kind, n, False])
        return groups, fixed, budget

    def decide(self, view):
        started = perf_counter()
        seed = super().decide(view)
        enemy_view = View(view.turn, self.mirrored, view.opp_resource,
                          view.my_resource, view.units, view.buildings)
        predicted = self.predictor.decide(enemy_view)
        enemies, _, _ = self.decode(view, predicted, self.opp)
        own, fixed, _ = self.decode(view, seed, self.team)
        # 작은 부대로 분할해 일부는 공격하고 나머지는 수비할 수 있게 한다.
        groups = []
        for source, target, kind, n, locked in own:
            if locked:
                groups.append([source, target, kind, n, locked])
            else:
                chunk = 1 if kind == "F" else max(2, (n + 3) // 4)
                while n:
                    take = min(n, chunk)
                    groups.append([source, target, kind, take, False])
                    n -= take
        kind_index = {"W": 0, "F": 1, "S": 2}
        mine = [[0, 0, 0] for _ in self.cells]
        forecast = [[0, 0, 0] for _ in self.cells]
        stationary = [[0, 0, 0] for _ in self.cells]
        for _, p, kind, n, _ in groups:
            mine[self.index[p]][kind_index[kind]] += n
        for source, target, kind, n, _ in enemies:
            forecast[self.index[target]][kind_index[kind]] += n
            stationary[self.index[source]][kind_index[kind]] += n

        # 소유 가치는 현재 점수와 경제·전선 거점의 가치를 함께 반영한다.
        owned_value = [0.0] * self.size
        owners = ["N"] * self.size
        for p, b in self.buildings.items():
            i = self.index[p]
            owned_value[i] = self.value(p) * 2.6
            owners[i] = b["owner"]
        threat_next = []
        for scenario in (forecast, stationary):
            threat_next.append([scenario[i][0] + sum(scenario[j][0] for j in self.neighbors[i])
                                for i in range(self.size)])
        friendly_next = [mine[i][0] + sum(mine[j][0] for j in self.neighbors[i])
                         for i in range(self.size)]
        future = min(1.0, self.remaining / 4.0)

        def cell_value(i, enemy, scenario):
            w, f, s = mine[i]
            ew, ef, es = enemy[i]
            alive_f = f if w >= ew else 0
            alive_ef = ef if ew >= w else 0
            advantage = w - ew
            value = future * (2.5 * advantage + 11 * (alive_f - alive_ef))
            value += future * 2 * ((s if w >= ew else 0) - (es if ew >= w else 0))
            old = owners[i]
            owner = old
            if (old == self.team and f and not alive_f) or (old == self.opp and ef and not alive_ef):
                owner = "N"
            if alive_f and not alive_ef:
                owner = self.team if owner == "N" else ("N" if owner == self.opp else owner)
            elif alive_ef and not alive_f:
                owner = self.opp if owner == "N" else ("N" if owner == self.team else owner)
            sign = 1 if owner == self.team else -1 if owner == self.opp else 0
            value += owned_value[i] * sign
            # 다음 턴에도 깃발병이 살아남을 수 있는지 보조 평가한다.
            if alive_f and threat_next[scenario][i] > max(w, friendly_next[i]):
                value -= 3.0 * future
            if advantage > 0 and alive_ef == 0:
                value += min(advantage, 3) * 0.2
            return value

        def local(i):
            a = cell_value(i, forecast, 0)
            b = cell_value(i, stationary, 1)
            return 0.86 * a + 0.14 * b

        # 행동 묶음에 좌표 하강을 두 번 적용한다. 각 개선은 실제 전투 수를 비교한다.
        goal_lists = {p: list(goals) for p, goals in self.previous.items()}
        goals = []
        for source, target, kind, n, locked in groups:
            goal = None
            if kind == "F" and goal_lists.get(target):
                goal = goal_lists[target].pop(0)
            goals.append(goal)
        order = sorted(range(len(groups)), key=lambda j: (
            groups[j][2] != "W", -groups[j][3]))
        seed_targets = [g[1] for g in groups]
        for sweep in range(2):
            for j in order:
                if perf_counter() - started > 0.18:
                    break
                source, old, kind, n, locked = groups[j]
                if locked or kind == "S":
                    continue
                k = kind_index[kind]
                old_i = self.index[old]
                choices = [source] + self.adj[source]

                def position_value(p):
                    if kind == "F" and goals[j] is not None:
                        d = self.distance(p, goals[j])
                        return 12.0 / (d + 1.5)
                    return -0.45 * n * self.distance(p, seed_targets[j])

                mine[old_i][k] -= n
                best, best_gain = old, float("-inf")
                for p in choices:
                    i = self.index[p]
                    before = local(i)
                    mine[i][k] += n
                    gain = local(i) - before + position_value(p)
                    mine[i][k] -= n
                    if gain > best_gain + 1e-8 or (abs(gain - best_gain) < 1e-8 and p == old):
                        best, best_gain = p, gain
                mine[self.index[best]][k] += n
                groups[j][1] = best
        self.previous = defaultdict(list)
        movements = defaultdict(int)
        for j, (source, target, kind, n, locked) in enumerate(groups):
            if kind == "F":
                self.previous[target].extend([goals[j]] * n)
            if not locked and source != target:
                movements[source, target, kind] += n
        commands = fixed[:]
        for (source, target, kind), n in movements.items():
            commands.append(move(*source, kind, n, self.direction[source, target]))
        return commands
