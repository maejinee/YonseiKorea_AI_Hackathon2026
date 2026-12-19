"""Package runtime sources only; no test data, replays, or opponent packages."""
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED

ROOT=Path(__file__).resolve().parent
SOURCES=("main.py","safety.py","search.py","world.py","actions.py","tactical.py","policy_core.py",
         "protocol.py","campus_bot.py","_generated.py","submission.json")

if __name__=="__main__":
    with ZipFile(ROOT/'claude1.zip','w',ZIP_DEFLATED) as z:
        for name in SOURCES:z.write(ROOT/name,name)
    print(ROOT/'claude1.zip')
