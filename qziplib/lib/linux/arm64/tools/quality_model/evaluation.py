"""Measure rule losses and select features by leave-one-group-out validation."""

from collections.abc import Iterator, Mapping, Sequence
from dataclasses import dataclass, replace
from typing import Optional

from .regression import FitConfig
from .rules import (
    RANGE_CODER,
    LinearFit,
    LinearRule,
    PrefixRule,
    Rule,
    current,
    fixed_order,
    longest_prefix,
    mixed_rule,
    oracle,
    short_prefix,
)
from .samples import ORDERS, Sample

MIN_TRAIN = 50


@dataclass(frozen=True)
class Score:
    """One decision and its measured loss above the block's best bits per symbol."""

    sample: Sample
    order: int
    loss: float

    @property
    def extra_bytes(self) -> float:
        """Convert per-symbol loss to the cost of this block."""
        return self.sample.symbols * self.loss / 8.0


@dataclass(frozen=True)
class Metrics:
    """Aggregate only the blocks a rule could score."""

    mean: float
    extra_mb: float
    range_percent: int
    near_percent: int

    @classmethod
    def from_scores(cls, scores: Sequence[Score]) -> "Metrics":
        """Compute block-weighted mean loss and payload-weighted total cost."""
        count = len(scores)
        if not count:
            raise ValueError("cannot summarize an empty set of scores")
        return cls(
            mean=sum(score.loss for score in scores) / count,
            extra_mb=sum(score.extra_bytes for score in scores) / (1 << 20),
            range_percent=100 * sum(s.order == RANGE_CODER for s in scores) // count,
            near_percent=100 * sum(s.loss <= 0.01 for s in scores) // count,
        )


@dataclass(frozen=True)
class RuleResult:
    """Keep the fit and holdout columns together, leaving unmeasured sides empty."""

    name: str
    fit: Sequence[Score]
    holdout: Sequence[Score]


def evaluate(samples: Sequence[Sample], rule: Rule) -> list[Score]:
    """Score only measured choices on blocks for which the rule applies."""
    scores = []
    for sample in samples:
        if not sample.scoreable:
            continue
        order = rule(sample)
        if order is None:
            continue
        cost = sample.range_bits if order == RANGE_CODER else sample.ppm_bits.get(order)
        if cost is not None:
            scores.append(Score(sample, order, cost - sample.floor_bits))
    return scores


def _holdout_scores(
    samples: Sequence[Sample], models: Mapping[str, LinearRule]
) -> list[Score]:
    """Keep input order and skip groups without a valid training fold."""

    def predict(sample: Sample) -> Optional[int]:
        model = models.get(sample.group)
        return model(sample) if model is not None else None

    return evaluate(samples, predict)


def fixed_sweep(samples: Sequence[Sample]) -> dict[int, Metrics]:
    """Compare the costs of using one fixed PPM order for every block."""
    results = {}
    for order in ORDERS:
        scores = evaluate(samples, fixed_order(order))
        if scores:
            results[order] = Metrics.from_scores(scores)
    return results


def _prefix_results(
    samples: Sequence[Sample], models: Mapping[str, LinearRule]
) -> tuple[RuleResult, RuleResult, RuleResult]:
    """Train the prefix correction on the same folds as the linear rule."""
    extrapolated = []
    mixed = []
    mixed_extrapolated = []
    for group, linear in models.items():
        train = [s for s in samples if s.group != group]
        test = [s for s in samples if s.group == group]
        prefix = PrefixRule.fit(train)
        extrapolated.extend(evaluate(test, prefix))
        mixed.extend(evaluate(test, mixed_rule(longest_prefix, linear)))
        mixed_extrapolated.extend(evaluate(test, mixed_rule(prefix, linear)))

    return (
        RuleResult("pre1x", evaluate(samples, PrefixRule.fit(samples)), extrapolated),
        RuleResult("mix", (), mixed),
        RuleResult("mix_x", (), mixed_extrapolated),
    )


def compare_rules(
    samples: Sequence[Sample], config: FitConfig, *, selected_only: bool = False
) -> Iterator[RuleResult]:
    """Compare all rules, or just the oracle and a newly selected linear rule."""
    # Rules without fitted parameters have identical fit and holdout columns.
    baselines: dict[str, Rule] = {"oracle": oracle}
    if not selected_only:
        baselines.update(cur=current, pre1=short_prefix, pre_mix=longest_prefix)
    for name, rule in baselines.items():
        scores = evaluate(samples, rule)
        yield RuleResult(name, scores, scores)

    fit = LinearFit(samples, config, grouped=True)
    models = fit.holdouts(MIN_TRAIN)
    linear = RuleResult(
        "lin", evaluate(samples, fit.model()), _holdout_scores(samples, models)
    )
    if selected_only:
        yield linear
        return

    prefix, mixed, mixed_extrapolated = _prefix_results(samples, models)
    yield from (prefix, linear, mixed, mixed_extrapolated)


def select_features(
    samples: Sequence[Sample],
    config: FitConfig,
    *,
    limit: int = 6,
    objective: str = "mb",
) -> Iterator[tuple[str, Metrics]]:
    """Yield each accepted feature and the holdout metrics after adding it."""

    def rank(candidate: tuple[str, Metrics]) -> tuple[float, float, str]:
        """Use the other metric and then the feature name to break ties."""
        name, metrics = candidate
        if objective == "mean":
            return metrics.mean, metrics.extra_mb, name
        return metrics.extra_mb, metrics.mean, name

    tolerance = 1e-5 if objective == "mean" else 1e-3
    chosen: list[str] = []
    best = float("inf")
    while len(chosen) < limit:
        candidates = []
        for name in config.features:
            if name in chosen:
                continue
            trial = replace(config, features=(*chosen, name))
            models = LinearFit(samples, trial, grouped=True).holdouts(MIN_TRAIN)
            scores = _holdout_scores(samples, models)
            if not scores:
                return
            candidates.append((name, Metrics.from_scores(scores)))

        if not candidates:
            break
        winner = min(candidates, key=rank)
        loss = rank(winner)[0]
        if loss >= best - tolerance:
            break
        best = loss
        chosen.append(winner[0])
        yield winner
