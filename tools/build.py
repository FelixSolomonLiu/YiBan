#!/usr/bin/env python3
"""Cross-version build helper for YiBan (works on Windows Python 3 without PowerShell 7)."""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CACHE = ROOT / ".cache"
DEPS = ROOT / ".deps"
BUILD = ROOT / "build"
RUN = BUILD / "run"
BUNDLE = BUILD / "YiBan"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fp:
        for chunk in iter(lambda: fp.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def find_vs_dev_env() -> dict:
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.is_file():
        raise RuntimeError("vswhere.exe not found. Install Visual Studio 2022 Build Tools (C++ desktop workload).")
    vs_path = subprocess.check_output(
        [str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
        text=True,
    ).strip()
    if not vs_path:
        raise RuntimeError("Visual C++ x64 build tools not found.")
    vcvars = Path(vs_path) / "VC/Auxiliary/Build/vcvars64.bat"
    dump = subprocess.check_output(f'cmd /c ""{vcvars}" >nul && set"', text=True)
    env = {}
    for line in dump.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            env[k] = v
    cmake_dir = Path(vs_path) / "Common7/IDE/CommonExtensions/Microsoft/CMake"
    env["PATH"] = f"{cmake_dir / 'CMake/bin'};{cmake_dir / 'Ninja'};{env.get('PATH', '')}"
    return env


def ensure_artifacts():
    artifacts = json.loads((ROOT / "tools/artifacts.json").read_text(encoding="utf-8"))

    def fetch(key: str, item: dict):
        dst = CACHE / key
        expected = item["sha256"].lower()
        if dst.is_file() and sha256(dst) == expected:
            return f"cached {key}"
        dst.parent.mkdir(parents=True, exist_ok=True)
        urls = [item["url"]]
        if key.startswith("onnxruntime") and key.endswith(".h"):
            urls.append(f"https://cdn.jsdelivr.net/gh/microsoft/onnxruntime@v1.31.1/include/onnxruntime/core/session/{key}")
        for url in urls:
            part = dst.with_suffix(dst.suffix + ".part")
            try:
                req = urllib.request.Request(url, headers={"User-Agent": "YiBan-Build/2.2"})
                with urllib.request.urlopen(req, timeout=60) as resp, part.open("wb") as out:
                    shutil.copyfileobj(resp, out, 1 << 20)
                if sha256(part) == expected:
                    os.replace(part, dst)
                    return f"downloaded {key}"
                part.unlink(missing_ok=True)
            except Exception:
                part.unlink(missing_ok=True)
        raise RuntimeError(f"Failed download or SHA-256 check for {key}")

    with ThreadPoolExecutor(max_workers=6) as ex:
        futs = [ex.submit(fetch, k, v) for k, v in artifacts.items()]
        for f in as_completed(futs):
            print(f.result())

    for folder in ("lib", "Qt", "bin", "licenses"):
        (DEPS / folder).mkdir(parents=True, exist_ok=True)
    for arch in ("qtbase", "qtsvg"):
        flag = DEPS / f"{arch}.ready"
        if not flag.exists():
            subprocess.run([str(CACHE / "7z.exe"), "x", "-y", f"-o{DEPS / 'Qt'}", str(CACHE / f"{arch}.7z")], check=True, stdout=subprocess.DEVNULL)
            flag.write_text("6.9.3\n", encoding="utf-8")
    for arch in ("ct", "sp"):
        flag = DEPS / f"{arch}.ready"
        if not flag.exists():
            with zipfile.ZipFile(CACHE / f"{arch}.zip") as z:
                z.extractall(DEPS)
            flag.write_text("ok\n", encoding="utf-8")
    for key in artifacts:
        if key.startswith("onnxruntime") and key.endswith(".h"):
            shutil.copy2(CACHE / key, DEPS / key)

    def extract_sel(archive: str, mapping: dict):
        with zipfile.ZipFile(CACHE / archive) as z:
            for member, target in mapping.items():
                target.parent.mkdir(parents=True, exist_ok=True)
                with z.open(member) as src, target.open("wb") as dst:
                    shutil.copyfileobj(src, dst)

    extract_sel("ctranslate2-4.9.0-cp312-cp312-win_amd64.whl", {
        "ctranslate2/ctranslate2.dll": DEPS / "bin/ctranslate2.dll",
        "ctranslate2/libiomp5md.dll": DEPS / "bin/libiomp5md.dll",
    })
    extract_sel("onnxruntime-1.31.1-cp312-cp312-win_amd64.whl", {
        "onnxruntime/capi/onnxruntime.dll": DEPS / "bin/onnxruntime.dll",
        "onnxruntime/capi/onnxruntime_providers_shared.dll": DEPS / "bin/onnxruntime_providers_shared.dll",
        "onnxruntime/LICENSE": DEPS / "licenses/ONNXRuntime.txt",
        "onnxruntime/ThirdPartyNotices.txt": DEPS / "licenses/ONNXRuntime-ThirdPartyNotices.txt",
    })
    extract_sel("faster_whisper-1.2.1-py3-none-any.whl", {
        "faster_whisper/assets/silero_vad_v6.onnx": DEPS / "models/silero_vad_v6.onnx",
    })
    for folder in ("base.en", "small.en"):
        dst_dir = DEPS / "models" / folder
        dst_dir.mkdir(parents=True, exist_ok=True)
        for fn in ("model.bin", "vocabulary.txt", "config.json"):
            shutil.copy2(CACHE / folder / fn, dst_dir / fn)
    extract_sel("en-zh.argosmodel", {
        f"translate-en_zh-1_9/{name}": DEPS / "models/en-zh" / name
        for name in ("README.md", "metadata.json", "sentencepiece.model", "model/config.json", "model/model.bin", "model/shared_vocabulary.json")
    })


def link_or_copy(src: Path, dst: Path):
    if dst.exists():
        dst.unlink()
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def copy_runtime(target: Path, env: dict, include_llm: bool = True):
    target.mkdir(parents=True, exist_ok=True)
    crt = Path(env["VCToolsRedistDir"]) / "x64/Microsoft.VC143.CRT"
    for pattern in ("msvcp140*.dll", "vcruntime140*.dll", "concrt140.dll"):
        for f in crt.glob(pattern):
            shutil.copy2(f, target / f.name)
    for f in (DEPS / "bin").glob("*.dll"):
        shutil.copy2(f, target / f.name)
    for name in ("Core", "Gui", "Widgets", "Svg", "Network"):
        shutil.copy2(DEPS / f"Qt/bin/Qt6{name}.dll", target / f"Qt6{name}.dll")
    for rel in ("platforms/qwindows.dll", "imageformats/qico.dll"):
        dst = target / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(DEPS / "Qt/plugins" / rel, dst)
    for folder in ("assets", "licenses"):
        shutil.copytree(ROOT / folder, target / folder, dirs_exist_ok=True)
    if (ROOT / "extension").is_dir():
        shutil.copytree(ROOT / "extension", target / "浏览器插件", dirs_exist_ok=True)
    for opt in ("cuda", "llm"):
        if opt == "llm" and not include_llm:
            continue
        src_opt = DEPS / opt
        if src_opt.is_dir():
            dst_opt = target / opt
            dst_opt.mkdir(parents=True, exist_ok=True)
            if opt == "llm":
                # Keep only llama-server.exe, runtime DLLs, Vulkan/CPU fallback DLLs, license, and .gguf models.
                keep_prefixes = ("llama-server", "llama.dll", "llama-common.dll", "mtmd.dll",
                                 "ggml.dll", "ggml-base.dll", "ggml-vulkan.dll", "libomp.dll",
                                 "LICENSE-LLVM-OpenMP", "ggml-cpu-x64.dll", "ggml-cpu-sse42.dll",
                                 "ggml-cpu-sandybridge.dll", "ggml-cpu-haswell.dll",
                                 "ggml-cpu-alderlake.dll", "ggml-cpu-zen4.dll")
                for f in src_opt.iterdir():
                    if f.is_file() and (f.suffix.lower() == ".gguf" or f.name.startswith(keep_prefixes)):
                        link_or_copy(f, dst_opt / f.name)
            else:
                for f in src_opt.iterdir():
                    if f.is_file():
                        link_or_copy(f, dst_opt / f.name)
    shutil.copytree(DEPS / "models", target / "models", dirs_exist_ok=True)
    for f in (DEPS / "licenses").glob("*.txt"):
        shutil.copy2(f, target / "licenses" / f.name)
    shutil.copy2(ROOT / "LICENSE", target / "LICENSE.txt")
    shutil.copy2(ROOT / "docs/guide.html", target / "快速上手.html")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--skip-prepare", action="store_true")
    parser.add_argument("--installer", action="store_true")
    parser.add_argument("--desktop-test", action="store_true")
    args = parser.parse_args()

    env = find_vs_dev_env()
    if not args.skip_prepare:
        ensure_artifacts()
        subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ROOT / "tools/import-libs.ps1"), "-Deps", str(DEPS)],
            env=env, check=True,
        )
        spbuild = DEPS / "spbuild"
        if not (spbuild / "src/sentencepiece.lib").is_file():
            subprocess.run(["cmake", "-S", str(DEPS / "sentencepiece-0.2.1"), "-B", str(spbuild), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DSPM_ENABLE_SHARED=OFF", "-DSPM_ENABLE_TCMALLOC=OFF"], env=env, check=True)
            subprocess.run(["cmake", "--build", str(spbuild), "--target", "sentencepiece-static", "-j", "6"], env=env, check=True)

    cmake_exe = shutil.which("cmake", path=env["PATH"]) or "cmake"
    ctest_exe = shutil.which("ctest", path=env["PATH"]) or "ctest"
    cfg = [cmake_exe, "-S", str(ROOT), "-B", str(BUILD), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", f"-DDEPS={DEPS}"]
    bld = [cmake_exe, "--build", str(BUILD), "-j", "6"]
    if args.installer:
        cfg.insert(1, "--fresh")
        bld.append("--clean-first")
    subprocess.run(cfg, env=env, check=True)
    subprocess.run(bld, env=env, check=True)

    copy_runtime(RUN, env, include_llm=False)
    subprocess.run([ctest_exe, "--test-dir", str(BUILD), "--output-on-failure"], env=env, check=True)
    if args.desktop_test:
        subprocess.run([str(RUN / "desktop_tests.exe")], env=env, check=True)

    if BUNDLE.exists():
        shutil.rmtree(BUNDLE)
    copy_runtime(BUNDLE, env, include_llm=True)
    shutil.copy2(RUN / "YiBan.exe", BUNDLE / "译伴.exe")
    print(f"Ready {BUNDLE / '译伴.exe'}")

    if args.installer:
        iscc = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/Inno Setup 6/ISCC.exe"
        if not iscc.is_file():
            found = shutil.which("ISCC.exe")
            if not found:
                raise RuntimeError("Inno Setup 6 (ISCC.exe) not found.")
            iscc = Path(found)
        subprocess.run([str(iscc), "/Qp", str(ROOT / "tools/setup.iss")], env=env, check=True)


if __name__ == "__main__":
    sys.exit(main())
