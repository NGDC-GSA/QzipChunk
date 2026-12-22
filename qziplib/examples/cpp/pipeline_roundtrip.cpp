// The C++ ownership wrapper follows the same cache/block loops as the C API.
#include <cstdio>
#include <stdexcept>
#include <string>
#include <qzip.hpp>

static void Require(const qzip::Status &status)
{
    if (!status.ok())
        throw std::runtime_error(std::string(status.message()));
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "Usage: %s input.fastq archive.qz restored.fastq\n", argv[0]);
        return 2;
    }
    try {
        qzip::Options options;
        options.get().codec = QZIP_CODEC_BIT2;
        options.get().target_block_bytes = UINT64_C(32) << 20;
        qzip::Context context;
        qzip::Cache cache;
        qzip::Fastq fastq;
        qzip::File archive;
        Require(context.Create(&options.get()));
        Require(cache.Create(&options.get()));
        Require(fastq.Open(argv[1], "rb", &options.get()));
        Require(archive.Open(argv[2], "wb", &options.get()));

        qzip::Block block;
        Require(block.Create());
        for (;;) {
            auto status = fastq.ReadCache(&cache);
            if (status.eof())
                break;
            Require(status);
            Require(context.Compress(cache, &block));
            Require(archive.WriteBlock(block));
        }
        Require(fastq.Close());
        Require(archive.Close());

        Require(archive.Open(argv[2], "rb"));
        Require(fastq.Open(argv[3], "wb"));
        for (;;) {
            auto status = archive.ReadBlock(&block);
            if (status.eof()) {
                status = archive.NextMember();
                if (status.eof())
                    break;
                Require(status);
                continue;
            }
            Require(status);
            Require(context.Verify(block, QZIP_VERIFY_DECODED));
            Require(context.Decompress(block, &cache));
            Require(fastq.WriteCache(cache));
        }
        Require(fastq.Close());
        Require(archive.Close());
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
