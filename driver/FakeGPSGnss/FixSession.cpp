/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    FixSession.cpp

Abstract:

    This file contains the fix session and the logic that hands the virtual
    position to the GNSS adapter.  Derived from the Microsoft gnssUmdf sample;
    the polling worker thread was replaced by event driven position
    injection (see FixSession.h).

Environment:

    Windows User-Mode Driver Framework

--*/

#include "precomp.h"
#include "Trace.h"
#include "Defaults.h"
#include "FakeGpsIoctl.h"
#include "PositionState.h"
#include "PositionConverter.h"
#include "FixSession.h"

#include "FixSession.tmh"


CFixSession::CFixSession()
{
    InitializeCriticalSection(&_Lock);
}

CFixSession::~CFixSession()
{
    DeleteCriticalSection(&_Lock);
}

NTSTATUS
CFixSession::Initialize(
    _In_ WDFQUEUE Queue,
    _In_ CPositionState* PositionState
)
{
    if (Queue == nullptr || PositionState == nullptr)
    {
        return STATUS_INVALID_PARAMETER;
    }

    // Create the manual dispatch queue that parks GET_FIXDATA requests
    WDF_IO_QUEUE_CONFIG queueConfiguration;
    WDF_IO_QUEUE_CONFIG_INIT(&queueConfiguration, WdfIoQueueDispatchManual);

    // Initialize the attributes of the queue. Set the execution level to
    // passive to force all IRPs to be sent to the driver at passive IRQL.
    WDF_OBJECT_ATTRIBUTES ioQueueAttributes;
    WDF_OBJECT_ATTRIBUTES_INIT(&ioQueueAttributes);
    ioQueueAttributes.SynchronizationScope = WdfSynchronizationScopeQueue;
    ioQueueAttributes.ExecutionLevel = WdfExecutionLevelPassive;

    WDFQUEUE requestQueue = nullptr;
    NTSTATUS status = WdfIoQueueCreate(WdfIoQueueGetDevice(Queue),
                                       &queueConfiguration,
                                       &ioQueueAttributes,
                                       &requestQueue);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "WdfIoQueueCreate(manual) failed with %!STATUS!", status);
        return status;
    }

    EnterCriticalSection(&_Lock);
    _FixAcquisitionRequestQueue = requestQueue;
    _PositionState = PositionState;
    _State = STOPPED;
    _Id = INVALID_SESSION_ID;
    _HasCachedFix = false;
    _FinalFixDelivered = false;
    LeaveCriticalSection(&_Lock);

    return STATUS_SUCCESS;
}

NTSTATUS
CFixSession::StartAcquiringFix(
    _In_ PGNSS_FIXSESSION_PARAM FixSessionParameters
)
{
    EnterCriticalSection(&_Lock);

    if (_FixAcquisitionRequestQueue == nullptr || _PositionState == nullptr)
    {
        // Not initialized
        LeaveCriticalSection(&_Lock);
        return STATUS_INVALID_DEVICE_STATE;
    }

    // Single shot sessions are not multiplexed.  A session whose final fix
    // was already delivered is over, even if the adapter has not sent the
    // stop yet, so it may be replaced.
    if (_State == ACQUIRING && !_FinalFixDelivered)
    {
        LeaveCriticalSection(&_Lock);
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "StartFix while a session is still acquiring");
        return STATUS_DEVICE_BUSY;
    }

    _Id = FixSessionParameters->FixSessionID;
    _State = ACQUIRING;
    _FixParameter = *FixSessionParameters;
    _HasCachedFix = false;       // never serve a fix cached by an older session
    _FinalFixDelivered = false;

    // (Re)start the GetFix queue (it is purged when a session stops)
    WdfIoQueueStart(_FixAcquisitionRequestQueue);

    LeaveCriticalSection(&_Lock);

    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Single shot session %u started", FixSessionParameters->FixSessionID);

    // If a position is already available, have its fix ready right away.
    ReportLatestFix();

    return STATUS_SUCCESS;
}

void
CFixSession::StopSessionInternal()
{
    EnterCriticalSection(&_Lock);
    _State = STOPPED;
    _Id = INVALID_SESSION_ID;
    _HasCachedFix = false;
    _FinalFixDelivered = false;
    WDFQUEUE requestQueue = _FixAcquisitionRequestQueue;
    LeaveCriticalSection(&_Lock);

    // Drain the GetFix queue.  Done outside the lock: the purge waits for
    // requests that are being completed elsewhere.
    if (requestQueue != nullptr)
    {
        WdfIoQueuePurgeSynchronously(requestQueue);
    }
}

NTSTATUS
CFixSession::StopAcquiringFix(
    _In_ PGNSS_STOPFIXSESSION_PARAM StopFixSessionParam
)
{
    EnterCriticalSection(&_Lock);
    const bool idMatches = (StopFixSessionParam->FixSessionID == _Id);
    const bool wasAcquiring = (_State == ACQUIRING);
    LeaveCriticalSection(&_Lock);

    // If Ids don't match return Error
    if (!idMatches)
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Id mismatch in Stop Fix Session call");
        return STATUS_UNSUCCESSFUL;
    }

    if (!wasAcquiring)
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Can't stop an inactive session.");
        return STATUS_SUCCESS;
    }

    StopSessionInternal();
    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Session %u stopped", StopFixSessionParam->FixSessionID);

    return STATUS_SUCCESS;
}

void
CFixSession::StopActiveSession()
{
    StopSessionInternal();
}

NTSTATUS
CFixSession::ModifyAcquiringFix(
    _In_ PGNSS_FIXSESSION_PARAM ModifyFixSessionParam
)
{
    NTSTATUS status = STATUS_SUCCESS;

    EnterCriticalSection(&_Lock);

    // FakeGPS fix: the sample copied the parameters without checking the id.
    if (_State != ACQUIRING || ModifyFixSessionParam->FixSessionID != _Id)
    {
        status = STATUS_UNSUCCESSFUL;
    }
    else
    {
        _FixParameter = *ModifyFixSessionParam;
    }

    LeaveCriticalSection(&_Lock);

    return status;
}

NTSTATUS
CFixSession::GetFix(
    _In_ WDFREQUEST Request
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PGNSS_EVENT outputEvent = nullptr;
    ULONG* pSessionId = nullptr;

    // Verify the size of where output goes eventually, when this IRP is serviced
    status = WdfRequestRetrieveOutputBuffer(Request, sizeof(GNSS_EVENT), (void**)&outputEvent, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Could not retrieve output buffer for request with %!STATUS!", status);
        return status;
    }

    // Get the session ID this get fix is for
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(ULONG), (void**)&pSessionId, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "Could not retrieve input sessionID for request");
        return status;
    }

    const ULONG sessionId = *pSessionId;

    bool completeNow = false;
    GNSS_FIXDATA fix = {};

    //
    // The "is there a cached fix?" check and the forward-to-queue must be one
    // atomic step with respect to ReportLatestFix(); otherwise an update
    // could cache a fix right after we looked and our request would wait
    // forever next to a ready fix.  Forwarding to a WDF queue is not a
    // request completion and never calls back into this class.
    //
    EnterCriticalSection(&_Lock);

    if (_State != ACQUIRING || _Id != sessionId)
    {
        status = STATUS_UNSUCCESSFUL;
    }
    else if (_HasCachedFix)
    {
        // A fix was prepared while no GetFix was waiting: answer immediately.
        fix = _CachedFix;
        _HasCachedFix = false;
        _FinalFixDelivered = true;
        completeNow = true;
    }
    else
    {
        // Otherwise, we push the request into a queue
        status = WdfRequestForwardToIoQueue(Request, _FixAcquisitionRequestQueue);
        if (NT_SUCCESS(status))
        {
            status = STATUS_PENDING;
        }
        else
        {
            TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_FIX, "WdfRequestForwardToIoQueue failed with %!STATUS!", status);
        }
    }

    LeaveCriticalSection(&_Lock);

    if (completeNow)
    {
        CompleteGetFixRequest(Request, sessionId, fix);
        status = STATUS_PENDING; // already completed
    }

    return status;
}

void
CFixSession::OnPositionUpdated()
{
    ReportLatestFix();
}

void
CFixSession::OnPositionReset()
{
    // The virtual position is gone: a fix prepared from it must not be served.
    EnterCriticalSection(&_Lock);
    _HasCachedFix = false;
    LeaveCriticalSection(&_Lock);
}

bool
CFixSession::IsActive() const
{
    EnterCriticalSection(&_Lock);
    const bool active = (_State == ACQUIRING);
    LeaveCriticalSection(&_Lock);
    return active;
}

void
CFixSession::ReportLatestFix()
{
    // 1. Is there a session that still waits for its final fix?
    EnterCriticalSection(&_Lock);
    const bool waiting = (_State == ACQUIRING) && !_FinalFixDelivered;
    const ULONG sessionId = _Id;
    CPositionState* positionState = _PositionState;
    LeaveCriticalSection(&_Lock);

    if (!waiting || positionState == nullptr)
    {
        return;
    }

    // 2. Build the fix from a snapshot of the authoritative position.  No
    //    position (or an invalid one) means no fix: pending requests keep
    //    waiting, exactly as for a receiver without a satellite lock.
    FAKEGPS_POSITION_V1 snapshot = {};
    NTSTATUS status = positionState->GetPosition(&snapshot);
    if (!NT_SUCCESS(status))
    {
        return;
    }

    GNSS_FIXDATA fix = {};
    status = CPositionConverter::ToGnssFix(snapshot, sessionId, TRUE /* single shot: final fix */, &fix);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "Could not build fix: %!STATUS!", status);
        return;
    }

    // 3. Hand it over: complete a waiting GetFix, or cache it for the next
    //    one.  Re-check the session: it may have been stopped or replaced
    //    while the fix was built.
    WDFREQUEST request = nullptr;

    EnterCriticalSection(&_Lock);
    if (_State == ACQUIRING && _Id == sessionId && !_FinalFixDelivered)
    {
        const NTSTATUS retrieved = WdfIoQueueRetrieveNextRequest(_FixAcquisitionRequestQueue, &request);
        if (NT_SUCCESS(retrieved))
        {
            _HasCachedFix = false;
            _FinalFixDelivered = true;
        }
        else
        {
            // Nobody is waiting (STATUS_NO_MORE_ENTRIES): keep the newest fix
            request = nullptr;
            _CachedFix = fix;
            _HasCachedFix = true;
        }
    }
    LeaveCriticalSection(&_Lock);

    // 4. Complete outside the lock.  The request was removed from the queue
    //    under the lock, so no other path can complete it a second time.
    if (request != nullptr)
    {
        CompleteGetFixRequest(request, sessionId, fix);
    }
}

void
CFixSession::CompleteGetFixRequest(
    _In_ WDFREQUEST Request,
    _In_ ULONG SessionId,
    _In_ const GNSS_FIXDATA& Fix
)
{
    PVOID outputBuffer = nullptr;
    size_t outputBufferLength = 0;
    const size_t size = FIELD_OFFSET(GNSS_EVENT, FixData) + sizeof(GNSS_FIXDATA);

    NTSTATUS status = WdfRequestRetrieveOutputBuffer(Request,
                                                     size,
                                                     &outputBuffer,
                                                     &outputBufferLength);

    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_FIX, "WdfRequestRetrieveOutputBuffer() failed with %!STATUS!", status);
        WdfRequestComplete(Request, status);
        return;
    }

    // Zero the whole buffer (the sample only cleared |size| bytes but
    // reported the full length back to the caller).
    memset(outputBuffer, 0, outputBufferLength);

    PGNSS_EVENT gnssEvent = static_cast<PGNSS_EVENT>(outputBuffer);
    gnssEvent->Version = GNSS_DRIVER_VERSION_2;
    gnssEvent->EventType = GNSS_Event_FixAvailable;
    gnssEvent->EventDataSize = sizeof(GNSS_FIXDATA);
    gnssEvent->Size = static_cast<ULONG>(size);
    memcpy_s(&gnssEvent->FixData, sizeof(GNSS_FIXDATA), &Fix, sizeof(GNSS_FIXDATA));
    gnssEvent->FixData.FixSessionID = SessionId;

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, outputBufferLength);
}
