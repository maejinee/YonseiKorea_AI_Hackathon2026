"""Generic legal action generator, adapted from the user-provided a1 policy.
Used symmetrically to construct choices, never to identify an opponent.
"""
# Original user-provided a1 action heuristics are retained as candidate machinery.
# Bot 5 adds resource-horizon values and coordinated mission candidates symmetrically.
import sys
from collections import deque

from protocol import BALANCE, spawn, move, move2, tele, priority, run

N = 15
NN = N * N
DIRS4 = (("U", 0, -1), ("D", 0, 1), ("L", -1, 0), ("R", 1, 0))
INF = 999
TOTAL_TURNS = BALANCE["total_turns"]
F_COST = BALANCE["units"]["F"]["cost"]
S_COST = BALANCE["units"]["S"]["cost"]
W_BASE = BALANCE["units"]["W"]["cost"]
W_FLOOR = BALANCE["buildings"]["eng_cost_floor"]
CAP_COST = BALANCE["capture"]["capture_cost"]
PLAZA_MULT = BALANCE["capture"]["plaza_multiplier"]
BASE_INCOME = BALANCE["resource"]["base_income"]
HALL_BONUS = BALANCE["resource"]["hall_bonus"]

PRIOR = {"PLAZA": 3.0, "HALL": 1.5, "LIBRARY": 1.5, "ENG": 1.5, "HOSPITAL": 1.5,
         "STATION": 2.25, "WATCH": 3.0, "DEPOT": 3.0}

# 조정 가능한 파라미터 (자기대전 A/B 실험으로 정한 값)
P = {
    # 깃발 수 상한: 초반/중반/후반
    "f_cap_early": 6, "f_cap_mid": 4, "f_cap_late": 3,
    "early_turn": 25, "late_turn": 120,
    # 수비대: 위협받는 건물(적 거점·깃발과 가까움)에만 기본 1, 고가치 2, 공학관·학생회관은 대규모
    "garrison": 1, "garrison_hot": 2, "gar_r": 5, "gar_md": 8,
    "econ_gar": 8, "hall_gar": 8, "econ_gar_r": 6, "econ_gar_f": 0.12,
    # 깃발 목표 선택: 위험 반경·감쇠, 경주 패배 감쇠, 거리 민감도
    "danger_mult": 0.3, "danger_k": 0.3, "dng_r": 3,
    "race_lose_mult": 0.6, "t_off": 2.0, "t_pow": 1.0,
    # 깃발 안전: 도착 칸 아군 전투병 >= 적 최대 도달 전투병 * bold + bold_add
    "bold": 1.0, "bold_add": 0, "flag_joint": 1, "flag_hold": 1, "bold_tgt": 1.0, "hold2": 0.0,
    "final_rush": 0,
    # 전투병 과제 가중치
    "esc_mult": 1.0, "guard_mode": 1, "guard_far": 0.0, "guard_tf": 4,
    "s_sup": 0.8, "s_sup_r": 2, "staging": 1,
    "s_chase": 2.0, "chase_r": 1,
    "s_enemyb": 0.25, "staging_b": 0,
    "s_own_mode": 1, "s_own": 0.5,
    "ahead_margin": 6, "leftover": 0,
    # 기타 기능 스위치
    "tele": 1, "tele_save": 3, "pred_model": 0.0, "fpath": 0.0, "adapt": 0,
    "late_n": 40, "late_att": 1.0, "late_def": 1.0,
    # 건물 가치
    "eng_gain": 50.0, "eng_deny": 35.0, "hall_gain": 8.0, "depot_gain": 2.5,
    "econ_win": 60.0, "keep_s": 2.0,
}

PARAMS = P      # arena 매개변수 연결 (같은 객체)

G = {}


# ------------------------------------------------------------------ setup

def _setup(init):
    pas = [False] * NN
    for y in range(N):
        row = init.terrain[y]
        for x in range(N):
            pas[y * N + x] = row[x] != "#"
    nb = [[] for _ in range(NN)]
    for i in range(NN):
        if not pas[i]:
            continue
        x, y = i % N, i // N
        for d, dx, dy in DIRS4:
            nx, ny = x + dx, y + dy
            if 0 <= nx < N and 0 <= ny < N and pas[ny * N + nx]:
                nb[i].append((d, ny * N + nx))
    D = [None] * NN
    for s in range(NN):
        if not pas[s]:
            continue
        d = [INF] * NN
        d[s] = 0
        q = deque([s])
        while q:
            u = q.popleft()
            du = d[u] + 1
            for _, v in nb[u]:
                if d[v] > du:
                    d[v] = du
                    q.append(v)
        D[s] = d
    G["pas"] = pas
    G["nb"] = nb
    G["D"] = D
    me, op = init.team, init.opp
    bx, by = init.bases[me]
    G["base"] = by * N + bx
    ox, oy = init.bases[op]
    G["obase"] = oy * N + ox
    G["known"] = {}
    G["claimed"] = set()
    flip = bx * 2 > N - 1
    G["nk"] = [(NN - 1 - i) if flip else i for i in range(NN)]


def _need(e):
    if e <= 0:
        return 0
    return int(e * P["bold"] + P["bold_add"] + 0.999)


def _xy(i):
    return i % N, i // N


def _steps(c, t):
    """c 에서 t 로 가는 최단경로 첫 칸 후보들."""
    if c == t:
        return [c]
    D = G["D"]
    d0 = D[c][t]
    res = [j for _, j in G["nb"][c] if D[j][t] == d0 - 1]
    return res or [c]


def _dir(c, j):
    for d, k in G["nb"][c]:
        if k == j:
            return d
    return None


# ------------------------------------------------------------------ main

def decide(view, init):
    if not G:
        _setup(init)
    me, op = view.team, view.opp
    turn = view.turn
    rem = TOTAL_TURNS - turn          # 이번 턴 이후 남은 턴 수
    D = G["D"]
    nb = G["nb"]
    base, obase = G["base"], G["obase"]
    known = G["known"]
    nk = G["nk"]

    myF, myW, myS, eF, eW, eS = {}, {}, {}, {}, {}, {}
    for u in view.units:
        i = u["y"] * N + u["x"]
        k = u["kind"]
        if u["team"] == me:
            dct = myF if k == "F" else (myW if k == "W" else myS)
        else:
            dct = eF if k == "F" else (eW if k == "W" else eS)
        dct[i] = dct.get(i, 0) + u["count"]

    bld = {}
    for b in view.buildings:
        i = b["y"] * N + b["x"]
        bld[i] = b
        if b["score"] >= 0:
            known[i] = b["score"]
            known[(N - 1 - b["y"]) * N + (N - 1 - b["x"])] = b["score"]
        if b["owner"] == me and b["type"] == "DEPOT":
            G["claimed"].add(i)

    def est(i):
        v = known.get(i)
        if v is not None:
            return float(v)
        return PRIOR.get(bld[i]["type"], 2.0)

    my_eng = sum(1 for b in bld.values() if b["type"] == "ENG" and b["owner"] == me)
    op_eng = sum(1 for b in bld.values() if b["type"] == "ENG" and b["owner"] == op)
    my_hall = sum(1 for b in bld.values() if b["type"] == "HALL" and b["owner"] == me)
    my_lib = any(b["type"] == "LIBRARY" and b["owner"] == me for b in bld.values())
    wc_me = max(W_FLOOR, W_BASE - my_eng)
    wc_op = max(W_FLOOR, W_BASE - op_eng)
    income = BASE_INCOME + HALL_BONUS * my_hall

    my_spawns = [base] + sorted(i for i, b in bld.items() if b["type"] == "HOSPITAL" and b["owner"] == me)
    op_spawns = [obase] + sorted(i for i, b in bld.items() if b["type"] == "HOSPITAL" and b["owner"] == op)

    def cap_cost(i):
        c = CAP_COST * (PLAZA_MULT if bld[i]["type"] == "PLAZA" else 1)
        if my_lib:
            c -= 1
        return max(1, c)

    # ---------------- threat maps
    op_spawn_w = view.opp_resource // wc_op
    eW1 = [0] * NN
    for i, c in eW.items():
        eW1[i] += c
        for _, j in nb[i]:
            eW1[j] += c
    if op_spawn_w:
        for s in op_spawns:
            eW1[s] += op_spawn_w
            for _, j in nb[s]:
                eW1[j] += op_spawn_w

    # 상대 역 순간이동 위협(도착 역 칸에만 최대 5명)
    op_st = [i for i, b in bld.items() if b["type"] == "STATION" and b["owner"] == op]
    if len(op_st) >= 2:
        for s2 in op_st:
            src = max(eW.get(s1, 0) for s1 in op_st if s1 != s2)
            eW1[s2] += min(5, src)

    # Optional scenario threat envelope. Used to create aggressive/safe action candidates.
    if "threat_envelope" in G:
        forecast, uncertainty = G["threat_envelope"]
        eW1 = [int((1 - uncertainty) * forecast.get(i, 0) + uncertainty * v + 0.999)
               for i, v in enumerate(eW1)]

    eW_items = list(eW.items())

    def eW_within(i, r):
        di = D[i]
        tot = 0
        for j, c in eW_items:
            if di[j] <= r:
                tot += c
        if op_spawn_w and r >= 1:
            for s in op_spawns:
                if di[s] <= r - 1 + 1:
                    tot += op_spawn_w
                    break
        return tot

    def myW_within(i, r):
        di = D[i]
        tot = 0
        for j, c in myW.items():
            if di[j] <= r:
                tot += c
        return tot

    total_eW = sum(eW.values())
    total_myW = sum(myW.values())

    # ---------------- building values
    econ_scale = min(1.0, rem / P["econ_win"])

    def bval(i):
        b = bld[i]
        t = b["type"]
        s = est(i)
        bonus = 0.0
        if t == "ENG":
            if my_eng == 0:
                bonus += P["eng_gain"]
            if b["owner"] == op and op_eng == 1:
                bonus += P["eng_deny"]
            elif b["owner"] == "N" and op_eng == 0:
                bonus += P["eng_deny"] * 0.6
        elif t == "HALL":
            bonus += P["hall_gain"]
            if b["owner"] == op:
                bonus += P["hall_gain"] * 0.5
        elif t == "DEPOT":
            if i not in G["claimed"]:
                bonus += P["depot_gain"]
        elif t == "HOSPITAL":
            bonus += G.get("hospital_values", {}).get(i, 8.0)
        elif t == "LIBRARY":
            bonus += 0.5
        elif t in ("STATION", "WATCH"):
            bonus += 0.3
        if "economic_values" in G:
            bonus = G["economic_values"].get(i, bonus * econ_scale)
        else:
            bonus *= econ_scale
        if b["owner"] == op:
            return 2.0 * s + bonus
        return s + bonus

    def keep_val(i):
        b = bld[i]
        t = b["type"]
        s = est(i)
        bonus = 0.0
        if t == "ENG":
            if my_eng == 1:
                bonus += P["eng_gain"]
            if op_eng == 0:
                bonus += P["eng_deny"] * 0.6
        elif t == "HALL":
            bonus += P["hall_gain"]
        elif t == "HOSPITAL":
            bonus += G.get("hospital_values", {}).get(i, 8.0)
        if "economic_keep" in G:
            bonus = G["economic_keep"].get(i, bonus * econ_scale)
        else:
            bonus *= econ_scale
        return (P["keep_s"] * s + bonus) * G.get("keep_focus", {}).get(i, 1.0)

    targets = sorted(i for i, b in bld.items() if b["owner"] != me)
    owned = sorted(i for i, b in bld.items() if b["owner"] == me)
    my_sc = sum(est(i) for i in owned)
    op_sc = sum(est(i) for i, b in bld.items() if b["owner"] == op)
    att_m = 1.0
    def_m = 1.0
    if rem <= P["late_n"]:
        if my_sc <= op_sc:
            att_m = P["late_att"]
        else:
            def_m = P["late_def"]
    ef_cells = sorted(eF.keys())

    # 적 깃발 도달 시간(경주 판단)
    op_can_f = view.opp_resource >= F_COST

    def t_enemy(i):
        best = INF
        for p in ef_cells:
            if D[p][i] < best:
                best = D[p][i]
        if op_can_f:
            for s in op_spawns:
                if D[s][i] < best:
                    best = D[s][i]
        return best

    # ---------------- spawn
    R = view.my_resource
    cmds = []
    nflags = sum(myF.values())

    exp_cap = 0
    for i, c in myF.items():
        if i in bld and bld[i]["owner"] != me and not eF.get(i):
            exp_cap += cap_cost(i)
        else:
            for _, j in nb[i]:
                if j in bld and bld[j]["owner"] != me:
                    exp_cap += cap_cost(j)
                    break
    budget = R
    over = exp_cap - income
    if over > 0:
        budget = max(0, R - over)

    if turn <= P["early_turn"]:
        f_cap = P["f_cap_early"]
    elif turn <= P["late_turn"]:
        f_cap = P["f_cap_mid"]
    else:
        f_cap = P["f_cap_late"]
    safe_targets = 0
    for t in targets:
        if eW_within(t, 2) <= myW_within(t, 3) + 1:
            safe_targets += 1
    want_f = min(f_cap, len(targets))
    if total_eW > total_myW + 4 and turn > 12:
        want_f = min(want_f, 2)
    want_f = min(want_f, safe_targets + 1)
    if rem < 4:
        want_f = 0
    # 생산 위치
    spawn_w_at = base
    if len(my_spawns) > 1:
        ref = [p for p in ef_cells if min(D[p][o] for o in owned) <= 4] if owned else []
        if not ref:
            ref = ef_cells or [obase]
        best = None
        for s in my_spawns:
            dd = min(D[s][r] for r in ref)
            if best is None or dd < best[0]:
                best = (dd, s)
        spawn_w_at = best[1]
    spawn_f_at = base
    if len(my_spawns) > 1 and targets:
        best = None
        for s in my_spawns:
            if eW1[s] > 0:
                continue
            dd = min(D[s][t] for t in targets)
            if best is None or dd < best[0]:
                best = (dd, s)
        if best:
            spawn_f_at = best[1]

    f_ok = any(eW1[c] == 0 for c in [spawn_f_at] + [j for _, j in nb[spawn_f_at]])
    scout_at = G.get("scout_spawn")
    new_s = int(scout_at is not None and budget >= S_COST)
    budget -= new_s * S_COST
    if turn == 1 and P.get("opening") in ("fw", "fws"):
        want_f = min(want_f, 1)
    # Military candidates reserve an affordable W production floor before buying F.
    warrior_reserve = min(budget, P.get("w_floor", 0) * wc_me)
    flag_budget = max(0, budget - warrior_reserve)
    new_f = max(0, min(want_f - nflags, flag_budget // F_COST)) if f_ok else 0
    budget -= new_f * F_COST
    new_w = budget // wc_me
    budget -= new_w * wc_me

    def sp(kind, n, at):
        if n <= 0:
            return
        if at == base:
            cmds.append(spawn(kind, n))
        else:
            x, y = _xy(at)
            cmds.append(spawn(kind, n, x, y))

    sp("F", new_f, spawn_f_at)
    sp("W", new_w, spawn_w_at)
    sp("S", new_s, scout_at)
    if new_f:
        myF[spawn_f_at] = myF.get(spawn_f_at, 0) + new_f
    if new_w:
        myW[spawn_w_at] = myW.get(spawn_w_at, 0) + new_w
        total_myW += new_w
    if new_s:
        myS[scout_at] = myS.get(scout_at, 0) + new_s

    # ---------------- flag planning
    flag_agents = []
    for i in sorted(myF):
        flag_agents += [i] * myF[i]

    tvals = {t: bval(t) for t in targets}
    tdanger = {t: eW_within(t, P["dng_r"]) - myW_within(t, P["dng_r"]) for t in targets}
    tenemy = {t: t_enemy(t) for t in targets}

    pairs = []
    for fi, c in enumerate(flag_agents):
        dc = D[c]
        for t in targets:
            d = dc[t]
            if d >= INF or d > rem:
                continue
            own_op = bld[t]["owner"] == op
            v = tvals[t]
            if own_op and d + 1 > rem:
                v = est(t)          # 중립화만 가능
            turns = d + (1 if own_op else 0)
            u = v * G.get("focus", {}).get(t, 1.0) / (turns + P["t_off"]) ** P["t_pow"]
            if tdanger[t] > 0:
                u *= min(1.0, P["danger_mult"] * att_m) / (1.0 + P["danger_k"] * tdanger[t] / att_m)
            if not own_op and tenemy[t] < d:
                u *= P["race_lose_mult"]
            if eF.get(t) and not own_op:
                u *= 0.5
            pairs.append((u, fi, t))
    pairs.sort(key=lambda p: (-p[0], p[1], nk[p[2]]))
    f_target = [None] * len(flag_agents)
    t_taken = set()
    for u, fi, t in pairs:
        if f_target[fi] is not None or t in t_taken:
            continue
        f_target[fi] = t
        t_taken.add(t)

    # 내 전투병이 1턴 안에 도달 가능한 수
    myW1 = [0] * NN
    for i, c in myW.items():
        myW1[i] += c
        for _, j in nb[i]:
            myW1[j] += c

    def defendable(k):
        return eW1[k] == 0 or myW1[k] >= _need(eW1[k])

    # 위험 가중 경로 거리(목표 → 각 칸), 목표별 캐시
    cell_pen = [0.0] * NN
    for k in range(NN):
        if G["pas"][k] and eW1[k] > myW1[k]:
            cell_pen[k] = P["fpath"] * min(3.0, 1.0 + (eW1[k] - myW1[k]) * 0.25)
    dd_cache = {}

    def danger_dist(t):
        r = dd_cache.get(t)
        if r is not None:
            return r
        import heapq
        dist = [1e9] * NN
        dist[t] = 0.0
        hq = [(0.0, t)]
        while hq:
            d0, u = heapq.heappop(hq)
            if d0 > dist[u]:
                continue
            for _, v in nb[u]:
                nd = d0 + 1.0 + cell_pen[u]
                if nd < dist[v]:
                    dist[v] = nd
                    heapq.heappush(hq, (nd, v))
        dd_cache[t] = dist
        return dist

    f_next = [None] * len(flag_agents)
    held = set()
    for fi, c in enumerate(flag_agents):
        t = f_target[fi]
        if t is None:
            opts = [c] + [k for _, k in nb[c]]
            good = [k for k in opts if defendable(k) and not (k in bld and bld[k]["owner"] == me and eW1[k] > 0)]
            if eW1[c] == 0 or not good:
                f_next[fi] = c
            else:
                good.sort(key=lambda k: (eW1[k], D[k][base], nk[k]))
                f_next[fi] = good[0]
            continue
        if P["flag_hold"] and c in bld and bld[c]["owner"] == me and defendable(c) and \
                any(eF.get(k) for _, k in nb[c]) and c not in held:
            held.add(c)
            f_next[fi] = c
            continue
        if P["fpath"] > 0 and D[c][t] > 1:
            dt = danger_dist(t)
            opts = [c] + [k for _, k in nb[c]]
            opts.sort(key=lambda k: (dt[k] + cell_pen[k], eW1[k] - myW1[k], nk[k]))
            j = opts[0]
            if j == c and D[c][t] > 0:
                cands = _steps(c, t)
                cands.sort(key=lambda k: (dt[k] + cell_pen[k], eW1[k] - myW1[k], nk[k]))
                j = cands[0]
        else:
            dt = None
            cands = _steps(c, t)
            cands.sort(key=lambda j: (eW1[j] - myW1[j], nk[j]))
            j = cands[0]
        if not defendable(j) and P["flag_joint"]:
            opts = [c] + [k for _, k in nb[c]]
            good = [k for k in opts if defendable(k)]
            if good:
                if dt is not None:
                    good.sort(key=lambda k: (dt[k] + cell_pen[k], eW1[k], nk[k]))
                else:
                    good.sort(key=lambda k: (D[k][t], eW1[k], nk[k]))
                j = good[0]
            else:
                opts.sort(key=lambda k: (eW1[k] - myW1[k], D[k][base], nk[k]))
                j = opts[0]
        if P["hold2"] and j == t and j != c and bld[t]["owner"] == op and rem > 1:
            if eW_within(t, 2) > myW_within(t, 2) * P["hold2"]:
                j = c if defendable(c) else j
        f_next[fi] = j

    # ---------------- warrior planning
    avail = dict(myW)
    w_moves = []   # (from, target_cell, count)
    committed = [0] * NN  # 목표별 배정 수

    def take_near(cell, need, maxdist, partial=False):
        dc = D[cell]
        cand = sorted((dc[j], nk[j], j) for j, c in avail.items() if c > 0 and dc[j] <= maxdist)
        tot = sum(avail[j] for _, _k, j in cand)
        if tot < need and not partial:
            return 0
        left = need
        got = 0
        for d, _k, j in cand:
            if left <= 0:
                break
            n = min(avail[j], left)
            avail[j] -= n
            left -= n
            got += n
            w_moves.append((j, cell, n))
        committed[cell] += got
        return got

    # 상대 깃발 목표 모델(내 목표 선택 방식을 상대 관점에 적용)
    op_tgt = {}
    if P["pred_model"] > 0 and ef_cells:
        op_targets = [i for i, b in bld.items() if b["owner"] != op]
        opairs = []
        for p in ef_cells:
            dp = D[p]
            for t in op_targets:
                d = dp[t]
                if d >= INF:
                    continue
                b = bld[t]
                v = est(t)
                if b["type"] == "ENG" and op_eng == 0:
                    v += P["eng_gain"]
                elif b["type"] == "HALL":
                    v += P["hall_gain"]
                if b["owner"] == me:
                    v = 2.0 * v
                    d += 1
                opairs.append((v / (d + 2.0), p, t))
        opairs.sort(key=lambda q: (-q[0], nk[q[1]], nk[q[2]]))
        used_t = set()
        for u, p, t in opairs:
            if p in op_tgt or t in used_t:
                continue
            op_tgt[p] = t
            used_t.add(t)

    fst = G.setdefault("fstat", {"cap": [0.0, 0.0], "own": [0.0, 0.0], "open": [0.0, 0.0]})
    prior = {"cap": 0.9, "own": 0.35, "open": 0.1}

    def fcat(p):
        b = bld.get(p)
        if b is not None and b["owner"] != op:
            return "cap"
        if b is not None:
            return "own"
        return "open"

    # 지난 턴 관찰로 적 깃발 정지 확률 갱신
    for p, cat in G.get("prev_ef", []):
        if p in G.get("prev_warr", ()):
            continue
        fst[cat][1] += 1.0
        if eF.get(p):
            fst[cat][0] += 1.0

    def enemy_flag_pred(p):
        cat = fcat(p)
        if P["adapt"]:
            a = P["adapt"]
            pstay = (fst[cat][0] + a * prior[cat]) / (fst[cat][1] + a)
        else:
            pstay = prior[cat]
        best = None
        for i, bb in bld.items():
            if bb["owner"] == op:
                continue
            d = D[p][i]
            if best is None or d < best[0] or (d == best[0] and i < best[1]):
                best = (d, i)
        dist = {p: pstay}
        if best is not None and best[0] > 0:
            steps = _steps(p, best[1])
            wmodel = P["pred_model"] if p in op_tgt else 0.0
            share = (1.0 - pstay) * (1.0 - wmodel) / len(steps)
            for j in steps:
                dist[j] = dist.get(j, 0) + share
            if wmodel > 0:
                t2 = op_tgt[p]
                if t2 != p:
                    st2 = _steps(p, t2)
                    st2.sort(key=lambda k: (myW1[k], nk[k]))
                    k2 = st2[0]
                    dist[k2] = dist.get(k2, 0) + (1.0 - pstay) * wmodel
                else:
                    dist[p] = dist.get(p, 0) + (1.0 - pstay) * wmodel
        else:
            dist[p] = 1.0
        return dist


    urgent = []   # (value, cell, need, maxdist)
    for p in ef_cells:
        k = eF[p]
        pred = enemy_flag_pred(p)
        for q, pr in pred.items():
            if pr < 0.15:
                continue
            extra = 0.0
            bq = bld.get(q)
            if bq is not None:
                if bq["owner"] == me:
                    extra = keep_val(q)
                elif bq["owner"] == op and q == p:
                    extra = 2.0 * est(q)
                else:
                    extra = est(q)
            val = pr * (F_COST * k + extra)
            urgent.append((val, q, eW1[q] + 1, 1))

    guard_need = {}
    for i in owned:
        if not ef_cells:
            break
        tF = min(D[p][i] for p in ef_cells)
        if tF > P["guard_tf"]:
            continue
        w = (1.0, 1.0, 0.7, 0.45, 0.3)[tF]
        gm = P["guard_mode"]
        if gm == 0:
            need = eW_within(i, max(1, tF)) + 1
            urgent.append((keep_val(i) * w, i, need, max(1, tF)))
        else:
            need = eW1[i] + 1
            urgent.append((keep_val(i) * w * def_m, i, need, 1))
            if tF >= 2:
                guard_need[i] = (keep_val(i) * w, eW_within(i, tF) + 1)

    for fi, c in enumerate(flag_agents):
        j = f_next[fi]
        if eW1[j] > 0:
            t = f_target[fi]
            v = P["esc_mult"] * (F_COST + (0.5 * tvals[t] if t is not None else 0))
            urgent.append((v, j, _need(eW1[j]), 1))

    merged = {}
    for val, cell, need, md in urgent:
        m = merged.get(cell)
        if m is None:
            merged[cell] = [val, need, md]
        else:
            m[0] += val
            m[1] = max(m[1], need)
            m[2] = max(m[2], md)
    urgent = sorted(((v[0], cell, v[1], v[2]) for cell, v in merged.items()),
                    key=lambda t: (-t[0], nk[t[1]]))
    for val, cell, need, md in urgent:
        if val < 0.5:
            continue
        take_near(cell, need, md)

    # 수비대: 모든 내 건물에 최소 인원
    expo = {}
    for i in owned:
        dd = min(D[i][s] for s in op_spawns)
        if ef_cells:
            dd = min(dd, min(D[i][p] for p in ef_cells) + 1)
        expo[i] = dd
    gar = []
    for i in owned:
        g = P["garrison"] if expo[i] <= P["gar_r"] else 0
        if expo[i] <= 5 and keep_val(i) >= 4:
            g = P["garrison_hot"]
        if bld[i]["type"] in ("ENG", "HALL") and expo[i] <= P["econ_gar_r"]:
            eg = P["econ_gar"] if bld[i]["type"] == "ENG" else P["hall_gar"]
            g = max(g, eg, int(P["econ_gar_f"] * total_eW))
        g = max(g, G.get("defense_needs", {}).get(i, 0))
        g -= committed[i]
        if g > 0:
            gar.append((keep_val(i) / (1.0 + 0.2 * expo[i]), i, g))
    gar.sort(key=lambda t: (-t[0], nk[t[1]]))
    for v, i, g in gar:
        take_near(i, g, P["gar_md"], partial=True)

    # 야전군
    ahead = total_myW >= total_eW + P["ahead_margin"]
    strat = {}

    def add_s(cell, v, need):
        s = strat.get(cell)
        if s is None:
            strat[cell] = [v, need]
        else:
            s[0] += v
            s[1] = max(s[1], need)

    for fi, c in enumerate(flag_agents):
        t = f_target[fi]
        if t is None:
            continue
        need_t = (eW_within(t, P["s_sup_r"]) if P["s_sup_r"] > 1 else eW1[t]) + 1
        cell_t = t
        if P["staging"] and eW.get(t, 0) > 0 and myW1[t] < need_t:
            nbs = [k for _, k in nb[t]]
            if nbs:
                cell_t = min(nbs, key=lambda k: (eW1[k] - myW1[k], D[k][c], nk[k]))
        add_s(cell_t, P["s_sup"] * att_m * tvals[t], need_t)
    for p in ef_cells:
        add_s(p, P["s_chase"] * F_COST * eF[p], eW_within(p, P["chase_r"]) + 1)
    for i, (gv, gn) in guard_need.items():
        if P["guard_far"] > 0:
            add_s(i, gv * P["guard_far"], gn)
    for i, b in bld.items():
        if b["owner"] == op:
            if P["s_enemyb"] > 0:
                need_i = eW_within(i, 2) + 2
                cell_i = i
                if P["staging_b"] and eW.get(i, 0) > 0 and myW1[i] < need_i:
                    nbs = [k for _, k in nb[i]]
                    if nbs:
                        cell_i = min(nbs, key=lambda k: (eW1[k] - myW1[k], D[k][base], nk[k]))
                add_s(cell_i, P["s_enemyb"] * bval(i), need_i)
        elif b["owner"] == me:
            ex = 1.0 / (1.0 + expo[i] * 0.5)
            if P["s_own_mode"] == 0:
                add_s(i, keep_val(i) * ex * P["s_own"], 2 + eW_within(i, 3) // 2)
            else:
                add_s(i, keep_val(i) * ex * P["s_own"] * def_m, eW1[i] + 1)
    # A denial mission reserves an actual force for the chosen economic target.
    # W alone can neutralize only a building with its owner's F on it; otherwise
    # coordination with a capture flag is required to change ownership.
    mission = G.get("mission") or {}
    focus_target = mission.get("target")
    if mission.get("kind") in ("deny", "capture", "economy") and focus_target in bld:
        if bld[focus_target]["owner"] != me:
            need = eW_within(focus_target, 2) + 1
            if eF.get(focus_target) or any(t == focus_target for t in f_target):
                add_s(focus_target, 1.5 * bval(focus_target), need)
    if ahead:
        for j, c in eW_items:
            add_s(j, 0.3 * c, c + 1)

    if P.get("contain") and total_myW >= total_eW:
        for cell in G.get("contain_cells", []):
            need = eW_within(cell, 2) + 1
            add_s(cell, P["contain"] * 3.0, need)
        for cell in op_spawns:
            need = eW_within(cell, 2) + op_spawn_w + 1
            if myW_within(cell, 3) >= need:
                add_s(cell, P["contain"] * 12.0, need)

    remaining = {cell: s[1] - committed[cell] for cell, s in strat.items()}
    spairs = []
    for j, c in avail.items():
        if c <= 0:
            continue
        dj = D[j]
        for cell, s in strat.items():
            if remaining[cell] <= 0:
                continue
            spairs.append((s[0] / (dj[cell] + 1.0), j, cell))
    spairs.sort(key=lambda p: (-p[0], nk[p[1]], nk[p[2]]))
    for sc, j, cell in spairs:
        if avail[j] <= 0 or remaining[cell] <= 0:
            continue
        n = min(avail[j], remaining[cell])
        avail[j] -= n
        remaining[cell] -= n
        w_moves.append((j, cell, n))
    front = targets or [obase]
    lo = P["leftover"]
    if lo == 1 and owned:
        mexp = min(expo[i] for i in owned)
        front = [i for i in owned if expo[i] <= mexp + 2]
    for j in sorted(avail, key=lambda j: nk[j]):
        c = avail[j]
        if c <= 0:
            continue
        if lo == 2:
            t = j
        else:
            t = min(front, key=lambda f: (D[j][f], nk[f]))
        w_moves.append((j, t, c))
        avail[j] = 0

    # 역 순간이동: 아군 역 2개 이상이면 역 경유가 크게 짧은 병력은 역으로 이동 후 순간이동(턴당 1회, 5명)
    tele_cmd = None
    my_st = sorted((i for i, b in bld.items() if b["type"] == "STATION" and b["owner"] == me), key=lambda i: nk[i])
    if P["tele"] and len(my_st) >= 2:
        best = None
        new_moves = []
        for gi, (j, cell, n) in enumerate(w_moves):
            if n <= 0 or j == cell:
                new_moves.append((j, cell, n))
                continue
            d0 = D[j][cell]
            bv = None
            for sA in my_st:
                dA = D[j][sA]
                if dA >= d0:
                    continue
                for sB in my_st:
                    if sB == sA:
                        continue
                    dv = dA + 1 + D[sB][cell]
                    if bv is None or dv < bv[0]:
                        bv = (dv, sA, sB)
            if bv is None or bv[0] > d0 - P["tele_save"]:
                new_moves.append((j, cell, n))
                continue
            dv, sA, sB = bv
            if j == sA:
                sc = (d0 - dv) * min(n, 5)
                if best is None or sc > best[0]:
                    best = (sc, len(new_moves), sA, sB)
                new_moves.append((j, cell, n))
            else:
                new_moves.append((j, sA, n))
        w_moves = new_moves
        if best is not None:
            _, gi, sA, sB = best
            j, cell, n = w_moves[gi]
            k = min(n, 5)
            w_moves[gi] = (j, cell, n - k)
            tele_cmd = ("W", sA, sB, k)
    w_arr = [0] * NN
    if tele_cmd is not None:
        w_arr[tele_cmd[2]] += tele_cmd[3]
    move_cnt = {}
    for j, cell, n in w_moves:
        if n <= 0:
            continue
        if j == cell:
            w_arr[j] += n
            continue
        cands = _steps(j, cell)
        cands.sort(key=lambda k: (-eF.get(k, 0), eW1[k], nk[k]))
        k = cands[0]
        if k == j:
            w_arr[j] += n
            continue
        w_arr[k] += n
        key = (j, _dir(j, k))
        move_cnt[key] = move_cnt.get(key, 0) + n

    # ---------------- flag finalize (safety)
    f_moves = {}
    f_final = {}
    final_turn = rem <= P["final_rush"]
    def safe(k):
        return w_arr[k] >= _need(eW1[k])

    f_tele = None
    if P["tele"] and tele_cmd is None and len(my_st) >= 2 and not (rem <= P["final_rush"]):
        best = None
        for fi, c in enumerate(flag_agents):
            t = f_target[fi]
            if t is None or c not in my_st:
                continue
            for s2 in my_st:
                if s2 == c or not safe(s2):
                    continue
                save = (D[c][t] - 1) - D[s2][t]
                if save >= 2 and (best is None or save > best[0]):
                    best = (save, fi, s2)
        if best is not None:
            f_tele = (best[1], best[2])
            tele_cmd = ("F", flag_agents[best[1]], best[2], 1)

    for fi, c in enumerate(flag_agents):
        j = f_next[fi]
        t = f_target[fi]
        if f_tele is not None and f_tele[0] == fi:
            f_final[f_tele[1]] = f_final.get(f_tele[1], 0) + 1
            continue

        if final_turn:
            # 마지막 턴: 인접한 비소유 건물로 무조건 진입
            opts = [c] + [k for _, k in nb[c]]
            bo = [k for k in opts if k in bld and bld[k]["owner"] != me and k not in f_final]
            if bo:
                bo.sort(key=lambda k: (-tvals.get(k, 0), nk[k]))
                j = bo[0]
            elif not safe(j):
                j = c
        elif not safe(j) and not (P["bold_tgt"] < 1.0 and j == t and j != c and
                                  w_arr[j] >= eW1[j] * P["bold_tgt"]):
            opts = [c] + [k for _, k in nb[c]]
            good = [k for k in opts if safe(k)]
            if good:
                if t is not None:
                    good.sort(key=lambda k: (D[k][t], nk[k]))
                else:
                    good.sort(key=lambda k: (D[k][base], nk[k]))
                j = good[0]
            else:
                opts.sort(key=lambda k: (eW1[k] - w_arr[k], D[k][base], nk[k]))
                j = opts[0]
        f_final[j] = f_final.get(j, 0) + 1
        if j != c:
            key = (c, _dir(c, j))
            f_moves[key] = f_moves.get(key, 0) + 1

    if tele_cmd is not None:
        kd, j, s2, k = tele_cmd
        x, y = _xy(j)
        tx, ty = _xy(s2)
        cmds.append(tele(x, y, kd, k, tx, ty))
    for (c, d), n in sorted(move_cnt.items()):
        x, y = _xy(c)
        cmds.append(move(x, y, "W", n, d))
    for (c, d), n in sorted(f_moves.items()):
        x, y = _xy(c)
        cmds.append(move(x, y, "F", n, d))

    G["prev_ef"] = [(p, fcat(p)) for p in ef_cells]
    G["prev_warr"] = set(k for k in range(NN) if w_arr[k] > 0)
    pr = []
    for i in f_final:
        if i in bld and bld[i]["owner"] != me:
            pr.append((-tvals.get(i, 0), i))
    pr.sort()
    if pr:
        cmds.append(priority([_xy(i) for _, i in pr]))
    # Expose destinations to the search and to the persistent mission controller.
    G["plan"] = {"flags": list(zip(flag_agents, f_target)),
                 "values": {i: bval(i) for i in bld},
                 "keep": {i: keep_val(i) for i in bld},
                 "warriors": list(w_moves), "mission": G.get("mission"),
                 "production": {"F": new_f, "W": new_w, "S": new_s},
                 "flag_target_count": want_f}
    return cmds


def _safe(view, init):
    try:
        return decide(view, init)
    except Exception:
        import traceback
        traceback.print_exc(file=sys.stderr)
        return []


if __name__ == "__main__":
    run(_safe)
