/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    Queue.h

Abstract:

    This file contains the queue definitions for the FakeGPS UMDF 2 GNSS driver.

Environment:

    Windows User-Mode Driver Framework

--*/

#pragma once

#include "FakeGpsIoctl.h"
#include "PositionState.h"
#include "FixSession.h"
#include "FixHandler.h"

//
// This class sets up the IO queue, performs the IOCTL operations (standard
// IOCTL_GNSS_* plus the FakeGPS private IOCTLs), and implements the type
// definitions for the driver's device callback.
//
// The default queue is sequential, so IOCTL handlers never run concurrently
// with each other.  Other contexts (PnP/power callbacks) still reach the
// members through thread-safe entry points only (StopSessions()).
//
class CQueue
{
public:
    static NTSTATUS AddQueueToDevice(_In_ WDFDEVICE device, _Outptr_ CQueue** queue);

    // Called from D0Exit: stop the active fix session, purge pending requests.
    void StopSessions();

private:
    enum
    {
        AGNSS_TIME_IDX = GNSS_AGNSS_TimeInjection,
        AGNSS_POS_IDX = GNSS_AGNSS_PositionInjection,
        AGNSS_BLOB_IDX = GNSS_AGNSS_BlobInjection,
        AGNSS_MAX_IDX
    };

    typedef struct {
        DWORD OperationMode;
        BOOL SetLocationNiRequestAllowed;
        BOOL SetLocationServiceEnabled;
    } GnssInternalState;

    WDFQUEUE _Queue;
    CRITICAL_SECTION _Lock;
    CPositionState _Position;          // the one authoritative virtual position
    CFixHandler _FixHandler;
    ULONG _ForcedDriverVersion = GNSS_DRIVER_DDK_VERSION;
    GnssInternalState _InternalState = {};
    BOOL _AgnssNeeded[AGNSS_MAX_IDX] = {};

    CQueue(WDFQUEUE Queue);
    ~CQueue();

    static EVT_WDF_OBJECT_CONTEXT_CLEANUP OnCleanup;
    static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL OnIoDeviceControl;

    template <class DataT>
    BOOL GetDataFromCommand(_In_ PGNSS_DRIVERCOMMAND_PARAM Command,
                            _Out_ DataT* Data);

    NTSTATUS Initialize();
    void OnIoDeviceControl(_In_ WDFREQUEST Request,
                           _In_ ULONG IoControlCode,
                           _In_ size_t InputBufferLength,
                           _In_ size_t OutputBufferLength);
    NTSTATUS GetDeviceCapability(_In_ WDFREQUEST Request);
    NTSTATUS GetChipsetInfo(_In_ WDFREQUEST Request);
    NTSTATUS HandleDriverCommand(_In_ WDFREQUEST Request);

    NTSTATUS ResetEngine(_In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam);
    NTSTATUS ClearAgnssData(_In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam);
    NTSTATUS SetLocationServiceStatus(_In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam);
    NTSTATUS SetOperationMode(_In_ PGNSS_DRIVERCOMMAND_PARAM CommandParam);

    // FakeGPS private IOCTLs.  Same convention as the GNSS handlers:
    // STATUS_PENDING = the request was already completed here.
    NTSTATUS SetFakeGpsPosition(_In_ WDFREQUEST Request, _In_ size_t OutputBufferLength);
    NTSTATUS GetFakeGpsPosition(_In_ WDFREQUEST Request);
    NTSTATUS GetFakeGpsStatus(_In_ WDFREQUEST Request);
    NTSTATUS ResetFakeGpsPosition(_In_ WDFREQUEST Request, _In_ size_t OutputBufferLength);

    void BuildStatus(_Out_ FAKEGPS_STATUS_V1* Status) const;
    NTSTATUS CompleteWithStatusSnapshot(_In_ WDFREQUEST Request, _In_ size_t OutputBufferLength);
};

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(CQueue, GetQueueObject);
