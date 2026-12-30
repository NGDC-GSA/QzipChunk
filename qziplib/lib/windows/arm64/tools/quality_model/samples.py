"""Read measured blocks and derive the features available to the encoder."""

import csv
import math
from collections.abc import Iterable, Mapping
from dataclasses import dataclass
from pathlib import Path

ORDERS = range(2, 17)
PREFIX_ORDERS = range(2, 13)
PPM_METHOD = 3
RANGE_METHOD = 4
_HAZARD_DEPTHS = (1, 2, 3, 4, 6, 8, 12, 16)
_LAGS = (1, 2, 3, 4, 5, 6, 7, 8, 12, 16)

_STREAM_STATS = (
    "mean_run",
    "run_cv",
    "frac_run1",
    "h_id",
    "top5_ratio",
    "max_freq",
)
_COMMON_FEATURES = (
    "log2_nsym",
    "log2_nsymb",
    *_STREAM_STATS,
    "lag1",
    "lag2",
    "lag3",
    "lag4",
)

# The encoder checks both the names and their order when loading a model.
CORE_FEATURES = ("h1", "pd2", "pd16", "lag16")
CANDIDATE_FEATURES = (
    "h0",
    "h2",
    "d1",
    "d2",
    "h2_major",
    "h1_major",
    *_COMMON_FEATURES,
)
FREE_FEATURES = ("h0", "h1_major", "d1", *_COMMON_FEATURES, "lag8")
WIDE_FEATURES = (
    *FREE_FEATURES,
    "h1",
    "ctx1_share",
    "run_share",
    "lag12",
    "lag16",
    "eff0_share",
    "eff1_share",
    "h0_over_logsym",
    "h1_over_h0",
    *(f"{prefix}{depth}" for prefix in ("pe", "pm", "pd") for depth in _HAZARD_DEPTHS),
)


def _features(row: Mapping[str, str], symbols: float) -> dict[str, float]:
    """Derive predictors from the quality stream without using group labels."""
    measured = ("h0", "h1", "h2", "h1_major", "h2_major", *_STREAM_STATS)
    values = {name: float(row[name]) for name in measured}
    for lag in _LAGS:
        values[f"lag{lag}"] = float(row[f"lag{lag}"])
    for depth in _HAZARD_DEPTHS:
        values[f"pe{depth}"] = float(row[f"p_exact{depth}"])
        values[f"pm{depth}"] = float(row[f"p_marg{depth}"])
        values[f"pd{depth}"] = float(row[f"pd{depth}"])

    h0, h1 = values["h0"], values["h1"]
    alphabet = float(row["n_symbol"])
    log_alphabet = math.log2(alphabet)
    values.update(
        d1=h0 - h1,
        d2=h1 - values["h2"],
        log2_nsym=math.log2(symbols),
        log2_nsymb=log_alphabet,
        ctx1_share=float(row["n_ctx1"]) / alphabet,
        run_share=float(row["n_run"]) / symbols,
        rc_ideal=float(row["rc_ideal_bits"]),
        eff0_share=2.0**h0 / alphabet,
        eff1_share=2.0**h1 / alphabet,
        h0_over_logsym=h0 / max(0.1, log_alphabet),
        h1_over_h0=h1 / max(1e-9, h0),
    )
    return values


def _prefix(row: Mapping[str, str], size: int) -> dict[int, float]:
    """Read a prefix sweep, using the sampler's zero for an absent probe."""
    return {
        order: float(row.get(f"pre{size}_{order}_bits") or 0) for order in PREFIX_ORDERS
    }


@dataclass(frozen=True)
class Sample:
    """One complete sweep. All coding costs are in bits per symbol."""

    accession: str
    group: str
    block: str
    mode: str
    symbols: float
    range_bits: float
    ppm_bits: dict[int, float]
    prefix1: dict[int, float]
    prefix4: dict[int, float]
    best_order: int
    best_bits: float
    current_method: int
    current_order: int
    features: dict[str, float]

    @classmethod
    def from_row(cls, row: Mapping[str, str]) -> "Sample":
        """Parse one block and keep all blocks of the same run in one group."""
        symbols = float(row["n_sym"])
        return cls(
            accession=row["accession"],
            group=row.get("platform") or row["accession"],
            block=row.get("block") or "",
            mode=row["mode"],
            symbols=symbols,
            range_bits=float(row["rc_bits"]),
            ppm_bits={order: float(row[f"ppm{order}_bits"]) for order in ORDERS},
            prefix1=_prefix(row, 1),
            prefix4=_prefix(row, 4),
            best_order=int(row["best_order"]),
            best_bits=float(row["best_bits"]),
            current_method=int(row["cur_method"]),
            current_order=int(row["cur_order"]),
            features=_features(row, symbols),
        )

    @property
    def scoreable(self) -> bool:
        """Exclude constant and RLE streams whose production costs were not measured."""
        return self.current_method in (PPM_METHOD, RANGE_METHOD)

    @property
    def floor_bits(self) -> float:
        """Return the lower of the best measured PPM cost and the range cost."""
        return min(self.best_bits, self.range_bits)


def load_samples(paths: Iterable[Path]) -> list[Sample]:
    """Read complete, uncapped sweeps in file order, including repeated runs."""
    samples = []
    for path in paths:
        with path.open(encoding="utf-8", newline="") as stream:
            reader = csv.DictReader(stream, restval="")
            # A restricted --orders sweep omits columns from the header itself.
            columns = reader.fieldnames or []
            if any(f"ppm{order}_bits" not in columns for order in ORDERS):
                continue
            for row in reader:
                if not row.get("n_sym") or row["n_sym"] == "n_sym":
                    continue
                try:
                    if int(row["capped"]):
                        continue
                    samples.append(Sample.from_row(row))
                except ValueError:
                    # The sampler appends as it runs. Its last row may be incomplete.
                    continue
                except KeyError as error:
                    raise ValueError(
                        f"{path}: missing column {error.args[0]!r}"
                    ) from error
    return samples
