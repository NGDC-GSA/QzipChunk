"""Render the text reports and serialize fitted models in the encoder's format."""

from collections import Counter, defaultdict
from collections.abc import Iterable, Mapping, Sequence
from typing import TextIO

from .evaluation import Metrics, RuleResult, Score
from .rules import RANGE_CODER, LinearRule, PrefixRule
from .samples import CORE_FEATURES, Sample

_RULE_TABLE = """\
  The loss below is what a rule's own order costs against the best order the
  measure saw for that block, in bits/symbol. `fit` scores the rule on the rows
  it was fitted on, so it is optimistic; `holdout` fits it with one group (a
  platform, or the run a block came from) left out and scores it there -- that is
  the number to believe. A rule the corpus cannot teach gives the same number on
  both sides; a rule that only exists as a holdout has none. `extra MB` is the
  holdout loss in bytes over the whole corpus, `rc` how often the rule falls back
  to the range coder, `within 0.01` the share of blocks it gets that close to best.
  rule          fit  holdout   extra MB   rc% within 0.01"""

_MODEL_HEADER = """\
# The quality PPM order model of qzip's encoder: which order a block's quality
# stream is coded at, or that the range coder is the better branch.
#
# One file is one model. The feature names and the order rows are fixed by the
# code (order.c): the four features are the ones the analyser counts and the
# orders are PPM_MIN_ORDER..PPM_MAX_ORDER, so a file carries exactly those rows
# or the encoder refuses to start. Only the numbers change when a model is
# refitted, which is what makes one file per sequencing platform possible.
#
# To refit, run the following command in the directory containing complex_model.py."""


def print_inventory(samples: Sequence[Sample], file_count: int, stream: TextIO) -> None:
    """Describe the loaded corpus on the report or diagnostic stream."""
    groups = len({sample.group for sample in samples})
    modes = dict(Counter(sample.mode for sample in samples))
    orders = [sample.best_order for sample in samples]
    scored = [sample for sample in samples if sample.scoreable]
    gb = sum(s.symbols * s.floor_bits / 8.0 for s in scored) / (1 << 30)
    files = "file" if file_count == 1 else "files"
    print(f"loaded {len(samples)} rows from {file_count} {files}", file=stream)
    print(
        f"  {groups} group{'s' if groups != 1 else ''} (a platform, or the run a block "
        f"came from), {gb:.2f} GB of measured quality",
        file=stream,
    )
    print(
        f"  modes {modes}, best orders {min(orders)}..{max(orders)} "
        f"(mean {sum(orders) / len(orders):.2f})",
        file=stream,
    )
    if len(scored) == len(samples):
        print(f"  all {len(scored)} rows scored", file=stream)
    else:
        print(
            f"  {len(scored)} of {len(samples)} rows scored; the rest are streams the "
            "analyser codes as a constant or with rle+huffman, and neither of those "
            "picks an order",
            file=stream,
        )


def print_sweep(sweep: Mapping[int, Metrics], *, full: bool) -> None:
    """Print all fixed orders or just the cheapest and most expensive ones."""
    print("\n== if every block used one fixed order ==")
    print("  the loss against every block picking its own best order: the order that")
    print("  would have served the corpus best, and the one that serves it worst")
    if not sweep:
        print("  -- no scoreable blocks --")
        return

    if full:
        rows = [("", order) for order in sweep]
    else:
        rows = [
            ("best", min(sweep, key=lambda k: sweep[k].extra_mb)),
            ("worst", max(sweep, key=lambda k: sweep[k].extra_mb)),
        ]
    print("          order   extra MB   bits/symbol")
    for tag, order in rows:
        metrics = sweep[order]
        print(f"  {tag:<6} {order:6d} {metrics.extra_mb:10.2f} {metrics.mean:13.4f}")


def _print_blocks(scores: Sequence[Score]) -> None:
    """List the five blocks with the highest per-symbol loss."""
    for score in sorted(scores, key=lambda s: -s.loss)[:5]:
        sample = score.sample
        if sample.block:
            label = f"{sample.accession}#{sample.block}"
        else:
            label = f"{sample.group[:12]}/{sample.accession}"
        pick = "rc" if score.order == RANGE_CODER else str(score.order)
        print(
            f"       {label[:44]:<44} {sample.mode:<5} "
            f"pick {pick:<5} loss {score.loss:.4f}"
        )


def _print_groups(scores: Sequence[Score]) -> None:
    """Rank groups by total extra bytes across their scored blocks."""
    groups: dict[str, list[Score]] = defaultdict(list)
    for score in scores:
        groups[score.sample.group].append(score)
    totals = {name: Metrics.from_scores(rows) for name, rows in groups.items()}
    for name in sorted(totals, key=lambda key: -totals[key].extra_mb)[:6]:
        metrics = totals[name]
        print(
            f"       {name[:26]:<26} {metrics.extra_mb:8.2f} MB extra over "
            f"{len(groups[name]):3d} samples (mean {metrics.mean:.4f} bits/sym)"
        )


def _print_rule(result: RuleResult, *, full: bool) -> None:
    """Render missing scores as dashes and optionally list the worst blocks."""
    if not result.fit and not result.holdout:
        print(f"  {result.name:<9} -- no group was left out --")
        return

    fit = Metrics.from_scores(result.fit) if result.fit else None
    hold = Metrics.from_scores(result.holdout) if result.holdout else None
    fit_mean = f"{fit.mean:.4f}" if fit else "--"
    hold_mean = f"{hold.mean:.4f}" if hold else "--"
    extra_mb = f"{hold.extra_mb:.2f}" if hold else "--"
    rc = f"{hold.range_percent}%" if hold else "--"
    near = f"{hold.near_percent}%" if hold else "--"
    print(
        f"  {result.name:<9} {fit_mean:>7} {hold_mean:>8} "
        f"{extra_mb:>9} {rc:>5} {near:>10}"
    )
    if full:
        _print_blocks(result.holdout or result.fit)


def print_comparison(
    results: Iterable[RuleResult],
    heading: str,
    *,
    full: bool,
    selected_only: bool = False,
) -> None:
    """Print the rule table and optional holdout diagnostics."""
    print(f"\n== {heading} ==")
    print(_RULE_TABLE)
    groups = {}
    for result in results:
        _print_rule(
            result, full=full and not (selected_only and result.name == "oracle")
        )
        if full and result.name in ("lin", "cur"):
            groups[result.name] = result.holdout

    if "lin" in groups:
        print("\n  worst groups for lin (holdout):")
        _print_groups(groups["lin"])
    if "cur" in groups:
        print("\n  worst groups for cur:")
        _print_groups(groups["cur"])


def print_selection(steps: Iterable[tuple[str, Metrics]]) -> tuple[str, ...]:
    """Report progress as features are selected and return their names in order."""
    print("\n== picking the features, one at a time ==")
    print(
        "  each line is the holdout loss after adding that feature "
        "to the ones already chosen"
    )
    chosen = []
    for count, (name, metrics) in enumerate(steps, start=1):
        chosen.append(name)
        print(
            f"  add {name:<10} -> holdout loss {metrics.extra_mb:8.2f} MB "
            f"({metrics.mean:.4f} bits/sym), {count} feature{'s' if count > 1 else ''}"
        )
    if chosen:
        print("\n  chosen: " + ", ".join(chosen))
    return tuple(chosen)


def format_model(model: LinearRule) -> str:
    """Serialize the features, scaling parameters and one row per PPM order."""
    names = [f.name for f in model.features]
    lines = [
        _MODEL_HEADER,
        "#     python3 complex_model.py --input samples.csv --dump --feat "
        f"{','.join(names)} > model.txt",
        "",
        "feature " + " ".join(names),
        "mean " + " ".join(f"{f.mean:.12e}" for f in model.features),
        "std " + " ".join(f"{f.scale:.12e}" for f in model.features),
    ]
    for order, weights in model.coefficients.items():
        lines.append(f"order {order} " + " ".join(f"{w:.12e}" for w in weights))
    return "\n".join(lines) + "\n"


def print_diagnostics(model: LinearRule, prefix: PrefixRule, stream: TextIO) -> None:
    """Report nonstandard feature sets and prefix coefficients outside the model."""
    names = tuple(f.name for f in model.features)
    if names != CORE_FEATURES:
        print(
            f"note: the encoder reads a model of {' '.join(CORE_FEATURES)}, in that "
            "order, and refuses any other (qzip_model_load). "
            f"this file names {' '.join(names)}",
            file=stream,
        )
    print("prefix extrapolation: bits_full = a * bits_prefix + b", file=stream)
    for order, (intercept, slope) in prefix.coefficients.items():
        print(
            f"    pre_a[{order:2}] = {slope:.8e};  pre_b[{order:2}] = {intercept:.8e};",
            file=stream,
        )
    print(f"dumped {len(names)} features: {', '.join(names)}", file=stream)
