"""Derive expansion, production, and loss evidence from complete replays."""
import argparse
from collections import Counter
import json
from pathlib import Path


def analyze(path):
    replay=json.loads(path.read_text())
    buildings={b['id']:b for b in replay['map']['buildings']}
    at={(b['x'],b['y']):b for b in buildings.values()}
    stats={t:{'produced':Counter(),'hospital_w':0,'flag_losses':0,'warrior_losses':0,
              'owned_building_turns':Counter(),'first_capture':{},'ownership_events':[]} for t in ('Y','K')}
    previous={'resources':{'Y':10,'K':10},'units':[],
              'buildings':[{'id':i,'owner':'N','stage':0} for i in buildings]}
    timeline=[]
    for entry in replay['turns']:
        state=entry['state'];old_owners={b['id']:b['owner'] for b in previous['buildings']}
        owners={b['id']:b['owner'] for b in state['buildings']}
        row={'turn':entry['turn'],'teams':{}}
        for team in ('Y','K'):
            spawned=Counter();resource=previous['resources'][team]
            cost_w=2 if any(old_owners[i]==team and b['type']=='ENG' for i,b in buildings.items()) else 3
            for line in entry['commands'][team]:
                tokens=line.split()
                if tokens[0]!='SPAWN':continue
                if len(tokens)==5:
                    building=at.get((int(tokens[3]),int(tokens[4])))
                    if not building or building['type']!='HOSPITAL' or old_owners[building['id']]!=team:continue
                kind=tokens[1];cost={'W':cost_w,'F':5,'S':2}[kind]
                n=min(int(tokens[2]),resource//cost);resource-=n*cost
                spawned[kind]+=n
                if kind=='W' and len(tokens)==5:stats[team]['hospital_w']+=n
            now=Counter();old=Counter()
            for t,k,x,y,n in state['units']:
                if t==team:now[k]+=n
            for t,k,x,y,n in previous['units']:
                if t==team:old[k]+=n
            stats[team]['produced'].update(spawned)
            stats[team]['flag_losses']+=old['F']+spawned['F']-now['F']
            stats[team]['warrior_losses']+=old['W']+spawned['W']-now['W']
            owned=Counter(buildings[i]['type'] for i,o in owners.items() if o==team)
            stats[team]['owned_building_turns'].update(owned)
            score=sum(buildings[i]['score'] for i,o in owners.items() if o==team)
            for i,o in owners.items():
                if o!=team or old_owners[i]==team:continue
                b=buildings[i];kind=b['type']
                stats[team]['first_capture'].setdefault(kind,entry['turn'])
                if kind in ('ENG','HALL','HOSPITAL'):
                    stats[team]['ownership_events'].append({'turn':entry['turn'],'type':kind,'xy':[b['x'],b['y']]})
            row['teams'][team]={'score':score,'W':now['W'],'F':now['F'],'ENG':owned['ENG'],
                                'HALL':owned['HALL'],'HOSPITAL':owned['HOSPITAL']}
        timeline.append(row);previous=state
    return {'file':str(path),'seed':replay['seed'],'teams':replay['teams'],
            'result':replay['result'],'statistics':stats,'timeline':timeline}


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('directories',nargs='+',type=Path)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    results=[analyze(p) for folder in args.directories for p in sorted(folder.rglob('*.json'))]
    args.output.write_text(json.dumps(results,ensure_ascii=False,indent=2)+'\n')
    for r in results:
        print(r['file'],r['result'])
        for t in ('Y','K'):
            s=r['statistics'][t]
            print(t,r['teams'][t]['name'],'production',dict(s['produced']),'hospital W',s['hospital_w'],
                  'F losses',s['flag_losses'],'control',dict(s['owned_building_turns']))
        print('snapshots',[p for p in r['timeline'] if p['turn'] in (15,30,60,100,160)])
