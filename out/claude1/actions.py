"""Symmetric action abstraction: intentions are choices, not opponent identities."""
import policy_core as core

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
}


class Generator:
    def __init__(self, board):
        self.board = board
        self.static = []
        for team in (0,1):
            self.static.append({
                "pas": [p in board.cells for p in range(board.n)],
                "nb": [[(board.directions[p,q],q) for q in board.adj[p]] for p in range(board.n)],
                "D": board.dist, "base": board.base[team], "obase": board.base[1-team],
                "nk": list(range(board.n))[::-1] if board.base[team] % board.w > board.w//2 else list(range(board.n)),
            })
        self.last_plan = None

    def get(self, state, team, profile="balanced"):
        board = self.board
        params = dict(core.PARAMS)
        params.update(PROFILES["balanced" if profile=="wait" else profile])
        params["f_cap_late"] = 4
        # 깃발병 안전 기준은 어떤 성향에서도 낮추지 않는다
        params["bold"] = max(1.0, params["bold"])
        params["bold_tgt"] = max(1.0, params.get("bold_tgt", 1.0))
        params["late_att"], params["late_def"] = 1.8, 1.3
        g = dict(self.static[team])
        g["known"] = {p: board.scores[i] for i,p in enumerate(board.pos)}
        g["claimed"] = {board.pos[i] for i in state.claimed[team]}
        g["hospital_values"] = {p: params.get("hospital_scale",1.0)*board.hospital_value(state,team,p)
                                  for i,p in enumerate(board.pos) if board.types[i] == "HOSPITAL"}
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
        action.goals=g["plan"]["flags"]
        return action

    def candidates(self,state,team,names):
        result, seen = [], set()
        for name in names:
            action = self.get(state,team,name)
            if action.commands not in seen:
                seen.add(action.commands)
                result.append(action)
        return result
