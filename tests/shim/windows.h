// Host-side test shim: just enough of <windows.h> to compile the portable
// parts of the FakeGPS driver on a non-Windows machine.  NOT for production.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <cerrno>
#include <chrono>
#include <mutex>
#include <shared_mutex>

typedef uint32_t ULONG;
typedef uint32_t DWORD;
typedef int32_t  LONG;
typedef uint64_t ULONGLONG;
typedef int      BOOL;
typedef double   DOUBLE;
typedef uint8_t  BYTE;
typedef wchar_t  WCHAR;
typedef void*    PVOID;
typedef int32_t  NTSTATUS;
#define TRUE 1
#define FALSE 0

#define _In_
#define _Out_
#define _Inout_
#define _Out_opt_
#define _Outptr_
#define UNREFERENCED_PARAMETER(p) ((void)(p))
#define FIELD_OFFSET(type, field) (offsetof(type, field))

#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#define STATUS_SUCCESS               ((NTSTATUS)0x00000000)
#define STATUS_PENDING               ((NTSTATUS)0x00000103)
#define STATUS_NO_MORE_ENTRIES       ((NTSTATUS)0x8000001A)
#define STATUS_DEVICE_BUSY           ((NTSTATUS)0x80000011)
#define STATUS_UNSUCCESSFUL          ((NTSTATUS)0xC0000001)
#define STATUS_NOT_IMPLEMENTED       ((NTSTATUS)0xC0000002)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010)
#define STATUS_INVALID_PARAMETER     ((NTSTATUS)0xC000000D)
#define STATUS_BUFFER_TOO_SMALL      ((NTSTATUS)0xC0000023)
#define STATUS_REVISION_MISMATCH     ((NTSTATUS)0xC0000059)
#define STATUS_CANCELLED             ((NTSTATUS)0xC0000120)
#define STATUS_INVALID_DEVICE_STATE  ((NTSTATUS)0xC0000184)
#define STATUS_NOT_FOUND             ((NTSTATUS)0xC0000225)

struct FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; };
union ULARGE_INTEGER
{
    struct { DWORD LowPart; DWORD HighPart; };
    ULONGLONG QuadPart;
};

inline void GetSystemTimePreciseAsFileTime(FILETIME* ft)
{
    using namespace std::chrono;
    // FILETIME epoch is 1601-01-01; unix epoch offset in 100 ns units.
    const uint64_t unix100ns = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count() / 100;
    const uint64_t v = unix100ns + 116444736000000000ULL;
    ft->dwLowDateTime = static_cast<DWORD>(v & 0xFFFFFFFFULL);
    ft->dwHighDateTime = static_cast<DWORD>(v >> 32);
}

// CRITICAL_SECTION is re-entrant on Windows.
struct CRITICAL_SECTION { std::recursive_mutex* m; };
inline void InitializeCriticalSection(CRITICAL_SECTION* cs) { cs->m = new std::recursive_mutex(); }
inline void DeleteCriticalSection(CRITICAL_SECTION* cs) { delete cs->m; cs->m = nullptr; }
inline void EnterCriticalSection(CRITICAL_SECTION* cs) { cs->m->lock(); }
inline void LeaveCriticalSection(CRITICAL_SECTION* cs) { cs->m->unlock(); }

struct SRWLOCK { std::shared_mutex m; };
#define SRWLOCK_INIT SRWLOCK{}
inline void AcquireSRWLockExclusive(SRWLOCK* l) { l->m.lock(); }
inline void ReleaseSRWLockExclusive(SRWLOCK* l) { l->m.unlock(); }
inline void AcquireSRWLockShared(SRWLOCK* l) { l->m.lock_shared(); }
inline void ReleaseSRWLockShared(SRWLOCK* l) { l->m.unlock_shared(); }

inline int memcpy_s(void* dst, size_t dstSize, const void* src, size_t count)
{
    if (count > dstSize) { return ERANGE; }
    std::memcpy(dst, src, count);
    return 0;
}
