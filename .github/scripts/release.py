"""Define QzipChunk release artifacts and assemble checksums and release notes."""

import hashlib
import re
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLATFORMS = {"linux": "Linux", "macos": "Darwin", "windows": "Windows"}
ARCHES = ("amd64", "arm64")


@dataclass(frozen=True, slots=True)
class Target:
    """Identify a native build and its CPack layout."""

    system: str
    arch: str

    @property
    def directory_name(self) -> str:
        """Return the top-level directory inside the archive."""
        return f"QzipChunk-{self.system}-{self.arch}"

    @property
    def archive_name(self) -> str:
        """Return the archive filename produced by CPack."""
        suffix = ".zip" if self.system == "windows" else ".tar.gz"
        return self.directory_name + suffix

    def executable(self, name: str) -> str:
        """Return the platform-specific executable filename."""
        return f"{name}.exe" if self.system == "windows" else name


def sha256(path: Path) -> str:
    """Calculate the SHA-256 digest without loading the file into memory."""
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def checksum(path: Path) -> bytes:
    """Format a sha256sum record with an LF terminator on every platform."""
    return f"{sha256(path)}  {path.name}\n".encode("ascii")


def assemble(directory: Path) -> str:
    """Write and return SHA256SUMS only after verifying the full release matrix."""
    expected = {
        Target(system, arch).archive_name for system in PLATFORMS for arch in ARCHES
    }
    found = {
        p.name for p in directory.iterdir() if p.name.endswith((".tar.gz", ".zip"))
    }
    if found != expected:
        raise ValueError(
            f"Missing: {sorted(expected - found)}, "
            f"unexpected: {sorted(found - expected)}"
        )

    lines = []
    for name in sorted(expected):
        line = checksum(directory / name)
        if (directory / f"{name}.sha256").read_bytes() != line:
            raise ValueError(f"SHA-256 mismatch for {name}")
        lines.append(line)

    manifest = b"".join(lines)
    (directory / "SHA256SUMS").write_bytes(manifest)
    return manifest.decode("ascii")


def release_notes(path: Path, tag: str) -> str:
    """Select one version entry and append the shared platform table."""
    date = r"[0-9]{4}-[0-9]{2}-[0-9]{2}"
    heading = re.compile(rf"QzipChunk {re.escape(tag)} \({date}\)")
    sections = re.split(r"^##[ \t]+", path.read_text(encoding="utf-8"), flags=re.M)
    notes: list[str] = []
    platforms: list[str] = []
    for section in sections[1:]:
        title, _, body = section.partition("\n")
        if heading.fullmatch(title.strip()):
            notes.append(body.strip())
        elif title.strip() == "Supported platforms":
            platforms.append(body.strip())

    if len(notes) != 1 or not notes[0]:
        raise ValueError(
            f"{path} must contain exactly one nonempty version section for {tag}."
        )
    if len(platforms) != 1 or not platforms[0]:
        raise ValueError(
            f"{path} must contain exactly one nonempty "
            "'## Supported platforms' section."
        )
    return f"{notes[0]}\n\n### Supported platforms\n\n{platforms[0]}"
