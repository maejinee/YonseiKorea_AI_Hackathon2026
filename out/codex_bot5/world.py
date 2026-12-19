"""Observation-only board model and an exact public-rule turn simulator."""
from collections import deque
from dataclasses import dataclass, field
from protocol import Init, View, DIRS

KINDS = ("W", "F", "S")


class Board:
    def __init__(self, init):
        self.init = init
        self.inits = [Init(init.width, init.height, t, init.terrain, init.buildings, init.bases) for t in ("Y", "K")]
        self.n = init.width * init.height
        self.w = init.width
        self.cells = [y * self.w + x for y in range(init.height) for x in range(self.w) if init.passable(x, y)]
        self.xy = [(i % self.w, i // self.w) for i in range(self.n)]
        self.adj = [[] for _ in range(self.n)]
        self.directions = {}
        for p in self.cells:
            x, y = self.xy[p]
            for code, (dx, dy) in DIRS.items():
                if init.passable(x + dx, y + dy):
                    q = (y + dy) * self.w + x + dx
                    self.adj[p].append(q)
                    self.directions[p, q] = code
        self.dist = [[999] * self.n for _ in range(self.n)]
        for source in self.cells:
            ds = self.dist[source]
            ds[source] = 0
            todo = deque([source])
            while todo:
                p = todo.popleft()
                for q in self.adj[p]:
                    if ds[q] == 999:
                        ds[q] = ds[p] + 1
                        todo.append(q)
        self.base = [init.bases[t][1] * self.w + init.bases[t][0] for t in ("Y", "K")]
        self.buildings = [dict(b) for b in init.buildings]
        self.pos = [b["y"] * self.w + b["x"] for b in self.buildings]
        self.at = {p: i for i, p in enumerate(self.pos)}
        self.types = [b["type"] for b in self.buildings]
        self.ids = {b["id"]: i for i, b in enumerate(self.buildings)}
        self.known = {}
        self.observer = int(init.team == "K")
        self.scores = [3.0 if 5 <= p % self.w <= 9 else 1.5 for p in self.pos]
        self.claimed = [set(), set()]
        self.occupation = [0.0, 0.0]
        self.owned_turns = [[0] * len(self.pos) for _ in range(2)]
        self.last_observed_turn = 0
        public = {p for i,p in enumerate(self.pos) if self.types[i] == "PLAZA"}
        self.revealed = [set(public), set(public)]
        self.disclosed = [set(public), set(public)]
        for p in public:
            self.known[p] = 3.0
        self.chokes = self.find_chokes()

    def find_chokes(self):
        # Articulation points, plus degree-two corridor cells on important routes.
        number, low, parent, critical = {}, {}, {}, set()
        def visit(p):
            number[p] = low[p] = len(number)
            children = 0
            for q in self.adj[p]:
                if q not in number:
                    parent[q] = p
                    children += 1
                    visit(q)
                    low[p] = min(low[p], low[q])
                    if p in parent and low[q] >= number[p]:
                        critical.add(p)
                elif parent.get(p) != q:
                    low[p] = min(low[p], number[q])
            if p not in parent and children > 1:
                critical.add(p)
        for p in self.cells:
            if p not in number:
                visit(p)
        for p in self.cells:
            if len(self.adj[p]) <= 2 and 3 <= p % self.w <= 11:
                critical.add(p)
        return sorted(critical)

    def observe(self, view):
        units = [[[0] * self.n for _ in KINDS] for _ in range(2)]
        for u in view.units:
            units[u["team"] == "K"][KINDS.index(u["kind"])][u["y"] * self.w + u["x"]] += u["count"]
        owners, stages = [-1] * len(self.pos), [0] * len(self.pos)
        for b in view.buildings:
            i = self.ids[b["id"]]
            owners[i] = (0 if b["owner"] == "Y" else 1) if b["owner"] != "N" else -1
            stages[i] = b["stage"]
            if b["score"] >= 0:
                p = self.pos[i]
                self.known[p] = self.known[self.n - 1 - p] = b["score"]
                self.disclosed[self.observer].add(p)
            if self.types[i] == "DEPOT" and owners[i] >= 0:
                self.claimed[owners[i]].add(i)
        for i, p in enumerate(self.pos):
            if p in self.known:
                self.scores[i] = self.known[p]
        if view.turn > 1 and view.turn > self.last_observed_turn:
            for i, owner in enumerate(owners):
                if owner >= 0:
                    self.owned_turns[owner][i] += 1
        self.last_observed_turn = max(self.last_observed_turn, view.turn)
        self.occupation = [sum(n*s for n,s in zip(row,self.scores)) for row in self.owned_turns]
        self.revealed[self.observer].update(self.known)
        resources = [view.my_resource, view.opp_resource]
        if view.team == "K":
            resources.reverse()
        result = State(view.turn, units, resources, owners, stages,
                       [set(s) for s in self.claimed], self.occupation[:],
                       known=[set(s) for s in self.revealed],
                       disclosed=[set(s) for s in self.disclosed])
        self.reveal(result)
        self.revealed = [set(s) for s in result.known]
        self.disclosed = [set(s) for s in result.disclosed]
        return result

    def reveal(self, state):
        """Track information footprints without inventing any hidden score value."""
        for team in (0,1):
            positions = {p for k in range(3) for p in self.cells if state.units[team][k][p]}
            scouts = [p for p in self.cells if state.units[team][2][p]]
            watches = [p for i,p in enumerate(self.pos) if state.owner[i] == team and self.types[i] == "WATCH"]
            known = state.known[team]
            for i,p in enumerate(self.pos):
                x,y = self.xy[p]
                if state.owner[i] == team or p in positions or any(max(abs(x-self.xy[q][0]),abs(y-self.xy[q][1])) <= 2 for q in scouts) or any(max(abs(x-self.xy[q][0]),abs(y-self.xy[q][1])) <= 3 for q in watches):
                    known.add(p)
                    known.add(self.n-1-p)
                    state.disclosed[team].add(p)

    def view(self, state, team):
        units = []
        for t in (0, 1):
            for k in (1, 0, 2):
                for p in self.cells:
                    count = state.units[t][k][p]
                    if count:
                        x, y = self.xy[p]
                        units.append({"team": ("Y", "K")[t], "kind": KINDS[k], "x": x, "y": y, "count": count})
        buildings = [dict(b, owner=("Y", "K")[state.owner[i]] if state.owner[i] >= 0 else "N",
                          stage=state.stage[i], score=self.scores[i]) for i, b in enumerate(self.buildings)]
        return View(state.turn, self.inits[team], state.resources[team], state.resources[1-team], units, buildings)

    def production_sources(self, state, team):
        return [self.base[team]] + [p for i, p in enumerate(self.pos) if self.types[i] == "HOSPITAL" and state.owner[i] == team]

    def cost(self, state, team, kind=0):
        return (2 if any(o == team and self.types[i] == "ENG" for i, o in enumerate(state.owner)) else 3) if kind == 0 else (5 if kind == 1 else 2)

    def hospital_value(self, state, team, p):
        sources = self.production_sources(state, team)
        if p in sources:
            sources = [q for q in sources if q != p] or [self.base[team]]
        weights = []
        for i, target in enumerate(self.pos):
            if state.owner[i] == team and self.types[i] not in ("ENG", "HALL"):
                continue
            old = min(self.dist[q][target] for q in sources)
            saving = max(0, old - self.dist[p][target])
            weight = (2 if self.types[i] in ("ENG", "HALL") else 1) / (3 + self.dist[p][target])
            weights.append((saving, weight))
        benefit = sum(s * w for s, w in weights) / (sum(w for _, w in weights) or 1)
        return min(24.0, 2.0 + 2.0 * benefit)

    def decode(self, state, team, commands, label=""):
        pool = [u[:] for u in state.units[team]]
        arrivals = [[0] * self.n for _ in KINDS]
        resource = state.resources[team]
        priority = []
        parsed = [c.split() for c in commands]
        for t in parsed:
            if t[0] == "SPAWN":
                k, count = KINDS.index(t[1]), int(t[2])
                p = self.base[team] if len(t) == 3 else int(t[4]) * self.w + int(t[3])
                if p not in self.production_sources(state, team):
                    continue
                cost = self.cost(state, team, k)
                n = min(count, resource // cost)
                pool[k][p] += n
                resource -= n * cost
            elif t[0] == "PRIORITY":
                coords = list(map(int, t[1:]))
                priority = [self.at[y*self.w+x] for x, y in zip(coords[::2], coords[1::2]) if y*self.w+x in self.at]
        tele_used = False
        for t in parsed:
            if t[0] not in ("MOVE", "MOVE2", "TELE"):
                continue
            p, k = int(t[2])*self.w+int(t[1]), KINDS.index(t[3])
            if t[0] == "MOVE2" and k != 2:
                continue
            n = min(int(t[4]), pool[k][p])
            q = p
            if t[0] == "TELE":
                q = int(t[6])*self.w+int(t[5])
                if tele_used or p == q or any(v not in self.at or self.types[self.at[v]] != "STATION" or state.owner[self.at[v]] != team for v in (p, q)):
                    continue
                n = min(5, n)
                if n:
                    tele_used = True
            else:
                valid = True
                for direction in t[5:]:
                    dx, dy = DIRS[direction]
                    next_p = q + dx + dy*self.w
                    if next_p not in self.adj[q]:
                        valid = False
                        break
                    q = next_p
                if not valid:
                    continue
            pool[k][p] -= n
            arrivals[k][q] += n
        for k in range(3):
            for p in self.cells:
                arrivals[k][p] += pool[k][p]
        return Action(tuple(commands), arrivals, resource, tuple(priority), label)

    def step(self, state, a, b):
        if state.winner>=0:
            return state
        units = [[row[:] for row in action.units] for action in (a,b)]
        owners, stages = state.owner[:], state.stage[:]
        for i, o in enumerate(owners):
            if o == -1:
                stages[i] = 0
        wy, fy, sy = units[0]
        wk, fk, sk = units[1]
        for p in self.cells:
            y, k = wy[p], wk[p]
            if y and k:
                killed = min(y, k)
                wy[p] -= killed
                wk[p] -= killed
            if wy[p]:
                if fk[p] and p in self.at and owners[self.at[p]] == 1:
                    owners[self.at[p]], stages[self.at[p]] = -1, 1
                fk[p] = sk[p] = 0
            elif wk[p]:
                if fy[p] and p in self.at and owners[self.at[p]] == 0:
                    owners[self.at[p]], stages[self.at[p]] = -1, 1
                fy[p] = sy[p] = 0
        resources = [a.resource, b.resource]
        libraries = [False, False]
        for t in (0,1):
            halls = sum(o == t and self.types[i] == "HALL" for i, o in enumerate(owners))
            resources[t] = min(40, resources[t] + 10 + 2*halls)
            libraries[t] = any(o == t and self.types[i] == "LIBRARY" for i,o in enumerate(owners))
        claimed = [set(v) for v in state.claimed]
        pending = [0,0]
        for t, action in enumerate((a,b)):
            eligible = {i for i,p in enumerate(self.pos) if units[t][1][p] and not units[1-t][1][p] and owners[i] != t}
            rest = sorted(eligible, key=lambda i:(-self.scores[i] if self.pos[i] in state.disclosed[t] else 0,self.n-1-self.pos[i] if self.base[t] % self.w > self.w//2 else self.pos[i]))
            for i in list(action.priority) + rest:
                if i not in eligible:
                    continue
                eligible.remove(i)
                cost = (4 if self.types[i] == "PLAZA" else 2)-libraries[t]
                if resources[t] < cost:
                    continue
                resources[t] -= cost
                if owners[i] == -1:
                    owners[i], stages[i] = t, 2
                    if self.types[i] == "DEPOT" and i not in claimed[t]:
                        claimed[t].add(i)
                        pending[t] += 15
                else:
                    owners[i], stages[i] = -1, 1
        occupation = state.occupation[:]
        for t in (0,1):
            resources[t] = min(40, resources[t] + pending[t])
            occupation[t] += sum(self.scores[i] for i,o in enumerate(owners) if o == t)
        result=State(state.turn+1, units, resources, owners, stages, claimed, occupation,
                     known=[set(s) for s in state.known],
                     disclosed=[set(s) for s in state.disclosed])
        self.reveal(result)
        # Only call an instant victory certain if it holds for every unresolved
        # building score. Unseen scores do not turn into oracle information.
        for t in (0,1):
            if 1-t in owners:
                continue
            lower,opposite_upper=0,0
            for i,p in enumerate(self.pos):
                known=self.known.get(p,3 if self.types[i]=="PLAZA" else None)
                lo=known if known is not None else (2 if 5<=p%self.w<=9 else 1)
                hi=known if known is not None else (4 if 5<=p%self.w<=9 else 2)
                if owners[i]==t:lower+=lo
                else:opposite_upper+=hi
            if lower>opposite_upper:result.winner=t
        return result


@dataclass
class State:
    turn: int
    units: list
    resources: list
    owner: list
    stage: list
    claimed: list
    occupation: list
    winner: int = -1
    known: list = field(default_factory=lambda: [set(), set()])
    disclosed: list = field(default_factory=lambda: [set(), set()])


@dataclass
class Action:
    commands: tuple
    units: list
    resource: int
    priority: tuple
    label: str
    goals: object = None
