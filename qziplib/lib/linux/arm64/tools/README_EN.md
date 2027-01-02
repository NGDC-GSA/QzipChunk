# quality_complex

Qziplib's standalone `quality_order_block` measures quality coding costs per
FASTQ block. Its companion `complex_model.py` fits a model from the CSV and reports
how well it chooses a PPM order or the range coder.

Every block is measured twice over: once for the cheap statistics the analyser can
collect during the pass it already makes over the quality stream, and once for the
size the PPM model *really* produces at orders 2..16 plus the order-0 range coder.
The encoder uses the cheap statistics for prediction. Only the separate
measurement program runs the trials. `qzip encode -v` reports the encoder's
decisions without running any trials.

## Build and run

In a tool-enabled SDK, use `lib/<platform>/<arch>/tools/` for your target.
Keep `quality_model/` beside `complex_model.py`. The fitter uses only the
Python 3.9+ standard library.

From the Qziplib source root, enable the tools to compile the sampler from
`tools/quality_evaluate/` and copy the fitter and guides from
`tools/quality_complex/` into `build/tools/`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DQZIPLIB_BUILD_TOOLS=ON
cmake --build build -j
build/tools/quality_order_block --in CRR123456.fastq.gz --out out.csv --blocks 4
python3 build/tools/complex_model.py --input out.csv
```

Linux releases ship a fully static `quality_order_block`. The default Linux
build above uses `BUNDLED` dependencies and requires `libc.a` and `libm.a`
from the toolchain. With `SYSTEM` dependencies or sanitizers enabled, CMake
leaves runtime linkage to the toolchain.

Both tools run from any directory on the target system. A regular
`cmake --install build --prefix prefix` installs them in `prefix/bin/`.
Use `quality_order_block.exe` on Windows.

For training, append samples from multiple runs with the default `--orders 2-16`.
Use a fresh CSV for a different sweep. The fitter skips rows missing any of the
15 orders. For small tests add `--min-sym 1` to the measurement command.
The sampler needs at least two symbols. Each holdout requires at least 50
other rows. Use a separate FASTQ to check the resulting model.

```sh
python3 build/tools/complex_model.py --input out.csv --dump > model.txt
build/tools/quality_order_block --in check.fq --min-sym 1 --model model.txt > check.csv
```

If you also have the Qzip CLI on your PATH, check an archive round trip.

```sh
printf '%s\n' check.fq > check.list
qzip encode -l check.list -m BWT -c model.txt -v -o check.qz
qzip valid -i check.qz -d
mkdir -p restored
qzip decode -i check.qz -d restored
cmp check.fq restored/check.fq
```

Use canonical FASTQ for `cmp` (uppercase A/C/G/T/N, a plain `+` line and LF).
To test BIT2, change `-m BWT` to `-m BIT2`.

| option | meaning |
| --- | --- |
| `--in FILE` | one plain or gzip-compressed FASTQ file (use `.gz` for gzip) |
| `--out FILE` | CSV to append to; a header is written when the file is new (default stdout) |
| `--blocks N` | blocks to measure, default 0 = every block of the file |
| `--skip K` | blocks to read and drop before that, default 0. The block numbers a row carries are the file's own, so the first row of `--skip 5` is block 6 |
| `--block-mb N` | target batch size in MiB, 1 to 2047, default 128 |
| `--orders A-B` | orders to measure, default `2-16` (the model's own range) |
| `--min-sym N` | skip blocks below this many symbols, default 1,000,000, effective minimum 2 |
| `--model FILE` | custom model for the row's `current` column; defaults to the embedded universal model |

Use a separate CSV per process for parallel measurements. The fitter accepts repeated `--input` options.

The sampler and `qzip encode --block` count all four normalized FASTQ lines,
including `+\n`. Both keep reads intact and allow a shorter final block.
Older samplers omitted the plus line, so their block boundaries can differ.

Sampling is sequential from
the file's first block and stops as soon as the blocks asked for are measured,
so a file of any size costs only the blocks measured -- which is the point of
`--blocks`: a CRR file holds hundreds of blocks and the fit wants rows from as
many runs as possible, not one row per run. `--skip` reaches a window further in
without measuring what precedes it.

Its rows carry no `platform` column -- a fastq file names no sequencing platform
-- and the `accession` is the file name without its extension
(`CRR123456.fastq.gz` -> `CRR123456`), which leads the row, with the block's
place in the file in the column after it. `complex_model.py` groups by the
accession, so blocks of one run are never split across the fit and the holdout.

## What the columns say

`accession`, `block` and `mode` identify the row: a block of a fastq file by the
run it came from and its place in that file. `mode` is `const` when every read of
the block has the same length and
`var` otherwise -- which is the routing production itself uses, so the measured
stream is the stream that block would carry.

**Stream shape**

| column | meaning |
| --- | --- |
| `n_sym` | symbols in the coded stream (`sum(len)` for `const`, `sum(len+1)` for `var`) |
| `n_record` | reads in the read set |
| `min_len`, `max_len` | read lengths |
| `is_len_const`, `capped` | uniform-length read set; whether the read set was cut short by a symbol cap. The cap here is the block size, which a whole block never reaches, so `capped` is always 0 |
| `n_symbol`, `n_valid_symbol` | distinct codes; the same less the line break (`var` only) |

**Frequency** -- what the current rule looks at, plus the entropy it does not

| column | meaning |
| --- | --- |
| `h0`, `n_eff` | order-0 entropy in bits/symbol, and `2^h0`, the effective alphabet |
| `max_freq`, `top5_ratio` | highest symbol share; share of the five highest |
| `h1`, `h1_major`, `n_ctx1` | conditional entropy of the next symbol given the previous one; how often the previous symbol's commonest continuation is the one that follows; distinct predecessors. `h1_major` is what a one-symbol context predicts right |
| `h2`, `h2_major`, `n_ctx2` | the same for a two-symbol context, counted through a hashed table |

`h0 - h1` is what one symbol of context buys and `h1 - h2` what the second buys.
These are what PPM exploits, measured without running PPM. `n_ctx2` against
`n_sym` says how sparse the context table is, which is what a deeper order pays
for. Order 2 and up are counted in a hashed table because the exact one is the
code space cubed, 256^3 entries; the tool warns on stderr in the rare case a
read set fills it.

**Run structure** -- the part the old rule ignored

| column | meaning |
| --- | --- |
| `n_run`, `n_run_long` | runs in the stream; runs longer than the analyser's 254 cut |
| `n_rle_count`, `n_rle_ratio` | the analyser's counter in `src/core/analyse.c` (per-read reset, 254 cut) and its ratio, which is the RLE gate |
| `mean_run`, `frac_run1` | symbols per run; share of runs of length one |
| `run_cv` | spread of run lengths. A geometric (memoryless) run length has 1, a fixed-length one has 0 |
| `p_exact1..16` | break probability at a *known* depth j: `1 - g[j+1]/g[j]` |
| `p_marg1..16` | break probability when only "at least k" is known: `g[k] / sum_{j>=k} g[j]` |
| `pd1..16` | share of positions sitting at depth j: `g[j] / n_sym` |
| `h_id` | entropy of the next run's symbol given the previous run's |

where `g[j]` is the number of runs reaching depth j, which is also how many
positions sit at depth j.

`lag{d}` is the share of positions whose symbol repeats the one `d` back, over
`d = 1..16`: `lag1` is the run continuation rate, and the deeper lags see the
repeated patterns a longer context could use (a period, a quality profile). A
deeper order is worth its learning cost only where the agreement curve stays
above what an order-`k` context already knows.

**Sizes**

| column | meaning |
| --- | --- |
| `rc_bytes`, `rc_bits` | order-0 range coder payload (frequency table included) and its bits/symbol |
| `rc_ideal_bits` | `sum_s f_s log2(n/f_s)`: what the frequency table alone implies. The range coder's coding is static, so this is its cost without coding anything -- it is what makes the gate decidable without an encoding pass |
| `ppm{K}_bytes`, `ppm{K}_bits` | PPM payload at order K, and its bits/symbol |
| `pre1_{K}_bits`, `pre4_{K}_bits` | bits/symbol of the block's own *prefix*, 1M and 4M symbols, coded at order K. A rule that reads a prefix and stops pays the model's learning cost twice, so these are only worth anything if the short ranking survives to full length |
| `best_order`, `best_bits` | the measured argmin over the orders swept |
| `cur_method`, `cur_order` | what production picks today: 1 constant, 2 rle+huffman, 3 ppm, 4 range code, and the order `order_ppm_predict` returns for the read set (-1: range coder). Computed by calling order.c on the counters this tool already holds, so it is what the analyser decides for the same stream |

The two payload sizes exclude the common quality header (`method`, `n_symbol`,
`map`, `qual_len`, totaling `6 + n_symbol` bytes). PPM adds one order byte.

Prefix trials always cover orders 2–12, independently of `--orders`.
`pre1` starts at 4 × 2²⁰ symbols and `pre4` at 16 × 2²⁰. Below each threshold
the corresponding columns are zero.

**The rle+huffman branch is not measured.** Where production picks method 2 the
row still carries every PPM order's size, but nothing here measures what
rle+huffman itself costs, so those rows are reported but not scored.

## Fidelity

The sampler reads the original quality lines. During encoding, Qzip also
marks the positions of `N` bases. These changes can affect the method,
order and payload size. Compare the CSV and `encode -v` on reads without
`N` when checking a prediction directly.

The measured sizes were checked against the block encoder itself, on a FASTQ
rebuilt from a sample of the dataset: the sample's quality lines verbatim, the
sequences and names synthesized, so the quality stream of the block is the one
the tool measures (one block, well below the 128 MiB batch target).
The model picks the order itself, so no override is needed -- `qzip encode -v`
prints the order it picked and the size it wrote, and one row carries both:

| sample | mode | n_sym | `qzip encode -v` | row |
| --- | --- | --- | --- | --- |
| `Illumina_MiniSeq/CRR115630` | var | 29,069,890 | `[qual_analyse:3(order-5)] ... encode:2.21` | `cur_order` 5, `ppm5_bytes` 2.2079 MB |
| `Illumina_HiSeq_2500/CRR023835` | const | 15,800,000 | `[qual_analyse:3(order-5)] ... encode:1.44` | `cur_order` 5, `ppm5_bytes` 1.4421 MB |

Both agree to the two decimals the encoder prints. That one line checks both
halves at once: the size is the block's own `qual_encode_size` for the order the
block used, and `cur_order` is the same call to `order.c` on the same counters
the analyser read -- so a counter the analyser collects differently from the
measurement's would show up as a different order, not only as a different size.

Older measurements of consecutive blocks could carry context counts from
the preceding block into `h2_major`. The SDK resets them per block. Use
`--skip K --blocks 1` to compare an older measurement in isolation.

The rows for the other orders come from the same encoder call driven at a forced
order -- `ppm_encode_reset(ppm, k)` where production passes the model's choice --
so they differ from the checked row only in that argument. To check one of them
against the encoder directly, pass a fixed order where production passes the
model's (`qual_field_encode_method`), encode, and read the same line; the two
rows above are the check that needs no such edit.

## Fitting the model

`complex_model.py --input <csv>` reports how much each rule costs above the
measured minimum. Reports and `--dump` default to the four features the encoder
reads in order, `h1, pd2, pd16, lag16`. Use `--free` for inexpensive statistics,
`--wide` to include deeper lags and run-depth features, or `--feat a,b,c` for
an explicit ordered list.

`--select` alone searches the candidate pool defined in `quality_model/samples.py`.
Use `--select --wide` to include the four encoder features. Selection stops when
the pool is exhausted or another feature fails to improve the holdout loss.
If no scoreable group leaves at least 50 training rows, selection exits with
status 1. Ordinary reports show `--` for missing holdout scores.

`--input` may be repeated and a bare path does the same, so a corpus is handed
over as however many files it lives in -- or as one, since the measurement tool
writes the header only into a file that is new, which is what lets a run of many
fastq files append into a single csv. A header that reached the middle of a file
anyway, through the outputs being concatenated rather than appended, is skipped
rather than read as a row.

A rule may only look at the cheap half and must not key on the platform: the
library sees a quality stream and nothing else, so every feature is scale-free
(bits/symbol, ratios, hazard shape) or a size the block itself knows.
Cross-validation is by platform -- each rule is fitted with one platform held out
and scored on it -- so a rule that only works where it was fitted shows up as a
holdout loss much worse than its fit loss. A row measured per block has no
platform column, and its accession is the run it came from: the group is that
run, so blocks of one run never fall on both sides of the split, which is the
same promise one level down.

Rules compared, in the order they are tried:

| rule | what it does |
| --- | --- |
| `oracle` | the measured argmin; the floor |
| `cur` | the order the row's `cur_order` carries, i.e. what the analyser decides for that stream. Since the model shipped, the tool fills that column with the model's own call, so on a run of this tool `cur` replays the model -- the 0.2293 row below is the historical measurement of the rule it replaced |
| `pre1`, `pre4` | the order the block's own prefix prefers |
| `pre1x` | the prefix, extrapolated to full length by a fitted affine map (the model is still learning during the prefix, so its bits/symbol overestimate the block's) |
| `pre_mix` | the larger prefix where there is one, else the smaller |
| `lin` | per-order ridge regression on the cheap features, argmin of the predicted curve |
| `mix` | the prefix probe where the block carries one, the regression where it does not -- a block too small for a probe still needs an order, and the corpus cannot teach this rule to a group it was not shown |
| `mix_x` | the same, with the prefix extrapolated to full length |

The report is one table: every rule on one line, with the loss scored on the rows
it was fitted on (`fit`, which is optimistic) beside the loss on groups left out
for it (`holdout`, which is the number to ship on). A rule the corpus cannot teach
gives the same number on both sides, and a rule that only exists as a holdout has
no `fit` number. The rest of the line is the megabytes the holdout loss costs over
the whole measured payload, how often the rule falls back to the range coder, and
the share of read sets it gets within 0.01 bits/symbol of the best.

`--full` adds the worst read sets behind each rule and the worst groups. Those are
one line per read set, and five of them out of a corpus of hundreds of thousands
say nothing -- which is why the default report is the tables alone.

The gate is separate from the order and is decidable without encoding: the
range coder's cost is `n_sym * h0` plus its table, which `rc_ideal_bits` fixes
from the frequency table alone. PPM is worth it exactly when the predicted
cost of its best order beats that.

## The model that shipped

Four features, all of them counters the analyser's existing pass can carry
(`--feat h1,pd2,pd16,lag16`): the order-1 entropy, the share of positions at
depth 2 and at depth 16 of their run, and the share of positions that repeat the
symbol 16 back. One affine map per order over those, standardized; the order is
where the curve is lowest, and the range coder is chosen when it does not beat
the coder's exact cost. Free features only -- no hashed order-2 table, no
traversal beyond the remap pass, no encoding of a prefix.

Over the 432 scoreable samples (1.93 GB of payload), the model refitted with
each platform left out and then scored on it -- so the row for a platform is
never scored by a model that saw it:

| rule | mean loss (bits/sym) | worst sample | extra over the measured best | within 0.01 bits/sym | picks the range coder |
| --- | --- | --- | --- | --- | --- |
| best fixed order (4) | 0.0085 | 0.116 | 6.73 MB | 82% | 4% |
| prefix probe (`pre_mix`) | 0.0051 | 0.313 | 5.88 MB | 91% | 7% |
| production before (`cur`) | 0.2293 | 1.688 | 243.51 MB | 47% | 23% |
| **the model (`lin`)** | **0.0047** | **0.080** | **4.26 MB** | **87%** | **0%** |

The loss is bits per symbol above what the best order of that read set would have
cost, both sizes being the ones the measurement produced when the fit was made.
That run went against the PPM implementation the branch it was made on carried --
this tool linked the vendored Ppmd8 there -- while the tree's `ppm.c` is the
context trie it drives now, so the numbers in the historical `config/universal.txt` are that
fit's. The corpus was read groups of the quality cache, where the tool now
measures one block of a fastq at a time: re-deriving the model for this
implementation means re-running it over the fastq files. The last column is how
often the rule sends the field to the order-0 range coder, which is the fallback
and costs nothing extra to be wrong about except the bytes.

The three fixed rules need no fitting, so their two columns hold the same number;
the model's `holdout` column is the cross-validated one. Its `fit` column is
4.21 MB / 0.0046 bits-per-symbol, so the gap between the two columns is the whole
of the model's overfitting.

`cur`'s 243 MB is mostly one decision: its `max_freq < 0.5` gate sends streams
to the range coder that PPM codes 30-40% smaller, and the two Ion Torrent
platforms alone account for 120 MB of it. On `Ion_Torrent_S5/CRR138310` (21M
symbols) the model picks order 4 and encodes the field at 8.34 MiB where that
gate picked the range coder at 11.44 MiB -- `ppm4_bytes` and `rc_bytes` in its
csv row.

`lin`'s own worst samples are a different story, and a much smaller one: it
costs 0.080 bits/sym on `Illumina_HiSeq_2500/CRR028368`, 0.078 on
`OXFORD_NANOPORE_MinION/CRR300159` and 0.069 on `MGISEQ-2000RS/CRR324072`, all
of them a PPM order one or two away from the measured best rather than a coder
picked wrongly. Its largest whole-platform cost is 0.67 MB over the 20 samples
of `Illumina_Genome_Analyzer`.

### Regenerating it

The two commands that produce the model, and the numbers above:

```sh
python3 complex_model.py --input all.csv                        # the shipped four, and their holdout numbers
python3 complex_model.py --input all.csv --select --wide        # which features, and the candidate pool's numbers
python3 complex_model.py --input all.csv --dump > model.txt     # the model file the encoder reads
```

`--select` is forward selection on holdout loss; `--wide` is the pool it selects
from, the counters the analyser's own pass can carry -- frequencies, one
predecessor each, run lengths, the agreement profile. That it picks exactly
`h1, pd2, pd16, lag16` is what makes them the model, and the pool is wide enough
that they were not the only candidates: over the full pool, which also offers
the order-2 entropy of a hashed context table, the same selection settles on six
features and holds out *worse* (4.74 MB against these four's 4.26 MB), because a
context count that has to miss cache to be read earns less than it costs when a
per-order curve already has the order-1 entropy to lean on.

`--dump` produces the model file the encoder reads, header and all, plus the
prefix extrapolation the losing rule needed. It fits the four features the model
itself reads -- the `h1, pd2, pd16, lag16` the selection above arrived at --
unless a pool is named, so one command regenerates the model. The model goes to
stdout and the run notes go to stderr. Pass the file to `--model` and
`encode -c` for an immediate test. Both programs use Qziplib's embedded
`resource/universal.txt` by default. To change the embedded model, update
that file in the Qziplib source tree and rebuild. The installed copy under
`share/qziplib/resource/` is available for explicit loading.

`--select` and `--dump` are mutually exclusive: they answer different questions
and one run answers one of them, so asking for both is an error rather than a
silent choice between them.

`--help` lists every option, including the four that decide how the fit itself is
made and are not otherwise described here: `--lam` (the ridge penalty, 1.0 by
default), `--std` (standardize before fitting, on by default), `--obj` (what
`--select` minimizes, extra bytes over the corpus or mean bits/symbol) and
`--maxfeat` (how many features it may pick). An unknown option is an error too,
rather than a flag that quietly does nothing.
