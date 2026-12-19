"""Codex Bot 2: 공개 상태 기반 상대 행동 예측 + 동시 턴 전술 탐색."""
from protocol import run
from tactics import PlannerBot


def decide(view, init):
    if not hasattr(init, "planner"):
        init.planner = PlannerBot(init)
    return init.planner.decide(view)


if __name__ == "__main__":
    run(decide)
