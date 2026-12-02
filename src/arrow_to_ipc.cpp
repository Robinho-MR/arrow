#include "arrow_to_ipc.hpp"

#include "arrow/array/array_dict.h"
#include "arrow/array/array_nested.h"
#include "arrow/array/builder_primitive.h"
#include "arrow/buffer.h"
#include "arrow/c/bridge.h"
#include "arrow/io/memory.h"
#include "arrow/ipc/options.h"
#include "arrow/ipc/reader.h"
#include "arrow/ipc/type_fwd.h"
#include "arrow/ipc/writer.h"
#include "arrow/record_batch.h"
#include "arrow/result.h"
#include "arrow/status.h"
#include "arrow/type_fwd.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace duckdb_arrow {

using namespace duckdb::cxx;

namespace {

//! The number of vectors per record batch
constexpr idx_t DEFAULT_CHUNK_SIZE = 120;

struct ToIpcBindData {
  std::shared_ptr<arrow::Schema> schema;
  std::vector<std::string> names;
  std::vector<LogicalType> types;
};

struct ToIpcGlobalState {
  std::atomic<bool> sent_schema{false};
};

struct ToIpcLocalState {
  std::unique_ptr<ArrowExporter> exporter;
  bool checked_schema = false;
};

template <class T> T ValueOrThrow(arrow::Result<T> result, const char *what) {
  if (!result.ok()) {
    throw InvalidInputException(std::string(what) + ": " +
                                result.status().ToString());
  }
  return std::move(result).ValueUnsafe();
}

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

void ToIpcBind(TableFunction::BindInput &input) {
  auto bind = std::make_unique<ToIpcBindData>();
  for (idx_t i = 0; i < input.GetInputColumnCount(); i++) {
    bind->names.push_back(input.GetInputColumnName(i));
    bind->types.push_back(input.GetInputColumnType(i));
  }

  // The Arrow schema of the table
  ArrowExporter exporter(input.GetContext(), bind->types, bind->names);
  ArrowStructGuard<ArrowSchema> schema;
  exporter.GetSchema(schema.value);
  // ImportSchema takes the schema over, also when it fails
  auto imported = arrow::ImportSchema(&schema.value);
  bind->schema =
      ValueOrThrow(std::move(imported), "Could not import the Arrow schema");

  auto &factory = input.GetContext().GetFactory();
  input.AddResultColumn("ipc", factory.ParseType("BLOB"));
  input.AddResultColumn("header", factory.ParseType("BOOLEAN"));
  input.SetBindData<ToIpcBindData>(std::move(*bind));
}

void ToIpcInitGlobal(Operator::InitGlobalInput &input) {
  input.SetGlobalState<ToIpcGlobalState>();
}

void ToIpcInitLocal(Operator::InitLocalInput &input) {
  input.SetLocalState<ToIpcLocalState>();
}

//! Writes one IPC message as a row of the output chunk
void WriteMessage(DataChunk &output, idx_t row, const arrow::Buffer &message,
                  bool header) {
  auto ipc = output.GetVector(0);
  ipc.AssignString(
      row, std::string_view(reinterpret_cast<const char *>(message.data()),
                            static_cast<size_t>(message.size())));
  output.GetVector(1).GetDataMutable<bool>()[row] = header;
}

//! Serializes every array the exporter completed, one row each
idx_t WriteArrays(ArrowExporter &exporter, const ToIpcBindData &bind,
                  DataChunk &output) {
  idx_t rows = 0;
  while (true) {
    ArrowStructGuard<ArrowArray> array;
    if (!exporter.NextArray(array.value)) {
      break;
    }
    // ImportRecordBatch takes the array over, also when it fails
    auto record_batch =
        ValueOrThrow(arrow::ImportRecordBatch(&array.value, bind.schema),
                     "Could not import the Arrow record batch");
    auto message = ValueOrThrow(
        arrow::ipc::SerializeRecordBatch(
            *record_batch, arrow::ipc::IpcWriteOptions::Defaults()),
        "Could not serialize the Arrow record batch");
    WriteMessage(output, rows++, *message, false);
  }
  return rows;
}

void ToIpcExec(Operator::ExecInput &input) {
  auto &bind = input.GetBindData<ToIpcBindData>();
  auto &global = input.GetGlobalState<ToIpcGlobalState>();
  auto &local = input.GetLocalState<ToIpcLocalState>();
  auto output = input.GetOutputChunk();

  // The first thread to get here sends the schema, the others only send record
  // batches
  if (!local.checked_schema) {
    local.checked_schema = true;
    if (!global.sent_schema.exchange(true)) {
      auto message = ValueOrThrow(arrow::ipc::SerializeSchema(*bind.schema),
                                  "Could not serialize the schema");
      WriteMessage(output, 0, *message, true);
      output.GetVector(0).SetSize(1);
      // The input chunk is not processed yet
      input.SetResult(Operator::Result::HAVE_MORE_OUTPUT);
      return;
    }
  }

  if (!local.exporter) {
    local.exporter = std::make_unique<ArrowExporter>(
        input.GetContext(), bind.types, bind.names,
        DEFAULT_CHUNK_SIZE * output.GetCapacity());
  }
  local.exporter->Append(input.GetInputChunk());
  output.GetVector(0).SetSize(WriteArrays(*local.exporter, bind, output));
}

void ToIpcFinalize(Operator::FinalizeInput &input) {
  auto &bind = input.GetBindData<ToIpcBindData>();
  auto &local = input.GetLocalState<ToIpcLocalState>();
  auto output = input.GetOutputChunk();
  if (!local.exporter) {
    return;
  }
  local.exporter->Flush();
  output.GetVector(0).SetSize(WriteArrays(*local.exporter, bind, output));
}

} // namespace

void RegisterToArrowIPC(Extension &extension, Factory &factory) {
  auto op = Operator::Create(factory);
  op.SetInitGlobalCallback(ToIpcInitGlobal)
      .SetInitLocalCallback(ToIpcInitLocal)
      .SetExecCallback(ToIpcExec)
      .SetFinalizeCallback(ToIpcFinalize);

  auto function = TableFunction::Create(factory);
  function.SetName("to_arrow_ipc");
  function.SetBindCallback(ToIpcBind);
  function.SetOperator(op, TableFunction::OperatorInput::TABLE);
  extension.Register(function);
}

} // namespace duckdb_arrow
