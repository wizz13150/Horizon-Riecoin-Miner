#pragma once
#ifdef _WIN32
#include <windows.h>
#else
#include <cstdint>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
using BYTE=unsigned char;
using WORD=unsigned short;
using HANDLE=pthread_t;
using ULONGLONG=unsigned long long;
using ULONG64=ULONGLONG;
inline HANDLE GetCurrentThread(){return pthread_self();}
inline unsigned GetCurrentProcessId(){return unsigned(getpid());}
inline unsigned GetCurrentThreadId(){return unsigned(syscall(SYS_gettid));}
inline ULONGLONG GetTickCount64(){timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return ULONGLONG(t.tv_sec)*1000+t.tv_nsec/1000000;}
inline bool QueryThreadCycleTime(HANDLE,ULONGLONG*){return false;}
#endif
