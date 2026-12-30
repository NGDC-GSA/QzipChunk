#!/usr/bin/env python3
"""Fit and check the quality PPM order rule against the measured samples."""

import argparse
import sys
from collections.abc import Sequence
from dataclasses import replace
from pathlib import Path
from typing import Optional

from quality_model import evaluation, regression, report, rules, samples


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    """Parse input files, model settings and the requested output mode."""
    parser = argparse.ArgumentParser(
        prog="complex_model.py",
        description=__doc__,
        allow_abbrev=False,
        epilog=(
            "The report and --dump default to h1, pd2, pd16, lag16. "
            "Selection starts with the candidate pool unless you specify a pool. "
            "Redirect --dump to a file to save the model. Diagnostics go to stderr."
        ),
    )
    parser.add_argument(
        "--input",
        action="append",
        type=Path,
        default=[],
        metavar="CSV",
        help="read a measured CSV (repeatable, bare paths also work)",
    )
    parser.add_argument(
        "paths",
        nargs="*",
        type=Path,
        metavar="CSV",
        help=argparse.SUPPRESS
    )
    parser.add_argument(
        "--feat",
        metavar="a,b,c",
        help="fit the named features in order"
    )
    parser.add_argument(
        "--wide",
        action="store_true",
        help="use the wide feature pool"
    )
    parser.add_argument(
        "--free",
        action="store_true",
        help="use only cheap analyser features"
    )
    parser.add_argument(
        "--obj",
        choices=("mb", "mean"),
        default="mb",
        help="minimize extra MB or mean bits/symbol during selection (default: mb)",
    )
    parser.add_argument(
        "--maxfeat",
        type=int,
        default=6,
        metavar="N",
        help="maximum features to select (default: 6)",
    )
    parser.add_argument(
        "--lam",
        type=float,
        default=1.0,
        metavar="L",
        help="ridge penalty (default: 1.0)",
    )
    parser.add_argument(
        "--std",
        type=int,
        choices=(0, 1),
        default=1,
        metavar="0|1",
        help="standardize features before fitting (default: 1)",
    )
    parser.add_argument(
        "--full",
        action="store_true",
        help="include block and group details"
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--select",
        action="store_true",
        help="select features by holdout loss"
    )
    mode.add_argument(
        "--dump",
        action="store_true",
        help="write only the model to stdout"
    )
    # Retain a specific migration message for scripts that used --out.
    parser.add_argument("--out", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.select and args.maxfeat < 1:
        parser.error("--maxfeat must be positive")

    return args


def _input_paths(args: argparse.Namespace) -> list[Path]:
    """Reject missing inputs and ignore empty files before counting the corpus."""
    if args.out:
        raise ValueError(
            "--out is gone: this program writes no file. Redirect stdout instead "
            "(`--dump > model.txt`)"
        )
    paths = args.input + args.paths
    if not paths:
        raise ValueError(
            "no input: name the csv with --input <csv> (repeatable), "
            "or as an argument. `--help` lists the options."
        )
    for path in paths:
        if not path.is_file():
            raise ValueError(f"can not read '{path}'")
    return [path for path in paths if path.stat().st_size]


def _feature_pool(args: argparse.Namespace) -> tuple[tuple[str, ...], str]:
    """Resolve explicit names before pool flags and the mode-specific default."""
    if args.feat is not None:
        names = tuple(name.strip() for name in args.feat.split(","))
        kind = "--feat"
    elif args.wide:
        names, kind = samples.WIDE_FEATURES, "wide"
    elif args.free:
        names, kind = samples.FREE_FEATURES, "free"
    elif args.select:
        names, kind = samples.CANDIDATE_FEATURES, "candidate"
    else:
        names, kind = samples.CORE_FEATURES, "core"

    if set(names) == set(samples.CORE_FEATURES):
        kind = "core"
    label = (
        f"{kind}: {', '.join(names)}"
        if len(names) <= 8
        else f"{kind}, {len(names)} features"
    )
    return names, label


def main(argv: Optional[Sequence[str]] = None) -> int:
    """Validate the corpus, then dump, select or compare the requested model."""
    args = parse_args(argv)
    try:
        paths = _input_paths(args)
        rows = samples.load_samples(paths)
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 2
    if not rows:
        return 1

    names, label = _feature_pool(args)
    for name in names:
        if name not in rows[0].features:
            print(f"unknown feature: {name!r}", file=sys.stderr)
            return 2

    config = regression.FitConfig(names, penalty=args.lam, standardize=bool(args.std))
    report.print_inventory(rows, len(paths), sys.stderr if args.dump else sys.stdout)
    if args.dump:
        model = rules.LinearFit(rows, config).model()
        sys.stdout.write(report.format_model(model))
        report.print_diagnostics(model, rules.PrefixRule.fit(rows), sys.stderr)
        return 0

    if args.select:
        steps = evaluation.select_features(
            rows, config, limit=args.maxfeat, objective=args.obj
        )
        chosen = report.print_selection(steps)
        if not chosen:
            print(
                "selection requires a scoreable holdout group and at least "
                f"{evaluation.MIN_TRAIN} other rows",
                file=sys.stderr,
            )
            return 1
        config = replace(config, features=chosen)
        heading = "the chosen model"
    else:
        report.print_sweep(evaluation.fixed_sweep(rows), full=args.full)
        heading = f"the rules ({label})"

    results = evaluation.compare_rules(rows, config, selected_only=args.select)
    report.print_comparison(results, heading, full=args.full, selected_only=args.select)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
