/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    FixHandler.cpp

Abstract:

    This file contains the Fix handler: it dispatches the GNSS fix IOCTLs to
    the session objects.  Derived from the Microsoft gnssUmdf sample.

Environment:

    Windows User-Mode Driver Framework

--*/

#include "precomp.h"
#include "Trace.h"
#include "Defaults.h"
#include "FixSession.h"
#include "FixHandler.h"

#include "FixHandler.tmh"


NTSTATUS
CFixHandler::Initialize(
    _In_ WDFQUEUE Queue,
    _In_ CPositionState* PositionState
)
{
    return _SingleShotSession.Initialize(Queue, PositionState);
}

NTSTATUS
CFixHandler::StartFix(
    _In_ WDFREQUEST Request,
    _In_ BOOL LocationServiceEnabled
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PGNSS_FIXSESSION_PARAM fixSessionParameters = nullptr;

    // For privacy reasons, the location stack notifies the driver when user toggles the location device controls.
    // When set to off, the driver must not entertain any new location sessions.
    // FakeGPS never overrides this switch.
    if (!LocationServiceEnabled)
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "Location master switch is off, we do not start a fix session");
        return STATUS_UNSUCCESSFUL;
    }

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(GNSS_FIXSESSION_PARAM), (void**)&fixSessionParameters, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "WdfRequestRetrieveInputBuffer failed with %!STATUS!", status);
        return status;
    }

    //
    // Only single shot sessions are implemented (and GetDeviceCapability
    // says so).  Tracking sessions are a phase 2 item.
    //
    if (fixSessionParameters->SessionType != GNSS_FixSession_SingleShot)
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "Session type is not GNSS_FixSession_SingleShot");
        return STATUS_UNSUCCESSFUL;
    }

    status = _SingleShotSession.StartAcquiringFix(fixSessionParameters);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "StartFix failed with %!STATUS!", status);
        return status;
    }

    // Remember the id only once the session really started.
    _CurrentSingleShotSessionId = fixSessionParameters->FixSessionID;

    return status;
}

NTSTATUS
CFixHandler::StopFix(
    _In_ WDFREQUEST Request
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PGNSS_STOPFIXSESSION_PARAM stopFixSessionParam = nullptr;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(GNSS_STOPFIXSESSION_PARAM), (void**)&stopFixSessionParam, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "WdfRequestRetrieveInputBuffer failed with %!STATUS!", status);
        return status;
    }

    // The driver itself may already have stopped the session (location
    // service switched off, D0 exit): stopping it again is not an error.
    if (_CurrentSingleShotSessionId == INVALID_SESSION_ID)
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "StopFix: no active session");
        return STATUS_SUCCESS;
    }

    // Send the session parameters to the right session based on the ID
    if (stopFixSessionParam->FixSessionID != _CurrentSingleShotSessionId)
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "StopFix: session id mismatch");
        return STATUS_UNSUCCESSFUL;
    }

    _CurrentSingleShotSessionId = INVALID_SESSION_ID;

    status = _SingleShotSession.StopAcquiringFix(stopFixSessionParam);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "StopFix failed with %!STATUS!", status);
    }

    return status;
}

NTSTATUS
CFixHandler::StopExistingSingleShotFix()
{
    if (_CurrentSingleShotSessionId == INVALID_SESSION_ID && !_SingleShotSession.IsActive())
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "There is no single shot session to stop");
        return STATUS_SUCCESS;
    }

    _CurrentSingleShotSessionId = INVALID_SESSION_ID;

    // FakeGPS fix: the sample passed a null pointer through
    // INIT_POD_GNSS_STRUCT here, which dereferences it.
    _SingleShotSession.StopActiveSession();

    return STATUS_SUCCESS;
}

NTSTATUS
CFixHandler::ModifyFix(
    _In_ WDFREQUEST Request
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PGNSS_FIXSESSION_PARAM fixSessionParameters = nullptr;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(GNSS_FIXSESSION_PARAM), (void**)&fixSessionParameters, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "WdfRequestRetrieveInputBuffer failed with %!STATUS!", status);
        return status;
    }

    if (fixSessionParameters->SessionType != GNSS_FixSession_SingleShot)
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "Session type is not GNSS_FixSession_SingleShot");
        return STATUS_UNSUCCESSFUL;
    }

    // Single session only: use the single shot instance.  The session
    // checks the id.  (The sample ignored the result of this call.)
    status = _SingleShotSession.ModifyAcquiringFix(fixSessionParameters);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "ModifyFix failed with %!STATUS!", status);
    }

    return status;
}

NTSTATUS
CFixHandler::GetFixRequest(
    _In_ WDFREQUEST Request
)
{
    // Input buffer, output buffer and the session id are validated by the
    // session (single session only, so no id based lookup is needed here).
    NTSTATUS status = _SingleShotSession.GetFix(Request);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "SingleShotSession.GetFix failed with %!STATUS!", status);
    }

    return status;
}

void
CFixHandler::OnPositionUpdated()
{
    _SingleShotSession.OnPositionUpdated();
}

void
CFixHandler::OnPositionReset()
{
    _SingleShotSession.OnPositionReset();
}

bool
CFixHandler::IsFixSessionActive() const
{
    return _SingleShotSession.IsActive();
}
