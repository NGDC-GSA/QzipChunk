"""Verify a native QzipChunk archive before it enters the release job."""

import gzip
import os
import platform
import re
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

from release import PLATFORMS, ROOT, Target, checksum

HOST_ARCHES = {
    "x86_64": "amd64",
    "amd64": "amd64",
    "aarch64": "arm64",
    "arm64": "arm64",
}
MACHINE_IDS = {
    "linux": {"amd64": 62, "arm64": 183},
    "macos": {"amd64": 0x01000007, "arm64": 0x0100000C},
    "windows": {"amd64": 0x8664, "arm64": 0xAA64},
}
FORBIDDEN_DLLS = {
    "libqzip.dll",
    "libqzip-2.dll",
    "libqzip-3.dll",
    "libwinpthread-1.dll",
    "libc++.dll",
    "libunwind.dll",
}
MANIFEST_VERIFIER = "tools/verify_manifest.py"
REQUIRED_FILES = (
    "README.md",
    "licenses/Qziplib.txt",
    "licenses/threadpool.txt",
    MANIFEST_VERIFIER,
)


def _check_host(target: Target) -> None:
    arch = HOST_ARCHES.get(platform.machine().lower())
    if platform.system() != PLATFORMS[target.system] or arch != target.arch:
        raise ValueError(
            f"Expected native {target.system}/{target.arch}, got {platform.platform()}"
        )


def _extract(archive: Path, work: Path, target: Target) -> Path:
    """Extract the archive and check the installed support files."""
    if target.system == "windows":
        with zipfile.ZipFile(archive) as package:
            package.extractall(work)
    else:
        with tarfile.open(archive, "r:gz") as package:
            package.extractall(work, filter="data")

    installed = work / target.directory_name
    for item in REQUIRED_FILES:
        if not (installed / item).is_file():
            raise ValueError(f"{archive.name} is missing {item}")
    return installed


def _read_machine(binary: Path, system: str) -> int:
    """Read the machine ID directly, even on hosts supporting emulation."""
    with binary.open("rb") as stream:
        header = stream.read(64)
        if system == "linux" and header.startswith(b"\x7fELF\x02\x01"):
            return struct.unpack_from("<H", header, 18)[0]
        if system == "macos" and header.startswith(b"\xcf\xfa\xed\xfe"):
            return struct.unpack_from("<I", header, 4)[0]
        if system == "windows" and header.startswith(b"MZ"):
            # The DOS header points to the PE signature and COFF machine ID.
            stream.seek(struct.unpack_from("<I", header, 60)[0])
            signature, machine = struct.unpack("<4sH", stream.read(6))
            if signature != b"PE\0\0":
                raise ValueError(f"Invalid PE header in {binary}")
            return machine
    raise ValueError(f"{binary} is not a 64-bit {system} executable")


def _check_linux_static(binary: Path) -> None:
    """Reject an ELF interpreter or shared library dependencies."""
    elf = subprocess.check_output(
        ["readelf", "--wide", "--program-headers", "--dynamic", binary],
        env={**os.environ, "LC_ALL": "C"},
        text=True,
    )
    dynamic = [
        line.strip()
        for line in elf.splitlines()
        if line.lstrip().startswith("INTERP ") or "(NEEDED)" in line
    ]
    if dynamic:
        raise ValueError(f"{binary} is not fully static:\n" + "\n".join(dynamic))
    print(f"Verified static linkage of {binary.name} (no PT_INTERP or DT_NEEDED)")


def _check_windows_imports(binary: Path) -> None:
    imports = subprocess.check_output(
        ["llvm-readobj", "--coff-imports", binary], text=True
    )
    names = {name.lower() for name in re.findall(r"^\s*Name: (\S+)", imports, re.M)}
    if not names or names & FORBIDDEN_DLLS:
        raise ValueError(f"Unexpected imports in {binary}: {sorted(names)}")


def _check_architecture(binary: Path, target: Target) -> None:
    try:
        machine = _read_machine(binary, target.system)
    except struct.error as exc:
        raise ValueError(f"Truncated executable header in {binary}") from exc
    if machine != MACHINE_IDS[target.system][target.arch]:
        raise ValueError(f"{binary}: expected {target.arch}, got machine {machine:#x}")


class _InstalledPackage:
    """Run checks against one installation outside the source tree."""

    def __init__(self, target: Target, installed: Path, build: Path) -> None:
        self.name = target.archive_name
        self.work = installed.parent
        self.binary = installed / "bin" / target.executable("qchunk")
        self.verifier = installed / MANIFEST_VERIFIER
        self.decoder = build / "tests" / target.executable("check_sdk")
        # Keep the SDK and compiler runtime directories out of the CLI search path.
        self.env = {**os.environ, "PATH": ""}

    def check_version(self, tag: str) -> None:
        """Match the first line of the packaged CLI's help to the release tag."""
        help_text = subprocess.check_output(
            [self.binary, "--help"],
            cwd=self.work,
            env=self.env,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=30,
        )
        if not help_text.startswith(f"Program: QzipChunk ({tag})\n"):
            raise ValueError(f"{self.name}: packaged program does not match {tag}")

    def _run(self, program: Path, *args: str) -> None:
        subprocess.run(
            [program, *args], cwd=self.work, env=self.env, check=True, timeout=60
        )

    def check_round_trip(self) -> None:
        """Encode and merge with the packaged CLI, then decode with the SDK."""
        reads = (ROOT / "qziplib/examples/data/reads.fastq").read_bytes()
        (self.work / "reads.fastq.gz").write_bytes(gzip.compress(reads))

        self._run(
            self.binary, "encode", "-i", "reads.fastq.gz", "-d", "send", "-t", "2"
        )
        subprocess.run(
            [sys.executable, self.verifier, "send"],
            cwd=self.work,
            check=True,
            timeout=30,
        )
        self._run(self.binary, "merge", "-d", "send", "-o", "merged.qz")
        self._run(self.decoder, "merged.qz", "decoded.fastq")
        if (self.work / "decoded.fastq").read_bytes() != reads:
            raise ValueError(f"{self.name}: FASTQ round trip failed")


def verify(target: Target, build: Path, tag: str | None = None) -> Path:
    """Test an unpacked release and write its checksum only on success."""
    _check_host(target)
    build = build.resolve()
    archive = build / "packages" / target.archive_name
    with tempfile.TemporaryDirectory(prefix="qchunk-") as directory:
        installed = _extract(archive, Path(directory).resolve(), target)
        package = _InstalledPackage(target, installed, build)
        _check_architecture(package.binary, target)
        if target.system == "linux":
            _check_linux_static(package.binary)
        elif target.system == "windows":
            _check_windows_imports(package.binary)
        if tag:
            package.check_version(tag)
        package.check_round_trip()

    archive.with_name(f"{archive.name}.sha256").write_bytes(checksum(archive))
    return archive
