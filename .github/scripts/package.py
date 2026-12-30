#!/usr/bin/env python3
"""Configure a native QzipChunk build, test its archive and collect release packages."""

import argparse
import subprocess
import sys
from collections.abc import Sequence
from pathlib import Path

from release import ARCHES, PLATFORMS, ROOT, Target, assemble, release_notes
from toolchain import configure
from verification import verify


def _parse_args(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)

    config = commands.add_parser("configure")
    check = commands.add_parser("verify")
    for command in (config, check):
        command.add_argument("system", choices=PLATFORMS)
        command.add_argument("arch", choices=ARCHES)
        command.add_argument("build", type=Path)
    check.add_argument(
        "--tag", help="Check that the packaged CLI reports the release tag"
    )

    collect = commands.add_parser("assemble")
    collect.add_argument("directory", type=Path)
    notes = commands.add_parser("notes")
    notes.add_argument("tag")
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    """Run one packaging step and report failures on stderr."""
    args = _parse_args(argv)
    try:
        match args.command:
            case "configure":
                configure(Target(args.system, args.arch), args.build)
            case "verify":
                archive = verify(Target(args.system, args.arch), args.build, args.tag)
                print(f"Verified {archive.name}")
            case "assemble":
                print(assemble(args.directory), end="")
            case "notes":
                print(release_notes(ROOT / "RELEASE.md", args.tag))
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        print(exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
