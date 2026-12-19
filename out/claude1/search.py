"""Depth-limited simultaneous minimax over a state-dependent action abstraction.

Each node is a zero-sum matrix game. Both sides choose without observing the
other side's current command. Regret matching approximates its mixed solution.
"""
from random import Random
from time import perf_counter
from actions import Generator, PROFILES
from world import Board
from tactical import response
from safety import FlagGuard


def solve_matrix(matrix, iterations=160):
    rows, cols = len(matrix), len(matrix[0])
    positive_r, positive_c = [0.0]*rows, [0.0]*cols
    average_r, average_c = [0.0]*rows, [0.0]*cols
    low, high = min(map(min,matrix)), max(map(max,matrix))
    scale = max(1.0, high-low)
    a = [[(v-low)/scale for v in row] for row in matrix]
    warmup=iterations//4
    for iteration in range(iterations):
        sr, sc = sum(positive_r), sum(positive_c)
        p = [v/sr for v in positive_r] if sr else [1/rows]*rows
        q = [v/sc for v in positive_c] if sc else [1/cols]*cols
        u = [sum(v*q[j] for j,v in enumerate(row)) for row in a]
        v = [sum(p[i]*a[i][j] for i in range(rows)) for j in range(cols)]
        expected = sum(p[i]*u[i] for i in range(rows))
        for i in range(rows):
            positive_r[i] = max(0.0,positive_r[i]+u[i]-expected)
            if iteration>=warmup:average_r[i] += p[i]
        for j in range(cols):
            positive_c[j] = max(0.0,positive_c[j]+expected-v[j])
            if iteration>=warmup:average_c[j] += q[j]
    p, q = [v/(iterations-warmup) for v in average_r], [v/(iterations-warmup) for v in average_c]
    lower = min(sum(p[i]*matrix[i][j] for i in range(rows)) for j in range(cols))
    upper = max(sum(q[j]*matrix[i][j] for j in range(cols)) for i in range(rows))
    return (lower+upper)/2, p, q, max(0.0,upper-lower)


def evaluate(board, state):
    if state.winner>=0:
        return (1000000-100*state.turn)*(1 if state.winner==0 else -1)
    remaining = max(0,161-state.turn)
    future = min(1.0,remaining/25)
    scores = [sum(board.scores[i] for i,o in enumerate(state.owner) if o==t) for t in (0,1)]
    material = [sum(state.units[t][0])*3+sum(state.units[t][1])*7+sum(state.units[t][2])*2+state.resources[t] for t in (0,1)]
    if not remaining:
        units=[sum(state.units[t][0])*3+sum(state.units[t][1])*5+sum(state.units[t][2])*2 for t in (0,1)]
        return 100000*(scores[0]-scores[1])+0.01*(state.occupation[0]-state.occupation[1])+0.00001*(units[0]-units[1])
    value = 8*(scores[0]-scores[1])+future*(material[0]-material[1])
    value += 0.002*(state.occupation[0]-state.occupation[1])
    eng = [sum(o==t and board.types[i]=="ENG" for i,o in enumerate(state.owner)) for t in (0,1)]
    flags = [[p for p in board.cells if state.units[t][1][p]] for t in (0,1)]
    for i,p in enumerate(board.pos):
        kind,owner = board.types[i],state.owner[i]
        bonus = {"ENG":60,"HALL":25,"LIBRARY":4,"DEPOT":3,"STATION":2}.get(kind,0)
        if kind == "HOSPITAL":
            bonus = 2.0*board.hospital_value(state,owner if owner>=0 else 0,p)
        if owner>=0:
            if kind=="ENG" and eng[owner]>1:
                bonus*=0.5
            value += (1 if owner==0 else -1)*future*bonus
        for t in (0,1):
            if owner==t or not flags[t]:
                continue
            distance=min(board.dist[p][f] for f in flags[t])+(owner>=0)
            if distance<=remaining:
                worth=8*board.scores[i]+bonus
                value+=(1 if t==0 else -1)*future*0.4*worth/(distance+2)
    for t in (0,1):
        fronts=flags[1-t] or [board.base[1-t]]
        for p in board.cells:
            n=state.units[t][0][p]
            if n:
                distance=min(board.dist[p][f] for f in fronts)
                value+=(1 if t==0 else -1)*future*0.7*n/(distance+3)
    return value


class SearchTimeout(Exception):
    pass


class SearchBot:
    def __init__(self, init):
        self.board = Board(init)
        self.guard = FlagGuard(init)
        self.generator = Generator(self.board)
        self.team = int(init.team=="K")
        self.opening = "balanced"
        self.rng = Random(sum((p+1)*(len(self.board.adj[p])+1) for p in self.board.cells)+101*self.team)
        self.stats = {}
        self.opening_report = {}

    def check_time(self):
        if perf_counter()>self.deadline:
            raise SearchTimeout()

    def choose_opening(self,state):
        names=["balanced","expand","economy","forward","pressure"]
        threats=["expand","pressure","forward"]
        values=[]
        for name in names:
            row=[]
            for enemy in threats:
                sim=state
                for _ in range(14):
                    self.check_time()
                    profiles=[name,enemy] if self.team==0 else [enemy,name]
                    a=self.generator.get(sim,0,profiles[0])
                    b=self.generator.get(sim,1,profiles[1])
                    sim=self.board.step(sim,a,b)
                row.append(evaluate(self.board,sim)*(1 if self.team==0 else -1))
            values.append(row)
        # A robust opening is chosen for this map, not for a named opponent.
        ranking=[min(row)*0.7+sum(row)/len(row)*0.3 for row in values]
        self.opening=names[max(range(len(names)),key=lambda i:ranking[i])]
        self.opening_report={"names":names,"threats":threats,"horizon":14,"matrix":values,"selected":self.opening}

    def continuation(self,state,first,second):
        self.check_time()
        if state.winner>=0 or state.turn>160:
            return evaluate(self.board,state)
        # Genuine branching at depth two: either retain the intention, or change
        # to a different defensive/offensive response in the resulting state.
        names0=list(dict.fromkeys([first,"hold","pressure"]))
        names1=list(dict.fromkeys([second,"hold","pressure"]))
        a=self.generator.candidates(state,0,names0)
        b=self.generator.candidates(state,1,names1)
        matrix=[]
        for own in a:
            row=[]
            for enemy in b:
                self.check_time()
                next_state=self.board.step(state,own,enemy)
                row.append(evaluate(self.board,next_state))
                self.stats["leaves"]+=1
            matrix.append(row)
        return solve_matrix(matrix,64)[0]

    def decide(self,view):
        started=perf_counter()
        self.deadline=started+(2.35 if view.turn==1 else 0.20)
        state=self.board.observe(view)
        self.stats={"depth":1,"leaves":0}
        if view.turn==1:
            try:
                self.choose_opening(state)
            except SearchTimeout:
                self.opening_report["incomplete"]=True
            # Keep margin for protocol IO, even on unusually slow first turns.
            self.deadline=min(started+2.65,perf_counter()+0.20)
        preferred=self.opening if state.turn<=15 else "balanced"
        names=list(dict.fromkeys([preferred,"balanced","forward","raid","hold","pressure","expand"]))
        actions=[[],[]];seen=[set(),set()]
        for name in names:
            for t in (0,1):
                action=self.generator.get(state,t,name)
                if action.commands not in seen[t]:
                    seen[t].add(action.commands);actions[t].append(action)
            if perf_counter()>self.deadline-0.07:
                break
        next_states={}
        payoff=[]
        for i,a in enumerate(actions[0]):
            row=[]
            for j,b in enumerate(actions[1]):
                sim=self.board.step(state,a,b)
                next_states[i,j]=sim
                row.append(evaluate(self.board,sim))
                self.stats["leaves"]+=1
            payoff.append(row)
        value,p,q,gap=solve_matrix(payoff)
        # Expand both players' action sets with newly constructed best responses.
        # Neither side's response is treated as the observed enemy's actual move.
        for _ in range(1):
            seeds=[max(range(len(p)),key=p.__getitem__),max(range(len(q)),key=q.__getitem__)]
            responses=[response(self.board,state,t,actions[t][seeds[t]],actions[1-t],(q,p)[t],self.deadline)
                       for t in (0,1)]
            for t in (0,1):
                if responses[t].commands not in {a.commands for a in actions[t]}:
                    actions[t].append(responses[t])
            for i,a in enumerate(actions[0]):
                if i==len(payoff):payoff.append([])
                for j,b in enumerate(actions[1]):
                    if j<len(payoff[i]):continue
                    sim=self.board.step(state,a,b);next_states[i,j]=sim
                    payoff[i].append(evaluate(self.board,sim));self.stats["leaves"]+=1
            value,p,q,gap=solve_matrix(payoff)
        # Selective iterative deepening: retain four promising actions per side.
        rows=sorted(range(len(p)),key=lambda i:(-p[i],-min(payoff[i])))[:4]
        cols=sorted(range(len(q)),key=lambda j:(-q[j],max(row[j] for row in payoff)))[:4]
        try:
            deeper=[]
            for i in rows:
                row=[]
                for j in cols:
                    row.append(self.continuation(next_states[i,j],actions[0][i].label,actions[1][j].label))
                deeper.append(row)
            value,pp,qq,gap=solve_matrix(deeper)
            p=[0.0]*len(actions[0]);q=[0.0]*len(actions[1])
            for i,x in zip(rows,pp):p[i]=x
            for j,x in zip(cols,qq):q[j]=x
            self.stats["depth"]=2
        except SearchTimeout:
            pass
        distribution=(p,q)[self.team]
        # Sample the mixed strategy rather than pretend we move after the enemy.
        target=self.rng.random();index=len(distribution)-1
        for i,probability in enumerate(distribution):
            target-=probability
            if target<=0:
                index=i;break
        choice=actions[self.team][index]
        self.stats.update({"value":value,"gap":gap,"profile":choice.label,"probabilities":distribution,
                           "actions":[a.label for a in actions[self.team]],"elapsed_ms":1000*(perf_counter()-started)})
        return self.guard.filter(view, list(choice.commands))
