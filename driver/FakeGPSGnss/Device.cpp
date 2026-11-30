/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    Device.cpp

Abstract:

    This file contains the device entry points and callbacks.
    (Derived from the Microsoft gnssUmdf sample.)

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

#include "Device.tmh"


CDevice::CDevice(
    _In_ WDFDEVICE Device
) :
    _Device(Device),
    _Queue(nullptr)
{
}

CDevice::~CDevice()
{
    if (_Queue != nullptr)
    {
        _Queue = nullptr;
    }
}

CQueue*
CDevice::GetQueue()
{
    return _Queue;
}

NTSTATUS
CDevice::OnDeviceAdd(
    _In_ WDFDRIVER /*Driver*/,
    _Inout_ PWDFDEVICE_INIT DeviceInit
)
{
    NTSTATUS status = STATUS_SUCCESS;

    WDF_PNPPOWER_EVENT_CALLBACKS powerCallbacks;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&powerCallbacks);

    powerCallbacks.EvtDeviceD0Entry = CDevice::OnD0Entry;
    powerCallbacks.EvtDeviceD0Exit = CDevice::OnD0Exit;

    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &powerCallbacks);

    WDF_OBJECT_ATTRIBUTES deviceAttributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&deviceAttributes,
                                            CDevice);

    deviceAttributes.EvtCleanupCallback = CDevice::OnCleanup;
    deviceAttributes.SynchronizationScope = WdfSynchronizationScopeNone;
    deviceAttributes.ExecutionLevel = WdfExecutionLevelPassive;

    WDFDEVICE device;
    status = WdfDeviceCreate(&DeviceInit, &deviceAttributes, &device);

    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_DEVICE, "WdfDeviceCreate failed with Status %!STATUS!", status);
        goto Exit;
    }

    {
        // Construct device object on the preallocated buffer using placement 'new'
        CDevice* pDevice = new (GetDeviceObject(device)) CDevice(device);

        status = pDevice->Initialize();
    }

Exit:
    return status;
}

NTSTATUS
CDevice::Initialize()
{
    NTSTATUS status = STATUS_SUCCESS;

    // The queue (and with it the position state and fix handler) must exist
    // before the GNSS interface becomes visible to Windows.
    //
    // FakeGPS fix: the Microsoft sample overwrote this status with the result
    // of WdfDeviceCreateDeviceInterface(), so a failed queue creation was
    // silently ignored.
    status = CQueue::AddQueueToDevice(_Device, &_Queue);
    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_DEVICE, "AddQueueToDevice failed with %!STATUS!", status);
        goto Exit;
    }

    // Register GNSS Device interface. Note that no symbolic link is
    // published: clients enumerate GUID_DEVINTERFACE_GNSS instead.
    status = WdfDeviceCreateDeviceInterface(_Device,
                                            (LPGUID)&GUID_DEVINTERFACE_GNSS,
                                            nullptr);

    if (!NT_SUCCESS(status))
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_DEVICE, "WdfDeviceCreateDeviceInterface failed with %!STATUS!", status);
        goto Exit;
    }

Exit:
    return status;
}

void
CDevice::OnCleanup(
    _In_ WDFOBJECT Object
)
{
    CDevice *pDevice = GetDeviceObject(Object);

    // Device object constructed using placement 'new' so explicitly invoke destructor
    pDevice->~CDevice();
}

NTSTATUS
CDevice::OnD0Entry(
    _In_ WDFDEVICE /*Device*/,
    _In_ WDF_POWER_DEVICE_STATE /*PreviousState*/
)
{
    //
    // Software-only device: nothing to power up.  The last injected position
    // survives in CPositionState (it lives as long as the device object);
    // sessions are re-created by the GNSS adapter after a power transition.
    //
    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_DEVICE, "%!FUNC! D0Entry");

    return STATUS_SUCCESS;
}

NTSTATUS
CDevice::OnD0Exit(
    _In_ WDFDEVICE Device,
    _In_ WDF_POWER_DEVICE_STATE /*TargetState*/
)
{
    //
    // A software GNSS has no hardware power, but the WDF lifecycle still
    // applies: before leaving D0 (disable, removal, sleep) stop the active
    // fix session so that no pending GET_FIXDATA request outlives it.
    //
    TraceEvents(TRACE_LEVEL_INFORMATION, TRACE_DEVICE, "%!FUNC! D0Exit");

    CDevice* pDevice = GetDeviceObject(Device);
    if (pDevice != nullptr && pDevice->_Queue != nullptr)
    {
        pDevice->_Queue->StopSessions();
    }

    return STATUS_SUCCESS;
}
