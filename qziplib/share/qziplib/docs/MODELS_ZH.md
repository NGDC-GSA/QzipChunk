# 质量模型

[English](MODELS_EN.md)

## 内嵌通用模型

默认质量模型系数统一在 `universal.txt` 中维护。构建系统读取该文件并生成 `<build>/model/default.h`。`src/model/model.c` 将其中的常量编译进两种 SDK 库。应用通过公开头文件 `qzip.h` 接入。

将 `options.model` 设为 `NULL` 即可使用默认模型。通过 `qzip_model_load(NULL, ...)` 显式加载也会得到同一个模型。两种方式都直接使用库中的常量，默认编码可脱离运行时模型文件和资源目录运行。

更新默认模型时，先替换 `universal.txt` 中的拟合系数，再构建并运行模型测试。

```sh
cmake -S . -B build-tests -DQZIPLIB_BUILD_TESTS=ON
cmake --build build-tests --target model_test
ctest --test-dir build-tests --output-on-failure -R '^model_contracts$'
```

运行 `python3 tests/check_model_generation.py .` 可检查生成器的输入校验和增量构建。

构建系统会自动重新生成头文件并编译使用它的源文件。首次构建、生成头文件缺失或生成器变更时也会触发生成。模型系数的修改统一在文本源文件中进行，由构建系统管理生成的 C 头文件。模型输入无效时，构建会报错并停止。生成步骤只调用 CMake，适用于仅启用 C 的构建和交叉编译。

发布新的默认模型时，需要重新构建和分发库，以将更新后的系数嵌入库中。

## 平台专用模型

单独拟合的平台模型可以与通用模型放在同一目录，例如 `resource/illumina_hiseq2500.txt`。这是用于说明命名规则的示例路径，使用前需要提供相应的拟合文件。平台模型采用相同的文本格式，可以在运行时加载。

```c
qzip_option_t options;
qzip_error_t error;
qzip_model_t *model = NULL;

qzip_option_init(&options, sizeof(options));
qzip_error_init(&error, sizeof(error));

qzip_status_t status = qzip_model_load(
    "resource/illumina_hiseq2500.txt", &model, &error);
if (status != QZIP_OK) {
    /* 报告 error.message 并返回加载失败的状态。 */
    return status;
}

options.model = model;
status = qzip_compress_file("reads.fastq", "reads.qz", &options, &error);
qzip_model_release(model);
return status;
```

使用块接口编码时，将同一组选项传给 `qzip_ctx_create`。上下文或写端创建成功后各自持有一个模型引用，调用方可释放自己的引用。`qzip_model_load` 在加载时读取一次模型文件，后续编码使用已加载的句柄。解码和校验采用归档中保存的编码参数。

SDK 直接使用调用方给出的模型路径。相对路径以应用的工作目录为基准。由调用方选择模型及路径，并处理显式加载模型时返回的错误。Qzip CLI 等应用可自行决定如何让用户指定模型。

默认安装路径下，`resource` 目录复制到 `<prefix>/share/qziplib/resource`。这些文本文件可供查看和显式加载，默认编码仍使用内嵌模型。应用也可以从其他目录加载模型。

## 模型文本格式

允许空行和以 `#` 开头的整行注释。每份模型按以下格式定义。

- 一行 `feature h1 pd2 pd16 lag16`，特征按该顺序排列。
- 一行 `mean`，包含四个有限系数。
- 一行 `std`，包含四个有限且严格大于零的系数。
- 阶数 2 至 16 各有一行 `order`。每行包含五个有限系数，按截距和四个特征的系数排列。

系数可采用拟合程序输出的十进制或科学计数法。重复、缺失或无法识别的行会导致校验失败。不同平台可以使用各自的拟合系数，特征名和阶数范围由编解码器格式规定。构建时，生成器先校验模型文本再写出头文件。运行时显式加载模型也会校验文本。
