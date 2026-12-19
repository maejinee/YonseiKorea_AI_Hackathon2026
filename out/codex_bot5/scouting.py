"""Scout routes buy score information; unit positions are already public.

Information utility is a bounded proxy for useful unknown symmetric score pairs,
not hidden-score access or a prediction that revealing a score changes its mean.
"""


def known_cells(board, state, team):
    if hasattr(state, "known"):
        return state.known[team]
    return set(board.known) if team == (board.init.team == "K") else set()


def unknown_pairs(board, state, team):
    """One representative and a relevance weight for each uncertain score pair."""
    known = known_cells(board, state, team)
    flags = [p for p in board.cells if state.units[team][1][p]]
    sources = board.production_sources(state, team)
    pairs = {}
    for i, p in enumerate(board.pos):
        mirror = board.n - 1 - p
        key = min(p, mirror)
        if p in known or mirror in known or board.types[i] == "PLAZA":
            continue
        distance = min(board.dist[q][p] for q in flags or sources)
        # Scores can affect a near-term choice; remote information is worth less.
        near = 1.0 / (1.0 + distance / 6.0)
        uncertainty = 1.0 if 5 <= p % board.w <= 9 else 0.55
        relevance = (0.55 if state.owner[i] == team else 1.0) * uncertainty * near
        pairs[key] = max(pairs.get(key, 0.0), relevance)
    return pairs


def information_gain(board, state, team, endpoints):
    """Weighted newly visible symmetric pairs at surviving scout endpoints."""
    pairs = unknown_pairs(board, state, team)
    return _gain(board, pairs, endpoints)


def _gain(board, pairs, endpoints):
    seen = set()
    for p in endpoints:
        x, y = board.xy[p]
        for q in board.pos:
            qx, qy = board.xy[q]
            if max(abs(qx - x), abs(qy - y)) <= 2:
                seen.add(min(q, board.n - 1 - q))
    return sum(pairs.get(p, 0.0) for p in seen)


def threat_map(board, state, team):
    """Conservative one-turn enemy W reach, including affordable production."""
    threat = [0] * board.n
    enemy = 1 - team
    warriors = state.units[enemy][0]
    for p in board.cells:
        n = warriors[p]
        if n:
            threat[p] += n
            for q in board.adj[p]:
                threat[q] += n
    n = state.resources[enemy] // board.cost(state, enemy)
    if n:
        for p in board.production_sources(state, enemy):
            threat[p] += n
            for q in board.adj[p]:
                threat[q] += n
    stations = [p for i, p in enumerate(board.pos)
                if board.types[i] == "STATION" and state.owner[i] == enemy]
    if len(stations) >= 2:
        for q in stations:
            threat[q] += min(5, max(warriors[p] for p in stations if p != q))
    return threat


def endpoints(board, source):
    result = {source: ()}
    for q in board.adj[source]:
        result[q] = (board.directions[source, q],)
    for q in board.adj[source]:
        for r in board.adj[q]:
            result.setdefault(r, (board.directions[source, q], board.directions[q, r]))
    return result


def spawn_site(board, state, team):
    """Propose a single optional scout; search must compare its opportunity cost."""
    if state.turn > 80 or sum(state.units[team][2]) or state.resources[team] < 2:
        return None
    pairs = unknown_pairs(board, state, team)
    if sum(pairs.values()) < 1.0:
        return None
    threats = threat_map(board, state, team)
    best = None
    for source in board.production_sources(state, team):
        safe = [p for p in endpoints(board, source) if threats[p] == 0]
        if not safe:
            continue
        # A scout may need a few moves before information is useful.
        utility = max(_gain(board, pairs, [p]) for p in safe)
        future = max((v / (1.0 + min(board.dist[source][p], board.dist[source][board.n-1-p]) / 2.0)
                      for p, v in pairs.items()), default=0.0)
        rank = utility + future
        if best is None or rank > best[0]:
            best = rank, source
    return best[1] if best is not None and best[0] > 0.15 else None


def route(board, state, team, action):
    """Move existing/new scouts safely; movement at an intermediate cell reveals nothing."""
    scouts = state.units[team][2][:]
    for command in action.commands:
        fields = command.split()
        if fields[:2] == ["SPAWN", "S"]:
            p = board.base[team] if len(fields) == 3 else int(fields[4]) * board.w + int(fields[3])
            scouts[p] += int(fields[2])
    if not any(scouts):
        return [], 0.0
    pairs = unknown_pairs(board, state, team)
    threats = threat_map(board, state, team)
    commands, chosen = [], []
    canonical = lambda p: p if team == 0 else board.n - 1 - p
    for source in sorted(board.cells, key=canonical):
        count = scouts[source]
        if not count:
            continue
        choices = endpoints(board, source)
        safe = [p for p in choices if threats[p] <= action.units[0][p]]
        candidates = safe or list(choices)
        before = _gain(board, pairs, chosen)
        def rank(p):
            gain = _gain(board, pairs, chosen + [p]) - before
            future = max((v / (1.0 + min(board.dist[p][q], board.dist[p][board.n-1-q]) / 2.0)
                          for q, v in pairs.items()), default=0.0)
            danger = max(0, threats[p] - action.units[0][p])
            # A single wasted step is cheaper than entering a potentially fatal cell.
            return gain + 0.65 * future - 5.0 * danger, -len(choices[p]), -canonical(p)
        destination = max(candidates, key=rank)
        chosen.append(destination)
        dirs = choices[destination]
        if dirs:
            x, y = board.xy[source]
            verb = "MOVE2" if len(dirs) == 2 else "MOVE"
            commands.append(f"{verb} {x} {y} S {count} " + " ".join(dirs))
    return commands, _gain(board, pairs, chosen)
