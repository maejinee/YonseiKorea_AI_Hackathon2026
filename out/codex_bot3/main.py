"""공개 상태로 상대 행동을 비교하고 동시 이동을 탐색하는 Codex Bot 3."""
from protocol import run
from tactics import AdaptiveBot


def decide(view, init):
    if not hasattr(init, "planner"):
        init.planner = AdaptiveBot(init)
    return init.planner.decide(view)


if __name__ == "__main__":
    run(decide)
