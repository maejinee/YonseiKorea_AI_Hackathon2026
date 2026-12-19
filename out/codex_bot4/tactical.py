"""Approximate best responses to an adversarial distribution of legal actions.

This creates new joint moves, instead of assuming the enemy follows a bot.
Production is fixed within a response; moves are reassigned from source pools.
"""
from collections import defaultdict
from protocol import DIRS
from world import KINDS


def response(board,state,team,seed,enemies,probabilities,deadline):
    from time import perf_counter
    pool=[u[:] for u in state.units[team]]
    budget=state.resources[team]
    fixed,groups=[],[]
    for line in seed.commands:
        t=line.split()
        if t[0]=="SPAWN":
            k,n=KINDS.index(t[1]),int(t[2])
            p=board.base[team] if len(t)==3 else int(t[4])*board.w+int(t[3])
            n=min(n,budget//board.cost(state,team,k));budget-=n*board.cost(state,team,k)
            pool[k][p]+=n;fixed.append(line)
    for line in seed.commands:
        t=line.split()
        if t[0] not in ("MOVE","MOVE2","TELE"):continue
        p,k,n=int(t[2])*board.w+int(t[1]),KINDS.index(t[3]),int(t[4])
        n=min(n,pool[k][p]);pool[k][p]-=n
        q=p
        if t[0]=="TELE":q=int(t[6])*board.w+int(t[5])
        else:
            for d in t[5:]:
                dx,dy=DIRS[d];q+=dx+dy*board.w
        locked=t[0]!="MOVE"
        if locked:fixed.append(line)
        groups.append([p,q,k,n,locked])
    for k in range(3):
        for p in board.cells:
            if pool[k][p]:groups.append([p,p,k,pool[k][p],False])
    split=[]
    for p,q,k,n,locked in groups:
        chunk=n if locked else 1 if k==1 else max(1,(n+5)//6)
        while n:
            take=min(n,chunk);split.append([p,q,k,take,locked]);n-=take
    groups=split
    mine=[u[:] for u in seed.units]
    scenarios=[(action.units,prob) for action,prob in zip(enemies,probabilities) if prob>0.002]
    total=sum(p for _,p in scenarios)
    scenarios=[(u,p/total) for u,p in scenarios]
    remaining=max(0,161-state.turn)
    future=min(1.0,(remaining-1)/5)
    reach=[]
    for enemy,_ in scenarios:
        reach.append([enemy[0][p]+sum(enemy[0][q] for q in board.adj[p]) for p in range(board.n)])
    values=[0.0]*board.n;owners=[-1]*board.n
    for i,p in enumerate(board.pos):
        bonus={"ENG":50,"HALL":16,"HOSPITAL":board.hospital_value(state,team,p)*1.5,"LIBRARY":3,"STATION":1,"DEPOT":4}.get(board.types[i],0)
        if board.types[i]=="ENG" and board.cost(state,team)==2 and state.owner[i]!=team:bonus*=0.5
        values[p]=4*board.scores[i]+min(1.0,remaining/40)*bonus
        owners[p]=state.owner[i]

    def local(p):
        w,f,s=mine[0][p],mine[1][p],mine[2][p]
        value=0.0
        for si,(e,prob) in enumerate(scenarios):
            ew,ef,es=e[0][p],e[1][p],e[2][p]
            af=f if w>=ew else 0;ae=ef if ew>=w else 0
            v=future*(22*(af-ae)+2*((s if w>=ew else 0)-(es if ew>=w else 0)))
            owner=old=owners[p]
            if (old==team and f and not af) or (old==1-team and ef and not ae):owner=-1
            if af and not ae:owner=team if owner==-1 else -1 if owner==1-team else owner
            elif ae and not af:owner=1-team if owner==-1 else -1 if owner==team else owner
            v+=values[p]*(1 if owner==team else -1 if owner==1-team else 0)
            if af and reach[si][p]>w+sum(mine[0][q] for q in board.adj[p]):v-=6*future
            value+=prob*v
        return value

    goals=defaultdict(list)
    for p,q in seed.goals or []:goals[p].append(q)
    assignments=[]
    initial=[g[1] for g in groups]
    for p,q,k,n,locked in groups:
        assignments.append(goals[p].pop(0) if k==1 and goals[p] else None)
    order=sorted(range(len(groups)),key=lambda j:(groups[j][2]!=0,-groups[j][3]))
    for _ in range(2):
        for j in order:
            if perf_counter()>deadline:break
            p,old,k,n,locked=groups[j]
            if locked or k==2:continue
            mine[k][old]-=n
            best,best_value=old,-1e100
            for q in [old]+[q for q in [p]+board.adj[p] if q!=old]:
                before=local(q);mine[k][q]+=n
                value=local(q)-before;mine[k][q]-=n
                if k==1 and assignments[j] is not None:
                    value+=14/(board.dist[q][assignments[j]]+2)
                else:value-=1.0*n*board.dist[q][initial[j]]
                if value>best_value+1e-8:best,best_value=q,value
            mine[k][best]+=n;groups[j][1]=best
    movements=defaultdict(int)
    for p,q,k,n,locked in groups:
        if not locked and p!=q:movements[p,q,k]+=n
    for (p,q,k),n in movements.items():
        x,y=board.xy[p];fixed.append(f"MOVE {x} {y} {KINDS[k]} {n} {board.directions[p,q]}")
    pr=sorted((p for i,p in enumerate(board.pos) if state.owner[i]!=team and mine[1][p]),key=lambda p:-values[p])
    if pr:fixed.append("PRIORITY "+" ".join(str(v) for p in pr for v in board.xy[p]))
    action=board.decode(state,team,fixed,seed.label)
    action.goals=seed.goals
    return action
