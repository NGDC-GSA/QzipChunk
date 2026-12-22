"""Compare the received DATA files with a trusted QzipChunk manifest."""

import argparse
import hashlib
import json
from pathlib import Path


def verify(directory):
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    blocks = manifest["blocks"]
    if manifest["version"] != 1 or manifest["block_count"] != len(blocks):
        raise ValueError("unsupported manifest version or incorrect block count")

    original = manifest["original_file"]
    if Path(original).name != original or "\0" in original or len(original.encode("utf-8")) >= 128:
        raise ValueError("invalid original filename")

    prefix = original[:-3] if original.endswith(".gz") else original
    for suffix in (".fastq", ".fq"):
        if prefix.endswith(suffix):
            prefix = prefix[:-len(suffix)]
            break

    if prefix in ("", ".", ".."):
        raise ValueError("invalid transfer prefix")

    records = 0
    for number, block in enumerate(blocks, 1):
        name = f"{prefix}-{number:05d}.qz"
        if block["number"] != number or block["filename"] != name or block["records"] < 1:
            raise ValueError(f"invalid manifest entry for {name}")

        path = directory / name
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"missing regular file {name}")

        sha = hashlib.sha256()
        with path.open("rb") as stream:
            for data in iter(lambda: stream.read(1 << 20), b""):
                sha.update(data)
        if sha.hexdigest() != block["sha256"]:
            raise ValueError(f"SHA-256 mismatch for {name}")

        records += block["records"]

    if records != manifest["record_count"]:
        raise ValueError("incorrect total record count")

    print(f"Verified {len(blocks)} DATA files for {original} ({records} records)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory containing manifest.json and all DATA files")
    try:
        verify(parser.parse_args().directory)
    except (KeyError, TypeError, ValueError, OSError) as exc:
        parser.exit(1, f"Manifest verification failed: {exc}\n")
