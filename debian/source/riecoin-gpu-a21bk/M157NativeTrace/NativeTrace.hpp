#pragma once
namespace horizon_native_trace {
// Diagnostic builds only. Caller must own a fresh output directory and the
// existing native work authorization. This interface never grants GPU use.
const char* collection_mode() noexcept; // compiled mode, never inferred from a filename
bool begin(const char* raw_csv);
// Call after the EXISTING actual worker drain, before CUDA/CRT teardown.
// No implicit device synchronization, atexit, DLL detach or process kill.
// A false result rejects the TRACE, not a reinterpretation of miner counters.
bool finish(const char* receipt_json);
}
