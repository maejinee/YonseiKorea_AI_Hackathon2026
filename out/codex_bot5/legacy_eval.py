"""Frozen bot4 leaf heuristic used only by feature-ablation settings."""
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
