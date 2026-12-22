// Compress and restore one FASTQ record with a reference index and RAII handles.
#include <cstdio>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <qzip.hpp>

static void Require(const qzip::Status &status)
{
    if (!status.ok()) {
        throw std::runtime_error(std::string(status.message()));
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "Usage: %s reference.fa\n", argv[0]);
        return 2;
    }

    try {
        // This read is a slice of examples/data/reference.fa.
        constexpr std::string_view sequence = "AGTGCGGCATCGGTTCTTGAAAACCGGGAACGGCCGCTCACGTTGGGATTGGTCCATCAC"
                                              "AAACAAGATCTCAGAACATTCGGACGGAGTTGTTAGGAGTTGCACCCGATCAAGTGGGCT";
        const std::string quality(sequence.size(), 'I');
        const qzip_record_t record = {
            {"@refer:1", sizeof("@refer:1") - 1},
            {sequence.data(), sequence.size()},
            {"+", 1},
            {quality.data(), quality.size()},
        };

        const char *reference_path = argv[1];
        // Build .pac, .bwt and .sa using the C SDK through the C++ status adapter.
        Require(qzip::Status::Call([&](qzip_error_t *error) {
            return qzip_refer_build(reference_path, nullptr, error);
        }));

        qzip::Reference encode_reference;
        Require(encode_reference.Load(reference_path, QZIP_REFER_ENCODE));
        qzip::Options encode_options;
        encode_options.get().codec = QZIP_CODEC_REFERENCE;
        encode_options.get().reference = encode_reference.get();
        qzip::Context encoder;
        Require(encoder.Create(&encode_options.get()));

        qzip::Cache input;
        qzip::Block block;
        Require(input.Create());
        Require(block.Create());
        Require(input.Append(record));
        Require(encoder.Compress(input, &block));

        // Decoding takes its codec from the block and loads only the matching .pac.
        qzip::Reference decode_reference;
        Require(decode_reference.Load(reference_path, QZIP_REFER_DECODE));
        qzip::Options decode_options;
        decode_options.get().reference = decode_reference.get();
        qzip::Context decoder;
        Require(decoder.Create(&decode_options.get()));

        qzip::Cache output;
        Require(output.Create());
        Require(decoder.Verify(block, QZIP_VERIFY_COMPRESSED | QZIP_VERIFY_DECODED));
        Require(decoder.Decompress(block, &output));

        qzip_record_t restored{};
        Require(output.Get(0, &restored));
        // The restored fields borrow storage from the output cache.
        const qzip_string_t fields[] = {restored.name, restored.sequence, restored.plus, restored.quality};
        for (const auto &field : fields) {
            std::cout << std::string_view(field.data, field.size) << '\n';
        }
        if (!std::cout.flush()) {
            throw std::runtime_error("Cannot write restored FASTQ to stdout");
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
