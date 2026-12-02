#include "duckdb_cpp_extension.hpp"

#include "arrow_scan_ipc.hpp"
#include "arrow_to_ipc.hpp"

DUCKDB_CPP_EXTENSION_ENTRYPOINT(duckdb::cxx::Extension &extension,
                                duckdb::cxx::Context &context) {
  auto &factory = context.GetFactory();
  duckdb_arrow::RegisterToArrowIPC(extension, factory);
  duckdb_arrow::RegisterArrowIPCScan(extension, factory);
}
