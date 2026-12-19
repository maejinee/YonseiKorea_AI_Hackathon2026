"""Small submission-local forward model for simultaneous turns.

Only observed inputs and remembered depot ownership are used. Unknown scores
stay unknown. The official engine is used only in the external test suite.
"""
from protocol import BALANCE, View


def advance(view, my_commands, enemy_commands, bot, claimed):
    teams = (view.team, view.opp)
    groups, resources = {}, {}
    for team, commands in zip(teams, (my_commands, enemy_commands)):
        groups[team], _, resources[team] = bot.decode(view, commands, team)
    armies = {team: bot.arrivals(groups[team]) for team in teams}
    buildings = [dict(b) for b in view.buildings]
    by_pos = {(b["x"], b["y"]): b for b in buildings}
    for b in buildings:
        if b["owner"] == "N" and b["stage"] == 1:
            b["stage"] = 0
    for i, p in enumerate(bot.cells):
        a, b = (armies[t][i] for t in teams)
        killed = min(a[0], b[0])
        a[0] -= killed
        b[0] -= killed
        for winner, victim in ((0, 1), (1, 0)):
            if armies[teams[winner]][i][0] > 0:
                v = armies[teams[victim]][i]
                building = by_pos.get(p)
                if v[1] and building and building["owner"] == teams[victim]:
                    building["owner"], building["stage"] = "N", 1
                v[1] = v[2] = 0
    for team in teams:
        halls = sum(b["owner"] == team and b["type"] == "HALL" for b in buildings)
        resources[team] = min(40, resources[team] + 10 + 2 * halls)
    libraries = {t: any(b["owner"] == t and b["type"] == "LIBRARY" for b in buildings) for t in teams}
    claimed = {t: set(claimed[t]) for t in teams}
    depot_bonus = {t: 0 for t in teams}
    for team, commands in zip(teams, (my_commands, enemy_commands)):
        opponent = view.opp if team == view.team else view.team
        candidates = {}
        for p, b in by_pos.items():
            i = bot.index[p]
            if armies[team][i][1] and not armies[opponent][i][1] and b["owner"] != team:
                candidates[p] = b
        order = []
        for line in commands:
            tokens = line.split()
            if tokens[0] == "PRIORITY":
                coords = list(map(int, tokens[1:]))
                order = list(zip(coords[::2], coords[1::2]))
        flip = view.init.bases[team][0] * 2 > view.init.width - 1
        rest = sorted(candidates, key=lambda p: (-max(0, candidates[p]["score"]),
                         (view.init.height - 1 - p[1], view.init.width - 1 - p[0]) if flip else (p[1], p[0])))
        for p in order + rest:
            b = candidates.pop(p, None)
            if b is None:
                continue
            cost = (4 if b["type"] == "PLAZA" else 2) - libraries[team]
            if resources[team] < cost:
                continue
            resources[team] -= cost
            if b["owner"] == "N":
                b["owner"], b["stage"] = team, 2
                if b["type"] == "DEPOT" and p not in claimed[team]:
                    claimed[team].add(p)
                    depot_bonus[team] += 15
            else:
                b["owner"], b["stage"] = "N", 1
    for team in teams:
        resources[team] = min(40, resources[team] + depot_bonus[team])
    units = []
    for team in ("Y", "K"):
        for kind, ki in (("F", 1), ("W", 0), ("S", 2)):
            for i, (x, y) in enumerate(bot.cells):
                n = armies[team][i][ki]
                if n:
                    units.append({"team": team, "kind": kind, "x": x, "y": y, "count": n})
    return View(view.turn + 1, view.init, resources[view.team], resources[view.opp], units, buildings), claimed


def evaluate(view, bot):
    remaining = max(0, BALANCE["total_turns"] - view.turn + 1)
    future = min(1.0, remaining / 30.0)
    known = bot.strategy.state["known"]
    own, enemy = view.team, view.opp
    value = future * (view.my_resource - view.opp_resource)
    flags = {own: [], enemy: []}
    for u in view.units:
        sign = 1 if u["team"] == own else -1
        value += sign * future * {"W": 3.0, "F": 8.0, "S": 2.0}[u["kind"]] * u["count"]
        if u["kind"] == "F":
            flags[u["team"]].append((u["x"], u["y"]))
    eng = {t: sum(b["owner"] == t and b["type"] == "ENG" for b in view.buildings) for t in flags}
    for b in view.buildings:
        p = b["x"], b["y"]
        score = b["score"] if b["score"] >= 0 else known.get(p[1] * 15 + p[0], 3.0 if 5 <= p[0] <= 9 else 1.5)
        worth = 8.0 * score + future * {"ENG": 65, "HALL": 26, "HOSPITAL": 15, "LIBRARY": 4, "DEPOT": 3}.get(b["type"], 0)
        if b["owner"] in flags:
            worth_owned = worth
            if b["type"] == "ENG" and eng[b["owner"]] > 1:
                worth_owned -= 32 * future
            value += (1 if b["owner"] == own else -1) * worth_owned
        for team in flags:
            if b["owner"] != team and flags[team]:
                distance = min(bot.distance(p, f) for f in flags[team])
                if distance <= remaining:
                    value += (1 if team == own else -1) * future * 0.3 * worth / (distance + 2)
    return value
