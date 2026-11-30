/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    Queue.cpp

Abstract:

    This file contains the queue entry points and callbacks.  Derived from
    the Microsoft gnssUmdf sample; adds the FakeGPS private IOCTLs.

Environment:

    Windows User-Mode Driver Framework

--*/

#include "precomp.h"
#include "Trace.h"
#include "Defaults.h"
#include "Device.h"
#include "FixSession.h"
#include "FixHandler.h"
#include "Queue.h"

#include "Queue.tmh"


CQueue::CQueue(
    WDFQUEUE Queue
) :
    _Queue(Queue),
    _ForcedDriverVersion(GNSS_DRIVER_DDK_VERSION)
{
    InitializeCriticalSection(&_Lock);
}

CQueue::~CQueue()
{
    DeleteCriticalSection(&_Lock);
    _Queue = nullptr;
}


void
CQueue::OnCleanup(
    _In_ WDFOBJECT Object
)
{
    CQueue *pQueue = GetQueueObject(Object);

    // Queue object constructed using placement 'new' so explicitly invoke destructor
    pQueue->~CQueue();
}

NTSTATUS
CQueue::Initialize()
{
    // Initialize the Fix Handler (it shares the authoritative position state)
    NTSTATUS status = _FixHandler.Initialize(_Queue, &_Position);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_QUEUE, "_FixHandler->Initialize failed with %!STATUS!", status);
    }

    return status;
}

void
CQueue::StopSessions()
{
    _FixHandler.StopExistingSingleShotFix();
}

void
CQueue::OnIoDeviceControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode
)
{
    CQueue *pQueue = GetQueueObject(Queue);

    pQueue->OnIoDeviceControl(Request, IoControlCode, InputBufferLength, OutputBufferLength);
}

NTSTATUS
CQueue::AddQueueToDevice(
    _In_ WDFDEVICE Device,
    _Outptr_ CQueue** Queue
)
{
    NTSTATUS status = STATUS_SUCCESS;

    *Queue = nullptr;

    // Create a sequential IO Queue for serial operation and supply all the callbacks.
    // A sequential queue will cause all IO requests to be serialized to the device (i.e., only one request will sent at a time).
    WDF_IO_QUEUE_CONFIG queueConfig;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig,
                                           WdfIoQueueDispatchSequential);

    queueConfig.PowerManaged = WdfFalse;
    queueConfig.EvtIoDeviceControl = CQueue::OnIoDeviceControl;

    WDF_OBJECT_ATTRIBUTES queueAttributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&queueAttributes,
                                            CQueue);

    queueAttributes.EvtCleanupCallback = CQueue::OnCleanup;

    WDFQUEUE queue = nullptr;
    status = WdfIoQueueCreate(Device,
                              &queueConfig,
                              &queueAttributes,
                              &queue);

    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_DEVICE, "WdfIoQueueCreate failed with Status %!STATUS!", status);
        return status;
    }

    // Construct a queue object on the preallocated buffer using placement new operation
    CQueue* constructed = new (GetQueueObject(queue)) CQueue(queue);

    status = constructed->Initialize();
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_DEVICE, "CQueue::Initialize failed with %!STATUS!", status);
        return status;
    }

    *Queue = constructed;
    return status;
}

void
CQueue::OnIoDeviceControl(
    _In_ WDFREQUEST Request,
    _In_ ULONG IoControlCode,
    _In_ size_t InputBufferLength,
    _In_ size_t OutputBufferLength)
{
    TraceEvents(TRACE_LEVEL_INFORMATION,
                TRACE_QUEUE,
                "Request = %p, IoControlCode = 0x%x InputBufferLength=%d OutputBufferLength=%d",
                Request, IoControlCode, (int)InputBufferLength, (int)OutputBufferLength);

    NTSTATUS status = STATUS_SUCCESS;

    switch (IoControlCode)
    {
        // Capability Exchange
    case IOCTL_GNSS_SEND_PLATFORM_CAPABILITY:
        break;
    case IOCTL_GNSS_GET_DEVICE_CAPABILITY:
        status = GetDeviceCapability(Request);
        break;

    case IOCTL_GNSS_GET_CHIPSETINFO:
        status = GetChipsetInfo(Request);
        break;

        // Fix
    case IOCTL_GNSS_START_FIXSESSION:
        status = _FixHandler.StartFix(Request, _InternalState.SetLocationServiceEnabled);
        break;
    case IOCTL_GNSS_STOP_FIXSESSION:
        status = _FixHandler.StopFix(Request);
        break;
    case IOCTL_GNSS_MODIFY_FIXSESSION:
        status = _FixHandler.ModifyFix(Request);
        break;
    case IOCTL_GNSS_GET_FIXDATA:
        status = _FixHandler.GetFixRequest(Request);
        break;

        // Driver Command
    case IOCTL_GNSS_SEND_DRIVERCOMMAND:
        status = HandleDriverCommand(Request);
        break;

        // FakeGPS private control interface (not part of the GNSS DDI)
    case IOCTL_FAKEGPS_SET_POSITION:
        status = SetFakeGpsPosition(Request, OutputBufferLength);
        break;
    case IOCTL_FAKEGPS_GET_POSITION:
        status = GetFakeGpsPosition(Request);
        break;
    case IOCTL_FAKEGPS_GET_STATUS:
        status = GetFakeGpsStatus(Request);
        break;
    case IOCTL_FAKEGPS_RESET_POSITION:
        status = ResetFakeGpsPosition(Request, OutputBufferLength);
        break;

        //
        // Optional IOCTLs of the GNSS DDI that FakeGPS does not implement
        // (and does not advertise in GetDeviceCapability).
        //

        // Agnss
    case IOCTL_GNSS_INJECT_AGNSS:
    case IOCTL_GNSS_LISTEN_AGNSS:
        // Supl
    case IOCTL_GNSS_SET_SUPL_HSLP:
    case IOCTL_GNSS_CONFIG_SUPL_CERT:
    case IOCTL_GNSS_SET_V2UPL_CONFIG:
        //Ni
    case IOCTL_GNSS_LISTEN_DRIVER_REQUEST:
    case IOCTL_GNSS_RESPOND_NI:
    case IOCTL_GNSS_LISTEN_NI:
        //Geofence
    case IOCTL_GNSS_LISTEN_GEOFENCE_ALERT:
    case IOCTL_GNSS_LISTEN_GEOFENCES_TRACKINGSTATUS:
    case IOCTL_GNSS_CREATE_GEOFENCE:
    case IOCTL_GNSS_DELETE_GEOFENCE:
        // Breadcrumbing
    case IOCTL_GNSS_START_BREADCRUMBING:
    case IOCTL_GNSS_STOP_BREADCRUMBING:
    case IOCTL_GNSS_LISTEN_BREADCRUMBING_ALERT:
    case IOCTL_GNSS_POP_BREADCRUMBS:
        // Ioctls that are not implemented
    case IOCTL_GNSS_LISTEN_ERROR:
    case IOCTL_GNSS_EXECUTE_CWTEST:
    case IOCTL_GNSS_EXECUTE_SELFTEST:
    case IOCTL_GNSS_LISTEN_NMEA:
        status = STATUS_NOT_IMPLEMENTED;
        break;

    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    // STATUS_PENDING means the handler already completed (or queued) the request.
    if (status != STATUS_PENDING)
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "%!FUNC! Completing Request with status %!STATUS!", status);
        WdfRequestComplete(Request, status);
    }
}

NTSTATUS
CQueue::GetDeviceCapability(
    _In_ WDFREQUEST Request
)
{
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    PGNSS_DEVICE_CAPABILITY outputParam;

    status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*outputParam), (void**)&outputParam, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "%!FUNC! Could not retrieve output buffer for request with status = %!STATUS!", status);
        return status;
    }

    INIT_POD_GNSS_STRUCT(outputParam);

    //
    // Capabilities are declared truthfully: single shot only.  Declaring a
    // capability that is not implemented would only make the GNSS test fail
    // later.  Enable these only together with their implementation.
    //
    {
        outputParam->SupportContinuousTracking = FALSE;

        outputParam->SupportDistanceTracking = FALSE;

        outputParam->GeofencingSupport = FALSE;
        outputParam->MaxGeofencesSupported = 0;

        outputParam->RequireAGnssInjection = FALSE;
        outputParam->AgnssFormatSupported = FALSE;
        outputParam->AgnssFormatPreferred = FALSE;

        outputParam->SupportCpLocation = FALSE;
        outputParam->SupportSuplV2 = FALSE;
        outputParam->SupportSuplV1 = FALSE;
        outputParam->SupportUplV2 = FALSE;
        outputParam->SupportedSuplVersion.MajorVersion = 0;
        outputParam->SupportedSuplVersion.MinorVersion = 0;

        outputParam->MaxGnssBreadCrumbFixes = 0;
        outputParam->GnssBreadCrumbPayloadVersion = BREADCRUMBING_UNSUPPORTED;

        // Update the Driver version if forced through IOCTL
        outputParam->Version = _ForcedDriverVersion;
    }

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*outputParam));
    return STATUS_PENDING;
}

NTSTATUS
CQueue::GetChipsetInfo(
    _In_ WDFREQUEST Request
)
{
    // Kept short on purpose (the sample's strings are of the same size).
    static const wchar_t s_ManufacturerID[] = L"FakeGPS";
    static const wchar_t s_HardwareID[] = L"FakeGPS GNSS";
    static const wchar_t s_FirmwareVersion[] = L"2.0.0.0";

    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    PGNSS_CHIPSETINFO outputParam;

    status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*outputParam), (void**)&outputParam, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "%!FUNC! Could not retrieve output buffer for request with status = %!STATUS!", status);
        return status;
    }

    INIT_POD_GNSS_STRUCT(outputParam);

    memset(&(outputParam->ManufacturerID), 0, sizeof(outputParam->ManufacturerID));
    memset(&(outputParam->HardwareID), 0, sizeof(outputParam->HardwareID));
    memset(&(outputParam->FirmwareVersion), 0, sizeof(outputParam->FirmwareVersion));

    memcpy_s(&(outputParam->ManufacturerID), sizeof(outputParam->ManufacturerID), &s_ManufacturerID, sizeof(s_ManufacturerID));
    memcpy_s(&(outputParam->HardwareID), sizeof(outputParam->HardwareID), &s_HardwareID, sizeof(s_HardwareID));
    memcpy_s(&(outputParam->FirmwareVersion), sizeof(outputParam->FirmwareVersion), &s_FirmwareVersion, sizeof(s_FirmwareVersion));

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*outputParam));
    return STATUS_PENDING;
}

NTSTATUS
CQueue::HandleDriverCommand(
    _In_ WDFREQUEST Request
)
{
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    PGNSS_DRIVERCOMMAND_PARAM command = nullptr;
    size_t inputLength = 0;

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(*command), (void**)&command, &inputLength);

    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "%!FUNC! Could not retrieve input buffer for DriverCommand request with status = %!STATUS!", status);
        return status;
    }

    // Check that the sizes are well-formed.
    // FakeGPS: the sample returned success here and did not compare the
    // claimed command data size with the real buffer length.
    const size_t requiredLength = FIELD_OFFSET(GNSS_DRIVERCOMMAND_PARAM, CommandData) + (size_t)command->CommandDataSize;
    if ((command->Size < (ULONG)FIELD_OFFSET(GNSS_DRIVERCOMMAND_PARAM, CommandData[command->CommandDataSize])) ||
        requiredLength > inputLength)
    {
        TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "Command is not formatted correctly : unexpected sizes specified");
        return STATUS_INVALID_PARAMETER;
    }

    switch (command->CommandType)
    {
    case GNSS_ClearAgnssData:
        status = ClearAgnssData(command);
        break;
    case GNSS_ResetEngine:
        status = ResetEngine(command);
        break;
    case GNSS_SetLocationServiceEnabled:
        status = SetLocationServiceStatus(command);
        break;
    case GNSS_ForceOperationMode:
        status = SetOperationMode(command);
        break;

    //
    // Optional driver commands that FakeGPS does not implement.
    //
    case GNSS_SetLocationNIRequestAllowed:
    case GNSS_ResetGeofencesTracking:
    case GNSS_SetNiTimeoutInterval:
    case GNSS_SetSuplVersion:
    case GNSS_SetUplServerAccessInterval:
        status = STATUS_NOT_IMPLEMENTED;
        break;
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    return status;
}

NTSTATUS
CQueue::SetLocationServiceStatus(
    _In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam
)
{
    BOOL enabled = FALSE;

    // FakeGPS fix: the sample read straight into _InternalState, so a
    // malformed command silently reset the switch to "disabled".
    if (!GetDataFromCommand(CommandParam, &enabled))
    {
        return STATUS_INVALID_PARAMETER;
    }

    _InternalState.SetLocationServiceEnabled = enabled;
    _Position.SetLocationServiceEnabled(enabled != FALSE);

    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_QUEUE, "Location service %s",
                enabled ? "enabled" : "disabled");

    if (!enabled)
    {
        // The DDI requires stopping every ongoing location session when the
        // service is switched off.  FakeGPS has the single shot session only.
        return _FixHandler.StopExistingSingleShotFix();
    }

    return STATUS_SUCCESS;
}

NTSTATUS
CQueue::ResetEngine(
    _In_ PGNSS_DRIVERCOMMAND_PARAM /*CommandParam*/
)
{
    //
    // Mandatory command.  There is no engine to reset: the virtual position
    // is user data, not engine state, so it is intentionally kept (use the
    // private RESET_POSITION to clear it).  The AGNSS bookkeeping below is
    // the sample's.
    //
    _AgnssNeeded[AGNSS_TIME_IDX] = TRUE;
    _AgnssNeeded[AGNSS_POS_IDX] = TRUE;
    _AgnssNeeded[AGNSS_BLOB_IDX] = TRUE;

    return STATUS_SUCCESS;
}

NTSTATUS
CQueue::ClearAgnssData(
    _In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam
)
{
    DWORD data = 0;

    if (!GetDataFromCommand(CommandParam, &data))
    {
        return STATUS_UNSUCCESSFUL;
    }

    // Bounds check added: the value comes from the caller.
    if (data >= AGNSS_MAX_IDX)
    {
        return STATUS_INVALID_PARAMETER;
    }

    GNSS_AGNSS_REQUEST_TYPE reqType = (GNSS_AGNSS_REQUEST_TYPE)data;
    _AgnssNeeded[reqType] = TRUE;

    return STATUS_SUCCESS;
}

NTSTATUS
CQueue::SetOperationMode(
    _In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam
)
{
    // Only meaningful with SUPL, which FakeGPS does not support; the value is
    // stored for completeness.
    return GetDataFromCommand(CommandParam, &_InternalState.OperationMode) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

template <class DataT>
BOOL CQueue::GetDataFromCommand(
    _In_ PGNSS_DRIVERCOMMAND_PARAM Command,
    _Out_ DataT* Data)
{
    size_t dataLen = sizeof(*Data);

    memset(Data, 0, dataLen);

    if (!Command || (Command->CommandDataSize != dataLen))
    {
        return FALSE;
    }

    memcpy_s(Data, dataLen, Command->CommandData, dataLen);
    return TRUE;
}

//
// ---------------------------------------------------------------------------
// FakeGPS private IOCTLs
//
// Access is limited twice: by the Access bits of each CTL_CODE (checked by the
// I/O manager against the handle) and by the device security descriptor set
// in the INF.  The ids of the IOCTLs are not a secret and not a defense.
// ---------------------------------------------------------------------------
//

void
CQueue::BuildStatus(
    _Out_ FAKEGPS_STATUS_V1* Status
) const
{
    _Position.GetStatus(Status);
    Status->IsFixSessionActive = _FixHandler.IsFixSessionActive() ? 1UL : 0UL;
}

NTSTATUS
CQueue::CompleteWithStatusSnapshot(
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength
)
{
    // The status output of Set/Reset is optional.
    if (OutputBufferLength < sizeof(FAKEGPS_STATUS_V1))
    {
        return STATUS_SUCCESS; // the caller completes the request (no data)
    }

    PFAKEGPS_STATUS_V1 output = nullptr;
    NTSTATUS status = WdfRequestRetrieveOutputBuffer(Request, sizeof(FAKEGPS_STATUS_V1), (void**)&output, nullptr);
    if (!NT_SUCCESS(status))
    {
        // The update itself succeeded; do not fail it because of the optional output.
        return STATUS_SUCCESS;
    }

    BuildStatus(output);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(FAKEGPS_STATUS_V1));
    return STATUS_PENDING;
}

NTSTATUS
CQueue::SetFakeGpsPosition(
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength
)
{
    PFAKEGPS_POSITION_V1 input = nullptr;

    NTSTATUS status = WdfRequestRetrieveInputBuffer(Request, sizeof(FAKEGPS_POSITION_V1), (void**)&input, nullptr);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_WARNING, TRACE_QUEUE, "SET_POSITION: input buffer too small, %!STATUS!", status);
        return status;
    }

    // The driver validates everything again; the CLI check is a courtesy.
    ULONGLONG sequence = 0;
    status = _Position.SetPosition(*input, &sequence);
    if (!NT_SUCCESS(status))
    {
        return status;
    }

    // Order matters: the state is already updated (and unlocked) when the
    // session is told, so a woken GET_FIXDATA reads the new position.
    _FixHandler.OnPositionUpdated();

    return CompleteWithStatusSnapshot(Request, OutputBufferLength);
}

NTSTATUS
CQueue::GetFakeGpsPosition(
    _In_ WDFREQUEST Request
)
{
    PFAKEGPS_POSITION_V1 output = nullptr;

    NTSTATUS status = WdfRequestRetrieveOutputBuffer(Request, sizeof(FAKEGPS_POSITION_V1), (void**)&output, nullptr);
    if (!NT_SUCCESS(status))
    {
        return status;
    }

    status = _Position.GetPosition(output);
    if (!NT_SUCCESS(status))
    {
        return status; // STATUS_NOT_FOUND: nothing has been set
    }

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(FAKEGPS_POSITION_V1));
    return STATUS_PENDING;
}

NTSTATUS
CQueue::GetFakeGpsStatus(
    _In_ WDFREQUEST Request
)
{
    PFAKEGPS_STATUS_V1 output = nullptr;

    NTSTATUS status = WdfRequestRetrieveOutputBuffer(Request, sizeof(FAKEGPS_STATUS_V1), (void**)&output, nullptr);
    if (!NT_SUCCESS(status))
    {
        return status;
    }

    BuildStatus(output);

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(FAKEGPS_STATUS_V1));
    return STATUS_PENDING;
}

NTSTATUS
CQueue::ResetFakeGpsPosition(
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength
)
{
    _Position.Reset(nullptr);
    _FixHandler.OnPositionReset();

    return CompleteWithStatusSnapshot(Request, OutputBufferLength);
}
