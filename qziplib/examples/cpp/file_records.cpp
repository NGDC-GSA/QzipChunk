// Read FASTQ records from every member in a QZ archive and write them to stdout.
#include <array>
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

static void WriteRecord(const qzip_record_t &record)
{
    const std::array<qzip_string_t, 4> fields = {record.name, record.sequence, record.plus, record.quality};
    for (const auto &field : fields) {
        if (std::fwrite(field.data, 1, field.size, stdout) != field.size || std::fputc('\n', stdout) == EOF) {
            throw std::runtime_error("Cannot write FASTQ record to stdout");
        }
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "Usage: %s input.qz > restored.fastq\n", argv[0]);
        return 2;
    }

    try {
        qzip::File file;
        Require(file.Open(argv[1], "rb"));

        for (;;) {
            qzip_record_t record{};
            auto status = file.ReadRecord(&record);
            if (status.eof()) {
                // Record EOF ends the current member; the archive may have more.
                status = file.NextMember();
                if (status.eof()) {
                    break;
                }
                Require(status);
                continue;
            }

            Require(status);
            // Consume the borrowed view before the next read invalidates it.
            WriteRecord(record);
        }

        Require(file.Close());
        if (std::fflush(stdout) != 0) {
            throw std::runtime_error("Cannot flush FASTQ output");
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
