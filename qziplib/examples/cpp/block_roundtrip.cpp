// Serialize a compressed block and restore it with the C++17 RAII handles.
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>
#include <qzip.hpp>

// This example chooses exceptions for application-level error handling.
// The SDK itself returns Status and does not throw.
static void Require(const qzip::Status &status)
{
    if (!status.ok()) {
        throw std::runtime_error(std::string(status.message()));
    }
}

int main()
{
    try {
        const qzip_record_t input_record = {{"@example:1", 10}, {"ACGTN", 5}, {"+", 1}, {"IIIII", 5}};
        qzip::Options options;
        options.get().codec = QZIP_CODEC_BIT2;

        qzip::Context ctx;
        qzip::Cache input;
        qzip::Cache output;
        qzip::Block compressed;
        Require(compressed.Create());
        qzip::Block parsed;
        Require(parsed.Create());

        Require(ctx.Create(&options.get()));
        Require(input.Create(&options.get()));
        Require(output.Create(&options.get()));
        Require(input.Append(input_record));
        Require(ctx.Compress(input, &compressed));

        // Query the required size before allocating a single-block Qzip archive.
        std::size_t frame_size = 0;
        Require(compressed.Export(nullptr, 0, &frame_size));
        std::vector<unsigned char> frame(frame_size);
        Require(compressed.Export(frame.data(), frame.size(), &frame_size));

        // Parse copies the frame; the parsed block owns its compressed bytes.
        Require(parsed.Parse(frame.data(), frame_size, &options.get()));
        Require(ctx.Verify(parsed, QZIP_VERIFY_COMPRESSED | QZIP_VERIFY_DECODED));
        Require(ctx.Decompress(parsed, &output));

        qzip_record_t record{};
        Require(output.Get(0, &record));
        if (std::printf("%.*s\n%.*s\n%.*s\n%.*s\n", static_cast<int>(record.name.size), record.name.data,
                static_cast<int>(record.sequence.size), record.sequence.data, static_cast<int>(record.plus.size),
                record.plus.data, static_cast<int>(record.quality.size), record.quality.data) < 0) {
            throw std::runtime_error("Cannot write restored record to stdout");
        }

        // Handles release their resources automatically, including on failures.
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
