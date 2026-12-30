"""Choose a PPM order, the range coder, or abstain when a probe is missing."""

from collections.abc import Callable, Sequence
from dataclasses import dataclass
from typing import Optional

from .regression import Feature, FitConfig, NormalEquations, design_row
from .samples import ORDERS, PREFIX_ORDERS, RANGE_METHOD, Sample

# Match cur_order in the sampler. None means the rule cannot score this block.
RANGE_CODER = -1
Rule = Callable[[Sample], Optional[int]]
_ORDER_BITS = 8.0


def oracle(sample: Sample) -> int:
    """Choose the smallest measured cost, preferring PPM on a tie."""
    order = min(ORDERS, key=sample.ppm_bits.__getitem__)
    return RANGE_CODER if sample.range_bits < sample.ppm_bits[order] else order


def current(sample: Sample) -> Optional[int]:
    """Replay the production choice recorded by the sampler."""
    if sample.current_method == RANGE_METHOD:
        return RANGE_CODER
    if sample.scoreable and sample.current_order in ORDERS:
        return sample.current_order
    return None


def fixed_order(order: int) -> Rule:
    """Use one PPM order whenever it recovers the extra order byte."""

    def choose(sample: Sample) -> int:
        cost = sample.ppm_bits[order] + _ORDER_BITS / sample.symbols
        return RANGE_CODER if cost > sample.range_bits else order

    return choose


def _prefix_order(sample: Sample, costs: dict[int, float]) -> Optional[int]:
    """Choose from a measured prefix, preferring range coding on a tie."""
    if costs[PREFIX_ORDERS.start] <= 0:
        return None
    order = min(PREFIX_ORDERS, key=costs.__getitem__)
    return RANGE_CODER if costs[order] >= sample.range_bits else order


def short_prefix(sample: Sample) -> Optional[int]:
    """Use the 1M-symbol probe when available."""
    return _prefix_order(sample, sample.prefix1)


def longest_prefix(sample: Sample) -> Optional[int]:
    """Prefer the 4M-symbol probe and fall back to the shorter one."""
    if sample.prefix4[PREFIX_ORDERS.start] > 0:
        return _prefix_order(sample, sample.prefix4)
    return short_prefix(sample)


def _predicted_order(sample: Sample, costs: dict[int, float]) -> int:
    """Charge the PPM order byte before comparing the best prediction with range."""
    order = min(costs, key=costs.__getitem__)
    if costs[order] * sample.symbols + _ORDER_BITS > sample.range_bits * sample.symbols:
        return RANGE_CODER
    return order


@dataclass(frozen=True)
class PrefixRule:
    """An affine correction from short-prefix to full-block cost for each order."""

    coefficients: dict[int, tuple[float, float]]

    @classmethod
    def fit(cls, samples: Sequence[Sample]) -> "PrefixRule":
        """Fit an intercept and slope per order using the recorded prefix values."""
        coefficients = {}
        for order in PREFIX_ORDERS:
            equations = NormalEquations(2)
            for sample in samples:
                equations.add([1.0, sample.prefix1[order]], [sample.ppm_bits[order]])
            intercept, slope = equations.solve()[0]
            coefficients[order] = (intercept, slope)
        return cls(coefficients)

    def __call__(self, sample: Sample) -> Optional[int]:
        """Extrapolate the 1M-symbol probe when present."""
        if sample.prefix1[PREFIX_ORDERS.start] <= 0:
            return None
        costs = {
            order: slope * sample.prefix1[order] + intercept
            for order, (intercept, slope) in self.coefficients.items()
        }
        return _predicted_order(sample, costs)


@dataclass(frozen=True)
class LinearRule:
    """A fitted cost curve sharing one feature vector across all PPM orders."""

    features: tuple[Feature, ...]
    coefficients: dict[int, list[float]]

    def __call__(self, sample: Sample) -> int:
        """Predict all order costs from one normalized row and apply the gate."""
        inputs = design_row(sample, self.features)
        costs = {
            order: sum(c * value for c, value in zip(weights, inputs))
            for order, weights in self.coefficients.items()
        }
        return _predicted_order(sample, costs)


class LinearFit:
    """Share one pass over the corpus between the full model and group holdouts."""

    def __init__(
        self, samples: Sequence[Sample], config: FitConfig, *, grouped: bool = False
    ) -> None:
        if not samples:
            raise ValueError("fitting requires at least one sample")
        # Keep one normalization for all folds so their equations can be subtracted.
        self.features = tuple(
            Feature.fit(name, samples) if config.standardize else Feature(name)
            for name in config.features
        )
        self.penalty = config.penalty
        width = len(self.features) + 1
        self._total = NormalEquations(width, len(ORDERS))
        self._groups: dict[str, NormalEquations] = {}
        for sample in samples:
            inputs = design_row(sample, self.features)
            targets = [sample.ppm_bits[order] for order in ORDERS]
            self._total.add(inputs, targets)
            if grouped:
                if sample.group not in self._groups:
                    self._groups[sample.group] = NormalEquations(width, len(ORDERS))
                self._groups[sample.group].add(inputs, targets)

    def model(self, *, exclude: Optional[str] = None) -> LinearRule:
        """Solve for the entire corpus or omit the named group's observations."""
        held = self._groups[exclude] if exclude is not None else None
        weights = self._total.solve(self.penalty, exclude=held)
        return LinearRule(self.features, dict(zip(ORDERS, weights)))

    def holdouts(self, min_train: int) -> dict[str, LinearRule]:
        """Fit only folds with enough training rows after removing the group."""
        return {
            group: self.model(exclude=group)
            for group, equations in sorted(self._groups.items())
            if self._total.count - equations.count >= min_train
        }


def mixed_rule(prefix: Rule, linear: LinearRule) -> Rule:
    """Use a measured or extrapolated prefix, then regression for short blocks."""

    def choose(sample: Sample) -> Optional[int]:
        order = prefix(sample)
        return linear(sample) if order is None else order

    return choose
