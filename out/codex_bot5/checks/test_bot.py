"""Independent rule and search checks against the official engine."""
from collections import defaultdict
from copy import deepcopy
import json
from pathlib import Path
import sys
import unittest

BOT=Path(__file__).resolve().parents[1]
ROOT=BOT.parents[1]
sys.path[:0]=[str(BOT),str(ROOT/'dev_tools')]
from world import Board
from search import SearchBot,solve_matrix,evaluate
from actions import Generator
from protocol import parse_init,parse_turn
from engine.config import load_config
from engine.commands import Spawn,Move,Move2,Tele,DIRECTIONS
from engine.pipeline import run_turn,step_spawn,step_move,unit_cost
from mapgen import generate,to_state
from runner.protocol import serialize_init,serialize_turn,parse_commands


def init_for(state,team):
    return parse_init(serialize_init(state,team).splitlines()[:-1])


def view_for(state,init):
    return parse_turn(serialize_turn(state,init.team,state.turn+1).splitlines()[:-1],init)


class SearchTests(unittest.TestCase):
    def test_terminal_tiebreak_excludes_unused_resources(self):
        actual=to_state(generate(21,load_config()))
        board=Board(init_for(actual,'Y'))
        state=board.observe(view_for(actual,board.inits[0]))
        state.turn=161
        state.resources=[40,0]
        self.assertEqual(evaluate(board,state),0)
        state.units[1][1][board.base[1]]=1
        self.assertAlmostEqual(evaluate(board,state),-0.00005)

    def test_matrix_game_mixed_strategy(self):
        for matrix,size in [([[1,-1],[-1,1]],2),([[0,-1,1],[1,0,-1],[-1,1,0]],3)]:
            value,p,q,gap=solve_matrix(matrix)
            self.assertAlmostEqual(value,0,places=6)
            self.assertLess(gap,1e-6)
            for v in p+q:self.assertAlmostEqual(v,1/size,places=6)
        value,p,q,gap=solve_matrix([[2,2],[1,1]])
        self.assertGreater(p[0],0.99)
        self.assertGreater(value,1.99)

    def test_forward_model_replays_every_official_turn(self):
        replay=json.loads((ROOT/'out/replays/s58_codex-vs-codex3.json').read_text())
        actual=to_state(generate(58,replay['config']))
        board=Board(init_for(actual,'Y'))
        state=board.observe(view_for(actual,board.inits[0]))
        # Full-information fixture checks rules; runtime never receives these scores.
        board.scores=[actual.buildings[b['id']].score for b in board.buildings]
        for turn in replay['turns']:
            a,b=[board.decode(state,t,turn['commands'][team]) for t,team in enumerate(('Y','K'))]
            state=board.step(state,a,b)
            actual,_=run_turn(actual,parse_commands(turn['commands']['Y']),parse_commands(turn['commands']['K']))
            self.assertEqual(state.resources,[actual.resources[t] for t in ('Y','K')])
            for i,meta in enumerate(board.buildings):
                real=actual.buildings[meta['id']]
                self.assertEqual((state.owner[i],state.stage[i]),(-1 if real.owner=='N' else int(real.owner=='K'),real.stage))
            for t,team in enumerate(('Y','K')):
                for k,kind in enumerate(('W','F','S')):
                    for p in board.cells:
                        self.assertEqual(state.units[t][k][p],actual.get_unit(*board.xy[p],team,kind))
                self.assertEqual(state.occupation[t],actual.occupation_score_turns[team])

    def test_input_unchanged_and_unknown_scores_independent(self):
        state=to_state(generate(31,load_config()))
        altered=state.clone()
        for b in altered.buildings.values():
            if b.btype!='PLAZA':b.score=4 if b.score!=4 else 1
        ia,ib=init_for(state,'Y'),init_for(altered,'Y')
        va,vb=view_for(state,ia),view_for(altered,ib)
        before=deepcopy((va.units,va.buildings,ia.terrain))
        a,b=SearchBot(ia),SearchBot(ib)
        self.assertEqual(a.decide(va),b.decide(vb))
        self.assertEqual(a.opening_report,b.opening_report)
        self.assertEqual(before,(va.units,va.buildings,ia.terrain))

    def test_action_generation_is_order_independent(self):
        official=to_state(generate(7,load_config()))
        board=Board(init_for(official,'Y'));state=board.observe(view_for(official,board.inits[0]))
        generator=Generator(board)
        before=deepcopy(state)
        a=generator.get(state,0,'expand')
        generator.get(state,1,'hold');generator.get(state,0,'raid')
        self.assertEqual(a,generator.get(state,0,'expand'))
        self.assertEqual(before,state)

    def test_full_match_actions_obey_resources_and_move_pools(self):
        state=to_state(generate(27,load_config()))
        inits={t:init_for(state,t) for t in ('Y','K')}
        bot=SearchBot(inits['Y'])
        opponent_board=Board(inits['K']);opponent=Generator(opponent_board)
        reached_depth_two=0
        for _ in range(160):
            lines=bot.decide(view_for(state,inits['Y']))
            reached_depth_two+=bot.stats['depth']==2
            cmds=parse_commands(lines)
            self.assertEqual(len(cmds),len(lines))
            budget=state.resources['Y']
            spawns=[c for c in cmds if isinstance(c,Spawn)]
            moves=[c for c in cmds if isinstance(c,(Move,Move2,Tele))]
            for c in spawns:
                budget-=c.count*unit_cost(state,'Y',c.kind)
                self.assertGreaterEqual(budget,0)
                if c.x is not None:
                    b=state.building_at(c.x,c.y)
                    self.assertIsNotNone(b);self.assertEqual((b.btype,b.owner),('HOSPITAL','Y'))
            after=state.clone();step_spawn(after,{'Y':spawns,'K':[]})
            pool=defaultdict(int,after.units);teleports=0
            for c in moves:
                key=c.x,c.y,'Y',c.kind
                self.assertGreater(c.count,0);self.assertLessEqual(c.count,pool[key]);pool[key]-=c.count
                if isinstance(c,Tele):
                    teleports+=1;self.assertLessEqual(teleports,1);self.assertLessEqual(c.count,5)
                    for p in ((c.x,c.y),(c.tx,c.ty)):
                        b=state.building_at(*p);self.assertIsNotNone(b)
                        self.assertEqual((b.btype,b.owner),('STATION','Y'))
                else:
                    p=c.x,c.y
                    for d in ((c.dir1,c.dir2) if isinstance(c,Move2) else (c.direction,)):
                        dx,dy=DIRECTIONS[d];p=p[0]+dx,p[1]+dy
                        self.assertTrue(state.is_passable(*p))
            sv=opponent_board.observe(view_for(state,inits['K']))
            enemy=opponent.get(sv,1,'pressure')
            state,result=run_turn(state,cmds,parse_commands(enemy.commands))
            if result:break
        self.assertGreater(reached_depth_two,10)


if __name__=='__main__':unittest.main()
