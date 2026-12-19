"""대회 제출 진입점. 입출력은 공식 스타터 킷을 사용한다."""
from protocol import run
from strategy import BattleBot

def decide(view, init):
    # 게임별 Init에 저장하여 연속 대전에서도 기억이 섞이지 않는다.
    if not hasattr(init, "battle_bot"):
        init.battle_bot = BattleBot(init)
    return init.battle_bot.decide(view)


if __name__ == "__main__":
    run(decide)
