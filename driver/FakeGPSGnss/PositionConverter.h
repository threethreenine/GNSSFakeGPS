/*++

Module Name:

    PositionConverter.h

Abstract:

    Converts a FakeGPS position snapshot into the WDK's GNSS_FIXDATA.

Environment:

    Windows User-Mode Driver Framework

--*/

#pragma once

#include "FakeGpsIoctl.h"

class CPositionConverter
{
public:
    // Builds a GNSS_FIXDATA from |position| (a snapshot from CPositionState).
    //
    // On failure *Fix is left untouched: a fix that looks successful is never
    // built from invalid data.
    static NTSTATUS ToGnssFix(_In_ const FAKEGPS_POSITION_V1& position,
                              _In_ ULONG FixSessionId,
                              _In_ BOOL IsFinalFix,
                              _Out_ PGNSS_FIXDATA Fix);
};
