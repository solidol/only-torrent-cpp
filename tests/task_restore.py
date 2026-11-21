# +-----------------------------------------------------------------------+
# | EN  Creates isolated torrent fixtures for the task restore check.    |
# | UK  Створює ізольовані торренти для перевірки відновлення задач.       |
# +-----------------------------------------------------------------------+
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def create(path):
    name = path.stem.encode()
    files = b"ld6:lengthi1e4:pathl5:a.bineed6:lengthi1e4:pathl5:b.bineee"
    path.write_bytes(b"d4:infod5:files" + files + b"4:name" + str(len(name)).encode() +
                     b":" + name + b"12:piece lengthi16384e6:pieces20:" +
                     hashlib.sha1(b"xy").digest() + b"7:privatei1eee")


def main():
    probe, runtime = (Path(argument).resolve() for argument in sys.argv[1:])
    env = dict(os.environ, PATH=str(runtime) + os.pathsep + os.environ["PATH"])
    with tempfile.TemporaryDirectory(prefix="otorrent-tasks-") as folder:
        root = Path(folder)
        paths = [root / "first.torrent", root / "second.torrent"]
        for path in paths:
            create(path)
        subprocess.run([probe, *paths, root], env=env, check=True, timeout=30)
        profile = root / "profile"
        reachable = {json.loads(path.read_text(encoding="utf-8"))["resumeFile"]
                     for path in (profile / "Tasks").iterdir() if path.suffix in {".json", ".bak"}}
        resume = {path.name for path in (profile / "Resume").iterdir()}
        assert resume == reachable - {""}, (resume, reachable)
        assert not list(profile.rglob("*.tmp"))
        assert len(list((profile / "Tasks").glob("*.json.deleted"))) == 2


if __name__ == "__main__":
    main()
