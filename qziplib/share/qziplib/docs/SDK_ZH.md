# Qziplib SDK 使用指南

[English](SDK_EN.md)

Qziplib **0.1.0** 的 C ABI 版本号为 **2**，QZ 归档格式为 **1.1.1**。
从 0.0.1 升级时，若 CMake 指定了 SDK 版本，请将其改为 0.1.0。
请安装到干净目录，用配套的 ABI 2 头文件和库重新编译、链接所有 C 和 C++ 调用方。ABI 1 程序需要原版运行库。已有 QZ 1.1.1 文件无需转换。
成员信息中的参考字段为 `refer_id`、`refer_name` 和 `refer_md5`，块信息中的参考摘要字段为 `refer_md5`。

只有文件路径时，用 `qzip_compress_file`、`qzip_decompress_file` 或 `qzip_verify_file`。程序已经持有一批 reads 时，可以用 `qzip_write_records` 直接写出一个 DATA。需要在内存里保存、传递或调度压缩结果时，先创建 `qzip_block_t`，再用 `qzip_block_compress` 填充。接入管道或自定义存储时，用相应的 `*_open_io` 入口。

**目录**

- [1 数据处理流程](#1-数据处理流程)
  - [1.1 编码流程](#11-编码流程)
  - [1.2 解码流程](#12-解码流程)
  - [1.3 校验流程](#13-校验流程)
- [2 配置与 FASTQ 数据](#2-配置与-fastq-数据)
  - [2.1 配置与诊断](#21-配置与诊断)
  - [2.2 FASTQ 流](#22-fastq-流)
  - [2.3 可写 FASTQ cache](#23-可写-fastq-cache)
- [3 内存编解码与资源](#3-内存编解码与资源)
  - [3.1 内存编解码](#31-内存编解码)
  - [3.2 独立块与校验](#32-独立块与校验)
  - [3.3 质量模型与参考索引](#33-质量模型与参考索引)
- [4 归档读写与整文件操作](#4-归档读写与整文件操作)
  - [4.1 打开归档与成员信息](#41-打开归档与成员信息)
  - [4.2 归档数据读写](#42-归档数据读写)
  - [4.3 成员切换与关闭](#43-成员切换与关闭)
  - [4.4 整文件操作与流式验证](#44-整文件操作与流式验证)
- [5 C 和 C++ 接入](#5-c-和-c-接入)
  - [5.1 SDK 产物目录](#51-sdk-产物目录)
  - [5.2 接入自己的项目](#52-接入自己的项目)
    - [5.2.1 C 项目](#521-c-项目)
    - [5.2.2 C++ 项目](#522-c-项目)
    - [5.2.3 构建与部署](#523-构建与部署)
  - [5.3 头文件与 C++ 封装](#53-头文件与-c-封装)

# 1 数据处理流程

## 1.1 编码流程

![编码流程图。逐批读取 FASTQ，编码为独立 block，按提交顺序写入 DATA，输入结束后写出最终 END。](image/encode_zh.png)

读取时，`qzip_fastq_read_cache` 通过 `io.read` 取得字节，`qzip_internal_fastq_parser_feed` 组装并校验四行记录，随后把名称、序列和质量复制进 cache。`qzip_compress_file` 直接编码已校验的批次，写入时使用编码器算出的压缩流 MD5。`qzip_block_compress` 会按上下文的策略和限额检查调用方传入的批次。两条路径都经 `qzip_encode_core` 调用 `block_encode_process`。核心先计算三列原文的 MD5，再分析并编码这三列。序列分析原地将 `N` 的位置标到质量数据里，质量分析据此重编码。编码开始后，输入批次要清空重填，输出 block 由调用方单独管理。[整文件编码](../src/api/encode.c) · [块压缩](../src/codec/encode.c) · [核心块处理](../src/core/block.c)

手动组织流程时，可用 `qzip_fastq_read_cache` 或 `qzip_cache_append` 填批。`qzip_write_records` 使用 writer 持有的 block 压缩并写入各批数据。需要自行管理输出时，在循环外调用 `qzip_block_create(&block, error)` 创建 block，每批调用 `qzip_block_compress(ctx, cache, block, error)`，再用 `qzip_write_block` 写出。循环结束后统一调用 `qzip_block_destroy(block)`。[批量写入](#42-归档数据读写) · [C 流程示例](../examples/c/pipeline_roundtrip.c)

## 1.2 解码流程

![解码流程图。顺序读取 DATA，校验压缩流，解码到暂存 cache，再按归档顺序写出 FASTQ。](image/decode_zh.png)

归档 reader 在读取压缩负载前校验 DATA 结构，并把解析好的块头交给解码器。`qzip_block_decompress` 会检查调用方传入的块结构。两条路径都先校验压缩流 MD5，再由 `qzip_internal_decode_process` 驱动核心解码。`block_decode_process` 依次恢复名称、质量、序列，因为序列恢复要用到质量流里的 `N` 位置。通过原文校验和记录检查后，`qzip_internal_cache_swap` 把暂存 cache 的结果交给输出。手动解码时先创建一个 block，再用 `qzip_read_block` 逐块填充，循环结束后销毁。直接调用 `qzip_read`、`qzip_read_record` 或 `qzip_read_records` 时，reader 自己持有解码上下文和 cache。[整文件解码](../src/api/decode.c) · [块解压](../src/codec/decode.c) · [归档读取](../src/io/reader.c)

## 1.3 校验流程

![校验流程图。对 DATA 按标志做检查并累计报告，对 END 核对成员统计后切换成员，最终确认物理 EOF。](image/validate_zh.png)

路径和流入口都通过 `qzip_verify_archive` 遍历成员。reader 检查每个 DATA 的结构，`qzip_internal_verify_block` 按标志核对压缩流 MD5。请求深度校验时，`qzip_internal_decode_process` 调用 `block_valid_process` 解码并比对原文 MD5，解码结果留在上下文的暂存 cache。独立块入口 `qzip_block_verify` 校验传入的块结构并复用内容校验逻辑。归档校验还检查成员衔接、END 统计及最终物理 EOF。[归档校验](../src/api/validate.c) · [块校验](../src/codec/validate.c)

# 2 配置与 FASTQ 数据

## 2.1 配置与诊断

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_version` | 查询已链接库的版本。返回借用的 NUL 结尾字符串，库存续期间有效。 |
| `qzip_abi_version` | 查询运行库的 C ABI 版本，可与编译时的 `QZIPLIB_ABI_VERSION` 比对。 |
| `qzip_error_init` | 用 `sizeof(error)` 初始化调用方的诊断对象，再把地址传给 SDK。 |
| `qzip_status_string` | 将状态码转换成可打印的英文说明。 |
| `qzip_option_init` | 用 `sizeof(options)` 初始化配置并返回状态。随后按需修改公开字段。 |
| `qzip_io_init` | 用 `sizeof(io)` 初始化 I/O 描述符，再填入 `user_data`、回调和标志。 |

`qzip_status_t` 是 `int32_t`。`QZIP_OK`（0）表示成功，`QZIP_EOF`（1）表示当前读取边界，负值表示失败。读取循环要分别处理这三种情况。可选 `error` 传 `NULL` 时只接收返回码。失败时读取 `error.message`，I/O 错误还可读取 `system_errno`。归档诊断中的成员、块、记录下标从 0 开始，记录下标相对于当前成员。

带 `struct_size` 的结构体应当用对应的 `*_init(&value, sizeof(value))` 初始化，保留字段置零。ABI 2 要求提供完整的公开结构体，即使关闭编码统计也要提供完整的 `qzip_block_info_t`。SDK 保留调用方声明的长度和额外的尾部空间。尺寸无效且空间足以容纳长度字段时，初始化函数将 `struct_size` 清零。传入空指针或不足 4 字节时不写入。参数无效时 `qzip_option_init` 返回 `QZIP_EINVAL`。查询和校验函数拒绝过短的元数据或报告结构，诊断缓冲区太短时仍可通过返回码获知错误。

| `qzip_option_t` 字段 | 默认值 | 使用时机 |
| --- | --- | --- |
| `codec` | `QZIP_CODEC_BWT` | 编码时为序列选择 `QZIP_CODEC_BIT2`、`QZIP_CODEC_BWT` 或 `QZIP_CODEC_REFERENCE`。解码按压缩元数据选取。 |
| `fidelity` | `QZIP_FIDELITY_STRICT` | 接收 FASTQ 时采用严格校验或显式归一化。 |
| `target_block_bytes` | 64 MiB | FASTQ reader 和 QZ 字节、单条记录 writer 自动攒批的目标。编码和 FASTQ reader 要求它大于 0 且不超过 `max_block_bytes`。 |
| `max_block_bytes` | 256 MiB | 单批规范 FASTQ 字节数和单块压缩负载各自的硬上限，也适用于手动分批。 |
| `max_record_bytes` | 8 MiB | 单条完整 FASTQ 的上限。字节流解析按读入的原始字节计数，cache 按规范化后的记录计数。 |
| `bwt_chunk_mb` | 32 | BWT 在一个 DATA 内的序列子块大小，以 MiB 为单位，可选 16、32 或 64。每条序列需小于单个子块。 |
| `memory_limit_bytes` | 512 MiB | 编解码工作区及暂存区的预算，也可通过 `limits` 传给参考索引的加载和构建。0 表示工作区预算不限。 |
| `encode_flags` | 0 | 在编码上下文中设置 `QZIP_ENCODE_STATS` 采集逐块统计，在 QZ 写端设置 `QZIP_ENCODE_TIMESTAMP` 自动记录成员开始时间。可按位或组合。 |
| `thread_count` | 1 | 三个整文件入口的 worker 数，范围 1 到 256，0 按 1 处理。 |
| `reference`、`model` | `NULL` | 按所选编码和解码任务传入参考索引或质量模型。 |

可选 `options` 传 `NULL` 使用默认值。打开句柄或创建上下文时会复制配置，之后调整选项需创建新的句柄或上下文。`target_block_bytes` 在完整记录加入后判断，实际批次可能多出最后一条完整记录。记录和块超限通常返回 `QZIP_ELIMIT`，无法分配内存时返回 `QZIP_ENOMEM`。

`qzip_fastq_open_io` 和 `qzip_qzip_open_io` 都用同步阻塞回调。读端提供 `read`，写端提供 `write`，顺序传输可省略 `seek`，`flush` 可选。回调返回 `QZIP_OK` 或负状态码，读写回调还要填写实际传输量，正数短读写会继续处理。读返回 `QZIP_OK` 和 0 字节表示 EOF，写返回 `QZIP_OK` 和 0 字节会触发 `QZIP_EIO`。回调中的缓冲区只在当前回调内有效。打开成功后可释放描述符本身，`user_data` 的存储要保留到句柄关闭。设置 `QZIP_IO_OWN` 时须提供 `close`，打开成功后由 SDK 调用一次。打开失败时由调用方清理传输，QZ 读端可能已读取了首成员头的部分字节。

## 2.2 FASTQ 流

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_fastq_open` | 打开路径。用 `"rb"` 读，用 `"wb"` 创建或截断文件。按路径后缀 `.gz` 或 `.bz2` 选择传输封装。 |
| `qzip_fastq_open_io` | 从调用方的 `read` 接收 FASTQ 字节，或把 FASTQ 字节交给 `write`。封装层可由调用方接在回调外。 |
| `qzip_fastq_read_cache` | 清空已有目标 cache 后填入下一批完整记录。`QZIP_OK` 给出非空批次，`QZIP_EOF` 给出空批次。 |
| `qzip_fastq_write_cache` | 借用源 cache，将每条记录按名称、序列、`+`、质量的顺序加 LF 写出。返回后仍可继续使用这批记录。 |
| `qzip_fastq_close` | 写端刷新输出，随后消耗句柄并关闭归 SDK 所有的传输。返回状态包含刷新或关闭错误。 |
| `qzip_fastq_abort` | 错误路径释放句柄、解析缓冲和归 SDK 所有的传输。 |

分批目标、缓存硬上限和 `qzip_cache_bytes` 均按规范化后的四行统计，包含 `+\n`。独立测量工具也使用相同的计数规则。解压按归档中的 DATA 头读取，与编码端如何分批无关。

reader 通过 64 KiB 读缓冲取字节，解析器保留跨回调的部分行。解析器为每行维护可复用的缓冲。首次分配以 256 字节为起点，按片段长度扩容，容量受使用方传入的单条记录上限限制。收到第四个 LF 后，解析器校验记录并按策略归一化。读取端随后将三列复制进目标 cache。若下一条会让非空 cache 超过它的 `max_block_bytes`，该条暂留在解析缓冲中，下次读批时先处理它。单条记录无法装入空 cache 时返回错误。解析、传输或追加失败后，已追加的部分记录可能留在 cache 中，后续读操作会返回保存的错误。关闭读端会释放缓冲，并关闭由 SDK 持有的传输。

每条记录四行，字节流中的每行都要以 LF 结束，包括最后一条记录的质量行。严格模式下名称以 `@` 开头且至少两个字节，序列非空且只允许大写 A/C/G/T/N，质量等长且字节在 ASCII 33–126，第三行恰为 `+`。四个字段内部禁用 CR、LF 和 NUL。选择 `QZIP_FIDELITY_NORMALIZE` 后，输入流接受 CRLF 并输出 LF，小写碱基大写化，IUPAC 中 A/C/G/T 以外的字符归为 N，第三行注释舍弃。名称与质量值保留。归档读端的成员信息报告 `QZIP_FIDELITY_UNKNOWN`。

writer 直接序列化各字段和换行，通过同步回调写出。每批写完可复用 cache，最终应用检查 `qzip_fastq_close` 的返回值，因为底层传输可能缓存了字节。失败时传输中可能已有部分输出。[FASTQ 流实现](../src/fastq/stream.c) · [增量解析器](../src/fastq/parser.c)

## 2.3 可写 FASTQ cache

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_cache_create` | 新建空 cache，复制输入策略和大小限制。调用方持有句柄，三列内存由 SDK 管理。 |
| `qzip_cache_reserve` | 为每列预留至少 `records` 个槽位，记录数保持原值。 |
| `qzip_cache_append` | 校验并复制一个 `qzip_record_t`，按配置归一化并更新行数和字节统计。返回后即可释放输入字段。 |
| `qzip_cache_get` | 按从 0 开始的行索引借用字段。返回的四个字段排除 LF，plus 字段为 `+`。 |
| `qzip_cache_count` | 查询批次的完整记录数，空或已消耗批次返回 0。 |
| `qzip_cache_bytes` | 查询重建为规范 FASTQ 的字节数，含四行的 LF。空或已消耗批次返回 0。 |
| `qzip_cache_clear` | 重置行数、字节统计和消耗状态，保留已分配的槽位和字段缓冲。 |
| `qzip_cache_destroy` | 释放 cache 及其全部槽位、字段缓冲。接受 `NULL`。 |

`qzip_record_t` 的四个 `qzip_string_t` 是带字节长度的借用视图，包含 `@` 和 `+` 标记，长度排除 LF 和末尾 NUL。追加成功时，cache 持有名称、序列和质量的副本，各列存为 LF 后接 NUL。第三行在输出时统一生成 `+\n`。

下面的 C99 示例将一条 12 字节的 FASTQ 记录填入清空后的批次。

```c
#include <qzip.h>

qzip_status_t fill_example(qzip_cache_t *cache, qzip_error_t *error)
{
    const qzip_record_t record = {{"@r1", 3}, {"AC", 2}, {"+", 1}, {"II", 2}};

    qzip_cache_clear(cache);
    return qzip_cache_append(cache, &record, error);
}
```

三个列数组共用一块槽位内存。槽位与每行的字段缓冲分别扩容，槽位通常从每列 64 个起步，之后翻倍，或按更大的请求值扩容，受 `max_block_bytes` 和平台大小限制。字段缓冲按所需长度扩容，已有容量足够时直接复用。申请失败时，已完成的部分扩容仍由 cache 持有。每次扩容后都应重新取得借用的字段视图，借用视图应在追加、原地编码、清空、目标 cache 被替换或销毁前用完。需要长期保留记录时，先复制字段。[cache 实现](../src/fastq/cache.c)

# 3 内存编解码与资源

## 3.1 内存编解码

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_ctx_create` | 创建可复用上下文，复制选项并持有所传模型和参考索引的引用。核心工作区按需分配。 |
| `qzip_ctx_reset` | 释放编解码工作区和暂存 cache，继续沿用配置及资源引用。 |
| `qzip_ctx_destroy` | 释放上下文、工作区和资源引用。此前交给调用方的 block 与输出 cache 可继续使用。 |
| `qzip_block_compress` | 接收整个非空可写 cache，原地处理其中的序列和质量，把结果写入已创建的 block，容量不足时才扩容。成功后旧压缩流视图失效，失败时仍可读取原有 block。 |
| `qzip_block_decompress` | 借用 block，成功后用解码记录替换现有目标 cache。提前返回错误时仍可使用目标 cache 的原有记录。 |

创建 context 前设置 `options.encode_flags |= QZIP_ENCODE_STATS`。调用 `qzip_block_compress` 成功后，用 `qzip_block_info_init(&info, sizeof(info))` 初始化，再调用 `qzip_block_get_info` 读取 `info.stats`。未开启统计、从归档读取或从内存解析的块，其 `stats` 各字段均为零。统计不会写入 QZ。

每个在途任务独占输出 block。`name_fields` 的 `name_field_count` 个条目由 block 持有，记录各名称字段的方法编号和编码字节数，字段长度不含目录。工作线程可立即复用 context 和输入 cache。写线程读完统计后，才能清空、替换或销毁关联 block。

`original_bytes` 与 `encoded_bytes` 按三个 `QZIP_STREAM_*` 常量索引，原始字节数含 LF，加号行单独计入 FASTQ 总长度。`map_ratio` 为比对成功的比例，非参考编码时为 −1。`quality_method` 的 1、2、3、4 分别表示常量、游程与哈夫曼、PPM、范围编码。仅方法 3 返回选中的 `ppm_order`，其余为 0。

首次编码建立核心上下文并准备质量模型。每批先检查完整记录、列统计及输入限额，随后原地处理 cache。三路压缩流写入上下文的工作缓冲，需要时由 SDK 扩容，尤其是 BWT/BCM 流可能超出起始的大小估算。核心编码开始时 cache 被标记为已消耗，之后即使编码失败或输出 block 扩容失败，也应 clear 再重填。提交前先读取要保留的行数和字节统计。输出 block 由调用方销毁。

暂存 cache 按 block 头的 `record_number` 预留槽位，每个槽位的三列都按该列在整个块中的最大行长预留，另加一个 NUL 字节。因此一条长 read 就可能增大整列的暂存需求。解码器将三路压缩负载复制到可复用的流缓冲，再恢复到暂存 cache。完成压缩与原文校验，并按上下文与目标 cache 中较严的记录和块上限检查重建结果后，SDK 交换底层存储。目标 cache 获得新批次，其旧存储交给上下文复用。解压成功后可直接遍历或写出 FASTQ，也可以将同一 cache 用于下一个块。上下文遇到不同 codec 或 BWT 子块配置时会重建解码工作区。[编码实现](../src/codec/encode.c) · [解码实现](../src/codec/decode.c)

解码的核心工作区和暂存 cache 共用一个 `memory_limit_bytes` 预算。估算进程总内存时还需计入公开 cache、独立 block、FASTQ 读写缓冲、序列化输出和第三方库内部空间。单个可变 context、cache 或文件句柄并发使用时由调用方同步。并发编码时每个在途任务独占一个输出 block。多个线程可同时读取同一个 block，待所有读取结束后再复用。模型和参考索引可在线程间共享。

## 3.2 独立块与校验

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_block_create` | 创建空 block，压缩数据缓冲区按需分配。 |
| `qzip_block_reserve` | 可选，按字节预留 DATA 头及负载的容量。扩容保留内容，旧视图失效。 |
| `qzip_block_clear` | 丢弃当前内容和借用视图，保留容量。下次填充也可直接覆盖已有内容。 |
| `qzip_block_info_init` | 初始化接收 `qzip_block_get_info` 输出的结构体。 |
| `qzip_verify_report_init` | 初始化校验报告，或在开始统计另一批块之前重置报告。 |
| `qzip_block_get_info` | 复制 codec、记录数、编码和解码字节数及可选统计。`encoded_bytes` 包含 512 字节 DATA 头。`refer_md5` 保存有参编码使用的 `.pac` 文件摘要，无参时全为零。 |
| `qzip_block_get_stream` | 用 `QZIP_STREAM_NAME`、`QZIP_STREAM_SEQUENCE` 或 `QZIP_STREAM_QUALITY` 借用一列的压缩字节及长度。 |
| `qzip_block_export` | 先以 `buffer = NULL` 查询所需大小，再分配调用方缓冲并传入容量，得到单成员、单 DATA 的完整归档。 |
| `qzip_block_parse` | 读入恰含一个成员、一个 DATA 和一个最终 END 的完整字节串，检查边界、限制和压缩校验和，并复制 DATA 到独立 block。 |
| `qzip_block_verify` | 按 `flags` 校验一个 block，成功时将该块计入可选报告。浅层检查可传 `ctx = NULL` 采用默认限制。 |
| `qzip_block_destroy` | 释放 block 及其压缩负载。所有压缩流视图在此失效。接受 `NULL`。 |

`qzip_block_get_stream` 返回只读切片，用于查看一列压缩数据。需要传给 `qzip_block_parse` 时，使用 `qzip_block_export` 产生带成员头和 END 的字节串。导出缓冲由调用方分配和释放，容量过小时返回 `QZIP_ELIMIT`，并经 `size` 给出所需大小。parse 成功后即可释放输入缓冲。[归档布局](FORMAT_ZH.md)

| 校验标志 | 执行内容 |
| --- | --- |
| `QZIP_VERIFY_STRUCTURE` | 检查 DATA 字段、长度、边界和配置上限。 |
| `QZIP_VERIFY_COMPRESSED` | 检查结构，并比对名称、序列、质量三路压缩负载的 MD5。 |
| `QZIP_VERIFY_DECODED` | 检查结构和压缩负载，解码后再比对三列重建内容的 MD5。 |

标志可按位或组合，至少选择一个。深度校验需要 `ctx`，并沿用其限制与参考配置。浅层校验可以检查缺少本地参考的块。MD5 用于 QZ 格式兼容和内容完整性校验。

## 3.3 质量模型与参考索引

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_model_load` | 传 `NULL` 取得内嵌 universal 模型，或显式传入自定义模型的文本路径。成功时调用方持有一个引用。 |
| `qzip_model_retain` | 增加不可变模型的一个引用。 |
| `qzip_model_release` | 释放一个模型引用，最后一个引用释放时回收资源。 |
| `qzip_refer_build` | 以 FASTA 路径为前缀构建 `.pac`、`.bwt` 和 `.sa`，同一前缀应串行构建。 |
| `qzip_refer_load` | 按前缀加载，`QZIP_REFER_ENCODE` 载入三份索引文件，`QZIP_REFER_DECODE` 载入 `.pac`。 |
| `qzip_refer_get_md5` | 将 packed reference 的 MD5 复制到调用方提供的 16 字节缓冲区。 |
| `qzip_refer_retain` | 增加不可变索引的一个引用。 |
| `qzip_refer_release` | 释放一个索引引用，最后一个引用释放时回收资源。 |

`options.model` 为 `NULL` 时，编码器按需加载由 `resource/universal.txt` 生成的内嵌模型。使用自定义模型时，直接把文件路径传给 `qzip_model_load`，加载成功后把句柄赋给 `options.model`。质量解码使用块内存储的参数。[模型格式和样例](MODELS_ZH.md)

BIT2 和 BWT 可直接编码。参考编码先用 `QZIP_REFER_ENCODE` 加载索引，再设置 `options.codec = QZIP_CODEC_REFERENCE` 和 `options.reference`。参考解码和深度校验需要匹配的 `.pac`，可用 `QZIP_REFER_DECODE` 加载后设置 `options.reference`，codec 和 BWT 参数由块元数据决定。解码时依据 packed reference 的 MD5 匹配，缺失或不匹配返回 `QZIP_EREFERENCE`。例如从 `ref.fa` 构建 `ref.fa.pac`、`ref.fa.bwt`、`ref.fa.sa` 后，加载前缀为 `ref.fa`。构建会拒绝已有索引路径，失败时可能留下部分索引文件。

选项只借用资源指针。资源需存续到上下文或归档句柄创建成功，之后可以释放调用方的引用。同步整文件入口会在返回前结束对资源的使用。已加载的模型和索引在存续期间可由多个独立上下文共享，引用计数采用原子操作。

# 4 归档读写与整文件操作

## 4.1 打开归档与成员信息

一个 `qzip_file_t` 顺序处理一个或多个成员。每个成员有成员头、零个或多个 DATA 和一个 END。写端打开后可填写默认名为 `data.fastq` 的首成员，成员头在写首个 DATA 或结束空成员时发出。读端打开时会读取首成员头。[磁盘格式](FORMAT_ZH.md)

| 函数 | 功能与用法 |
| --- | --- |
| `qzip_qzip_open` | 按路径打开 QZ。`"rb"` 读取，`"wb"` 创建或截断输出。 |
| `qzip_qzip_open_io` | 在调用方的同步回调上读写 QZ，可用于管道。传输关闭责任由 `QZIP_IO_OWN` 决定。 |
| `qzip_qzip_open_fp` | 从当前位置借用 `FILE *`，可接标准输入、标准输出或管道。关闭 SDK 句柄后，由调用方关闭底层流。 |
| `qzip_member_info_init` | 初始化接收成员信息的结构体。 |
| `qzip_get_member_info` | 返回成员名、codec、四字节版本、Unix 时间及累计统计。参考信息包括注册 ID `refer_id`（0 表示未指定）、参考文件名 `refer_name` 和 `.pac` 文件的 MD5 摘要 `refer_md5`。读到 END 后得到最终统计。 |

写端的 `QZIP_ENCODE_TIMESTAMP` 使每个新成员（含空成员）记录创建时的 Unix 秒数。这个时间与输入文件的文件系统修改时间无关。默认写 0，以便复现归档。读取时返回归档里保存的值。

快速查看归档时，对尚未读取数据的成员调用 `qzip_scan_member`。它用 64 KiB 缓冲顺序读到 END，检查 DATA 头、截断和 END 统计，无须加载参考索引。返回 `QZIP_OK` 后，从成员信息读取 `block_count`、`decoded_bytes` 和 `payload_bytes`。负载统计不含成员头、DATA 头和 END。再调用 `qzip_next_member` 进入下一成员或确认归档结束。扫描跳过负载校验和。要检查完整性，在新打开的读端上调用 `qzip_verify_stream`，传入 `QZIP_VERIFY_COMPRESSED` 或 `QZIP_VERIFY_DECODED`。

## 4.2 归档数据读写

| 访问方式 | 读函数 | 写函数 | 数据交接 |
| --- | --- | --- | --- |
| FASTQ 字节 | `qzip_read` | `qzip_write` | 读端将一块的解码 cache 序列化，按缓冲容量复制并保留剩余字节。写端增量解析，允许一次调用只提交一段记录。 |
| 单条记录 | `qzip_read_record` | `qzip_write_record` | 读端返回借用视图。写端复制输入并自动攒批，返回后可复用原输入字段。 |
| 记录批次 | `qzip_read_records` | `qzip_write_records` | 读端把记录复制到调用方的 cache。写端消费非空 cache 中的 reads，每次成功写一个 DATA。 |
| 压缩块 | `qzip_read_block` | `qzip_write_block` | 读端填充已创建的 block 并校验结构和压缩 MD5。到达成员末尾或读取出错时，block 为空。写端借用已压缩 block，检查压缩 MD5、codec 配置和参考标识，再写入 DATA。 |
| 成员扫描 | `qzip_scan_member` | — | 消费当前成员直到 END，支持空成员。 |

同一成员选用一种数据访问方式，切换会返回 `QZIP_ESTATE`。字节模式的实际传输量即使在返回错误时也可用于判断进度，有效读端上的零容量读取返回零字节。单条记录的借用视图在下次读取、切换成员或关闭句柄之前用完。批次读取在开始后清空目标 cache，最多拷贝 `max_records` 条，可跨 DATA。若成员结束时已经读到一些记录，本次返回 `QZIP_OK`，随后空批次才返回 `QZIP_EOF`。失败可能留下部分结果，目标 cache 超限时，导致追加失败的记录已从 reader 取出。应提前配置足够的 cache 容量。

字节和单条记录写入在 SDK 的 cache 中自动攒批，达到目标大小或下一条即将使其超出硬上限时写出块。批次写入由调用方决定边界，例如分别提交 6 MiB 和 10 MiB 会得到两个 DATA。非空批次在提交给 `qzip_write_records` 时即视为消耗，旧视图失效。句柄状态检查、编码或写入失败后，同样要清空并重新填充才能复用。空批次产生零个 DATA。需要保留原输入时可在提交前复制。

## 4.3 成员切换与关闭

| 函数 | 调用时机与结果 |
| --- | --- |
| `qzip_begin_member` | 传入 1 到 127 字节的 NUL 结尾名称，为首个空成员命名，或在 end 之后写出带 `MORE_MEMBERS` 的上一成员 END 并开始下一成员。 |
| `qzip_end_member` | 完成当前成员的 DATA 并保存待写的 END 统计。字节写入应停在完整记录边界，否则返回 `QZIP_ETRUNCATED`。 |
| `qzip_next_member` | 读尽当前成员后调用。`QZIP_OK` 表示已读取下一成员头，`QZIP_EOF` 表示已确认最终 END 和物理 EOF。 |
| `qzip_flush` | 压缩已缓存的完整记录并刷新底层输出。未收齐的 FASTQ 记录和待定的 END 留给后续操作。 |
| `qzip_finish` | 结束当前写入成员，写最终 END 并刷新输出。保留句柄，可重复调用。 |
| `qzip_close` | 写端先 finish，再关闭归 SDK 所有的传输。返回时句柄已释放，包括关闭失败。 |
| `qzip_abort` | 直接释放句柄并关闭归 SDK 所有的传输，已写到路径上的部分归档留在原处。 |

打开 writer 后，按所选访问方式写入。需要下一个成员时先 end，再 begin，各成员使用同一 codec 与参考配置。最后检查 `qzip_close` 的返回值以确认归档完整写出。以下 C99 函数把调用方已有的非空 batch 写到一个成员。打开失败时，调用方可以继续使用原 batch。提交后，调用方仍负责清空复用或销毁 cache。

```c
#include <qzip.h>

qzip_status_t save_batch(const char *path, qzip_cache_t *batch,
    const qzip_option_t *options, qzip_error_t *error)
{
    qzip_file_t *writer = NULL;
    qzip_status_t status = qzip_qzip_open(path, "wb", options, &writer, error);
    if (status != QZIP_OK)
        return status;

    status = qzip_write_records(writer, batch, error);
    if (status != QZIP_OK) {
        qzip_abort(writer);
        return status;
    }
    return qzip_close(writer, error);
}
```

数据读取返回 `QZIP_EOF` 后，再调用 `qzip_next_member`。`QZIP_OK` 时可查询新成员信息并选择该成员的访问方式。若缓冲中还有字节、记录或流中还有 DATA，切换成员会返回 `QZIP_ESTATE`。归档 EOF 需通过 `qzip_next_member` 确认。要检查整个归档，可对新打开的读端使用整流校验入口。[成员遍历示例](../examples/c/stream_recompress.c)

## 4.4 整文件操作与流式验证

| 函数 | 输入和输出 | 完成条件 |
| --- | --- | --- |
| `qzip_compress_file` | FASTQ 路径 → 新建单成员 QZ。成员名取输入路径的 basename。 | 读完整输入，按顺序写完 DATA 并关闭输出。 |
| `qzip_decompress_file` | 单成员 QZ → 新建 FASTQ。 | 写完恢复的记录，确认最终 END 与物理 EOF，再关闭输出。遇到下一成员返回 `QZIP_EUNSUPPORTED`，多成员可用 reader 循环处理。 |
| `qzip_verify_file` | QZ 路径、校验标志 → 状态和可选报告。 | 检查全部成员、最终 END 和物理 EOF，由 SDK 关闭句柄。 |
| `qzip_verify_stream` | 刚打开且尚未读取数据的 QZ reader、校验标志 → 状态和可选报告。 | 在调用线程验证整条流，结束后由调用方关闭 reader。 |

两个路径转换函数都要求输出路径尚不存在。转换失败时清理本次新建的输出。FASTQ 路径可用 `.gz` 或 `.bz2`，QZ 路径直接读写归档字节。

三个整文件路径操作使用 `options.thread_count`。设为 1 时直接在调用线程上处理。设为 2 到 256 时，编码、解码和深度校验的每个 worker 持有独立上下文，待处理的批次或块最多为 worker 数。调用线程顺序读入、按提交顺序取回结果并写出或计数。每个任务槽在结果用完后清空 block 和 cache，并保留已分配的缓冲供下一批复用。遇到较晚的读取错误时，先处理此前已提交的任务，以保留按输入顺序的结果和错误位置。函数返回前会等待所有 worker 退出。总工作区用量可能随并行数增长。其他块和流接口在调用线程同步执行。[整文件任务调度](../src/api/pipeline.c)

先调用 `qzip_verify_report_init`。整文件和整流调用会替换报告内容，单块调用在成功时累加。归档校验失败时，`blocks_checked`、`records_checked` 和 `bytes_checked` 统计已通过的连续前缀，字节数包含这些 DATA 的头和压缩负载。`members_checked` 统计已开始校验的成员，可能包含校验失败的成员。当已有块通过或整体校验成功时，`checked_flags` 记录所选标志和隐含的 `QZIP_VERIFY_STRUCTURE`。无须计数时，报告可以传 `NULL`。

DATA 读入、解码或校验失败时，诊断定位到该 DATA 和它的首条记录。END 统计错误定位到当前成员中下一块和下一条记录的位置。声明还有成员但读不到完整成员头时，诊断指向新成员的第 0 块、第 0 条记录。对回调或 `FILE *` 输入，先用对应的 `qzip_qzip_open_*` 打开，再把 reader 交给 `qzip_verify_stream`。

# 5 C 和 C++ 接入

## 5.1 SDK 产物目录

从 GitHub Releases 下载 `qziplib-<version>.tar.gz`，也可以从成功的 **Build Private**
运行产物 `qziplib-<version>` 中取出该压缩包。包根目录包含项目 README，所有目标共用
一份公开头文件，每个平台提供 `amd64` 和 `arm64` 两个目标目录。[Qziplib Releases](https://github.com/NGDC-GSA/Qziplib/releases)

```text
qziplib-<version>/
├── README.md        项目介绍
├── examples/        C/C++ 用法示例、样例数据和构建说明
├── include/
│   ├── qzip.h
│   └── qzip.hpp
├── lib/
│   ├── cmake/Qziplib/
│   │   ├── QziplibConfig.cmake
│   │   └── QziplibConfigVersion.cmake
│   ├── linux/
│   │   ├── amd64/     libqzip.a, libqzip.so*
│   │   └── arm64/     libqzip.a, libqzip.so*
│   ├── macos/
│   │   ├── amd64/     libqzip.a, libqzip*.dylib
│   │   └── arm64/     libqzip.a, libqzip*.dylib
│   └── windows/
│       ├── amd64/     libqzip.a, libqzip.dll.a, libqzip-2.dll
│       └── arm64/     libqzip.a, libqzip.dll.a, libqzip-2.dll
└── share/qziplib/
    ├── docs/
    ├── resource/
    └── licenses/
```

**Build Private** 为全部六个目标打包测量程序、复杂度模型拟合脚本、中英文指南和
`static.sha256` 校验清单。以下是 Linux amd64 的目录结构。

```text
lib/linux/amd64/
├── cmake/Qziplib/
│   ├── QziplibTarget.cmake
│   ├── QziplibTargets.cmake
│   └── QziplibTargets-release.cmake
├── libqzip.a
├── libqzip.so -> libqzip.so.2
├── libqzip.so.2 -> libqzip.so.<version>
├── libqzip.so.<version>
├── pkgconfig/qzip.pc
├── qziplib/
│   ├── libqzip_vendor_bz2.a
│   ├── libqzip_vendor_deflate.a
│   ├── libqzip_vendor_sais.a
│   └── libqzip_vendor_z.a
├── static.sha256
└── tools/
    ├── quality_order_block
    ├── complex_model.py
    ├── quality_model/
    ├── README_EN.md
    └── README_ZH.md
```

Windows 下测量程序名为 `quality_order_block.exe`。拟合脚本需要 Python 3.9 及以上版本，
复制 `complex_model.py` 时请将 `quality_model/` 保留在同一目录。

Linux 和 macOS 的 ABI 2 运行库名分别为 `libqzip.so.2` 和 `libqzip.2.dylib`，部署时请保留符号链接。
Windows 使用 MinGW 导入库 `libqzip.dll.a` 链接，运行时部署 `libqzip-2.dll`。

## 5.2 接入自己的项目

应用通过 SDK 根目录的统一 CMake 入口选择库。将解压目录加入 `CMAKE_PREFIX_PATH`，
`find_package(Qziplib 0.1.0 CONFIG REQUIRED)` 就会根据应用的**目标平台和编译器架构**
加载对应库。交叉编译时由目标工具链声明平台和架构。macOS 每个构建目录配置一个目标架构。

### 5.2.1 C 项目

将以下内容分别保存为 `CMakeLists.txt` 和 `main.c`。C 项目启用 `LANGUAGES C`，
并通过 `<qzip.h>` 访问 SDK。

```cmake
cmake_minimum_required(VERSION 3.18)
project(MyApp LANGUAGES C)

find_package(Qziplib 0.1.0 CONFIG REQUIRED)
add_executable(my_app main.c)
target_compile_features(my_app PRIVATE c_std_99)

option(MY_APP_QZIPLIB_STATIC "Link the Qziplib static library" OFF)
if(MY_APP_QZIPLIB_STATIC)
    target_link_libraries(my_app PRIVATE Qziplib::Static)
else()
    target_link_libraries(my_app PRIVATE Qziplib::Qziplib)
endif()
```

```c
#include <stdio.h>
#include <qzip.h>

int main(void)
{
    puts(qzip_version());
    return 0;
}
```

### 5.2.2 C++ 项目

将以下内容分别保存为 `CMakeLists.txt` 和 `main.cpp`。纯 C++ 项目启用 `LANGUAGES CXX`，
并为应用目标开启 C++17 以使用 `<qzip.hpp>`。下面通过 `qzip::Cache` 创建一个可复用的
FASTQ cache，并用 `qzip::Status` 检查结果。`Cache` 对象离开作用域时释放句柄。

```cmake
cmake_minimum_required(VERSION 3.18)
project(MyApp LANGUAGES CXX)

find_package(Qziplib 0.1.0 CONFIG REQUIRED)
add_executable(my_app main.cpp)
target_compile_features(my_app PRIVATE cxx_std_17)

option(MY_APP_QZIPLIB_STATIC "Link the Qziplib static library" OFF)
if(MY_APP_QZIPLIB_STATIC)
    target_link_libraries(my_app PRIVATE Qziplib::Static)
else()
    target_link_libraries(my_app PRIVATE Qziplib::Qziplib)
endif()
```

```cpp
#include <iostream>
#include <qzip.hpp>

int main()
{
    qzip::Cache cache;
    const qzip::Status status = cache.Create();
    if (!status.ok()) {
        std::cerr << status.message() << '\n';
        return 1;
    }
    std::cout << qzip_version() << '\n';
    return 0;
}
```

### 5.2.3 构建与部署

在所选示例的项目根目录解开 SDK 归档，例如运行 `tar -xzf qziplib-0.1.0.tar.gz`。
下列命令适用于 C 和 C++ 示例。默认通过 `Qziplib::Qziplib` 链接动态库，
启用示例中的 `MY_APP_QZIPLIB_STATIC` 选项后，通过 `Qziplib::Static` 链接静态库。
两个 CMake 目标都会传递头文件路径和所需的链接依赖。

```sh
# Shared Qziplib
cmake -S . -B build-shared "-DCMAKE_PREFIX_PATH=$PWD/qziplib-0.1.0"
cmake --build build-shared

# Static Qziplib
cmake -S . -B build-static "-DCMAKE_PREFIX_PATH=$PWD/qziplib-0.1.0" -DMY_APP_QZIPLIB_STATIC=ON
cmake --build build-static
```

Windows 预编译包使用 LLVM-MinGW UCRT。LLVM-MinGW 和 Ninja 已加入 PATH 时，
为上面的配置命令添加 `-G Ninja`，并按项目语言和目标架构选择编译器。

| Windows 目标 | C 项目 | C++ 项目 |
| --- | --- | --- |
| amd64 | `-DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang` | `-DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++` |
| arm64 | `-DCMAKE_C_COMPILER=aarch64-w64-mingw32-clang` | `-DCMAKE_CXX_COMPILER=aarch64-w64-mingw32-clang++` |

部署使用 Qziplib 动态库的程序时，将同架构的 `libqzip-2.dll` 放到可执行文件旁。
该 DLL 静态链接 winpthreads。应用使用 `Qziplib::Static` 时，可在配置命令中加上
`-DCMAKE_EXE_LINKER_FLAGS=-static`，把线程库一并链接进可执行文件。

使用 pkg-config 的项目将 `PKG_CONFIG_PATH` 指向目标的 `pkgconfig/` 目录。
以 Linux AMD64 为例，可用以下命令取得编译和链接参数。

```sh
PKG_CONFIG_PATH="$PWD/qziplib-0.1.0/lib/linux/amd64/pkgconfig" pkg-config --cflags --libs qzip
```

使用静态库时，加入 `--static` 获取额外的依赖链接参数，并在链接器中选择静态库。

## 5.3 头文件与 C++ 封装

C 使用 `#include <qzip.h>`，头文件可独立用 C99 或 C++ 编译。安装的 CMake 目标和静态 pkg-config 元数据带有线程链接依赖。在 POSIX 系统上，`QZIP_API` 为 GCC 和 Clang 标记默认可见性，共享库由链接器导出清单限定公开符号。Windows 构建使用 MinGW 兼容工具链，通过 DLL 导入导出声明公开符号。C++ 使用公开 C 函数时通过 `extern "C"` 获得 C 链接。构建与集成方式见项目 `README.md`。[公开 C 头文件](../include/qzip.h)

C++17 可选用 `#include <qzip.hpp>`。移动构造或移动赋值会转移 `qzip::Cache`、`Context`、`Block`、`Fastq`、`File`、`Model` 和 `Reference` 的所有权。`qzip::Status` 提供 `ok()`、`eof()`、`code()` 和诊断。`Fastq` 与 `File` 的析构走 abort 清理，写入结束时显式调用 `Close()` 并检查状态。对已有对象再次调用 `Create()`、`Open()` 或 `Load()` 会先清理旧句柄，需要保留旧对象时应使用另一个 wrapper。C I/O 回调必须在回调内处理异常并返回状态。[C++ 包装头文件](../include/qzip.hpp) · [C 与 C++ 完整示例](../examples/README.md)

### 并行输出 gzip FASTQ

对非空且未消费的缓存调用 `qzip_cache_gzip(cache, NULL, 0, &bound, &error)` 查询上界。
第二次调用使用至少 bound 字节的调用方缓冲区，成功后只写出返回的实际长度。
C++ 可用 `Cache::Gzip`。每次调用生成一个独立的 level-6 gzip 成员，缓存内容不变。
各工作线程独占缓存和目标缓冲区，调用方按序拼接结果，空批次跳过。每次压缩临时使用
一个明文批次及一个压缩器，单独计入内存，独立于编解码上下文预算。QZ 和路径流式写法不变。
