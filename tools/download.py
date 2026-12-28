"""Fetch the pinned build inputs. Used only when building YiBan."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import time
from urllib.request import Request, urlopen

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".cache"
ARTIFACTS = json.loads((ROOT / "tools" / "artifacts.json").read_text("utf-8"))


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fetch(name):
    meta = ARTIFACTS[name]
    target = CACHE / name
    target.parent.mkdir(exist_ok=True, parents=True)
    if target.is_file() and digest(target) == meta["sha256"]:
        return
    temp = target.with_name(target.name + ".part")
    for attempt in range(3):
        try:
            request = Request(meta["url"], headers={
                "User-Agent": "YiBan-Build/1.0 (+https://github.com/FelixSolomonLiu/YiBan)"
            })
            with urlopen(request, timeout=120) as response, temp.open("wb") as dest:
                shutil.copyfileobj(response, dest, length=1024 * 1024)
            if digest(temp) != meta["sha256"]:
                raise OSError(f"SHA-256 mismatch: {name}")
            temp.replace(target)
            print(f"Verified {name}", flush=True)
            return
        except OSError:
            if attempt == 2:
                raise
            time.sleep(3 * (attempt + 1))


def prepare():
    if sys.platform != "win32" or sys.version_info[:2] != (3, 12) or sys.maxsize < 2**32:
        raise SystemExit("Build with 64-bit CPython 3.12 on Windows x64.")
    with ThreadPoolExecutor(4) as pool:
        tasks = [pool.submit(fetch, name) for name in ARTIFACTS]
        subprocess.run([
            sys.executable, "-m", "pip", "download", "--no-deps", "--require-hashes",
            "--only-binary=:all:", "--disable-pip-version-check", "--timeout", "90",
            "--dest", str(CACHE / "wheels"), "-r", str(ROOT / "requirements.txt"),
        ], check=True)
        for task in tasks:
            task.result()


if __name__ == "__main__":
    prepare()
