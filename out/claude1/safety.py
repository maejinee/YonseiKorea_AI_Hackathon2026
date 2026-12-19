"""최종 깃발병 안전 필터.

탐색이 고른 명령을 엔진 순서(생산 → 이동)대로 흉내 내어 이번 턴 끝의 깃발병·전투병
위치를 구한다. 깃발병이 서게 될 칸마다 "우리 전투병 수 >= 그 칸에 올 수 있는 적 전투병
최대치"를 요구하고, 어기면 그 깃발병 무리를 출발 칸과 인접 칸 중 가장 안전하면서 원래
목적지에 가까운 칸으로 바꾼다. 깃발은 깃발병이 떠나도 유지되므로 비켜서는 쪽이 죽는
쪽보다 항상 낫다(규칙서 6·7장).
"""
from collections import defaultdict, deque

from protocol import DIRS, BALANCE, move, tele

COST = {k: v["cost"] for k, v in BALANCE["units"].items()}
ENG_FLOOR = BALANCE["buildings"]["eng_cost_floor"]
TELE_MAX = BALANCE["tele"]["max_units"]


def _w_cost(buildings, team):
    n = sum(1 for b in buildings if b["type"] == "ENG" and b["owner"] == team and b["stage"] == 2)
    return max(ENG_FLOOR, COST["W"] - n) if n else COST["W"]


class FlagGuard:
    def __init__(self, init):
        self.init = init
        self.w, self.h = init.width, init.height
        self.cells = [(x, y) for y in range(self.h) for x in range(self.w) if init.passable(x, y)]
        self.nb = {}
        for x, y in self.cells:
            self.nb[x, y] = [((x + dx, y + dy), d) for d, (dx, dy) in DIRS.items()
                             if init.passable(x + dx, y + dy)]
        self.dist_cache = {}
        self.stats = {"turns": 0, "rerouted": 0}

    def dist(self, src):
        d = self.dist_cache.get(src)
        if d is None:
            d = {src: 0}
            q = deque([src])
            while q:
                c = q.popleft()
                for n, _ in self.nb[c]:
                    if n not in d:
                        d[n] = d[c] + 1
                        q.append(n)
            self.dist_cache[src] = d
        return d

    def threat(self, view):
        """다음 턴 끝에 각 칸에 모일 수 있는 적 전투병 최대치."""
        op = view.opp
        eW = defaultdict(int)
        for u in view.units:
            if u["team"] == op and u["kind"] == "W":
                eW[u["x"], u["y"]] += u["count"]
        t = defaultdict(int)
        for c, n in eW.items():
            t[c] += n
            for k, _ in self.nb[c]:
                t[k] += n
        spawn_n = view.opp_resource // _w_cost(view.buildings, op)
        spots = []
        if spawn_n:
            spots = [tuple(self.init.bases[op])]
            spots += [(b["x"], b["y"]) for b in view.buildings
                      if b["type"] == "HOSPITAL" and b["owner"] == op and b["stage"] == 2]
            reach = set()
            for s in spots:
                reach.add(s)
                reach.update(k for k, _ in self.nb[s])
            for c in reach:
                t[c] += spawn_n
        st = [(b["x"], b["y"]) for b in view.buildings
              if b["type"] == "STATION" and b["owner"] == op and b["stage"] == 2]
        if len(st) >= 2:
            for s2 in st:
                t[s2] += min(TELE_MAX, max(eW.get(s1, 0) for s1 in st if s1 != s2))
        # 두 턴 안에 올 수 있는 적 전투병(추격 위험). 생산 가능 인원은 생산 칸에 쌓아 둔다.
        src2 = defaultdict(int, eW)
        if spawn_n:
            for s in spots:
                src2[s] += spawn_n
        t2 = defaultdict(int)
        for c, n in src2.items():
            for k, dk in self.dist(c).items():
                if dk <= 2:
                    t2[k] += n
        return t, t2

    def simulate(self, view, commands):
        """명령을 적용한 뒤 우리 전투병 위치와 깃발병 무리 목록을 돌려준다."""
        me = view.team
        pool = {k: defaultdict(int) for k in "FWS"}
        for u in view.units:
            if u["team"] == me:
                pool[u["kind"]][u["x"], u["y"]] += u["count"]
        res = view.my_resource
        wc = _w_cost(view.buildings, me)
        hosp = {(b["x"], b["y"]) for b in view.buildings
                if b["type"] == "HOSPITAL" and b["owner"] == me and b["stage"] == 2}
        mine_st = {(b["x"], b["y"]) for b in view.buildings
                   if b["type"] == "STATION" and b["owner"] == me and b["stage"] == 2}
        base = tuple(self.init.bases[me])
        # 1) 생산
        for line in commands:
            t = line.split()
            if t[0] != "SPAWN" or len(t) not in (3, 5):
                continue
            kind, n = t[1], int(t[2])
            at = base if len(t) == 3 else (int(t[3]), int(t[4]))
            if at != base and at not in hosp:
                continue
            cost = wc if kind == "W" else COST[kind]
            n = min(n, res // cost)
            res -= n * cost
            pool[kind][at] += n
        # 2) 이동: 출발 칸에 있던(또는 생산된) 인원만 움직일 수 있다
        arrived = {k: defaultdict(int) for k in "FWS"}
        f_groups = []          # [출발, 도착, 인원, 원래 줄 번호]
        tele_used = False
        for idx, line in enumerate(commands):
            t = line.split()
            if t[0] == "MOVE" and len(t) == 6:
                x, y, kind, n, d = int(t[1]), int(t[2]), t[3], int(t[4]), t[5]
                dx, dy = DIRS[d]
                dst = (x + dx, y + dy)
                if dst not in self.nb:
                    continue
                n = min(n, pool[kind][x, y])
                if n <= 0:
                    continue
                pool[kind][x, y] -= n
                arrived[kind][dst] += n
                if kind == "F":
                    f_groups.append([(x, y), dst, n, idx])
            elif t[0] == "TELE" and len(t) == 7 and not tele_used:
                x, y, kind, n, tx, ty = int(t[1]), int(t[2]), t[3], int(t[4]), int(t[5]), int(t[6])
                if (x, y) not in mine_st or (tx, ty) not in mine_st or (x, y) == (tx, ty) or len(mine_st) < 2:
                    continue
                n = min(n, TELE_MAX, pool[kind][x, y])
                if n <= 0:
                    continue
                tele_used = True
                pool[kind][x, y] -= n
                arrived[kind][tx, ty] += n
                if kind == "F":
                    f_groups.append([(x, y), (tx, ty), n, idx])
        myW = defaultdict(int)
        for src in (pool["W"], arrived["W"]):
            for c, n in src.items():
                myW[c] += n
        for c, n in pool["F"].items():
            if n > 0:
                f_groups.append([c, c, n, None])
        return myW, f_groups

    def filter(self, view, commands):
        self.stats["turns"] += 1
        myW, groups = self.simulate(view, commands)
        if not groups:
            return commands
        threat, threat2 = self.threat(view)
        me = view.team
        targets = {(b["x"], b["y"]) for b in view.buildings if b["owner"] != me or b["stage"] != 2}

        def gap(c):
            return threat.get(c, 0) - myW.get(c, 0)

        def excess2(c):
            # 두 턴 추격 위험 - 한 칸 안에서 합류할 수 있는 우리 전투병
            sup = myW.get(c, 0) + sum(myW.get(k, 0) for k, _ in self.nb[c])
            return max(0, threat2.get(c, 0) - sup)

        changed = False
        for g in groups:
            src, dst, n, idx = g
            if gap(dst) <= 0 and (excess2(dst) == 0 or dst in targets and dst != src):
                continue
            opts = [src] + [k for k, _ in self.nb[src]]
            dd = self.dist(dst)
            best = min(opts, key=lambda k: (max(0, gap(k)), excess2(k), dd.get(k, 99), k != src))
            if best != dst:
                g[1] = best
                changed = True
                self.stats["rerouted"] += n
        if not changed:
            return commands
        # 깃발병 이동·순간이동 줄을 다시 쓴다(다른 줄과 순서는 그대로)
        f_lines = {i for i, line in enumerate(commands)
                   if line.split()[0] in ("MOVE", "TELE") and line.split()[3] == "F"}
        keep_tele = None
        moves = defaultdict(int)
        for src, dst, n, idx in groups:
            if src == dst:
                continue
            if idx is not None and commands[idx].startswith("TELE"):
                t = commands[idx].split()
                if (int(t[5]), int(t[6])) == dst:
                    keep_tele = idx
                    continue
            d = next(d for k, d in self.nb[src] if k == dst)
            moves[src, d] += n
        out = [line for i, line in enumerate(commands) if i not in f_lines or i == keep_tele]
        tail = [out.pop(i) for i in range(len(out) - 1, -1, -1) if out[i].startswith("PRIORITY")][::-1]
        for (src, d), n in sorted(moves.items()):
            out.append(move(src[0], src[1], "F", n, d))
        return out + tail
