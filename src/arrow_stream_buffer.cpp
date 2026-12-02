#include "arrow_stream_buffer.hpp"

/// Based on
/// https://github.com/duckdb/duckdb-wasm/blob/0ad10e7db4ef4025f5f4120be37addc4ebe29618/lib/src/arrow_stream_buffer.cc
namespace duckdb_arrow {

arrow::Status
ArrowIPCStreamBuffer::OnSchemaDecoded(std::shared_ptr<arrow::Schema> schema) {
  schema_ = std::move(schema);
  return arrow::Status::OK();
}

arrow::Status ArrowIPCStreamBuffer::OnRecordBatchDecoded(
    std::shared_ptr<arrow::RecordBatch> record_batch) {
  batches_.push_back(std::move(record_batch));
  return arrow::Status::OK();
}

arrow::Status ArrowIPCStreamBuffer::OnEOS() {
  is_eos_ = true;
  return arrow::Status::OK();
}

} // namespace duckdb_arrow
