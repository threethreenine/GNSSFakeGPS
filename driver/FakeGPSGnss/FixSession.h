/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    FixSession.h

Abstract:

    This module contains the type definitions of the fix logic of the
    FakeGPS UMDF 2 GNSS driver.

Environment:

    Windows User-Mode Driver Framework

--*/

#pragma once

#include "Defaults.h"

class CPositionState;

//
// This class implements the (single shot) fix session.
//
// Request ownership convention (inherited from the Microsoft sample):
// the methods that take a WDFREQUEST return STATUS_PENDING when they have
// already completed or queued the request - the caller must then NOT
// complete it again.  Any other status means "not handled": the caller
// completes the request with that status.
//
// Locking rules:
//  * _Lock protects the session state (id, state, cached fix).
//  * No WDF request is ever completed while _Lock is held.
//  * CPositionState is never called while _Lock is held (fixed lock order,
//    no nesting).
//
// Position injection model (no worker thread, no polling):
//  * The authoritative position lives in CPositionState.
//  * ReportLatestFix() builds a fix from the latest snapshot and either
//    completes a GET_FIXDATA request that is already waiting, or caches the
//    fix for the next GET_FIXDATA.  It runs on StartAcquiringFix() and on
//    every OnPositionUpdated(), so a Set before, during or after the request
//    all end up delivering the newest position.
//  * A single shot session delivers exactly one final fix.
//
class CFixSession
{
public:
    CFixSession();
    ~CFixSession();

    NTSTATUS Initialize(_In_ WDFQUEUE Queue, _In_ CPositionState* PositionState);
    NTSTATUS StartAcquiringFix(_In_ PGNSS_FIXSESSION_PARAM FixSessionParameters);
    NTSTATUS StopAcquiringFix(_In_ PGNSS_STOPFIXSESSION_PARAM StopFixSessionParam);
    NTSTATUS ModifyAcquiringFix(_In_ PGNSS_FIXSESSION_PARAM ModifyFixSessionParam);
    NTSTATUS GetFix(_In_ WDFREQUEST Request);

    // Stops the active session whatever its id (location service switched
    // off, D0 exit).  Purges pending GET_FIXDATA requests.
    void StopActiveSession();

    // FakeGPS: the virtual position changed / was reset.
    void OnPositionUpdated();
    void OnPositionReset();

    bool IsActive() const;

private:
    enum STATE
    {
        ACQUIRING = 0,
        STOPPED
    };

    ULONG _Id = INVALID_SESSION_ID;
    STATE _State = STOPPED;
    GNSS_FIXSESSION_PARAM _FixParameter = {};
    WDFQUEUE _FixAcquisitionRequestQueue = nullptr;
    CPositionState* _PositionState = nullptr;
    bool _HasCachedFix = false;
    bool _FinalFixDelivered = false;
    GNSS_FIXDATA _CachedFix = {};
    mutable CRITICAL_SECTION _Lock;

    void ReportLatestFix();
    void StopSessionInternal();

    // Always completes |Request| (success or failure).  Never call with
    // _Lock held.
    static void CompleteGetFixRequest(_In_ WDFREQUEST Request,
                                      _In_ ULONG SessionId,
                                      _In_ const GNSS_FIXDATA& Fix);
};
