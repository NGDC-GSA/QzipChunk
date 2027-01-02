"""Exercise the production CLI, public SDK and (when available) external Qzip."""

import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest

if os.name != "nt":
    import resource
else:
    import ctypes

MB = 1 << 20
HEADER, END = 1024, 512
CODEC_OFFSET = 12
BIT2, BWT, REFERENCE = 1, 2, 3


def record(index, length=118):
    """A unique, exactly 256-byte strict FASTQ record at the default length."""
    seq = (b"ACGTTTCGCANAGCACATTG" * 6)[:length]
    return b"@read:%09d\n" % index + seq + b"\n+\n" + b"J" * length + b"\n"


def digest(stream):
    sha = hashlib.sha256()
    for data in iter(lambda: stream.read(MB), b""):
        sha.update(data)
    return sha.digest()


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.source = self.root / "run-1.fastq.gz"
        self.send = self.root / "send"
        self.recv = self.root / "recv"
        self.recv.mkdir()
        self.output = self.root / "result.qz"
        self.log = self.root / "progress"
        self.source.write_bytes(gzip.compress(record(1) + record(2) + record(3)))

    def command(self, *args, success=True, fault=None):
        env = dict(os.environ)
        if fault:
            env["QCHUNK_TEST"] = fault
        result = subprocess.run(args, cwd=self.root, env=env, capture_output=True, timeout=150)
        if success:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertGreater(result.returncode, 0, result.stderr)
            self.assertTrue(result.stderr)
        return result.stderr

    def start(self, *args, fault=None):
        env = dict(os.environ)
        if fault:
            env["QCHUNK_TEST"] = fault
        # CTest can run without a console on a Windows CI worker. CTRL_BREAK
        # requires the test and the child group to share an attached console.
        if os.name == "nt" and not ctypes.windll.kernel32.GetConsoleCP():
            if not ctypes.windll.kernel32.AllocConsole():
                raise ctypes.WinError()
            self.addCleanup(ctypes.windll.kernel32.FreeConsole)
        with self.log.open("wb") as log:
            flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
            proc = subprocess.Popen(args, cwd=self.root, env=env, stdout=subprocess.DEVNULL,
                                    stderr=log, creationflags=flags)

        def reap():
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        self.addCleanup(reap)
        return proc

    def cancel(self, proc, signo=signal.SIGTERM):
        # On Windows terminate() kills the process before cleanup can run.
        proc.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signo)

    def wait_for(self, proc, message):
        deadline = time.monotonic() + 15
        while message not in self.log.read_text():
            if proc.poll() is not None or time.monotonic() > deadline:
                self.fail(self.log.read_text())
            time.sleep(0.02)

    def encode(self, *extra, binary=None, **options):
        return self.command(binary or cli.qchunk, "encode", "-i", self.source,
                            "-d", self.send, *extra, **options)

    def merge(self, folder=None, **options):
        return self.command(cli.qchunk, "merge", "-d", folder or self.recv,
                            "-o", self.output, **options)

    def part(self, number):
        return self.send / f"run-1-{number:05d}.qz"

    def deliver(self, number, data=None):
        file = self.part(number)
        temp = self.recv / ".upload.part"
        temp.write_bytes(file.read_bytes() if data is None else data)
        temp.replace(self.recv / file.name)

    def check_manifest(self, counts):
        manifest = json.loads((self.send / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["original_file"], self.source.name)
        self.assertEqual(manifest["block_count"], len(counts))
        self.assertEqual(manifest["record_count"], sum(counts))
        self.assertEqual(len(manifest["blocks"]), len(counts))
        for i, (entry, count) in enumerate(zip(manifest["blocks"], counts), start=1):
            file = self.send / entry["filename"]
            data = file.read_bytes()
            self.assertEqual(entry["number"], i)
            self.assertEqual(entry["records"], count)
            self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())
            totals = (len(data) - HEADER - 2 * END, entry["fastq_bytes"])
            self.assertEqual(struct.unpack_from("<QQQ", data, HEADER), (*totals, count))
            self.assertEqual(struct.unpack_from("<QQQ", data, -END), (*totals, 1))
        return manifest

    def check_result(self, count):
        # The complete DATA headers and all three compressed streams are preserved.
        terminal = self.part(count + 1).read_bytes()
        self.assertEqual(len(terminal), HEADER + END)
        self.assertEqual(struct.unpack_from("<QQQ", terminal, -END), (0, 0, 0))
        result = self.output.read_bytes()
        self.assertEqual(result[:HEADER], terminal[:HEADER])
        blocks = [self.part(i).read_bytes()[HEADER:-END] for i in range(1, count + 1)]
        self.assertEqual(result[HEADER:-END], b"".join(blocks))
        self.assertEqual(struct.unpack_from("<QQQ", result, -END),
                         (sum(len(b) - END for b in blocks),
                          sum(struct.unpack_from("<Q", b, 8)[0] for b in blocks), count))
        restored = self.root / "sdk.fastq"
        self.command(cli.sdk, self.output, restored)
        with self.source.open("rb") as stream:
            opener = gzip.open if stream.read(2) == b"\x1f\x8b" else open
        with opener(self.source, "rb") as original, restored.open("rb") as decoded:
            expected = digest(original)
            self.assertEqual(expected, digest(decoded))
        if cli.qzip:
            self.command(cli.qzip, "valid", "-i", self.output)
            dest = self.root / "restored"
            dest.mkdir()
            self.command(cli.qzip, "decode", "-i", self.output, "-d", dest)
            name = self.source.stem if self.source.suffix == ".gz" else self.source.name
            with (dest / name).open("rb") as decoded:
                self.assertEqual(expected, digest(decoded))

    def no_temp(self):
        self.assertEqual(list(self.root.rglob("*.part")), [])


class Protocol(Case):
    def test_arguments(self):
        help_text = self.command(cli.qchunk, "--help")
        self.assertIn(b"encode", help_text)
        self.assertIn(b"merge", help_text)
        self.assertNotIn(b"decode", help_text)
        for command in ("encode", "merge"):
            self.assertIn(b"[Required]", self.command(cli.qchunk, command, "-h"))
            self.command(cli.qchunk, command, success=False)
        encode_help = self.command(cli.qchunk, "encode", "--help")
        self.assertIn(b"-c|--codec", encode_help)
        self.assertIn(b"[bwt]", encode_help)
        self.assertIn(b"-b|--block ", encode_help)
        self.assertIn(b"[128]", encode_help)
        for value in ("0", "-32", "48", "32.5", "128MB", " 32", "+32", "2048", "18446744073709551616"):
            with self.subTest(size=value):
                self.assertIn(b"32 MB", self.encode("-b", value, success=False))
        for args in (("-t", "129"), ("-t", "0"), ("-t", "1.5"), ("-o", "file"),
                     ("-i", "another.fq.gz"), ("-b",), ("--block-size", "64"),
                     ("-c",), ("--codec=",), ("extra",)):
            self.encode(*args, success=False)
        for codec in ("reference", "BIT2", "BWT", "bit", "bwt ", "1"):
            with self.subTest(codec=codec):
                self.assertIn(b"--codec", self.encode("--codec", codec, success=False))
        self.command(cli.qchunk, "merge", "-d", self.recv, "-o", self.output, "-t", "1", success=False)
        self.command(cli.qchunk, "merge", "-d", self.recv, "-o", self.output, "--codec", "bwt", success=False)
        self.assertFalse(self.send.exists())
        for size in ("32", "96", "128", "256", "2016"):
            self.command(cli.qchunk, "encode", "--input", self.source, "--dir", self.root / size,
                         "--thread", "1", "--block", size)

    def test_single(self):
        self.encode()
        self.check_manifest([3])
        self.merge(self.send)
        self.assertEqual(self.output.read_bytes()[CODEC_OFFSET], BWT)
        self.check_result(1)
        self.no_temp()

    def test_bit2(self):
        self.encode("-c", "bit2")
        self.check_manifest([3])
        self.merge(self.send)
        self.assertEqual(self.output.read_bytes()[CODEC_OFFSET], BIT2)
        self.check_result(1)
        self.no_temp()

    def test_mixed_codecs(self):
        self.encode("--codec", "bwt", binary=cli.fault)
        bwt = self.send
        self.send = self.root / "bit2"
        self.encode("--codec", "bit2", binary=cli.fault)
        for i in range(1, 5):
            self.deliver(i)
        # Replace either a DATA chunk or the terminal chunk with its BWT counterpart.
        for i in (2, 4):
            with self.subTest(chunk=i):
                self.deliver(i, (bwt / self.part(i).name).read_bytes())
                self.assertIn(b"inconsistent", self.merge(success=False))
                self.assertFalse(self.output.exists())
                self.no_temp()
                self.deliver(i)
        self.merge()
        self.check_result(3)

    def test_unsupported_codec(self):
        self.source.write_bytes(gzip.compress(b""))
        self.encode("-c", "bit2")
        terminal = bytearray(self.part(1).read_bytes())
        terminal[CODEC_OFFSET] = REFERENCE
        self.deliver(1, terminal)
        self.assertIn(b"unsupported member codec", self.merge(success=False))
        self.assertFalse(self.output.exists())
        self.no_temp()
        self.deliver(1)
        self.merge()
        self.check_result(0)

    def test_member_metadata(self):
        self.encode()
        self.deliver(1)
        end = self.part(2).read_bytes()
        # QZ 1.1.1 header offsets, independent of the SDK's C structure layout.
        for field, offset in (("refer_name", 144), ("refer_md5", 320), ("refer_id", 336)):
            with self.subTest(field=field):
                changed = bytearray(end)
                changed[offset] ^= 1
                self.deliver(2, changed)
                self.assertIn(b"inconsistent", self.merge(success=False))
                self.assertFalse(self.output.exists())
                self.no_temp()

        # Different members may have been written at different times.
        timestamped = bytearray(end)
        struct.pack_into("<I", timestamped, 340, 1234567890)
        self.deliver(2, timestamped)
        self.merge()
        self.check_result(1)

    def check_input_format(self, name, data, counts):
        self.source = self.root / name
        self.source.write_bytes(data)
        self.encode("-t", "2", "-b", "32")
        self.check_manifest(counts)
        verifier = Path(__file__).resolve().parents[1] / "tools" / "verify_manifest.py"
        self.command(sys.executable, verifier, self.send)
        self.merge(self.send)
        self.check_result(len(counts))
        self.assertEqual(self.source.read_bytes(), data)
        self.assertFalse(list(self.root.rglob(".qchunk.*")))

    def test_plain_fastq(self):
        self.check_input_format("run-1.fastq", record(1) + record(2), [2])

    def test_empty_plain_fq(self):
        self.check_input_format("run-1.fq", b"", [])

    def test_gzip_by_content(self):
        # Preserve concatenated gzip members even when the input has no extension.
        data = gzip.compress(record(1)) + gzip.compress(record(2))
        self.check_input_format("run-1", data, [2])

    def test_corrupt_input_without_gz_suffix(self):
        valid = self.source.read_bytes()
        self.source = self.root / "run-1.fastq"
        bad_crc = valid[:-8] + bytes([valid[-8] ^ 1]) + valid[-7:]
        for payload in (valid[:1], valid[:2], valid[:3], valid[:10], valid[:-1], bad_crc,
                        b"\x1f\x8b\x00" + valid[3:], record(1) + b"@broken\nA\n+\n"):
            with self.subTest(size=len(payload)):
                self.source.write_bytes(payload)
                self.encode(success=False)
                self.assertEqual(list(self.send.iterdir()), [])
                self.assertEqual(self.source.read_bytes(), payload)

    def test_empty(self):
        self.source.write_bytes(gzip.compress(b""))
        self.encode("-t", "3")
        self.check_manifest([])
        self.merge(self.send)
        self.check_result(0)

    def test_filenames(self):
        prefix = '读段-R1' if os.name == 'nt' else '读段-"R1"'
        self.source = self.source.rename(self.root / f'{prefix}.fq.gz')
        self.encode()
        self.check_manifest([3])
        self.merge(self.send)
        self.assertTrue((self.send / f'{prefix}-00001.qz').is_file())
        self.source = self.source.rename(self.root / ("x" * 119 + ".fastq.gz"))
        self.assertIn(b"127", self.encode(success=False))

    def test_bad_input(self):
        valid = self.source.read_bytes()
        for payload in (b"", record(1), valid[:-1], valid[:-8] + bytes(8),
                        gzip.compress(record(1) + b"@x\nA\n+\n"),
                        gzip.compress(b"@x\na\n+\n!\n"), gzip.compress(b"@x\nA\n+x\n!\n"),
                        gzip.compress(b"@x\r\nA\r\n+\r\n!\r\n")):
            self.source.write_bytes(payload)
            self.encode(success=False)
            self.assertEqual(list(self.send.iterdir()), [])

    def test_invalid_archives(self):
        self.encode()
        data = self.part(1).read_bytes()
        end = self.part(2).read_bytes()
        extra_member = bytearray(data)
        extra_member[-END + 144] = 3
        two_blocks = data[:-END] + data[HEADER:-END] + data[-END:]
        for bad in (b"", data[:8], data[:-1], data[:-END], data + b"tail",
                    data[:-END] + end[-END:], two_blocks, extra_member + end, end + b"x"):
            self.deliver(1, bad)
            self.assertIn(b"run-1-00001.qz", self.merge(success=False))
            self.assertFalse(self.output.exists())
            self.no_temp()
        self.deliver(1)
        for offset in (13, 16):
            bad = bytearray(end)
            bad[offset] = 16 if offset == 13 else ord("X")
            self.deliver(2, bad)
            self.assertIn(b"run-1-00002.qz", self.merge(success=False))
            self.assertFalse(self.output.exists())
            self.no_temp()

    def test_compressed_checksums(self):
        self.encode(binary=cli.fault)
        for i in range(1, 5):
            self.deliver(i)
        # Corrupt the second chunk after a valid first block. Keep the terminal
        # available so a missing checksum check fails the test without waiting.
        data = self.part(2).read_bytes()
        # QZ 1.1.1 DATA starts with a 512-byte header containing three stream MD5s.
        for offset in (48, 64, 80, END):
            with self.subTest(offset=offset):
                self.output = self.root / f"damaged-{offset}.qz"
                damaged = bytearray(data)
                damaged[HEADER + offset] ^= 1
                self.deliver(2, damaged)
                message = self.merge(success=False)
                self.assertIn(b"run-1-00002.qz", message)
                self.assertIn(b"MD5", message)
                self.assertFalse(self.output.exists())
                self.no_temp()
        self.output = self.root / "result.qz"
        self.deliver(2)
        self.merge()
        self.check_result(3)

    def test_receive_out_of_order(self):
        self.encode(binary=cli.fault)
        proc = self.start(cli.qchunk, "merge", "-d", self.recv, "-o", self.output)
        self.wait_for(proc, "waiting for chunk 00001")
        self.deliver(1)
        self.wait_for(proc, "waiting for chunk 00002")
        self.deliver(3)
        self.deliver(4)
        self.deliver(1)  # a replacement of an already processed path is never appended twice
        time.sleep(0.35)
        self.assertIsNone(proc.poll())
        self.assertFalse(self.output.exists())
        self.deliver(2)
        self.assertEqual(proc.wait(10), 0, self.log.read_text())
        self.check_result(3)
        self.no_temp()

    def test_swapped_names(self):
        self.encode(binary=cli.fault)
        verifier = Path(__file__).resolve().parents[1] / "tools" / "verify_manifest.py"
        self.command(sys.executable, verifier, self.send)
        first, second = self.part(1).read_bytes(), self.part(2).read_bytes()
        self.part(1).write_bytes(second)
        self.part(2).write_bytes(first)
        self.assertIn(b"SHA-256 mismatch", self.command(sys.executable, verifier, self.send, success=False))

    def test_missing_and_cancel(self):
        self.encode()
        self.deliver(2)
        proc = self.start(cli.qchunk, "merge", "-d", self.recv, "-o", self.output)
        self.wait_for(proc, "waiting for chunk 00001")
        self.cancel(proc, signal.SIGINT)
        self.assertGreater(proc.wait(5), 0)
        self.assertFalse(self.output.exists())
        (self.recv / self.part(2).name).unlink()
        self.deliver(1)
        proc = self.start(cli.qchunk, "merge", "-d", self.recv, "-o", self.output)
        self.wait_for(proc, "waiting for chunk 00002")
        self.cancel(proc)
        self.assertGreater(proc.wait(5), 0)
        self.assertFalse(self.output.exists())
        self.no_temp()

    def test_conflict_and_no_overwrite(self):
        self.encode()
        self.encode(success=False)
        self.deliver(1)
        (self.recv / "other-00002.qz").write_bytes(self.part(2).read_bytes())
        self.assertIn(b"conflict", self.merge(success=False))
        self.output.write_bytes(b"previous result")
        self.merge(self.send, success=False)
        self.assertEqual(self.output.read_bytes(), b"previous result")
        self.no_temp()

    def test_output_race(self):
        self.encode()
        self.deliver(1)
        proc = self.start(cli.qchunk, "merge", "-d", self.recv, "-o", self.output)
        self.wait_for(proc, "waiting for chunk 00002")
        self.output.write_bytes(b"another writer")
        self.deliver(2)
        self.assertGreater(proc.wait(5), 0)
        self.assertEqual(self.output.read_bytes(), b"another writer")
        self.no_temp()


class Faults(Case):
    def test_merge_write_failure(self):
        self.encode()
        for fault in ("write", "close"):
            self.command(cli.fault, "merge", "-d", self.send, "-o", self.output,
                         success=False, fault=fault)
            self.assertFalse(self.output.exists())
            self.no_temp()

    def test_queue_cancel(self):
        proc = self.start(cli.fault, "encode", "-i", self.source, "-d", self.send, fault="queue-full")
        self.wait_for(proc, "queue full")
        self.cancel(proc)
        self.assertGreater(proc.wait(5), 0)
        self.assertEqual(list(self.send.iterdir()), [])

    def test_queue_retry(self):
        self.encode(binary=cli.fault, fault="retry")
        self.check_manifest([1, 1, 1])
        self.merge(self.send)
        self.check_result(3)

    def test_writer_and_reader_failure(self):
        for fault in ("write", "end", "close", "input-close"):
            self.send = self.root / fault
            self.encode(binary=cli.fault, fault=fault, success=False)
            self.assertFalse(self.part(4).exists())
            self.assertFalse((self.send / "manifest.json").exists())
            if fault != "input-close":
                self.assertEqual(list(self.send.iterdir()), [])
            self.no_temp()

    def test_delay_and_early_transfer(self):
        proc = self.start(cli.fault, "encode", "-i", self.source, "-d", self.send, "-t", "2", fault="delay")
        self.wait_for(proc, "delaying second chunk")
        self.wait_for(proc, "published run-1-00003.qz")
        self.assertFalse(self.part(2).exists())
        self.assertFalse(self.part(4).exists())
        self.assertFalse((self.send / "manifest.json").exists())
        moved = self.part(3).rename(self.recv / self.part(3).name)
        self.command(cli.sdk, moved, self.root / "third.fastq")
        self.assertEqual((self.root / "third.fastq").read_bytes(), record(3))
        (self.root / "release").touch()
        self.assertEqual(proc.wait(10), 0, self.log.read_text())
        moved.rename(self.part(3))
        self.check_manifest([1, 1, 1])
        self.assertEqual(self.part(4).stat().st_size, HEADER + END)
        self.no_temp()

    def test_chunk_race(self):
        proc = self.start(cli.fault, "encode", "-i", self.source, "-d", self.send, "-t", "2", fault="delay")
        self.wait_for(proc, "delaying second chunk")
        self.part(2).write_bytes(b"winner")
        (self.root / "release").touch()
        self.assertGreater(proc.wait(10), 0)
        self.assertEqual(self.part(2).read_bytes(), b"winner")
        self.assertFalse(self.part(4).exists())
        self.assertFalse((self.send / "manifest.json").exists())
        self.no_temp()


class Boundaries(Case):
    def test_merge_above_sdk_default_limit(self):
        # The final record takes a 256 MiB batch two bytes past the SDK default.
        length = 128 * 1024 - 10
        lines = b"A" * length + b"\n+\n" + b"J" * length + b"\n"
        with gzip.open(self.source, "wb", compresslevel=1) as stream:
            for i in range(1024):
                stream.write(b"@read:%09d" % i + (b"xx" if i == 1023 else b"") + b"\n" + lines)
        self.encode("-b", "256", "-c", "bit2")
        manifest = self.check_manifest([1024])
        self.assertEqual(manifest["blocks"][0]["fastq_bytes"], 256 * MB + 2)
        self.merge(self.send)
        self.assertEqual(self.output.read_bytes(), self.part(1).read_bytes())

    def test_complete_records(self):
        n = 32 * MB // 256
        with gzip.open(self.source, "wb", compresslevel=1) as stream:
            for i in range(4*n + 3):
                # Exact first block. Last record of the second overshoots by two bytes.
                stream.write(record(i, 119 if i == 2*n - 1 else 118))
        start = time.monotonic()
        self.encode("-b", "32", "-t", "3")
        seconds = time.monotonic() - start
        stats = f"32 MiB, 3 workers: {128/seconds:.1f} MiB/s"
        if os.name != "nt":
            peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
            peak /= MB if sys.platform == "darwin" else 1024
            stats += f", peak RSS {peak:.1f} MiB"
        print(stats, flush=True)
        manifest = self.check_manifest([n, n, n, n, 3])
        self.assertEqual([b["fastq_bytes"] for b in manifest["blocks"]],
                         [32*MB, 32*MB + 2, 32*MB, 32*MB, 768])
        self.merge(self.send)
        self.check_result(5)
        self.send = self.root / "default"
        self.encode()
        default = self.check_manifest([4*n, 3])
        self.assertEqual(default["blocks"][0]["fastq_bytes"], 128*MB + 2)
        self.send = self.root / "explicit"
        self.encode("--block", "128", "--codec", "bwt")
        self.assertEqual(default, self.check_manifest([4*n, 3]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("qchunk")
    parser.add_argument("fault")
    parser.add_argument("sdk")
    parser.add_argument("--qzip")
    cli, groups = parser.parse_known_args()
    unittest.main(argv=[sys.argv[0], *groups], verbosity=2)
