"""분산 점령 + 경제 건물 선점 + 전투병 집중 운용. 외부 의존성 없음.

공개된 입력만 사용한다. 상대의 다음 행동은 알 수 없으므로 깃발병은 적
전투병의 한 턴 도달 범위를 피하고, 전투병은 임무별 필요 수를 배정한다.
"""
from collections import defaultdict, deque
from heapq import heappop, heappush

from protocol import BALANCE, DIRS, move, priority, spawn, tele


class BattleBot:
    def __init__(self, init):
        self.init = init
        self.team, self.opp = init.team, init.opp
        self.home, self.enemy_home = init.bases[self.team], init.bases[self.opp]
        order = list(DIRS)
        if self.home[0] > self.enemy_home[0]:
            order = ["D", "U", "R", "L"]
        self.cells = [(x, y) for y in range(init.height) for x in range(init.width)
                      if init.passable(x, y)]
        self.adj = {}
        self.direction = {}
        for p in self.cells:
            self.adj[p] = []
            for d in order:
                dx, dy = DIRS[d]
                q = (p[0] + dx, p[1] + dy)
                if init.passable(*q):
                    self.adj[p].append(q)
                    self.direction[p, q] = d
        # 첫 턴에 모든 쌍의 최단 거리를 계산한다.
        self.dist = {}
        for start in self.cells:
            ds = {start: 0}
            queue = deque([start])
            while queue:
                p = queue.popleft()
                for q in self.adj[p]:
                    if q not in ds:
                        ds[q] = ds[p] + 1
                        queue.append(q)
            self.dist[start] = ds
        self.previous = defaultdict(list)
        self.depots_taken = set()

    def distance(self, a, b):
        return self.dist[a].get(b, 999)

    def score(self, b):
        if b["score"] >= 0:
            return b["score"]
        p = (self.init.width - 1 - b["x"], self.init.height - 1 - b["y"])
        pair = self.buildings.get(p)
        if pair is not None and pair["score"] >= 0:
            return pair["score"]
        center = BALANCE["regions"]["center"]
        return 3 if center[0] <= b["x"] <= center[1] else 1.5

    def value(self, p):
        b = self.buildings[p]
        value = 3 * self.score(b)
        economic = max(0.0, min(1.0, (130 - self.turn) / 80))
        bonus = {"HALL": 15, "ENG": 20, "HOSPITAL": 10,
                 "LIBRARY": 5, "DEPOT": 8, "STATION": 1, "WATCH": 1}
        if b["type"] == "ENG" and self.owns_eng:
            extra = 3
        elif b["type"] == "LIBRARY" and self.owns_library:
            extra = 0
        elif b["type"] == "DEPOT" and p in self.depots_taken:
            extra = 0
        else:
            extra = bonus.get(b["type"], 0)
        return value + economic * extra

    def capture_cost(self, p):
        cost = BALANCE["capture"]["capture_cost"]
        if self.buildings[p]["type"] == "PLAZA":
            cost *= BALANCE["capture"]["plaza_multiplier"]
        if self.owns_library:
            cost -= BALANCE["buildings"]["library_discount"]
        return max(BALANCE["capture"]["min_capture_cost"], cost)

    def risk_map(self, warriors, sources=(), resource=0, cost=3):
        risk = defaultdict(int)
        for p, n in warriors.items():
            for q in [p] + self.adj[p]:
                risk[q] += n
        # 한 자원 잔량을 여러 병원에 중복 사용하지 않는다.
        spawn_cells = set()
        for p in sources:
            spawn_cells.update([p] + self.adj[p])
        for p in spawn_cells:
            risk[p] += resource // cost
        return risk

    def flag_step(self, start, goal, cover):
        """적 도달 범위를 큰 비용으로 두는 가중 최단 경로의 첫 걸음."""
        if start == goal:
            return start
        queue = [(0, 0, start, start)]
        costs = {start: 0}
        serial = 0
        while queue:
            cost, _, p, first = heappop(queue)
            if cost != costs[p]:
                continue
            if p == goal:
                return first
            for q in self.adj[p]:
                danger = max(0, self.threat[q] - cover.get(q, 0))
                penalty = (12 + min(30, danger) * 2) if danger else 0
                nc = cost + 1 + penalty
                if nc < costs.get(q, float("inf")):
                    costs[q] = nc
                    serial += 1
                    heappush(queue, (nc, serial, q, q if p == start else first))
        return start

    def choose_target(self, start, claimed, preferred=None):
        best, best_value = None, -1
        for p in self.targets:
            if p in claimed:
                continue
            distance = self.distance(start, p)
            arrival = max(1, distance)
            if arrival > self.remaining:
                continue
            danger = max(0, self.threat[p] - self.support[p])
            delay = min(12, danger * 1.5)
            if self.enemy["F"].get(p, 0) and self.support[p] <= self.enemy["W"].get(p, 0):
                delay += 4
            utility = self.value(p) / (distance + 3 + delay)
            # 마지막 턴에도 적 소유 건물의 중립화는 상대 점수를 줄인다.
            # 수비 깃발을 전투로 제거하면 같은 턴 점령까지 가능하다.
            if self.buildings[p]["owner"] == self.opp and arrival == self.remaining:
                utility *= 0.8
            # 기존 담당을 조금 우선하여 매 턴 목표가 바뀌는 왕복을 억제한다.
            if p == preferred:
                utility *= 1.22
            if start == p:
                utility *= 2
            if utility > best_value:
                best, best_value = p, utility
        return best, best_value

    def add_spawn(self, kind, count, pos, commands):
        if count <= 0:
            return
        if pos == self.home:
            commands.append(spawn(kind, count))
        else:
            commands.append(spawn(kind, count, *pos))
        self.own[kind][pos] += count

    def decide(self, view):
        self.turn = view.turn
        self.remaining = BALANCE["total_turns"] - view.turn + 1
        self.buildings = {(b["x"], b["y"]): b for b in view.buildings}
        self.targets = [p for p, b in self.buildings.items() if b["owner"] != self.team]
        owned = [b for b in view.buildings if b["owner"] == self.team]
        self.owns_eng = any(b["type"] == "ENG" for b in owned)
        self.owns_library = any(b["type"] == "LIBRARY" for b in owned)
        self.depots_taken.update((b["x"], b["y"]) for b in owned if b["type"] == "DEPOT")
        self.own = {k: defaultdict(int) for k in ("F", "W", "S")}
        self.enemy = {k: defaultdict(int) for k in ("F", "W", "S")}
        for u in view.units:
            dest = self.own if u["team"] == self.team else self.enemy
            dest[u["kind"]][u["x"], u["y"]] += u["count"]
        sources = [self.home] + [(b["x"], b["y"]) for b in owned if b["type"] == "HOSPITAL"]
        enemy_sources = [self.enemy_home] + [p for p, b in self.buildings.items()
                                             if b["owner"] == self.opp and b["type"] == "HOSPITAL"]
        ec = max(BALANCE["buildings"]["eng_cost_floor"], BALANCE["units"]["W"]["cost"] -
                 sum(b["owner"] == self.opp and b["type"] == "ENG" for b in view.buildings) *
                 BALANCE["buildings"]["eng_discount_per"])
        self.threat = self.risk_map(self.enemy["W"], enemy_sources, view.opp_resource, ec)
        self.support = self.risk_map(self.own["W"])
        commands, plans, claimed = [], [], set()

        # 1. 기존 깃발병을 서로 다른 건물에 배정한다.
        flags = sorted(self.own["F"].items(), key=lambda item: (
            0 if item[0] in self.targets else 1,
            min((self.distance(item[0], t) for t in self.targets), default=999)))
        for p, count in flags:
            previous = self.previous.get(p, [])
            for i in range(min(count, len(self.buildings))):
                goal, _ = self.choose_target(p, claimed, previous[i] if i < len(previous) else None)
                plans.append((p, goal))
                if goal is not None:
                    claimed.add(goal)

        # 2. 이번 턴 가능한 전체 점령 비용에서 점령 전 기본 수입을 뺀 만큼 예약한다.
        imminent = {g for p, g in plans if g is not None and self.distance(p, g) <= 1}
        capture_budget = sum(self.capture_cost(p) for p in imminent)
        reserve = max(0, capture_budget - BALANCE["resource"]["base_income"])
        budget = max(0, view.my_resource - reserve)
        wc = max(BALANCE["buildings"]["eng_cost_floor"], BALANCE["units"]["W"]["cost"] -
                 int(self.owns_eng) * BALANCE["buildings"]["eng_discount_per"])
        fc = BALANCE["units"]["F"]["cost"]
        nf = sum(self.own["F"].values())
        desired = min(getattr(self, "flag_limit", 8), max(2, len(self.targets)))
        max_new = 2 if self.turn <= 3 else 1
        for _ in range(min(max_new, max(0, desired - nf))):
            if budget < fc:
                break
            options = []
            for source in sources:
                target, utility = self.choose_target(source, claimed)
                if target is not None:
                    danger = max(0, self.threat[source] - self.own["W"].get(source, 0))
                    options.append((utility / (1 + danger), source, target))
            if not options:
                break
            _, source, target = max(options)
            if self.threat[source] > self.own["W"].get(source, 0) and nf > 0:
                break
            added_capture = self.capture_cost(target) if self.distance(source, target) <= 1 else 0
            new_reserve = max(0, capture_budget + added_capture - BALANCE["resource"]["base_income"])
            extra_reserve = new_reserve - reserve
            if budget < fc + extra_reserve:
                break
            self.add_spawn("F", 1, source, commands)
            budget -= fc + extra_reserve
            reserve = new_reserve
            capture_budget += added_capture
            nf += 1
            plans.append((source, target))
            claimed.add(target)

        intended = [(p, g, self.flag_step(p, g, self.support) if g is not None else p)
                    for p, g in plans]

        # 3. 방어/호위/적 깃발 제거 임무. 적보다 한 명 많은 병력을 배정한다.
        tasks = {}

        def task(p, value, need):
            if p not in tasks:
                tasks[p] = [value, need]
            else:
                tasks[p][0] = max(tasks[p][0], value)
                tasks[p][1] = max(tasks[p][1], need)

        for p, n in self.enemy["F"].items():
            value = 17 + min(n, 6) * 2
            if p in self.buildings:
                value += self.value(p)
            task(p, value, self.threat[p] + 1)
        for p, b in self.buildings.items():
            if b["owner"] != self.team:
                continue
            nearest = min((self.distance(p, e) for e in self.enemy["F"]), default=999)
            if nearest <= 4:
                task(p, self.value(p) + 24 / (nearest + 1), max(1, self.threat[p] + 1))
        for p, goal, step in intended:
            if goal is None:
                continue
            if self.threat[step] or self.enemy["F"].get(step, 0):
                task(step, 25 + self.value(goal), self.threat[step] + 1)
            if self.threat[goal] or self.enemy["F"].get(goal, 0):
                task(goal, 15 + self.value(goal), self.threat[goal] + 1)
        if self.turn > 20:
            for p in enemy_sources:
                task(p, 12, self.threat[p] + 4)
        if not tasks:
            for p, goal, step in intended:
                if goal is not None:
                    task(goal, self.value(goal) * 0.5 + 3, 3)
        if not tasks:
            task(self.enemy_home, 4, self.threat[self.enemy_home] + 4)

        make_w = budget // wc
        if make_w:
            source = max(sources, key=lambda s: max(
                value / (self.distance(s, p) + 2) for p, (value, _) in tasks.items()))
            self.add_spawn("W", make_w, source, commands)

        projected = defaultdict(int)
        fulfilled = defaultdict(int)
        tele_used = False
        stations = [p for p, b in self.buildings.items()
                    if b["owner"] == self.team and b["type"] == "STATION"]
        # 임무 위치의 기존 수비대를 먼저 배정하고, 먼 증원은 나중에 배정한다.
        groups = sorted(self.own["W"].items(), key=lambda item: (
            min(self.distance(item[0], p) for p in tasks), -item[1]))
        for start, count in groups:
            while count:
                available = [p for p, (_, need) in tasks.items() if fulfilled[p] < need]
                if available:
                    goal = max(available, key=lambda p: tasks[p][0] /
                               (self.distance(start, p) + 2))
                    amount = min(count, tasks[goal][1] - fulfilled[goal])
                else:
                    goal = max(tasks, key=lambda p: tasks[p][0] / (self.distance(start, p) + 3))
                    amount = count
                fulfilled[goal] += amount
                count -= amount
                station = min(stations, key=lambda s: self.distance(s, goal), default=None)
                if (not tele_used and start in stations and station is not None and station != start
                        and self.distance(start, goal) > self.distance(station, goal) + 2):
                    moved = min(amount, BALANCE["tele"]["max_units"])
                    commands.append(tele(*start, "W", moved, *station))
                    projected[station] += moved
                    tele_used = True
                    amount -= moved
                if not amount:
                    continue
                choices = [start] + self.adj[start]
                dest = min(choices, key=lambda q: (
                    self.distance(q, goal),
                    max(0, self.enemy["W"].get(q, 0) - amount - projected[q]),
                    -projected[q]))
                projected[dest] += amount
                if dest != start:
                    commands.append(move(*start, "W", amount, self.direction[start, dest]))

        # 4. 전투병의 실제 도착 위치로 깃발병 안전 경로를 다시 계산한다.
        self.previous = defaultdict(list)
        flag_moves = defaultdict(int)
        for start, goal, _ in intended:
            dest = self.flag_step(start, goal, projected) if goal is not None else start
            if self.threat[dest] > projected[dest]:
                safe = [q for q in [start] + self.adj[start] if self.threat[q] <= projected[q]]
                if safe:
                    dest = min(safe, key=lambda q: (
                        self.distance(q, goal) if goal is not None else self.distance(q, self.home),
                        q in self.buildings and self.buildings[q]["owner"] == self.team,
                        -projected[q]))
                else:
                    dest = min([start] + self.adj[start], key=lambda q: (
                        self.threat[q] - projected[q],
                        q in self.buildings and self.buildings[q]["owner"] == self.team,
                        self.distance(q, goal) if goal is not None else 0))
            # 소유 건물을 비워 깃발병 사망으로 인한 즉시 중립화를 피한다.
            if (dest == start and start in self.buildings and
                    self.buildings[start]["owner"] == self.team):
                choices = [q for q in self.adj[start] if self.threat[q] <= projected[q]
                           and q not in self.buildings]
                if choices:
                    dest = min(choices, key=lambda q: self.distance(q, goal or self.home))
            self.previous[dest].append(goal)
            if dest != start:
                flag_moves[start, dest] += 1
        for (start, dest), count in flag_moves.items():
            commands.append(move(*start, "F", count, self.direction[start, dest]))
        ordered = sorted(self.targets, key=self.value, reverse=True)
        if ordered:
            commands.append(priority(ordered))
        return commands
