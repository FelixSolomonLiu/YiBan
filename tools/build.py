"""Build a self-contained Windows x64 folder from hashed public dependencies."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from download import CACHE, ROOT, digest, prepare


BUILD = ROOT / "build"
OUT = BUILD / "YiBan"


def copy_tree(source, target):
    shutil.copytree(source, target, ignore=shutil.ignore_patterns(
        "__pycache__", "*.pyc", "tests", "test", "include", "*.pyi", "*.h",
        "*.lib", "*.pdb", "doc", "examples"
    ))


def runtime(site, target):
    with zipfile.ZipFile(CACHE / "python312-embed.zip") as py:
        py.extractall(target, members=[x for x in py.namelist() if not x.endswith((".cat", "._pth"))])
    (target / "python312._pth").write_text("python312.zip\n.\nsite\n../app\n", encoding="ascii")
    libs = target / "site"
    libs.mkdir()
    for pkg in ("pyaudiowpatch", "sentencepiece", "sentencepiece.libs", "shiboken6",
                "soxr", "soxr.libs", "winrt", "numpy", "numpy.libs", "ctranslate2",
                "tokenizers", "packaging"):
        copy_tree(site / pkg, libs / pkg)
    shutil.copy2(site / "typing_extensions.py", libs)
    shutil.copy2(next(site.glob("_portaudiowpatch*.pyd")), libs)
    # Keep only the native inference component of ONNX Runtime.
    copy_tree(site / "onnxruntime/capi", libs / "onnxruntime/capi")
    for path in (site / "onnxruntime").iterdir():
        if path.is_file():
            shutil.copy2(path, libs / "onnxruntime")
    for dist in site.glob("*.dist-info"):
        for path in dist.rglob("*"):
            if path.is_file() and (path.name == "METADATA" or any(
                    k in path.name.lower() for k in ("license", "notice", "copying"))):
                dest = libs / path.relative_to(site)
                dest.parent.mkdir(exist_ok=True, parents=True)
                shutil.copy2(path, dest)
    # Keep the Qt modules that the desktop app imports, as separate libraries.
    qt = site / "PySide6"
    for pattern in ("__init__.py", "_config.py", "_git_pyside_version.py", "Qt6Core.dll",
                    "Qt6Gui.dll", "Qt6Widgets.dll", "Qt6Svg.dll", "QtCore.pyd", "QtGui.pyd",
                    "QtWidgets.pyd", "QtSvg.pyd", "pyside6.abi3.dll", "plugins/platforms/qwindows.dll",
                    "plugins/styles/*.dll", "plugins/imageformats/qico.dll", "plugins/imageformats/qjpeg.dll",
                    "plugins/imageformats/qsvg.dll", "plugins/iconengines/qsvgicon.dll",
                    "translations/qtbase_zh_CN.qm"):
        for path in qt.glob(pattern):
            dest = libs / path.relative_to(site)
            dest.parent.mkdir(exist_ok=True, parents=True)
            shutil.copy2(path, dest)
    for pattern in ("msvcp*.dll", "vcruntime*.dll", "concrt140.dll", "vcomp140.dll"):
        for path in qt.glob(pattern):
            shutil.copy2(path, target)


def models(site, target):
    for size in ("base.en", "small.en"):
        (target / size).mkdir(parents=True)
        for filename in ("config.json", "model.bin", "tokenizer.json", "vocabulary.txt"):
            shutil.copy2(CACHE / size / filename, target / size)
    with zipfile.ZipFile(CACHE / "en-zh.argosmodel") as pkg:
        for name in ("README.md", "metadata.json", "sentencepiece.model", "model/config.json",
                     "model/shared_vocabulary.json", "model/model.bin"):
            dest = target / "en-zh" / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            dest.write_bytes(pkg.read("translate-en_zh-1_9/" + name))
    vad = site / "faster_whisper/assets/silero_vad_v6.onnx"
    if digest(vad) != "4cbf549b8326f60f80f2536d9eefeb450a9abe83365a098031c89719f1be17d2":
        raise RuntimeError("Unexpected Silero VAD")
    shutil.copy2(vad, target)


def compile_launcher(out):
    compiler = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    subprocess.run([
        str(compiler), "/nologo", "/codepage:65001", "/optimize+", "/target:winexe",
        "/platform:x64", "/out:" + str(out / "译伴.exe"), "/win32icon:" + str(ROOT / "app/brand.ico"),
        "/reference:System.Windows.Forms.dll", str(ROOT / "app/Launcher.cs"),
    ], check=True, cwd=ROOT)


def installer():
    locations = [shutil.which("ISCC.exe"),
                 Path(os.environ["LOCALAPPDATA"]) / "Programs/Inno Setup 6/ISCC.exe",
                 Path(os.environ["ProgramFiles(x86)"]) / "Inno Setup 6/ISCC.exe"]
    iscc = next((p for p in locations if p and Path(p).is_file()), None)
    if iscc is None:
        raise FileNotFoundError("Install Inno Setup 6 or put ISCC.exe on PATH")
    subprocess.run([str(iscc), "/Qp", str(ROOT / "tools/setup.iss")], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installer", action="store_true", help="also compile the per-user installer")
    args = parser.parse_args()
    if OUT.exists():
        raise SystemExit(f"Output already exists. Move it aside first: {OUT}")
    prepare()
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as staging:
        site = Path(staging) / "packages"
        subprocess.run([
            sys.executable, "-m", "pip", "install", "--no-index", "--no-deps", "--no-compile",
            "--disable-pip-version-check", "--require-hashes", "--only-binary=:all:",
            "--find-links", str(CACHE / "wheels"), "--target", str(site),
            "-r", str(ROOT / "requirements.txt"),
        ], check=True)
        dest = Path(staging) / "YiBan"
        dest.mkdir()
        copy_tree(ROOT / "app", dest / "app")
        copy_tree(ROOT / "licenses", dest / "licenses")
        shutil.copy2(ROOT / "LICENSE", dest / "LICENSE.txt")
        guide = (ROOT / "docs/guide.html").read_text("utf-8").replace("../licenses/", "licenses/")
        (dest / "快速上手.html").write_text(guide, encoding="utf-8")
        models(site, dest / "models")
        runtime(site, dest / "runtime")
        compile_launcher(dest)
        dest.rename(OUT)
    print("Ready:", OUT / "译伴.exe")
    if args.installer:
        installer()


if __name__ == "__main__":
    main()
