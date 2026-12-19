"""Development-only official-engine trace. Not included in submission."""
from pathlib import Path
import json
import sys
ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "out/codex_bot3"), str(ROOT / "dev_tools")]
from tactics import AdaptiveBot, AlphaPolicy
from engine.config import load_config
from engine.pipeline import run_turn, team_score
from mapgen import generate, to_state
from protocol import parse_init, parse_turn
from runner.protocol import serialize_init, serialize_turn, parse_commands

def analyze(seed, team):
    state = to_state(generate(seed, load_config()))
    inits = {t: parse_init(serialize_init(state, t).splitlines()[:-1]) for t in ("Y", "K")}
    bots = {t: (AdaptiveBot if t == team else AlphaPolicy)(inits[t]) for t in inits}
    trace = []
    for _ in range(160):
        cmds = {t: bots[t].decide(parse_turn(serialize_turn(state, t, state.turn + 1).splitlines()[:-1], inits[t])) for t in inits}
        events = []
        state, result = run_turn(state, parse_commands(cmds["Y"]), parse_commands(cmds["K"]), events)
        trace.append({"turn": state.turn, "score": {t: team_score(state, t) for t in inits},
                      "units": {t: {k:sum(n for (x,y,te,ki),n in state.units.items() if te==t and ki==k) for k in ('F','W')} for t in inits},
                      "weights": bots[team].model_weights, "losses": bots[team].losses[:], "events": events,
                      "buildings": [(b.btype,b.x,b.y,b.owner) for b in state.sorted_buildings()]})
        if result:
            break
    return {"seed": seed, "team": team, "result": result, "trace": trace}

if __name__ == "__main__":
    result = analyze(int(sys.argv[1]), sys.argv[2])
    target = ROOT / f'out/codex_bot3/reports/trace-{sys.argv[1]}-{sys.argv[2]}.json'
    target.write_text(json.dumps(result, ensure_ascii=False, indent=2))
    print(result["result"])
    for r in result['trace'][::10]:
        print(r['turn'], r['score'], r['units'], [round(v,3) for v in r['losses']], [b for b in r['buildings'] if b[0] == 'ENG'])
