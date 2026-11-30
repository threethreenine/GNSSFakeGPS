/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    FixHandler.h

Abstract:

    This module contains the type definitions of the fix logic of the
    FakeGPS UMDF 2 GNSS driver.

Environment:

    Windows User-Mode Driver Framework

--*/

#pragma once

#include "FixSession.h"

class CPositionState;

class CFixHandler
{
public:
    NTSTATUS Initialize(_In_ WDFQUEUE Queue, _In_ CPositionState* PositionState);

    NTSTATUS StartFix(_In_ WDFREQUEST Request, _In_ BOOL LocationServiceEnabled);
    NTSTATUS StopFix(_In_ WDFREQUEST Request);
    NTSTATUS GetFixRequest(_In_ WDFREQUEST Request);
    NTSTATUS ModifyFix(_In_ WDFREQUEST Request);

    // Stops the active session regardless of its id (location service off,
    // D0 exit).  (Renamed from the sample's StopExistingSinglsShotFix.)
    NTSTATUS StopExistingSingleShotFix();

    // FakeGPS position injection
    void OnPositionUpdated();
    void OnPositionReset();
    bool IsFixSessionActive() const;

private:
    // Session objects (single shot, distance tracking etc.)
    CFixSession _SingleShotSession;

    ULONG _CurrentSingleShotSessionId = INVALID_SESSION_ID;
};
