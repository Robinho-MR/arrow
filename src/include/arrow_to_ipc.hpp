#pragma once

#include "duckdb_cpp.hpp"

namespace duckdb_arrow {

//! Registers to_arrow_ipc((table)): serializes a table to Arrow IPC. Produces
//! one row per IPC message, holding the message in `ipc` and whether it is the
//! schema message in `header`.
void RegisterToArrowIPC(duckdb::cxx::Extension &extension,
                        duckdb::cxx::Factory &factory);

} // namespace duckdb_arrow
