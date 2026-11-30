/*++

Module Name:

    PositionState.cpp

Abstract:

    See PositionState.h.

Environment:

    Windows User-Mode Driver Framework

--*/

#include "precomp.h"
#include "Trace.h"
#include "Defaults.h"
#include "PositionValidation.h"
#include "PositionState.h"

#include "PositionState.tmh"


namespace
{
    class CExclusiveLock
    {
    public:
        explicit CExclusiveLock(SRWLOCK* Lock) : _Lock(Lock) { AcquireSRWLockExclusive(_Lock); }
        ~CExclusiveLock() { ReleaseSRWLockExclusive(_Lock); }
        CExclusiveLock(const CExclusiveLock&) = delete;
        CExclusiveLock& operator=(const CExclusiveLock&) = delete;
    private:
        SRWLOCK* _Lock;
    };

    class CSharedLock
    {
    public:
        explicit CSharedLock(SRWLOCK* Lock) : _Lock(Lock) { AcquireSRWLockShared(_Lock); }
        ~CSharedLock() { ReleaseSRWLockShared(_Lock); }
        CSharedLock(const CSharedLock&) = delete;
        CSharedLock& operator=(const CSharedLock&) = delete;
    private:
        SRWLOCK* _Lock;
    };

    NTSTATUS StatusFromCheck(FakeGps::PositionCheck check)
    {
        switch (check)
        {
        case FakeGps::PositionCheck::Ok:
            return STATUS_SUCCESS;
        case FakeGps::PositionCheck::BadSizeOrVersion:
            return STATUS_REVISION_MISMATCH;
        default:
            return STATUS_INVALID_PARAMETER;
        }
    }
}

ULONGLONG
CurrentUtcFileTime100ns()
{
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);

    ULARGE_INTEGER value;
    value.LowPart = ft.dwLowDateTime;
    value.HighPart = ft.dwHighDateTime;
    return value.QuadPart;
}

NTSTATUS
CPositionState::SetPosition(
    _In_ const FAKEGPS_POSITION_V1& position,
    _Out_opt_ ULONGLONG* Sequence
)
{
    // Validate outside the lock; the lock only guards the stored data.
    FAKEGPS_POSITION_V1 normalized = {};
    const FakeGps::PositionCheck check = FakeGps::ValidateAndNormalize(position, &normalized);
    if (check != FakeGps::PositionCheck::Ok)
    {
        const NTSTATUS rejected = StatusFromCheck(check);

        {
            CExclusiveLock guard(&_Lock);
            _LastError = rejected;
        }

        TraceEvents(TRACE_LEVEL_WARNING, TRACE_POSITION,
                    "SetPosition rejected: %s (%!STATUS!)", FakeGps::ToString(check), rejected);
        return rejected;
    }

    if ((normalized.Flags & FAKEGPS_POS_HAS_TIMESTAMP) == 0)
    {
        normalized.TimestampUtc100ns = CurrentUtcFileTime100ns();
    }

    ULONGLONG sequence;
    {
        CExclusiveLock guard(&_Lock);
        _Position = normalized;
        _IsValid = true;
        _LastError = STATUS_SUCCESS;
        sequence = ++_Sequence;
    }

    // Coordinates are deliberately not traced.
    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_POSITION,
                "SetPosition accepted, sequence %I64u", sequence);

    if (Sequence != nullptr)
    {
        *Sequence = sequence;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
CPositionState::GetPosition(
    _Out_ FAKEGPS_POSITION_V1* position
) const
{
    if (position == nullptr)
    {
        return STATUS_INVALID_PARAMETER;
    }

    CSharedLock guard(&_Lock);
    if (!_IsValid)
    {
        return STATUS_NOT_FOUND;
    }

    *position = _Position;
    return STATUS_SUCCESS;
}

void
CPositionState::Reset(
    _Out_opt_ ULONGLONG* Sequence
)
{
    ULONGLONG sequence;
    {
        CExclusiveLock guard(&_Lock);
        _Position = {};
        _IsValid = false;
        _LastError = STATUS_SUCCESS;
        sequence = ++_Sequence;
    }

    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_POSITION,
                "Position reset, sequence %I64u", sequence);

    if (Sequence != nullptr)
    {
        *Sequence = sequence;
    }
}

void
CPositionState::GetStatus(
    _Out_ FAKEGPS_STATUS_V1* status
) const
{
    CSharedLock guard(&_Lock);

    *status = {};
    status->Size = sizeof(FAKEGPS_STATUS_V1);
    status->Version = FAKEGPS_PROTOCOL_VERSION;
    status->IsPositionValid = _IsValid ? 1UL : 0UL;
    status->IsLocationServiceEnabled = _LocationServiceEnabled ? 1UL : 0UL;
    status->IsFixSessionActive = 0;
    status->LastError = static_cast<ULONG>(_LastError);
    status->PositionSequence = _Sequence;
}

void
CPositionState::SetLocationServiceEnabled(
    bool enabled
)
{
    CExclusiveLock guard(&_Lock);
    _LocationServiceEnabled = enabled;
}

bool
CPositionState::IsLocationServiceEnabled() const
{
    CSharedLock guard(&_Lock);
    return _LocationServiceEnabled;
}
