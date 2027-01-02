// Copyright (c) 2026 Qziplib contributors. See LICENSE.
/*!
 * @file qzip.hpp
 * @brief Optional C++17 status values and move-only owners of the C SDK handles.
 *
 * Wrappers are synchronous and do not throw. Application callbacks must not throw.
 * They reuse the C SDK algorithms and inherit its limits and ownership contracts.
 */
#ifndef QZIPLIB_QZIP_HPP_
#define QZIPLIB_QZIP_HPP_
#include <cstddef>
#include <string_view>
#include <utility>
#include "qzip.h"

namespace qzip {

    /*!
     * @brief Value containing an SDK status code and caller-owned diagnostic details.
     * @note Diagnostic text and references returned by accessors belong to this object.
     */
    class Status {
    public:
        /*!
         * @brief Initialize a successful status and an empty diagnostic object.
         */
        Status() noexcept
        {
            qzip_error_init(&error_, sizeof(error_));
        }

        /*!
         * @brief Test whether the operation succeeded.
         * @return True exactly when code() is QZIP_OK.
         */
        bool ok() const noexcept
        {
            return code_ == QZIP_OK;
        }

        /*!
         * @brief Test whether the operation reached a member/archive boundary.
         * @return True exactly when code() is QZIP_EOF.
         */
        bool eof() const noexcept
        {
            return code_ == QZIP_EOF;
        }

        /*!
         * @brief Get the fixed-width C status code.
         * @return The QZIP_OK, QZIP_EOF or QZIP_E* value.
         */
        qzip_status_t code() const noexcept
        {
            return code_;
        }

        /*!
         * @brief Borrow the complete diagnostic structure.
         * @return A const reference valid for this Status object's lifetime.
         */
        const qzip_error_t &error() const noexcept
        {
            return error_;
        }

        /*!
         * @brief Borrow diagnostic text, falling back to a generic status description.
         * @return A text view valid while this Status object remains alive and unchanged.
         */
        std::string_view message() const noexcept
        {
            return error_.message[0] ? error_.message : qzip_status_string(code_);
        }

        /*!
         * @brief Invoke a nonthrowing C-API adapter with initialized diagnostics.
         *
         * @tparam Function Nonthrowing callable type.
         * @param[in] function Callable accepting qzip_error_t* and returning qzip_status_t.
         * @return An owned status/diagnostic value.
         * @note The callable must not throw because this adapter is noexcept.
         */
        template <typename Function>
        static Status Call(Function &&function) noexcept
        {
            Status result;
            result.code_ = function(&result.error_);
            return result;
        }

    private:
        /** @brief Fixed-width operation result. */
        qzip_status_t code_ = QZIP_OK;
        /** @brief Owned diagnostics with the same lifetime as this status. */
        qzip_error_t error_{};
    };

    /*!
     * @brief Value builder for the C compression options and resource limits.
     * @note This value borrows model/reference handles. Context/file creation retains them; keep them alive until then.
     */
    class Options {
    public:
        /*!
         * @brief Initialize the default C compression options and limits.
         */
        Options() noexcept
        {
            qzip_option_init(&value_, sizeof(value_));
        }

        /*!
         * @brief Access the underlying C options value.
         * @return A borrowed reference valid for this Options object's lifetime.
         */
        qzip_option_t &get() noexcept
        {
            return value_;
        }

        /*!
         * @brief Access the underlying C options value.
         * @return A borrowed reference valid for this Options object's lifetime.
         */
        const qzip_option_t &get() const noexcept
        {
            return value_;
        }

    private:
        /** @brief C options value; referenced resources are borrowed. */
        qzip_option_t value_{};
    };

    namespace internal {
        /*!
         * @brief Internal move-only owner of one opaque C SDK handle.
         * @tparam T Opaque C resource type.
         * @tparam Destroy Nonthrowing destroy/release function accepting a null handle.
         * @note Destroy consumes the handle. Derived public wrappers inherit get() and explicit bool conversion.
         */
        template <typename T, void (*Destroy)(T *)>
        class Handle {
        public:
            /*!
             * @brief Create an empty handle owner.
             */
            Handle() noexcept = default;

            /*!
             * @brief Destroy the currently owned resource, if any.
             */
            ~Handle()
            {
                Destroy(value_);
            }

            /*!
             * @brief Disable copying an owning handle.
             * @note Move the wrapper to transfer ownership.
             */
            Handle(const Handle &) = delete;

            /*!
             * @brief Disable copy assignment of an owning handle.
             * @note Move the wrapper to transfer ownership.
             */
            Handle &operator=(const Handle &) = delete;

            /*!
             * @brief Transfer ownership from another wrapper.
             *
             * @param[in,out] other Source wrapper; becomes empty.
             */
            Handle(Handle &&other) noexcept : value_(std::exchange(other.value_, nullptr))
            {
            }

            /*!
             * @brief Release the prior resource and transfer ownership from another wrapper.
             *
             * @param[in,out] other Source wrapper; becomes empty unless this is self-assignment.
             * @return A reference to this wrapper.
             */
            Handle &operator=(Handle &&other) noexcept
            {
                if (this != &other) {
                    Destroy(value_);
                    value_ = std::exchange(other.value_, nullptr);
                }
                return *this;
            }

            /*!
             * @brief Borrow the underlying opaque C handle.
             * @return The raw handle, or nullptr for an empty wrapper.
             * @note Do not destroy or release this borrowed handle independently of the owner.
             */
            T *get() const noexcept
            {
                return value_;
            }

            /*!
             * @brief Test whether the wrapper currently owns a handle.
             * @return True when get() is not nullptr.
             */
            explicit operator bool() const noexcept
            {
                return value_ != nullptr;
            }

        protected:
            /*!
             * @brief Release the current resource and prepare for a C output parameter.
             * @return Address of the now-null owned handle.
             * @note A failed subsequent factory call leaves this wrapper empty.
             */
            T **Prepare() noexcept
            {
                Destroy(value_);
                value_ = nullptr;
                return &value_;
            }

            /*!
             * @brief Transfer the raw handle out without destroying it.
             * @return The previously owned handle; this wrapper becomes empty.
             * @note The recipient must destroy or otherwise consume the returned handle.
             */
            T *Release() noexcept
            {
                return std::exchange(value_, nullptr);
            }

        private:
            /** @brief Sole owned handle, or nullptr. */
            T *value_ = nullptr;
        };
    } // namespace internal

    /*!
     * @brief Move-only owner of a reusable FASTQ record batch.
     * @note Append copies records; Get borrows fields. Mutations invalidate views. Destruction releases storage.
     */
    class Cache : public internal::Handle<qzip_cache_t, qzip_cache_destroy> {
    public:
        /*!
         * @brief Replace this owner with an empty reusable record cache.
         *
         * @param[in] options Validation options and limits, or nullptr for defaults.
         * @return Operation status.
         * @note Releases the prior cache before creation; failure leaves this wrapper empty.
         */
        Status Create(const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_cache_create(options, out, error);
            });
        }

        /*!
         * @brief Validate and copy a complete FASTQ record into the cache.
         *
         * @param[in] record Borrowed record fields, copied according to cache fidelity.
         * @return Operation status.
         * @note Reacquire borrowed views after mutation.
         */
        Status Append(const qzip_record_t &record) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_cache_append(get(), &record, error);
            });
        }

        /*!
         * @brief Borrow a record view at a zero-based index.
         *
         * @param[in] index Record index less than size().
         * @param[out] record Required destination for the borrowed record.
         * @return Operation status.
         * @note Views must be consumed before Append, reserve via C API, Clear or destruction.
         */
        Status Get(uint64_t index, qzip_record_t *record) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_cache_get(get(), index, record, error);
            });
        }

        /*!
         * @brief Get the record count.
         * @return The current count, or zero for an empty wrapper.
         */
        uint64_t size() const noexcept
        {
            return qzip_cache_count(get());
        }

        /*!
         * @brief Get the decoded FASTQ byte count, including LF endings.
         * @return The byte count, or zero for an empty wrapper.
         */
        uint64_t bytes() const noexcept
        {
            return qzip_cache_bytes(get());
        }

        /*!
         * @brief Serialize a nonempty FASTQ batch as one gzip member or query the required capacity.
         * @param[out] buffer Caller-owned storage separate from the cache, or nullptr to query an upper bound.
         * @param[in] capacity Writable bytes in @p buffer.
         * @param[out] size Upper bound on query or QZIP_ELIMIT, actual member size after compression.
         * @return Operation status, including QZIP_ELIMIT for insufficient capacity.
         */
        Status Gzip(void *buffer, size_t capacity, size_t *size) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_cache_gzip(get(), buffer, capacity, size, error);
            });
        }

        /*!
         * @brief Empty the cache while retaining storage for reuse.
         * @note Invalidates borrowed views; an empty wrapper is harmless.
         */
        void Clear() noexcept
        {
            qzip_cache_clear(get());
        }
    };

    /*!
     * @brief Move-only owner of an independent compressed block.
     * @note The block owns its bytes independently of contexts/caches. Repeated compression reuses its storage.
     */
    class Block : public internal::Handle<qzip_block_t, qzip_block_destroy> {
    public:
        /*!
         * @brief Create an empty reusable block, releasing any prior storage.
         * @return Operation status. Failure leaves this wrapper empty.
         */
        Status Create() noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_block_create(out, error);
            });
        }

        /*!
         * @brief Reserve storage without changing the encoded contents.
         * @param[in] capacity Minimum bytes for the DATA header and payload together.
         * @return Operation status.
         * @note Growing the buffer invalidates borrowed views.
         */
        Status Reserve(size_t capacity) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_reserve(get(), capacity, error);
            });
        }

        /*!
         * @brief Discard the encoded contents and invalidate borrowed views while retaining capacity.
         */
        void Clear() noexcept
        {
            qzip_block_clear(get());
        }

        /*!
         * @brief Check framing and copy a serialized single-block Qzip archive into this owner.
         *
         * @param[in] data Borrowed frame bytes.
         * @param[in] size Exact frame size in bytes.
         * @param[in] limits Resource limits, or nullptr for defaults.
         * @return Operation status.
         * @note Requires a created block. Failure preserves its prior contents.
         *     Verify or decompress the block to check its payload.
         */
        Status Parse(const void *data, size_t size, const qzip_option_t *limits = nullptr) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_parse(data, size, limits, get(), error);
            });
        }

        /*!
         * @brief Serialize the block into caller-owned bytes or query its frame size.
         *
         * @param[out] data Destination buffer, or nullptr to query size.
         * @param[in] capacity Buffer capacity in bytes; ignored for a query.
         * @param[out] size Required destination for the exact frame size.
         * @return Operation status; QZIP_ELIMIT if capacity is insufficient.
         */
        Status Export(void *data, size_t capacity, size_t *size) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_export(get(), data, capacity, size, error);
            });
        }

        /*!
         * @brief Copy block metadata into an initialized destination.
         *
         * @param[out] info Metadata initialized with qzip_block_info_init.
         * @return Operation status.
         */
        Status Info(qzip_block_info_t *info) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_get_info(get(), info, error);
            });
        }

        /*!
         * @brief Borrow the compressed payload of one field stream.
         * @param[in] stream One of QZIP_STREAM_NAME, QZIP_STREAM_SEQUENCE or QZIP_STREAM_QUALITY.
         * @param[out] data Read-only bytes valid until the block is modified or destroyed.
         * @param[out] size Payload length in bytes, excluding the DATA header.
         * @return Operation status.
         */
        Status GetStream(uint32_t stream, const uint8_t **data, size_t *size) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_get_stream(get(), stream, data, size, error);
            });
        }
    };

    /*!
     * @brief Move-only owner of a synchronous, reusable codec context.
     * @note Mutable contexts require caller synchronization; operations run on the calling thread.
     */
    class Context : public internal::Handle<qzip_ctx_t, qzip_ctx_destroy> {
    public:
        /*!
         * @brief Replace this owner with a reusable codec context.
         *
         * @param[in] options Configuration/resources, or nullptr for defaults.
         * @return Operation status.
         * @note Releases the prior context before creation; supplied resources are retained.
         */
        Status Create(const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_ctx_create(options, out, error);
            });
        }

        /*!
         * @brief Release codec workspace while preserving configuration and resources.
         * @return Operation status.
         */
        Status Reset() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_ctx_reset(get(), error);
            });
        }

        /*!
         * @brief Compress a nonempty record cache into an owned block.
         *
         * @param[in,out] input Writable cache consumed by encoding. Clear and refill before reuse.
         * @param[out] output Required, already-created output block.
         * @return Operation status.
         * @note Reuses the output block and its payload capacity. Failure preserves the prior contents.
         */
        Status Compress(Cache &input, Block *output) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_compress(get(), input.get(), output ? output->get() : nullptr, error);
            });
        }

        /*!
         * @brief Decode a compressed block directly into an existing cache and verify its contents.
         *
         * @param[in] input Source compressed block.
         * @param[in,out] output Required, already-created destination cache.
         * @return Operation status.
         * @note Borrowed views of @p output expire on entry. Failure clears the records while retaining capacity.
         */
        Status Decompress(const Block &input, Cache *output) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_decompress(get(), input.get(), output ? output->get() : nullptr, error);
            });
        }

        /*!
         * @brief Check block structure and requested integrity levels.
         *
         * @param[in] input Source compressed block.
         * @param[in,out] cache Created cache required for QZIP_VERIFY_DECODED, otherwise untouched and may be nullptr.
         * @param[in] flags Nonzero bitwise OR of QZIP_VERIFY_* checks.
         * @param[in,out] report Initialized report accumulating successful checks, or nullptr.
         * @return Operation status.
         * @note QZIP_VERIFY_DECODED invalidates borrowed cache views on entry. Success leaves readable records.
         *     Failure clears the records while retaining capacity.
         * @note Decoded reference blocks require a matching reference retained by this context.
         */
        Status Verify(const Block &input, Cache *cache, uint32_t flags, qzip_verify_report_t *report = nullptr) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_block_verify(get(), input.get(), cache ? cache->get() : nullptr, flags, report, error);
            });
        }
    };

    /*!
     * @brief Move-only raw FASTQ stream for synchronous cache input/output.
     * @note Destruction releases resources; explicit Close reports output flush/close failures.
     */
    class Fastq : public internal::Handle<qzip_fastq_t, qzip_fastq_abort> {
    public:
        /*!
         * @brief Open a FASTQ path, replacing any prior handle.
         * @param[in] path Raw, gzip or bzip2 FASTQ path.
         * @param[in] mode "rb" or "wb"; output is created/truncated.
         * @param[in] options Fidelity, automatic batch target and limits; nullptr selects defaults.
         * @return Operation status.
         */
        Status Open(const char *path, const char *mode, const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_fastq_open(path, mode, options, out, error);
            });
        }

        /*!
         * @brief Open a raw FASTQ transport, replacing any prior handle.
         * @param[in] io Initialized blocking callbacks; copied on successful open.
         * @param[in] mode "rb" or "wb"; no seek callback is required.
         * @param[in] options Fidelity, automatic batch target and limits; nullptr selects defaults.
         * @return Operation status.
         * @note OWN close responsibility transfers only on success; callbacks must not throw.
         */
        Status OpenIO(const qzip_io_t &io, const char *mode, const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_fastq_open_io(&io, mode, options, out, error);
            });
        }

        /*!
         * @brief Read the next complete-record batch into an existing cache.
         * @param[in,out] cache Created destination cache, cleared before reading.
         * @return Operation status; EOF leaves the cache empty; failures may leave a partial batch.
         */
        Status ReadCache(Cache *cache) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_fastq_read_cache(get(), cache ? cache->get() : nullptr, error);
            });
        }

        /*!
         * @brief Write a cache as canonical four-line FASTQ.
         * @param[in] cache Borrowed source batch, unchanged by serialization.
         * @return Operation status.
         */
        Status WriteCache(const Cache &cache) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_fastq_write_cache(get(), cache.get(), error);
            });
        }

        /*!
         * @brief Flush output, close owned transport and empty this wrapper.
         * @return Operation status; the handle is consumed even on failure.
         */
        Status Close() noexcept
        {
            auto file = Release();
            return Status::Call([&](auto error) {
                return qzip_fastq_close(file, error);
            });
        }

        /*!
         * @brief Release the FASTQ handle without reporting final errors.
         */
        void Abort() noexcept
        {
            qzip_fastq_abort(Release());
        }
    };

    /*!
     * @brief Move-only owner of a synchronous QZ file or callback stream.
     * @note Choose one access mode per member. Destruction aborts unfinished output; use Finish/Close to report errors.
     */
    class File : public internal::Handle<qzip_file_t, qzip_abort> {
    public:
        /*!
         * @brief Replace this owner with a QZ path opened for reading or writing.
         *
         * @param[in] path Archive path; write mode creates/truncates it.
         * @param[in] mode Exactly "rb" or "wb".
         * @param[in] options Configuration/resources, or nullptr for defaults.
         * @return Operation status.
         * @note Aborts any previously owned file before opening; failure leaves this wrapper empty.
         */
        Status Open(const char *path, const char *mode, const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_qzip_open(path, mode, options, out, error);
            });
        }

        /*!
         * @brief Replace this owner with a stream over synchronous caller callbacks.
         *
         * @param[in] io Initialized callback descriptor; copied at open.
         * @param[in] mode Exactly "rb" or "wb".
         * @param[in] options Configuration/resources, or nullptr for defaults.
         * @return Operation status.
         * @note OWN close responsibility transfers only on successful open. Aborts the prior file before opening.
         */
        Status OpenIO(const qzip_io_t &io, const char *mode, const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_qzip_open_io(&io, mode, options, out, error);
            });
        }

        /*!
         * @brief Open a QZ archive at the current position of a borrowed binary stream.
         * @param[in] stream Open FILE compatible with the requested mode.
         * @param[in] mode Exactly "rb" or "wb".
         * @param[in] options Codec settings and limits, or nullptr for defaults.
         * @return Operation status.
         * @note Keep @p stream open until Close or Abort. The caller remains responsible for fclose.
         */
        Status OpenFP(FILE *stream, const char *mode, const qzip_option_t *options = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_qzip_open_fp(stream, mode, options, out, error);
            });
        }

        /*!
         * @brief Verify all members of a freshly opened reader through physical EOF.
         * @param[in] flags Nonzero combination of QZIP_VERIFY_* checks.
         * @param[out] report Initialized report receiving totals for this call, or nullptr.
         * @return Operation status. On failure, the report counts the verified prefix.
         * @note Verification consumes the input and leaves the reader open.
         */
        Status Verify(uint32_t flags, qzip_verify_report_t *report = nullptr) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_verify_stream(get(), flags, report, error);
            });
        }

        /*!
         * @brief Read decoded FASTQ bytes from the current member.
         *
         * @param[out] data Destination buffer; nullptr only when capacity is zero.
         * @param[in] capacity Maximum bytes to return.
         * @param[out] count Required transferred-byte count, including progress before an error.
         * @return Operation status; QZIP_EOF at current member end.
         * @note Use NextMember after EOF to continue the archive; selects byte access mode.
         */
        Status Read(void *data, size_t capacity, size_t *count) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_read(get(), data, capacity, count, error);
            });
        }

        /*!
         * @brief Buffer FASTQ bytes for synchronous compression.
         *
         * @param[in] data Borrowed input bytes; nullptr only when size is zero.
         * @param[in] size Number of bytes to accept.
         * @param[out] count Required accepted-byte count, including progress before an error.
         * @return Operation status.
         * @note Input may split records. Selects byte mode; call Finish/Close to observe final output errors.
         */
        Status Write(const void *data, size_t size, size_t *count) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_write(get(), data, size, count, error);
            });
        }

        /*!
         * @brief Borrow the next FASTQ record from the current member.
         *
         * @param[out] record Required destination for borrowed fields.
         * @return Operation status; QZIP_EOF at member end.
         * @note Selects record mode; the view expires on the next read, member advance or close.
         */
        Status ReadRecord(qzip_record_t *record) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_read_record(get(), record, error);
            });
        }

        /*!
         * @brief Copy and buffer a complete FASTQ record.
         *
         * @param[in] record Borrowed input record; fields remain unchanged.
         * @return Operation status.
         * @note Selects record access mode; final success requires Finish/Close.
         */
        Status WriteRecord(const qzip_record_t &record) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_write_record(get(), &record, error);
            });
        }

        /*!
         * @brief Read an owned batch of at most maximum records.
         *
         * @param[in,out] records Required, already-created cache; cleared on a valid read.
         * @param[in] maximum Nonzero maximum record count.
         * @return Operation status; QZIP_EOF when no records remain in the member.
         * @note Selects batch mode. Failure can leave an already-delivered partial batch.
         */
        Status ReadRecords(Cache *records, uint64_t maximum) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_read_records(get(), records ? records->get() : nullptr, maximum, error);
            });
        }

        /*!
         * @brief Copy and buffer a record batch.
         *
         * @param[in,out] records Each nonempty batch is consumed on success or failure.
         * @return Operation status.
         * @note Selects batch mode; failure can follow partial acceptance. Finish/Close reports final errors.
         */
        Status WriteRecords(Cache &records) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_write_records(get(), records.get(), error);
            });
        }

        /*!
         * @brief Read a compressed block without decoding its records.
         *
         * @param[out] block Required, already-created destination block.
         * @return Operation status; QZIP_EOF at member end.
         * @note Checks framing and limits only. EOF and failures leave the destination empty with capacity retained.
         *     Use Context::Verify or Context::Decompress to check payload integrity.
         */
        Status ReadBlock(Block *block) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_read_block(get(), block ? block->get() : nullptr, error);
            });
        }

        /*!
         * @brief Write a precompressed block without re-encoding its records.
         *
         * @param[in] block Borrowed compressed block compatible with the member codec/reference.
         * @return Operation status.
         * @note Checks structure and member compatibility. Verify externally supplied blocks first.
         *     Payload checksums are copied unchanged. Final success requires Finish/Close.
         */
        Status WriteBlock(const Block &block) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_write_block(get(), block.get(), error);
            });
        }

        /*!
         * @brief Copy metadata for the current member.
         *
         * @param[out] info Destination initialized with qzip_member_info_init.
         * @return Operation status.
         */
        Status MemberInfo(qzip_member_info_t *info) const noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_get_member_info(get(), info, error);
            });
        }

        /*!
         * @brief Scan a member from its start through END and check its framing and totals.
         * @return Operation status.
         * @note Skips payload checksums and decoding. Use NextMember to advance after success.
         */
        Status ScanMember() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_scan_member(get(), error);
            });
        }

        /*!
         * @brief Advance a reader after consuming its current member.
         * @return Operation status; QZIP_EOF at archive end.
         * @note Invalidates borrowed views and resets the access mode. Unread data returns QZIP_ESTATE.
         */
        Status NextMember() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_next_member(get(), error);
            });
        }

        /*!
         * @brief Name the initial empty member or start the next output member.
         *
         * @param[in] name NUL-terminated name containing 1..127 bytes.
         * @return Operation status.
         * @note Subsequent members require EndMember first and share the file codec/reference configuration.
         */
        Status BeginMember(const char *name) noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_begin_member(get(), name, error);
            });
        }

        /*!
         * @brief Finalize and flush the active output member.
         * @return Operation status.
         * @note Incomplete byte-stream records return QZIP_ETRUNCATED.
         */
        Status EndMember() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_end_member(get(), error);
            });
        }

        /*!
         * @brief Compress complete buffered records and flush transport output.
         * @return Operation status.
         * @note An incomplete record may remain buffered; this does not finalize member headers.
         */
        Status Flush() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_flush(get(), error);
            });
        }

        /*!
         * @brief Finalize and flush output while retaining the handle.
         * @return Operation status.
         * @note Idempotent; further writes are rejected after success. Readers return success without checking unread
         *     data.
         */
        Status Finish() noexcept
        {
            return Status::Call([&](auto error) {
                return qzip_finish(get(), error);
            });
        }

        /*!
         * @brief Finalize output, close owned I/O and empty this wrapper.
         * @return Operation status.
         * @note Consumes the handle even on failure; returned diagnostics survive resource destruction.
         */
        Status Close() noexcept
        {
            auto file = Release();
            return Status::Call([&](auto error) {
                return qzip_close(file, error);
            });
        }

        /*!
         * @brief Release the file without completing unfinished output.
         * @note Empties this wrapper. Does not remove an incomplete output path or report finalization errors.
         */
        void Abort() noexcept
        {
            qzip_abort(Release());
        }
    };

    /*!
     * @brief Move-only owner of one retained immutable reference-index handle.
     * @note Immutable resources can be shared by independent contexts while references remain alive.
     */
    class Reference : public internal::Handle<qzip_refer_t, qzip_refer_release> {
    public:
        /*!
         * @brief Replace this owner with one retained immutable reference index.
         *
         * @param[in] prefix Index path prefix, excluding file suffixes.
         * @param[in] usage QZIP_REFER_DECODE or QZIP_REFER_ENCODE.
         * @param[in] limits Workspace limits, or nullptr for defaults.
         * @return Operation status.
         * @note Releases the prior reference before loading; failure leaves this wrapper empty.
         */
        Status Load(const char *prefix, uint32_t usage, const qzip_option_t *limits = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_refer_load(prefix, usage, limits, out, error);
            });
        }
    };

    /*!
     * @brief Move-only owner of one retained immutable quality-model handle.
     * @note Only encoding requires the fitted model; the decoder uses metadata stored in each block.
     */
    class Model : public internal::Handle<qzip_model_t, qzip_model_release> {
    public:
        /*!
         * @brief Replace this owner with one retained immutable quality model.
         *
         * @param[in] path Model text path, or nullptr for the embedded universal model.
         * @return Operation status.
         * @note Releases the prior model before loading; failure leaves this wrapper empty.
         */
        Status Load(const char *path = nullptr) noexcept
        {
            auto out = Prepare();
            return Status::Call([&](auto error) {
                return qzip_model_load(path, out, error);
            });
        }
    };
} // namespace qzip
#endif
