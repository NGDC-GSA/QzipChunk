"""Configure native Release builds for the GitHub Actions runners."""

import os
import subprocess
import zipfile
from pathlib import Path

from release import ROOT, Target, sha256

# Use the same UCRT release as Qziplib.
LLVM_MINGW_VERSION = "20250826"
LLVM_MINGW_SHA256 = {
    "x86_64": "51c347bf5dead6c4383ff16fa9baee362dacceb70ecda9448d2289c8e158af61",
    "aarch64": "9c3b0b98ae99de070fdd077aeb1584df4e93f130b68d80f59a03eb723c81addc",
}
LLVM_MINGW_URL = (
    f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VERSION}"
)


def _install_llvm_mingw(cpu: str, directory: Path) -> Path:
    """Verify the pinned toolchain before extracting any executable."""
    name = f"llvm-mingw-{LLVM_MINGW_VERSION}-ucrt-{cpu}"
    directory.mkdir(parents=True, exist_ok=True)
    archive = directory / f"{name}.zip"
    subprocess.run(
        [
            "curl",
            "--fail",
            "--location",
            "--retry",
            "3",
            "--silent",
            "--show-error",
            "--output",
            archive,
            f"{LLVM_MINGW_URL}/{archive.name}",
        ],
        check=True,
    )
    if sha256(archive) != LLVM_MINGW_SHA256[cpu]:
        raise ValueError(f"Unexpected SHA-256 for {archive.name}")
    with zipfile.ZipFile(archive) as package:
        package.extractall(directory)
    return directory / name / "bin"


def _windows_options(arch: str, build: Path, env: dict[str, str]) -> list[str]:
    """Expose the native tools to CMake and subsequent workflow steps."""
    cpu = {"amd64": "x86_64", "arm64": "aarch64"}[arch]
    compiler = f"{cpu}-w64-mingw32-clang"
    windres = f"{cpu}-w64-mingw32-windres"
    directory = Path(env.get("RUNNER_TEMP", build / "toolchains")).resolve()
    tools = _install_llvm_mingw(cpu, directory)
    for program in (compiler, windres, "llvm-readobj"):
        if not (tools / f"{program}.exe").is_file():
            raise ValueError(f"Missing {program}.exe in {tools.parent.name}.zip")

    # GITHUB_PATH only affects later steps. CMake needs the tools immediately.
    env["PATH"] = str(tools) + os.pathsep + env["PATH"]
    if "GITHUB_PATH" in env:
        with open(env["GITHUB_PATH"], "a", encoding="utf-8") as paths:
            print(tools, file=paths)
    return [f"-DCMAKE_C_COMPILER={compiler}", f"-DCMAKE_RC_COMPILER={windres}"]


def configure(target: Target, build: Path) -> None:
    """Configure Ninja with the native compiler and matching static SDK."""
    options = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON"]
    env = os.environ.copy()
    if target.system == "linux":
        options.append("-DQCHUNK_LINUX_STATIC=ON")
    elif target.system == "macos":
        cpu = "arm64" if target.arch == "arm64" else "x86_64"
        options.extend(
            [f"-DCMAKE_OSX_ARCHITECTURES={cpu}", "-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0"]
        )
    elif target.system == "windows":
        options.extend(_windows_options(target.arch, build, env))

    subprocess.run(["cmake", "-S", ROOT, "-B", build, *options], env=env, check=True)
