#pragma once

#include "duckdb_cpp.hpp"

namespace duckdb_arrow {

//! Registers scan_arrow_ipc(buffers): scans an Arrow IPC stream held in memory.
//! The argument is a list of (ptr, size) structs pointing at the buffers of the
//! stream, which together hold the entire stream.
void RegisterArrowIPCScan(duckdb::cxx::Extension &extension,
                          duckdb::cxx::Factory &factory);

} // namespace duckdb_arrow
