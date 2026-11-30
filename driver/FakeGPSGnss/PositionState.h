/*++

Module Name:

    PositionState.h

Abstract:

    CPositionState - the single authoritative copy of the virtual position.

    * Every accepted position is validated and normalised before it is stored.
    * GNSS_FIXDATA is always generated from a snapshot of this object
      (see CPositionConverter); nobody else keeps coordinates.
    * Readers get snapshots by value, never pointers into the state.
    * The lock only protects plain data.  No WDF request is ever completed,
      and no callback is ever invoked, while it is held.

Environment:

    Windows User-Mode Driver Framework

--*/

#pragma once

#include "FakeGpsIoctl.h"

// Current UTC time as FILETIME (100 ns units since 1601-01-01).
ULONGLONG CurrentUtcFileTime100ns();

class CPositionState
{
public:
    CPositionState() = default;
    CPositionState(const CPositionState&) = delete;
    CPositionState& operator=(const CPositionState&) = delete;

    // Validates, normalises and stores |position|.  When the client did not
    // supply a timestamp the time of this call is recorded.
    // On success *Sequence (optional) receives the new sequence number.
    NTSTATUS SetPosition(_In_ const FAKEGPS_POSITION_V1& position,
                         _Out_opt_ ULONGLONG* Sequence);

    // Snapshot of the stored position; STATUS_NOT_FOUND if none is valid.
    NTSTATUS GetPosition(_Out_ FAKEGPS_POSITION_V1* position) const;

    // Invalidates the stored position (no fix is reported until the next Set).
    void Reset(_Out_opt_ ULONGLONG* Sequence);

    // IsFixSessionActive is left 0 here; the owner of the session fills it.
    void GetStatus(_Out_ FAKEGPS_STATUS_V1* status) const;

    // As told by the GNSS adapter (GNSS_SetLocationServiceEnabled).
    // Per the DDI the driver must assume "disabled" until told otherwise.
    void SetLocationServiceEnabled(bool enabled);
    bool IsLocationServiceEnabled() const;

private:
    mutable SRWLOCK _Lock = SRWLOCK_INIT;
    FAKEGPS_POSITION_V1 _Position = {};
    bool _IsValid = false;
    bool _LocationServiceEnabled = false;
    ULONGLONG _Sequence = 0;
    NTSTATUS _LastError = 0; // STATUS_SUCCESS
};
