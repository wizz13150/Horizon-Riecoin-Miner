// Claude, RC8, 10 December 2026: Linux build of the R256 GPU engine.
// Minimal POSIX realisation of the few Win32 calls the engine's host code uses (sequential file I/O,
// atomic rename, monotonic clock). This directory is put on the include path ONLY when the target is
// not Windows (see CMakeLists.txt); the Windows build never sees this file and is unchanged.
#pragma once
#ifdef _WIN32
#error linux-compat/windows.h must never be on a Windows include path
#endif
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

typedef int BOOL;
typedef std::uint32_t DWORD;
typedef void* HANDLE;
typedef void* LPVOID;
#define INVALID_HANDLE_VALUE (reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(-1)))
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 0x00000001u
#define CREATE_NEW 1u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define MOVEFILE_REPLACE_EXISTING 0x00000001u
#define MOVEFILE_WRITE_THROUGH 0x00000008u

union LARGE_INTEGER { long long QuadPart; };

inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000LL; return 1; }
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* t) {
  timespec ts{};
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  t->QuadPart = static_cast<long long>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  return 1;
}
inline DWORD GetLastError() { return static_cast<DWORD>(errno); }
inline DWORD GetCurrentThreadId() { return static_cast<DWORD>(::syscall(SYS_gettid)); }

namespace claude_linux_compat {
inline int fd_of(HANDLE h) { return static_cast<int>(reinterpret_cast<std::intptr_t>(h)); }
inline std::string narrow(const wchar_t* w) {  // UTF-32 wchar_t -> UTF-8
  std::string s;
  for (; *w; ++w) {
    const std::uint32_t c = static_cast<std::uint32_t>(*w);
    if (c < 0x80u) s += static_cast<char>(c);
    else if (c < 0x800u) { s += static_cast<char>(0xC0u | (c >> 6)); s += static_cast<char>(0x80u | (c & 0x3Fu)); }
    else if (c < 0x10000u) { s += static_cast<char>(0xE0u | (c >> 12)); s += static_cast<char>(0x80u | ((c >> 6) & 0x3Fu)); s += static_cast<char>(0x80u | (c & 0x3Fu)); }
    else { s += static_cast<char>(0xF0u | (c >> 18)); s += static_cast<char>(0x80u | ((c >> 12) & 0x3Fu)); s += static_cast<char>(0x80u | ((c >> 6) & 0x3Fu)); s += static_cast<char>(0x80u | (c & 0x3Fu)); }
  }
  return s;
}
}  // namespace claude_linux_compat

inline HANDLE CreateFileA(const char* path, DWORD access, DWORD, void*, DWORD disposition, DWORD, void*) {
  int flags = (access & GENERIC_WRITE) ? O_WRONLY : O_RDONLY;
  if (disposition == CREATE_NEW) flags |= O_CREAT | O_EXCL;
  else if (disposition == CREATE_ALWAYS) flags |= O_CREAT | O_TRUNC;
  else if (disposition != OPEN_EXISTING) { errno = EINVAL; return INVALID_HANDLE_VALUE; }
  const int fd = ::open(path, flags | O_CLOEXEC, 0644);
  return fd < 0 ? INVALID_HANDLE_VALUE : reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(fd));
}
inline HANDLE CreateFileW(const wchar_t* path, DWORD access, DWORD share, void* sa, DWORD disposition, DWORD attributes, void* tmpl) {
  return CreateFileA(claude_linux_compat::narrow(path).c_str(), access, share, sa, disposition, attributes, tmpl);
}
inline BOOL ReadFile(HANDLE h, void* buffer, DWORD bytes, DWORD* done, void*) {
  const ssize_t r = ::read(claude_linux_compat::fd_of(h), buffer, bytes);
  if (r < 0) return 0;
  if (done) *done = static_cast<DWORD>(r);
  return 1;
}
inline BOOL WriteFile(HANDLE h, const void* buffer, DWORD bytes, DWORD* done, void*) {
  const ssize_t r = ::write(claude_linux_compat::fd_of(h), buffer, bytes);
  if (r < 0) return 0;
  if (done) *done = static_cast<DWORD>(r);
  return 1;
}
inline BOOL FlushFileBuffers(HANDLE h) { return ::fsync(claude_linux_compat::fd_of(h)) == 0; }
inline BOOL CloseHandle(HANDLE h) { return ::close(claude_linux_compat::fd_of(h)) == 0; }
inline BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD flags) {
  const std::string a = claude_linux_compat::narrow(from), b = claude_linux_compat::narrow(to);
  if (!(flags & MOVEFILE_REPLACE_EXISTING) && ::access(b.c_str(), F_OK) == 0) { errno = EEXIST; return 0; }
  return ::rename(a.c_str(), b.c_str()) == 0;
}
