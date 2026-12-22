// Recompress the decoded FASTQ bytes from every input member into one BIT2 member.
#include <array>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <qzip.hpp>

static void Require(const qzip::Status &status)
{
    if (!status.ok()) {
        throw std::runtime_error(std::string(status.message()));
    }
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "Usage: %s input.qz output.qz\n", argv[0]);
        return 2;
    }

    try {
        qzip::Options options;
        options.get().codec = QZIP_CODEC_BIT2;
        qzip::File input;
        qzip::File output;
        Require(input.Open(argv[1], "rb"));
        Require(output.Open(argv[2], "wb", &options.get()));

        std::array<unsigned char, 16 * 1024> buffer;
        for (;;) {
            std::size_t bytes_read = 0;
            const auto read_status = input.Read(buffer.data(), buffer.size(), &bytes_read);
            if (!read_status.eof()) {
                Require(read_status);
            }

            // Write any returned bytes before advancing to the next member.
            if (bytes_read != 0) {
                std::size_t bytes_written = 0;
                Require(output.Write(buffer.data(), bytes_read, &bytes_written));
                if (bytes_written != bytes_read) {
                    throw std::runtime_error("Incomplete SDK byte write");
                }
            }

            if (read_status.eof()) {
                const auto next_status = input.NextMember();
                if (next_status.eof()) {
                    break;
                }
                Require(next_status);
            }
        }

        // Close finalizes buffered output and reports errors. Destruction aborts unfinished output.
        Require(input.Close());
        Require(output.Close());
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
