"""Symmetric action abstraction: intentions are choices, not opponent identities."""
import policy_core as core
from scouting import route, spawn_site

PROFILES = {
    "balanced": {},
    "expand": {"f_cap_early": 8, "f_cap_mid": 6, "econ_gar": 5, "hall_gar": 5,
               "danger_mult": 0.6, "bold": 0.8, "s_sup": 1.2},
    "economy": {"f_cap_early": 5, "eng_gain": 65, "hall_gain": 16, "econ_gar": 9},
    "forward": {"f_cap_early": 5, "eng_gain": 35, "s_sup": 1.8, "hospital_scale": 2.0},
    "raid": {"f_cap_early": 6, "f_cap_mid": 5, "bold": 0.65, "garrison_hot": 1,
             "econ_gar": 3, "hall_gar": 3, "s_chase": 4.0, "s_sup": 1.1,
             "guard_tf": 3, "danger_mult": 0.8},
    "hold": {"f_cap_early": 4, "f_cap_mid": 3, "bold": 1.25, "garrison": 2,
             "garrison_hot": 3, "econ_gar": 10, "hall_gar": 10, "s_own": 1.0},
    "pressure": {"f_cap_early": 4, "f_cap_mid": 3, "bold": 0.7, "s_sup": 2.0,
                 "s_enemyb": 0.8, "s_chase": 3.0, "staging": 0, "contain": 1.0},
    "adaptive": {},
    "military": {"f_cap_early": 2, "f_cap_mid": 2, "f_cap_late": 2,
                 "w_floor": 2, "s_sup": 1.2, "econ_gar": 10, "hall_gar": 10},
    "deny": {"f_cap_early": 4, "f_cap_mid": 3, "s_sup": 1.5,
             "s_enemyb": 0.65, "staging_b": 1, "bold": 0.9},
    "scout": {"f_cap_early": 5, "f_cap_mid": 4},
    "opening_fw": {"opening": "fw", "w_floor": 1, "f_cap_early": 5},
    "opening_scout": {"opening": "fws", "w_floor": 1, "f_cap_early": 5},
}


class Generator:
    def __init__(self, board, options=None):
        self.board = board
        self.options = options or {}
        self.static = []
        for team in (0,1):
            self.static.append({
                "pas": [p in board.cells for p in range(board.n)],
                "nb": [[(board.directions[p,q],q) for q in board.adj[p]] for p in range(board.n)],
                "D": board.dist, "base": board.base[team], "obase": board.base[1-team],
                "nk": list(range(board.n))[::-1] if board.base[team] % board.w > board.w//2 else list(range(board.n)),
            })
        self.last_plan = None

    def metrics(self, state, team):
        from evaluation import building_metrics
        return building_metrics(self.board, state, team)

    def mission(self, state, team, profile, metrics, focus):
        board = self.board
        if not self.options.get("mission_focus", True):
            return None
        if isinstance(focus, int):
            focus = {"kind": "capture", "target": focus}
        if focus:
            p = focus.get("target")
            i = board.at.get(p)
            owned = i is not None and state.owner[i] == team
            valid = i is not None and (owned if focus.get("kind") == "hold" else not owned)
            if valid and state.turn <= focus.get("until", state.turn):
                return dict(focus)
        kind = "deny" if profile == "deny" else ("hold" if profile in ("hold", "military") else "capture")
        if profile == "economy":
            kind = "economy"
        if profile == "adaptive":
            threatened = [i for i in range(len(board.pos))
                          if state.owner[i] == team and board.types[i] in ("ENG", "HALL", "HOSPITAL")
                          and metrics[i]["enemy_eta"] <= 4 and metrics[i]["safety"] < 0.75]
            kind = "hold" if threatened else "economy"
        sources = [p for p in board.cells if state.units[team][1][p]] or board.production_sources(state, team)
        choices = []
        for i, p in enumerate(board.pos):
            own, economic = state.owner[i], board.types[i] in ("ENG", "HALL", "HOSPITAL")
            if kind == "hold":
                if own != team or not economic or metrics[i]["enemy_eta"] > 6:
                    continue
                value = (metrics[i]["economy_value"] + 8 * board.scores[i]) / (1 + metrics[i]["enemy_eta"])
            else:
                if own == team or (kind == "deny" and (own != 1-team or not economic)):
                    continue
                if kind == "economy" and not economic:
                    continue
                eta = min(board.dist[q][p] for q in sources)
                if eta > 160 - state.turn:
                    continue
                value = metrics[i]["capture_value"] / (3 + eta)
            choices.append((value, -(p if team == 0 else board.n - 1 - p), p))
        if not choices:
            return None
        target = max(choices)[2]
        return {"kind": kind, "target": target, "horizon": 4,
                "reason": {"deny": "interrupt enemy economy", "hold": "retain threatened production",
                           "economy": "capture durable economic value", "capture": "capture durable points"}[kind]}

    def get(self, state, team, profile="balanced", focus=None):
        board = self.board
        params = dict(core.PARAMS)
        params.update(PROFILES["balanced" if profile=="wait" else profile])
        params["f_cap_late"] = PROFILES["balanced" if profile == "wait" else profile].get("f_cap_late", 4)
        params["late_att"], params["late_def"] = 1.8, 1.3
        metrics = self.metrics(state, team) if (self.options.get("adaptive_economy", True)
                                               or self.options.get("mission_focus", True)) else None
        if profile == "adaptive":
            own_w, enemy_w = sum(state.units[team][0]), sum(state.units[1-team][0])
            threatened = any(state.owner[i] == team and board.types[i] in ("ENG", "HALL", "HOSPITAL")
                             and metrics[i]["enemy_eta"] <= 4 and metrics[i]["safety"] < 0.75
                             for i in range(len(board.pos))) if metrics else False
            if threatened or enemy_w > own_w + 4:
                params.update(PROFILES["military"])
            else:
                params.update(PROFILES["economy"])
                params["f_cap_mid"] = 5
        g = dict(self.static[team])
        g["known"] = {p: board.scores[i] for i,p in enumerate(board.pos)}
        g["claimed"] = {board.pos[i] for i in state.claimed[team]}
        g["hospital_values"] = {p: params.get("hospital_scale",1.0)*board.hospital_value(state,team,p)
                                  for i,p in enumerate(board.pos) if board.types[i] == "HOSPITAL"}
        mission = self.mission(state, team, profile, metrics, focus) if metrics else None
        g["mission"] = mission
        if mission:
            target = mission["target"]
            g["focus"] = {target: 2.0}
            if mission["kind"] == "hold":
                g["keep_focus"] = {target: 1.6}
        if self.options.get("adaptive_economy", True):
            scale = 1.25 if profile in ("economy", "adaptive") else 1.0
            g["economic_values"], g["economic_keep"] = {}, {}
            for i, p in enumerate(board.pos):
                m = metrics[i]
                bonus = max(0, m["economy_value"])
                # capture_value already includes denial; avoid inventing ownership
                # change from W-only occupation of an empty enemy building.
                denial = max(0, m["capture_value"] - m["score_value"] - bonus)
                g["economic_values"][p] = scale * bonus + denial
                g["economic_keep"][p] = bonus
            g["defense_needs"] = {}
            for i, p in enumerate(board.pos):
                if state.owner[i] != team or board.types[i] not in ("ENG", "HALL", "HOSPITAL"):
                    continue
                if metrics[i]["enemy_eta"] <= 4:
                    nearby = sum(n for q, n in enumerate(state.units[1-team][0])
                                 if n and board.dist[p][q] <= 3)
                    if nearby:
                        # Reaching and retaining this amount is still checked by search.
                        g["defense_needs"][p] = nearby + 1
        if self.options.get("scouting", True) and profile in ("scout", "opening_scout"):
            if profile == "scout" or state.turn == 1:
                g["scout_spawn"] = spawn_site(board, state, team)
        g["contain_cells"] = []
        if params.get("contain"):
            enemy_sources = board.production_sources(state,1-team)
            for p in board.chokes:
                if min(board.dist[p][q] for q in enemy_sources) <= 5:
                    g["contain_cells"].append(p)
        old_g, old_p = core.G, core.P
        core.G, core.P = g, params
        try:
            commands = core.decide(board.view(state,team),board.inits[team])
        finally:
            core.G, core.P = old_g, old_p
        self.last_plan = g.get("plan")
        if profile=="wait":
            commands=[c for c in commands if c.startswith(("SPAWN","PRIORITY"))]
        action=board.decode(state,team,commands,profile)
        scout_commands, info = route(board, state, team, action)
        if scout_commands:
            action = board.decode(state, team, list(commands) + scout_commands, profile)
        action.goals=g["plan"]["flags"]
        action.mission = mission
        action.info_gain = info
        return action

    def candidates(self,state,team,names):
        result, seen = [], set()
        for name in names:
            action = self.get(state,team,name)
            if action.commands not in seen:
                seen.add(action.commands)
                result.append(action)
        return result
