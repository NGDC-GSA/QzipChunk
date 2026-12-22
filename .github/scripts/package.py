#!/usr/bin/env python3
"""Configure a native QzipChunk build, test its archive and collect release packages."""

import argparse
import gzip
import hashlib
import os
from pathlib import Path
import platform
import re
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile


PLATFORMS = {"linux": "Linux", "macos": "Darwin", "windows": "Windows"}
ARCHES = {"amd64": "x86_64", "arm64": "aarch64"}
ROOT = Path(__file__).resolve().parents[2]

# Same UCRT release as Qziplib. These digests identify the two native Windows hosts.
LLVM_MINGW_VERSION = "20250826"
LLVM_MINGW_SHA256 = {
    "x86_64": "51c347bf5dead6c4383ff16fa9baee362dacceb70ecda9448d2289c8e158af61",
    "aarch64": "9c3b0b98ae99de070fdd077aeb1584df4e93f130b68d80f59a03eb723c81addc",
}


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def install_llvm_mingw(cpu, directory):
    """Verify the toolchain archive before extracting any executable."""
    name = f"llvm-mingw-{LLVM_MINGW_VERSION}-ucrt-{cpu}"
    directory.mkdir(parents=True, exist_ok=True)
    archive = directory / f"{name}.zip"
    url = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VERSION}/{archive.name}"
    subprocess.run(["curl", "--fail", "--location", "--retry", "3", "--silent",
                    "--show-error", "--output", archive, url], check=True)
    if sha256(archive) != LLVM_MINGW_SHA256[cpu]:
        raise SystemExit(f"Unexpected SHA-256 for {archive.name}")
    with zipfile.ZipFile(archive) as package:
        package.extractall(directory)

    tools = directory / name / "bin"
    for program in (f"{cpu}-w64-mingw32-clang", f"{cpu}-w64-mingw32-windres", "llvm-readobj"):
        if not (tools / f"{program}.exe").is_file():
            raise SystemExit(f"Missing {program}.exe in {archive.name}")
    return tools


def configure(system, arch, build):
    """Use each runner's native compiler and the matching static SDK."""
    options = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON"]
    env = os.environ.copy()
    if system == "macos":
        cpu = "arm64" if arch == "arm64" else "x86_64"
        options.extend([f"-DCMAKE_OSX_ARCHITECTURES={cpu}", "-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0"])
    elif system == "windows":
        cpu = ARCHES[arch]
        directory = Path(env.get("RUNNER_TEMP", build / "toolchains")).resolve()
        tools = install_llvm_mingw(cpu, directory)
        # GITHUB_PATH affects later build and verification steps only. CMake needs it now.
        env["PATH"] = str(tools) + os.pathsep + env["PATH"]
        if "GITHUB_PATH" in env:
            with open(env["GITHUB_PATH"], "a", encoding="utf-8") as paths:
                print(tools, file=paths)
        options.extend([f"-DCMAKE_C_COMPILER={cpu}-w64-mingw32-clang",
                        f"-DCMAKE_RC_COMPILER={cpu}-w64-mingw32-windres"])
    subprocess.run(["cmake", "-S", ROOT, "-B", build, *options], env=env, check=True)


def package_name(system, arch):
    suffix = ".zip" if system == "windows" else ".tar.gz"
    return f"QzipChunk-{system}-{arch}{suffix}"


def checksum(path):
    return f"{sha256(path)}  {path.name}\n"


def check_binary(binary, system, arch):
    """Check the CPU in the executable itself, even on hosts supporting emulation."""
    with binary.open("rb") as stream:
        header = stream.read(64)
        if system == "windows" and header.startswith(b"MZ"):
            stream.seek(struct.unpack_from("<I", header, 60)[0])
            signature, machine = struct.unpack("<4sH", stream.read(6))
            if signature != b"PE\0\0":
                raise SystemExit(f"Invalid PE header in {binary}")
            machines = {0x8664: "amd64", 0xAA64: "arm64"}
        elif system == "macos" and header.startswith(b"\xcf\xfa\xed\xfe"):
            machine = struct.unpack_from("<I", header, 4)[0]
            machines = {0x01000007: "amd64", 0x0100000C: "arm64"}
        elif system == "linux" and header.startswith(b"\x7fELF\x02\x01"):
            machine = struct.unpack_from("<H", header, 18)[0]
            machines = {62: "amd64", 183: "arm64"}
        else:
            raise SystemExit(f"{binary} is not a 64-bit {system} executable")
    if machines.get(machine) != arch:
        raise SystemExit(f"{binary}: expected {arch}, got machine {machine:#x}")


def check_windows_imports(binary):
    imports = subprocess.check_output(["llvm-readobj", "--coff-imports", binary], text=True)
    names = {name.lower() for name in re.findall(r"^\s*Name: (\S+)", imports, re.M)}
    unexpected = names & {"libqzip.dll", "libwinpthread-1.dll", "libc++.dll", "libunwind.dll"}
    if not names or unexpected:
        raise SystemExit(f"Unexpected imports in {binary}: {sorted(names)}")


def verify(system, arch, build, tag=None):
    """Run the packaged CLI outside the checkout, then decode using the SDK."""
    host = {"x86_64": "amd64", "amd64": "amd64", "aarch64": "arm64", "arm64": "arm64"}
    if platform.system() != PLATFORMS[system] or host.get(platform.machine().lower()) != arch:
        raise SystemExit(f"Expected native {system}/{arch}, got {platform.platform()}")

    build = build.resolve()
    archive = build / "packages" / package_name(system, arch)
    exe = ".exe" if system == "windows" else ""
    with tempfile.TemporaryDirectory(prefix="qchunk-") as directory:
        work = Path(directory).resolve()
        if system == "windows":
            with zipfile.ZipFile(archive) as package:
                package.extractall(work)
        else:
            with tarfile.open(archive, "r:gz") as package:
                package.extractall(work, filter="data")

        installed = work / f"QzipChunk-{system}-{arch}"
        binary = installed / "bin" / f"qchunk{exe}"
        for item in ("README.md", "licenses/Qziplib.txt", "licenses/threadpool.txt",
                     "tools/verify_manifest.py"):
            if not (installed / item).is_file():
                raise SystemExit(f"{archive.name} is missing {item}")
        check_binary(binary, system, arch)
        if system == "windows":
            check_windows_imports(binary)

        # Keep the SDK and compiler runtime directories out of the CLI search path.
        env = {**os.environ, "PATH": ""}
        if tag:
            help_text = subprocess.check_output([binary, "--help"], cwd=work, env=env,
                                                stderr=subprocess.STDOUT, text=True, timeout=30)
            if not help_text.startswith(f"Program: QzipChunk ({tag})\n"):
                raise SystemExit(f"{archive.name}: packaged program does not match {tag}")

        reads = (ROOT / "qziplib/examples/data/reads.fastq").read_bytes()
        (work / "reads.fastq.gz").write_bytes(gzip.compress(reads))
        subprocess.run([binary, "encode", "-i", "reads.fastq.gz", "-d", "send", "-t", "2"],
                       cwd=work, env=env, check=True, timeout=60)
        subprocess.run([sys.executable, installed / "tools/verify_manifest.py", "send"],
                       cwd=work, check=True, timeout=30)
        subprocess.run([binary, "merge", "-d", "send", "-o", "merged.qz"],
                       cwd=work, env=env, check=True, timeout=60)
        subprocess.run([build / "tests" / f"check_sdk{exe}", "merged.qz", "decoded.fastq"],
                       cwd=work, env=env, check=True, timeout=60)
        if (work / "decoded.fastq").read_bytes() != reads:
            raise SystemExit(f"{archive.name}: FASTQ round trip failed")

    # Only verified archives receive a checksum for the collection job.
    archive.with_suffix(archive.suffix + ".sha256").write_bytes(checksum(archive).encode("ascii"))
    print(f"Verified {archive.name}")


def assemble(directory):
    """Reject missing, extra or damaged archives after the artifact transfer."""
    expected = {package_name(system, arch) for system in PLATFORMS for arch in ARCHES}
    found = {p.name for p in directory.iterdir() if p.name.endswith((".tar.gz", ".zip"))}
    if found != expected:
        raise SystemExit(f"Missing: {sorted(expected - found)}, unexpected: {sorted(found - expected)}")

    lines = []
    for name in sorted(expected):
        line = checksum(directory / name)
        if (directory / f"{name}.sha256").read_bytes() != line.encode("ascii"):
            raise SystemExit(f"SHA-256 mismatch for {name}")
        lines.append(line)
    (directory / "SHA256SUMS").write_bytes("".join(lines).encode("ascii"))
    print("".join(lines), end="")


def release_notes(path, tag):
    """Select one version entry and the common platform table, as in Qziplib."""
    heading = re.compile(rf"QzipChunk {re.escape(tag)} \([0-9]{{4}}-[0-9]{{2}}-[0-9]{{2}}\)")
    notes, platforms = [], []
    for section in re.split(r"^##[ \t]+", path.read_text(encoding="utf-8"), flags=re.M)[1:]:
        title, _, body = section.partition("\n")
        if heading.fullmatch(title.strip()):
            notes.append(body.strip())
        elif title.strip() == "Supported platforms":
            platforms.append(body.strip())

    if len(notes) != 1 or not notes[0]:
        raise SystemExit(f"{path} must contain exactly one nonempty version section for {tag}.")
    if len(platforms) != 1 or not platforms[0]:
        raise SystemExit(f"{path} must contain exactly one nonempty '## Supported platforms' section.")
    return f"{notes[0]}\n\n### Supported platforms\n\n{platforms[0]}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    config = commands.add_parser("configure")
    check = commands.add_parser("verify")
    for command in (config, check):
        command.add_argument("system", choices=PLATFORMS)
        command.add_argument("arch", choices=ARCHES)
        command.add_argument("build", type=Path)
    check.add_argument("--tag", help="Check that the packaged CLI reports the release tag")
    collect = commands.add_parser("assemble")
    collect.add_argument("directory", type=Path)
    notes = commands.add_parser("notes")
    notes.add_argument("tag")
    args = parser.parse_args()
    if args.command == "configure":
        configure(args.system, args.arch, args.build)
    elif args.command == "verify":
        verify(args.system, args.arch, args.build, args.tag)
    elif args.command == "assemble":
        assemble(args.directory)
    else:
        print(release_notes(ROOT / "RELEASE.md", args.tag))
