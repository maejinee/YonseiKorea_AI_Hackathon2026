"""Symmetric resource/territory evaluation with an explicit holding horizon.

No opponent policy or opponent name is consulted.  The estimate asks whether
visible troops and affordable reinforcements can reach each building within
1, 3, 6 and 12 turns.  Those are simultaneous *possibilities*, not predictions
that every army will attack every building.  In particular this is a heuristic
terminal evaluation, not a proof that a territory can be held.

Search states are immutable once generated. A small identity cache lives on the
board (never on the state) so action generation and search share the estimates.
"""
from collections import OrderedDict


HORIZONS = (1, 3, 6, 12)


def _context(board, state):
    warriors = [[(p, n) for p, n in enumerate(state.units[t][0]) if n]
                for t in (0, 1)]
    flags = [[p for p, n in enumerate(state.units[t][1]) if n]
             for t in (0, 1)]
    counts = [{kind: sum(o == t and board.types[i] == kind
                        for i, o in enumerate(state.owner))
               for kind in ("ENG", "HALL", "LIBRARY", "HOSPITAL", "STATION")}
              for t in (0, 1)]
    income = [10 + 2 * counts[t]["HALL"] for t in (0, 1)]
    sources = [board.production_sources(state, t) for t in (0, 1)]
    cost = [2 if counts[t]["ENG"] else 3 for t in (0, 1)]
    horizon = min(12, max(0, 161 - state.turn))
    # Multiple endangered economic buildings cannot each spend all production.
    fronts = []
    for t in (0, 1):
        threatened = sum(
            state.owner[i] == t and board.types[i] in ("ENG", "HALL", "HOSPITAL")
            and any(board.dist[p][q] <= 5 for q, _ in warriors[1-t])
            for i, p in enumerate(board.pos))
        fronts.append(max(1.0, min(2.5, 1.0 + 0.5 * max(0, threatened-1))))
    return warriors, flags, counts, income, sources, cost, horizon, fronts


def _metrics(board, state):
    warriors, flags, counts, income, sources, costs, horizon, fronts = _context(board, state)
    thresholds = tuple(min(h, horizon) for h in HORIZONS)
    result = [[], []]
    for i, p in enumerate(board.pos):
        kind, owner = board.types[i], state.owner[i]
        distances = board.dist[p]
        flag_eta = [min((distances[q] for q in flags[t]), default=999) for t in (0, 1)]
        warrior_eta = [min((distances[q] for q, _ in warriors[t]), default=999) for t in (0, 1)]
        # Arrival buckets discount remote units, which also have other missions.
        reachable = [[], []]
        for t in (0, 1):
            buckets = [0.0, 0.0, 0.0, 0.0]
            for q, n in warriors[t]:
                d = distances[q]
                if d > thresholds[3]:
                    continue
                index = 0 if d <= thresholds[0] else 1 if d <= thresholds[1] else 2 if d <= thresholds[2] else 3
                buckets[index] += n/(1+0.10*d)
            total = 0.0
            for n in buckets:
                total += n
                reachable[t].append(total)
        for t in (0, 1):
            enemy = 1-t
            own_sources = sources[t]
            if kind == "HOSPITAL" and owner != t:
                own_sources = own_sources + [p]
            enemy_sources = [q for q in sources[enemy] if q != p or kind != "HOSPITAL"]
            own_source_eta = min(distances[q] for q in own_sources)
            enemy_source_eta = min(distances[q] for q in enemy_sources)
            own_cost = 2 if kind == "ENG" else costs[t]
            enemy_cost = 3 if kind == "ENG" and owner == enemy and counts[enemy]["ENG"] == 1 else costs[enemy]
            own_income = income[t]+(2 if kind == "HALL" and owner != t else 0)
            enemy_income = income[enemy]-(2 if kind == "HALL" and owner == enemy else 0)
            # Potential F production prevents treating an empty enemy army as
            # unable to capture forever; producing F costs a turn of W capacity.
            enemy_flag_eta = min(flag_eta[enemy], enemy_source_eta +
                                 (1 if state.resources[enemy] < 5 else 0))
            own_flag_here = bool(state.units[t][1][p]) or owner != t
            expected_hold, previous, final_safety, final_margin = 0.0, 0, 1.0, 0.0
            worst_safety = 1.0
            for k, raw_h in enumerate(HORIZONS):
                h = min(raw_h, horizon)
                if h <= previous:
                    continue
                # New hospitals start producing on the next turn. For already
                # owned hospitals/base, same-turn spawn and move are legal.
                own_delay = max(1, own_source_eta) + int(kind == "HOSPITAL" and owner != t)
                enemy_delay = max(1, enemy_source_eta)
                own_rounds = max(0, h-own_delay+1)
                enemy_rounds = max(0, h-enemy_delay+1)
                own_budget = (state.resources[t] + own_income*(own_rounds-1)) if own_rounds else 0
                enemy_budget = (state.resources[enemy] + enemy_income*(enemy_rounds-1)) if enemy_rounds else 0
                own_force = reachable[t][k] + 0.75 * own_budget / own_cost / fronts[t]
                enemy_force = reachable[enemy][k] + 0.75 * enemy_budget / enemy_cost / fronts[enemy]
                # W alone cannot neutralize an empty owned building. A resident
                # F can instead be killed and have its flag pulled immediately.
                can_remove = enemy_flag_eta <= h or (own_flag_here and warrior_eta[enemy] <= h)
                deficit = max(0.0, enemy_force-own_force)
                exposure = deficit/(3.0+enemy_force+own_force) if can_remove else 0.0
                if enemy_flag_eta <= h and own_force < 0.5 and not own_flag_here:
                    # A friendly F arriving sooner can contest, but cannot kill.
                    exposure = max(exposure, 0.6 if flag_eta[t] > enemy_flag_eta else 0.2)
                safety = 1.0/(1.0 + 5.0*exposure)
                # A later rescue does not undo an earlier ownership loss.
                worst_safety = min(worst_safety, safety)
                expected_hold += (h-previous)*worst_safety
                previous, final_safety = h, worst_safety
                final_margin = own_force-enemy_force
            if not horizon:
                expected_hold = 0.0
            # Production investments fade naturally when fewer turns remain.
            military_share = 0.65 if state.turn <= 15 else 0.85
            economy = 0.0
            if kind == "HALL":
                economy = 2.0*expected_hold
            elif kind == "ENG":
                # At cost 2, an unchanged W budget yields 50% more W than cost 3.
                # Owned copies are combined below with a max, so a vulnerable
                # additional copy cannot reduce an already secure discount.
                copies = counts[t]["ENG"]
                marginal = 1.0 if owner == t else (0.0 if copies else 1.0)
                economy = 0.5*income[t]*military_share*expected_hold*marginal
            elif kind == "HOSPITAL":
                other_sources = [q for q in sources[t] if q != p] or [board.base[t]]
                weights, saved = 0.0, 0.0
                for j, target in enumerate(board.pos):
                    if j == i or (state.owner[j] == t and board.types[j] not in ("ENG", "HALL")):
                        continue
                    weight = (2.0 if board.types[j] in ("ENG", "HALL") else 1.0)/(3+distances[target])
                    weights += weight
                    saved += weight*max(0, min(board.dist[q][target] for q in other_sources)-distances[target])
                saved_turns = saved/(weights or 1.0)
                # Pipeline troops delivered sooner, not repeated income forever.
                economy = min(expected_hold, saved_turns)*income[t]/costs[t]*0.8
            elif kind == "LIBRARY":
                copies = counts[t]["LIBRARY"]
                factor = 1.0 if owner == t else (0.0 if copies else 1.0)
                targets = sum(o != t for o in state.owner)
                economy = min(targets, 0.28*expected_hold*min(4, len(flags[t])))*factor
            elif kind == "DEPOT" and i not in state.claimed[t]:
                economy = min(15.0, max(0, 40-state.resources[t]))*final_safety
            elif kind == "STATION" and counts[t]["STATION"] >= (2 if owner == t else 1):
                economy = 0.2*expected_hold
            reliability = expected_hold/horizon if horizon else 1.0
            score_value = 8.0*board.scores[i]*(0.5+0.5*reliability)
            result[t].append({"hold_turns": expected_hold, "safety": reliability,
                              "enemy_eta": min(enemy_flag_eta, warrior_eta[enemy] if own_flag_here else 999),
                              "own_eta": min(warrior_eta[t], own_source_eta),
                              "reinforcement_margin": final_margin,
                              "economy_value": economy, "score_value": score_value,
                              "capture_value": score_value+economy})
    for t in (0, 1):
        for kind in ("ENG", "LIBRARY"):
            indexes = [i for i, typ in enumerate(board.types) if typ == kind and state.owner[i] == t]
            total = sum(result[t][i]["economy_value"] for i in indexes)
            strongest = max((result[t][i]["economy_value"] for i in indexes), default=0)
            for i in indexes:
                result[t][i]["economy_value"] *= strongest/(total or 1.0)
                result[t][i]["capture_value"] = result[t][i]["score_value"]+result[t][i]["economy_value"]
    for t in (0, 1):
        for i, metric in enumerate(result[t]):
            if state.owner[i] == 1-t:
                opposite = result[1-t][i]
                metric["capture_value"] += opposite["score_value"] + opposite["economy_value"]
    return result


def _cached_metrics(board, state):
    cache = getattr(board, "_economic_cache", None)
    if cache is None:
        cache = board._economic_cache = OrderedDict()
    key = (id(state), tuple(board.scores))
    found = cache.get(key)
    if found is not None and found[0] is state:
        cache.move_to_end(key)
        return found[1]
    metrics = _metrics(board, state)
    cache[key] = (state, metrics)
    if len(cache) > 32:
        cache.popitem(last=False)
    return metrics


def building_metrics(board, state, team):
    """Read-only metrics aligned with board.pos; caller must not mutate them.

    economy_value is a marginal gain/keep value in resource-equivalent units.
    capture_value additionally includes denial of an enemy-owned building.
    Assumes search states are not subsequently mutated in place.
    """
    return _cached_metrics(board, state)[team]


def terminal_value(board, state):
    """Integer lexicographic encoding, exact for supplied half-integer estimates.

    Actual hidden scores and their historical occupation are unavailable, so
    the ordering is exact for the model's estimates, not necessarily reality.
    Bounds follow 160 turns, max 4 per building, public income, and unit costs.
    """
    max_score = 4*len(board.pos)
    occupation_bound = 2*160*max_score  # Twice score-turns.
    income = 10+2*board.types.count("HALL")
    resources_bound = 10+160*income+15*board.types.count("DEPOT")
    unit_bound = 3*resources_bound  # Loose bound, also covers discounted W.
    unit_radix = 2*unit_bound+1
    occupation_radix = 2*occupation_bound+1
    max_rank = ((2*max_score)*occupation_radix+occupation_bound)*unit_radix+unit_bound
    if state.winner >= 0:
        return (1 if state.winner == 0 else -1)*(2*max_rank+161-state.turn)
    score_difference = sum(board.scores[i]*(1 if o == 0 else -1 if o == 1 else 0)
                           for i, o in enumerate(state.owner))
    occupation_difference = state.occupation[0]-state.occupation[1]
    units = [sum(state.units[t][0])*3+sum(state.units[t][1])*5+sum(state.units[t][2])*2
             for t in (0, 1)]
    rank = ((round(2*score_difference)*occupation_radix+round(2*occupation_difference))
            * unit_radix+units[0]-units[1])
    return rank+(max_rank if rank > 0 else -max_rank if rank < 0 else 0)


def evaluate(board, state):
    """Zero-sum heuristic utility from Y's point of view."""
    remaining = max(0, 161-state.turn)
    if state.winner >= 0 or remaining == 0:
        return terminal_value(board, state)
    metrics = _cached_metrics(board, state)
    material_weight = min(1.0, remaining/18.0)
    value = [0.0, 0.0]
    for t in (0, 1):
        nflags = sum(state.units[t][1])
        # Capture workers are useful; storing more of them has sharply lower
        # marginal value than the old constant 7 per F.
        flag_value = sum((5.0, 4.5, 3.5, 2.5, 1.5, 1.0)[:min(nflags, 6)])
        flag_value += 0.35*max(0, nflags-6)
        value[t] += material_weight*(3*sum(state.units[t][0])+flag_value+
                                    0.4*sum(state.units[t][2])+state.resources[t])
        flags = [p for p, n in enumerate(state.units[t][1]) if n]
        potential = []
        for i, p in enumerate(board.pos):
            metric = metrics[t][i]
            if state.owner[i] == t:
                value[t] += metric["score_value"]+metric["economy_value"]
            elif flags:
                distance = min(board.dist[p][f] for f in flags)+(state.owner[i] >= 0)
                if distance < remaining:
                    potential.append(metric["capture_value"]*metric["safety"]/(distance+3))
        # One F cannot simultaneously realize the potential of every building.
        potential.sort(reverse=True)
        value[t] += material_weight*0.45*sum(v/(1+0.35*i)
                                            for i, v in enumerate(potential[:max(1, min(nflags, 5))]))
        value[t] += 0.002*state.occupation[t]
    return value[0]-value[1]
