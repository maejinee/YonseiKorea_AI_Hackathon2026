from protocol import run
from search import SearchBot


def decide(view,init):
    if not hasattr(init,"planner"):
        init.planner=SearchBot(init)
    return init.planner.decide(view)


if __name__=="__main__":
    run(decide)
