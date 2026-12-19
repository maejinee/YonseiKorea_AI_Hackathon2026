"""Economy-aware simultaneous search; no enemy identity inference."""
from random import Random
from time import perf_counter
from actions import Generator
from evaluation import evaluate
from legacy_eval import evaluate as legacy_evaluate
from matrix import solve_matrix
from settings import OPTIONS
from tactical import response
from tree_search import Node, SearchTimeout, run as run_tree
from world import Board


class SearchBot:
    def __init__(self, init, options=None):
        self.options = dict(OPTIONS, **(options or {}))
        self.board = Board(init)
        self.generator = Generator(self.board,self.options)
        self.team = int(init.team == "K")
        self.opening, self.mission = "adaptive", None
        self.rng = Random(sum((p+1)*(len(self.board.adj[p])+1) for p in self.board.cells)+101*self.team)
        self.stats, self.opening_report = {}, {}
        self.root_known, self.info_weights = [set(),set()],[{},{}]

    def check_time(self):
        if perf_counter() >= self.deadline:
            raise SearchTimeout()

    def value(self, state):
        base = (evaluate if self.options["adaptive_economy"] else legacy_evaluate)(self.board,state)
        if not self.options["scouting"] or state.turn > 160 or state.winner >= 0:
            return base
        for t in (0,1):
            gain = sum(w for p,w in self.info_weights[t].items()
                       if p in state.known[t] and p not in self.root_known[t])
            base += (1 if t == 0 else -1)*min(5.0,gain)*min(1.0,(161-state.turn)/10)
        return base

    def prepare_information(self, state):
        self.root_known, self.info_weights = [set(s) for s in state.known],[{},{}]
        for t in (0,1):
            sources = [p for p in self.board.cells if state.units[t][1][p]] or self.board.production_sources(state,t)
            for p in self.board.pos:
                mirror, canonical = self.board.n-1-p,min(p,self.board.n-1-p)
                if canonical in self.info_weights[t] or p in state.known[t]:continue
                distance = min(min(self.board.dist[s][p],self.board.dist[s][mirror]) for s in sources)
                if distance <= min(12,160-state.turn):
                    self.info_weights[t][canonical] = (1.5 if 5 <= p%self.board.w <= 9 else 0.6)/(1+distance/4)

    @staticmethod
    def unique(actions):
        found, result = set(), []
        for action in actions:
            if action.commands not in found:
                result.append(action);found.add(action.commands)
        return result

    def choose_opening(self, state):
        names = ["adaptive","expand","economy","forward","military","opening_fw","deny"]
        if self.options["scouting"]:names.append("opening_scout")
        threats, values, completed = ["expand","military","deny"],[],[]
        for name in names:
            row=[]
            for enemy in threats:
                sim=state
                for _ in range(14):
                    self.check_time()
                    profiles=[name,enemy] if self.team == 0 else [enemy,name]
                    sim=self.board.step(sim,self.generator.get(sim,0,profiles[0]),self.generator.get(sim,1,profiles[1]))
                    if sim.winner >= 0:break
                row.append(self.value(sim)*(1 if self.team == 0 else -1))
            values.append(row);completed.append(name)
            ranking=[0.6*min(r)+0.4*sum(r)/len(r) for r in values]
            self.opening=completed[max(range(len(ranking)),key=ranking.__getitem__)]
            self.opening_report={"names":completed[:],"threats":threats,"horizon":14,
                                 "matrix":[r[:] for r in values],"selected":self.opening}

    def next_node(self, state, previous):
        self.check_time()
        actions=[]
        for t in (0,1):
            carry=previous[t]
            choices=[]
            for name in dict.fromkeys([carry.label,"hold","deny"]):
                self.check_time()
                focus=getattr(carry,"mission",None) if self.options["mission_focus"] and name == carry.label else None
                choices.append(self.generator.get(state,t,name,focus=focus))
            actions.append(self.unique(choices))
        return Node(state,actions,self.value(state))

    def depth_two(self, root):
        rows=sorted(range(len(root.actions[0])),key=lambda i:-sum(root.prior[i]))[:3]
        cols=sorted(range(len(root.actions[1])),key=lambda j:sum(r[j] for r in root.prior))[:3]
        revised=[r[:] for r in root.prior]
        for i in rows:
            for j in cols:
                self.check_time()
                a,b=root.actions[0][i],root.actions[1][j]
                state=self.board.step(root.state,a,b)
                if state.winner >= 0 or state.turn > 160:continue
                child=self.next_node(state,(a,b));matrix=[]
                for aa in child.actions[0]:
                    row=[]
                    for bb in child.actions[1]:
                        self.check_time()
                        row.append(self.value(self.board.step(state,aa,bb)))
                        self.stats["transitions"]+=1
                    matrix.append(row)
                revised[i][j]=solve_matrix(matrix,64)[0]
        self.stats["depth"]=2
        return revised

    def decide(self, view):
        started=perf_counter()
        self.deadline=started+(1.5 if view.turn == 1 else self.options["turn_budget"])
        state=self.board.observe(view)
        self.prepare_information(state)
        self.stats={"depth":1,"transitions":0,"simulations":0}
        if view.turn == 1:
            try:self.choose_opening(state)
            except SearchTimeout:self.opening_report["incomplete"]=True
            self.deadline=min(started+2.65,perf_counter()+self.options["turn_budget"])
        if self.mission and self.mission.get("until",0) < state.turn:self.mission=None
        preferred=self.opening if state.turn <= 15 else "adaptive"
        names=list(dict.fromkeys([preferred,"adaptive","economy","hold","deny","military","expand","forward"]))
        if self.options["scouting"] and state.turn < 140:names.append("scout")
        if state.turn == 1:names.extend(["opening_fw"]+(["opening_scout"] if self.options["scouting"] else []))
        actions=[[],[]]
        for name in names:
            for t in (0,1):actions[t].append(self.generator.get(state,t,name))
            if perf_counter() > self.deadline-0.12:break
        if self.options["mission_focus"] and self.mission:
            actions[self.team].append(self.generator.get(state,self.team,preferred,focus=self.mission))
        actions=[self.unique(a) for a in actions]
        payoff=[]
        for a in actions[0]:
            row=[]
            for b in actions[1]:
                row.append(self.value(self.board.step(state,a,b)));self.stats["transitions"]+=1
            payoff.append(row)
        value,p,q,gap=solve_matrix(payoff,96)
        if self.options["responses"] and perf_counter() < self.deadline-0.07:
            for t in (0,1):
                mixture=(p,q)[t]
                seed=actions[t][max(range(len(mixture)),key=mixture.__getitem__)]
                improved=response(self.board,state,t,seed,actions[1-t],(q,p)[t],self.deadline-0.04)
                improved.mission=getattr(seed,"mission",None)
                if improved.commands not in {a.commands for a in actions[t]}:actions[t].append(improved)
            for i,a in enumerate(actions[0]):
                if i == len(payoff):payoff.append([])
                for j,b in enumerate(actions[1]):
                    if j == len(payoff[i]):
                        payoff[i].append(self.value(self.board.step(state,a,b)));self.stats["transitions"]+=1
            value,p,q,gap=solve_matrix(payoff,96)
        root=Node(state,actions,value,payoff,(p,q))
        try:
            if self.options["search_mode"] == "mcts":run_tree(self,root)
            elif self.options["search_mode"] == "depth":payoff=self.depth_two(root)
        except SearchTimeout:self.stats["budget_reached"]=True
        if root.visits:
            payoff=[r[:] for r in payoff]
            for (i,j),count in root.counts.items():payoff[i][j]=(root.totals[i,j]+payoff[i][j])/(count+1)
        if self.options["mission_focus"] and self.mission and state.turn < 150:
            for i,a in enumerate(actions[self.team]):
                mission=getattr(a,"mission",None)
                if mission and mission.get("target") == self.mission.get("target"):
                    if self.team == 0:payoff[i]=[v+1.0 for v in payoff[i]]
                    else:
                        for row in payoff:row[i]-=1.0
        value,p,q,gap=solve_matrix(payoff,128)
        distribution=(p,q)[self.team];target=self.rng.random();index=len(distribution)-1
        for i,probability in enumerate(distribution):
            target-=probability
            if target <= 0:index=i;break
        chosen=actions[self.team][index];mission=getattr(chosen,"mission",None)
        if self.options["mission_focus"] and mission:
            same=self.mission and self.mission.get("target") == mission.get("target") and self.mission.get("kind") == mission.get("kind")
            until=self.mission["until"] if same else state.turn+mission.get("horizon",3)
            self.mission=dict(mission,until=until)
        self.stats.update(value=value,gap=gap,profile=chosen.label,mission=self.mission,
                          probabilities=distribution,actions=[a.label for a in actions[self.team]],
                          elapsed_ms=1000*(perf_counter()-started))
        return list(chosen.commands)
