"""Bounded simultaneous-move Monte Carlo tree search with Exp3 selection.

Both sides select before the turn resolves. Payoff estimates use resource-scale
leaf values; finite-budget/action-abstraction errors preclude a Nash guarantee.
"""
from math import exp, log, tanh


class SearchTimeout(Exception):
    pass


class Node:
    def __init__(self, state, actions, baseline, prior=None, mixtures=None):
        self.state, self.actions, self.baseline = state, actions, baseline
        self.children, self.totals, self.counts = {}, {}, {}
        self.prior, self.visits = prior, 0
        self.weights = []
        for t in (0, 1):
            n = len(actions[t])
            p = mixtures[t] if mixtures else [1/n]*n
            self.weights.append([log(0.65*v+0.35/n) for v in p])

    def sample(self, rng):
        chosen, distributions = [], []
        for t in (0, 1):
            largest = max(self.weights[t])
            raw = [exp(max(-50.0, v-largest)) for v in self.weights[t]]
            total = sum(raw)
            p = [0.85*v/total+0.15/len(raw) for v in raw]
            target, pick = rng.random(), len(p)-1
            for i, probability in enumerate(p):
                target -= probability
                if target <= 0:
                    pick = i
                    break
            chosen.append(pick); distributions.append(p)
        return tuple(chosen), distributions

    def update(self, key, distributions, value):
        self.visits += 1
        self.totals[key] = self.totals.get(key, 0.0)+value
        self.counts[key] = self.counts.get(key, 0)+1
        reward = 0.5+0.5*tanh((value-self.baseline)/100.0)
        for t, gain in ((0, reward), (1, 1-reward)):
            i = key[t]
            self.weights[t][i] += 0.15*gain/(len(self.actions[t])*distributions[t][i])


def run(bot, root):
    occupied = [p for i,p in enumerate(bot.board.pos) if root.state.owner[i] >= 0
                and any(root.state.units[t][1][p] for t in (0,1))]
    contested = any(sum(root.state.units[1-root.state.owner[bot.board.at[p]]][0][q]
                        for q in [p]+bot.board.adj[p]) for p in occupied)
    cap = bot.options["max_depth"]
    cap = cap if contested or root.state.turn >= 150 else min(4,cap)
    bot.stats["depth_limit"] = cap
    for _ in range(bot.options["simulations"]):
        bot.check_time()
        node, path, depth = root, [], 0
        while depth < cap:
            bot.check_time()
            key, distributions = node.sample(bot.rng)
            path.append((node,key,distributions))
            a,b = node.actions[0][key[0]],node.actions[1][key[1]]
            child = node.children.get(key)
            if child is None:
                state = bot.board.step(node.state,a,b)
                bot.stats["transitions"] += 1
            else:
                state = child.state
            depth += 1
            if state.winner >= 0 or state.turn > 160 or depth == cap:
                value = bot.value(state)
                break
            if child is None:
                child = bot.next_node(state,(a,b))
                node.children[key] = child
            node = child
        for visited,key,p in path:
            visited.update(key,p,value)
        bot.stats["simulations"] += 1
        bot.stats["depth"] = max(bot.stats["depth"],depth)
