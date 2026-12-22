# Quality models

[Simplified Chinese](MODELS_ZH.md)

## Embedded universal model

`universal.txt` is the only maintained source of the default quality-model
coefficients. The build reads this file and produces `<build>/model/default.h`.
`src/model/model.c` compiles the generated constant into both SDK library
variants. The generated header is private; applications include `qzip.h`.

Leave `options.model` as `NULL` to use this default. Explicitly loading it with
`qzip_model_load(NULL, ...)` has the same effect. Neither path opens a model file
at runtime, searches the working directory or requires a resource installation.

After replacing the fitted numbers in `universal.txt`, build and run the model
test.

```sh
cmake -S . -B build-tests -DQZIPLIB_BUILD_TESTS=ON
cmake --build build-tests --target model_test
ctest --test-dir build-tests --output-on-failure -R '^model_contracts$'
```

Run `python3 tests/check_model_generation.py .` to check generator validation
and incremental rebuilds.

The build regenerates the header and recompiles its consumer automatically.
The first build, a deleted header or a changed generator also triggers
generation. An unchanged build leaves it alone. Do not edit the generated
header or maintain a second set of coefficients in C. Invalid model input
stops the build with a diagnostic. Generation uses CMake only, so C-only and
cross-compilation builds do not require Python or a runnable target executable.

Updating the text does not change libraries that were already built or shipped;
rebuild and redistribute the library to change its embedded default.

## Platform-specific models

Keep separately fitted models beside the universal model, for example
`resource/illumina_hiseq2500.txt`. This filename illustrates the naming
convention; no fitted HiSeq 2500 model is supplied in this release. A platform
model uses the same schema and can be selected without rebuilding Qziplib:

```c
qzip_option_t options;
qzip_error_t error;
qzip_model_t *model = NULL;

qzip_option_init(&options, sizeof(options));
qzip_error_init(&error, sizeof(error));

qzip_status_t status = qzip_model_load(
    "resource/illumina_hiseq2500.txt", &model, &error);
if (status != QZIP_OK) {
    /* Report error.message; do not continue with an unintended default. */
    return status;
}

options.model = model;
status = qzip_compress_file("reads.fastq", "reads.qz", &options, &error);
qzip_model_release(model);
return status;
```

For low-level encoding, pass the same options to `qzip_ctx_create`. A successful
context or writer creation retains its own reference, allowing the caller to
release its reference. The model file is read once by `qzip_model_load`; it is
not needed during subsequent encoding through that loaded handle. Decode and
validation use stored coding choices and do not need the encoder's model file.

The SDK uses the supplied path exactly as provided. Relative paths are relative
to the application's working directory. There is no automatic platform
detection, directory scan or silent fallback if an explicit model fails to
load. Applications such as the future Qzip CLI choose how to expose paths to
users.

Installation copies `resource` to `<prefix>/share/qziplib/resource` by default.
Those text files are available for inspection and explicit selection; default
encoding works without them. Applications may also load models from other
directories.

## Text schema

Blank lines and full-line `#` comments are allowed. Each model has exactly:

- One `feature h1 pd2 pd16 lag16` row in that feature order.
- One `mean` row with four finite coefficients.
- One `std` row with four finite, strictly positive coefficients.
- One `order` row for each order from 2 through 16, each with five finite
  coefficients: intercept followed by one coefficient per feature.

Use decimal numbers or scientific notation as emitted by the model fitter.
Duplicate, missing or unknown rows are rejected. Only fitted values vary across
platforms; the feature names and order range belong to the codec's schema.
The generator validates the source before publishing its header. Runtime
loading continues to validate explicitly selected models.
