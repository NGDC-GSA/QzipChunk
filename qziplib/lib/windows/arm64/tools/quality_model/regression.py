"""Solve the small ridge regressions used by the order and prefix rules."""

import math
from collections.abc import Sequence
from dataclasses import dataclass
from typing import Optional

from .samples import CORE_FEATURES, Sample


@dataclass(frozen=True)
class FitConfig:
    """Choose the predictors and ridge settings for one linear model."""

    features: tuple[str, ...] = CORE_FEATURES
    penalty: float = 1.0
    standardize: bool = True


@dataclass(frozen=True)
class Feature:
    """A predictor and the normalization written to the encoder's model file."""

    name: str
    mean: float = 0.0
    scale: float = 1.0

    @classmethod
    def fit(cls, name: str, samples: Sequence[Sample]) -> "Feature":
        """Compute the sample standard deviation, leaving constant columns unscaled."""
        values = [sample.features[name] for sample in samples]
        mean = sum(values) / len(values)
        variance = sum((x - mean) ** 2 for x in values) / max(1, len(values) - 1)
        return cls(name, mean, math.sqrt(variance) if variance > 1e-12 else 1.0)


def design_row(sample: Sample, features: Sequence[Feature]) -> list[float]:
    """Prepend the intercept to the normalized predictors in model order."""
    return [1.0] + [(sample.features[f.name] - f.mean) / f.scale for f in features]


class NormalEquations:
    """Accumulate XᵀX and XᵀY once for all targets sharing a design matrix."""

    def __init__(self, width: int, targets: int = 1) -> None:
        self.width = width
        self.count = 0
        self._rows = [[0.0] * (width + targets) for _ in range(width)]

    def add(self, inputs: list[float], targets: list[float]) -> None:
        """Add one observation, storing only the upper triangle of XᵀX."""
        values = inputs + targets
        for index, value in enumerate(inputs):
            if not value:
                continue
            row = self._rows[index]
            for column in range(index, len(values)):
                row[column] += value * values[column]
        self.count += 1

    def solve(
        self, penalty: float = 0.0, *, exclude: Optional["NormalEquations"] = None
    ) -> list[list[float]]:
        """Return one coefficient vector per target, optionally leaving out a group."""
        matrix: list[list[float]] = []
        for index, row in enumerate(self._rows):
            if exclude is None:
                values = row.copy()
            else:
                values = [a - b for a, b in zip(row, exclude._rows[index])]
            for column in range(index):
                values[column] = matrix[column][index]
            # The reference fit also penalizes the intercept.
            values[index] += penalty
            matrix.append(values)

        _eliminate(matrix)
        target_columns = range(self.width, len(matrix[0]))
        return [[row[column] for row in matrix] for column in target_columns]


def _eliminate(matrix: list[list[float]]) -> None:
    """Reduce an augmented matrix in place using Gauss-Jordan elimination."""
    width = len(matrix)
    for column in range(width):
        pivot = max(range(column, width), key=lambda i: abs(matrix[i][column]))
        if abs(matrix[pivot][column]) < 1e-12:
            # A constant prefix can leave the unregularized slope undetermined.
            continue
        matrix[column], matrix[pivot] = matrix[pivot], matrix[column]
        basis = matrix[column]
        divisor = basis[column]
        for j in range(column, len(basis)):
            basis[j] /= divisor

        for i, row in enumerate(matrix):
            factor = row[column]
            if i == column or not factor:
                continue
            for j in range(column, len(row)):
                row[j] -= factor * basis[j]
