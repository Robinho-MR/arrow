#pragma once

#include "arrow/ipc/reader.h"
#include "arrow/record_batch.h"
#include "arrow/result.h"
#include "arrow/status.h"
#include "arrow/type.h"
#include "arrow/type_fwd.h"

#include <memory>
#include <vector>

/// Based on
/// https://github.com/duckdb/duckdb-wasm/blob/0ad10e7db4ef4025f5f4120be37addc4ebe29618/lib/include/duckdb/web/arrow_stream_buffer.h
namespace duckdb_arrow {

//! Collects the schema and record batches of an Arrow IPC stream while it is
//! decoded
struct ArrowIPCStreamBuffer : public arrow::ipc::Listener {
public:
  ArrowIPCStreamBuffer() = default;

  bool is_eos() const { return is_eos_; }
  const std::shared_ptr<arrow::Schema> &schema() const { return schema_; }
  const std::vector<std::shared_ptr<arrow::RecordBatch>> &batches() const {
    return batches_;
  }

protected:
  arrow::Status OnSchemaDecoded(std::shared_ptr<arrow::Schema> schema) override;
  arrow::Status OnRecordBatchDecoded(
      std::shared_ptr<arrow::RecordBatch> record_batch) override;
  arrow::Status OnEOS() override;

private:
  std::shared_ptr<arrow::Schema> schema_;
  std::vector<std::shared_ptr<arrow::RecordBatch>> batches_;
  bool is_eos_ = false;
};

//! An Arrow IPC stream decoder that keeps everything it decodes in a buffer
struct BufferingArrowIPCStreamDecoder : public arrow::ipc::StreamDecoder {
public:
  BufferingArrowIPCStreamDecoder(std::shared_ptr<ArrowIPCStreamBuffer> buffer =
                                     std::make_shared<ArrowIPCStreamBuffer>())
      : arrow::ipc::StreamDecoder(buffer), buffer_(std::move(buffer)) {}

  const std::shared_ptr<ArrowIPCStreamBuffer> &buffer() const {
    return buffer_;
  }

private:
  std::shared_ptr<ArrowIPCStreamBuffer> buffer_;
};

} // namespace duckdb_arrow
