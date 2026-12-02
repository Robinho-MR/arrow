#include "arrow_scan_ipc.hpp"

#include "arrow_stream_buffer.hpp"

#include "arrow/c/bridge.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace duckdb_arrow {

using namespace duckdb::cxx;

namespace {

//! Owns an exported Arrow schema or array until it is handed over
template <class T> struct ArrowStructGuard {
  T value{};

  ArrowStructGuard() { value.release = nullptr; }
  ~ArrowStructGuard() {
    if (value.release) {
      value.release(&value);
    }
  }
  ArrowStructGuard(const ArrowStructGuard &) = delete;
  ArrowStructGuard &operator=(const ArrowStructGuard &) = delete;
};

struct ScanBindData {
  std::shared_ptr<BufferingArrowIPCStreamDecoder> decoder;
  std::shared_ptr<arrow::Schema> schema;
  std::vector<std::shared_ptr<arrow::RecordBatch>> batches;
};

struct ScanGlobalState {
  std::atomic<idx_t> next_batch{0};
};

struct ScanLocalState {
  std::unique_ptr<ArrowImporter> importer;
  //! Whether the importer holds an array that is not drained yet
  bool pending = false;
  //! The chunk the output chunk references, kept alive until the next call
  std::unique_ptr<DataChunk> current;
};

void CheckArrow(const arrow::Status &status, const char *what) {
  if (!status.ok()) {
    throw InvalidInputException(std::string(what) + ": " + status.ToString());
  }
}

std::unique_ptr<ArrowImporter>
CreateImporter(Context &context, const ScanBindData &bind, idx_t batch_size) {
  ArrowStructGuard<ArrowSchema> schema;
  CheckArrow(arrow::ExportSchema(*bind.schema, &schema.value),
             "Could not export the Arrow schema");
  return std::make_unique<ArrowImporter>(context, schema.value, batch_size);
}

//! Same naming as the engine's arrow scan: empty names become v<index>,
//! duplicates get a _<n> suffix
std::vector<std::string> ResolveNames(const Schema &resolved) {
  std::vector<std::string> names;
  std::unordered_set<std::string> seen;
  for (idx_t i = 0; i < resolved.GetFieldCount(); i++) {
    std::string name(resolved.GetFieldName(i));
    if (name.empty()) {
      name = "v" + std::to_string(i);
    }
    if (seen.count(name)) {
      auto base = name;
      idx_t repetition = 1;
      while (seen.count(name)) {
        name = base + "_" + std::to_string(repetition++);
      }
    }
    seen.insert(name);
    names.push_back(std::move(name));
  }
  return names;
}

void ScanBind(TableFunction::BindInput &input) {
  auto decoder = std::make_shared<BufferingArrowIPCStreamDecoder>();

  // Decode the buffers of the stream
  auto buffers = input.GetConstantArgument(0);
  if (buffers.IsNull()) {
    throw InvalidInputException(
        "scan_arrow_ipc: the list of buffers cannot be NULL");
  }
  for (idx_t i = 0; i < buffers.GetChildCount(); i++) {
    auto buffer = buffers.GetChild(i);
    if (buffer.IsNull()) {
      throw InvalidInputException("scan_arrow_ipc: a buffer cannot be NULL");
    }
    auto ptr = buffer.GetChild(0).Get<uint64_t>();
    auto size = buffer.GetChild(1).Get<uint64_t>();
    auto status = decoder->Consume(reinterpret_cast<const uint8_t *>(ptr),
                                   static_cast<int64_t>(size));
    if (!status.ok()) {
      throw InvalidInputException("Invalid IPC stream");
    }
  }
  if (!decoder->buffer()->is_eos()) {
    throw InvalidInputException(
        "IPC buffers passed to arrow scan should contain entire stream");
  }

  auto bind = std::make_unique<ScanBindData>();
  bind->decoder = decoder;
  bind->schema = decoder->buffer()->schema();
  bind->batches = decoder->buffer()->batches();

  // Resolve the schema to the result columns
  auto importer = CreateImporter(input.GetContext(), *bind, 0);
  auto resolved = importer->GetSchema();
  auto names = ResolveNames(resolved);
  for (idx_t i = 0; i < resolved.GetFieldCount(); i++) {
    input.AddResultColumn(names[i], resolved.GetFieldType(i));
  }

  idx_t rows = 0;
  for (auto &batch : bind->batches) {
    rows += static_cast<idx_t>(batch->num_rows());
  }
  input.SetCardinality(rows, true);
  input.SetBindData<ScanBindData>(std::move(*bind));
}

void ScanInitGlobal(TableFunction::InitGlobalInput &input) {
  input.SetGlobalState<ScanGlobalState>();
  input.SetMaxThreads(
      std::max<idx_t>(1, input.GetBindData<ScanBindData>().batches.size()));
}

void ScanInitLocal(TableFunction::InitLocalInput &input) {
  input.SetLocalState<ScanLocalState>();
}

void ScanExec(TableFunction::ExecInput &input) {
  auto &bind = input.GetBindData<ScanBindData>();
  auto &global = input.GetGlobalState<ScanGlobalState>();
  auto &local = input.GetLocalState<ScanLocalState>();
  auto output = input.GetOutputChunk();

  if (!local.importer) {
    local.importer =
        CreateImporter(input.GetContext(), bind, output.GetCapacity());
  }
  while (true) {
    if (local.pending) {
      auto chunk = local.importer->NextChunk();
      if (chunk) {
        const auto rows = chunk.GetRowCount();
        for (idx_t col = 0; col < chunk.GetVectorCount(); col++) {
          output.GetVector(col).Reference(chunk.GetVector(col));
        }
        output.GetVector(0).SetSize(rows);
        local.current = std::make_unique<DataChunk>(std::move(chunk));
        return;
      }
      local.pending = false;
    }

    // Claim the next record batch
    auto batch_index = global.next_batch.fetch_add(1);
    if (batch_index >= bind.batches.size()) {
      return;
    }
    ArrowStructGuard<ArrowArray> array;
    CheckArrow(
        arrow::ExportRecordBatch(*bind.batches[batch_index], &array.value),
        "Could not export the Arrow record batch");
    // Every batch is converted on its own: flush releases rows that do not fill
    // a chunk
    local.importer->Append(array.value, true, true);
    local.pending = true;
  }
}

} // namespace

void RegisterArrowIPCScan(Extension &extension, Factory &factory) {
  auto function = TableFunction::Create(factory);
  function.SetName("scan_arrow_ipc");
  function.GetSignature().AddParameter(
      "buffers", factory.ParseType("STRUCT(ptr UBIGINT, size UBIGINT)[]"));
  function.SetBindCallback(ScanBind)
      .SetInitGlobalCallback(ScanInitGlobal)
      .SetInitLocalCallback(ScanInitLocal)
      .SetExecCallback(ScanExec);
  extension.Register(function);
}

} // namespace duckdb_arrow
