/*++

Module Name:

    PositionConverter.cpp

Abstract:

    See PositionConverter.h.

    GNSS structure layouts and version macros come from the installed WDK
    gnssdriver.h - never from the legacy Sensor API field names.

    Not reportable through the DDI:
      * vertical accuracy - GNSS_FIXDATA_ACCURACY::AltitudeAccuracy is
        "reserved, do not use".  It is stored and readable through the
        private IOCTLs but not forwarded to Windows.

Environment:

    Windows User-Mode Driver Framework

--*/

#include "precomp.h"
#include "Trace.h"
#include "Defaults.h"
#include "PositionValidation.h"
#include "PositionState.h"
#include "PositionConverter.h"

#include "PositionConverter.tmh"


NTSTATUS
CPositionConverter::ToGnssFix(
    _In_ const FAKEGPS_POSITION_V1& position,
    _In_ ULONG FixSessionId,
    _In_ BOOL IsFinalFix,
    _Out_ PGNSS_FIXDATA Fix
)
{
    if (Fix == nullptr)
    {
        return STATUS_INVALID_PARAMETER;
    }

    // Defense in depth: the snapshot was validated when it was stored, but a
    // fix is never built from anything that does not pass validation now.
    FAKEGPS_POSITION_V1 p = {};
    const FakeGps::PositionCheck check = FakeGps::ValidateAndNormalize(position, &p);
    if (check != FakeGps::PositionCheck::Ok)
    {
        TraceEvents(TRACE_LEVEL_ERROR, TRACE_POSITION,
                    "ToGnssFix: invalid snapshot (%s)", FakeGps::ToString(check));
        return STATUS_INVALID_PARAMETER;
    }

    // Always report the time of the fix itself unless the client pinned one.
    const ULONGLONG timestamp =
        (p.Flags & FAKEGPS_POS_HAS_TIMESTAMP) ? p.TimestampUtc100ns : CurrentUtcFileTime100ns();

    GNSS_FIXDATA fix;
    INIT_POD_GNSS_STRUCT(&fix);

    fix.FixSessionID = FixSessionId;
    fix.FixTimeStamp.dwLowDateTime = static_cast<DWORD>(timestamp & 0xFFFFFFFFULL);
    fix.FixTimeStamp.dwHighDateTime = static_cast<DWORD>(timestamp >> 32);
    fix.IsFinalFix = IsFinalFix;
    fix.FixStatus = STATUS_SUCCESS;
    fix.FixLevelOfDetails = GNSS_FIXDETAIL_BASIC | GNSS_FIXDETAIL_ACCURACY;

    fix.BasicData.Size = sizeof(GNSS_FIXDATA_BASIC);
    fix.BasicData.Version = GNSS_DRIVER_DDK_VERSION;
    fix.BasicData.Latitude = p.LatitudeDegrees;
    fix.BasicData.Longitude = p.LongitudeDegrees;
    fix.BasicData.Altitude =
        (p.Flags & FAKEGPS_POS_HAS_ALTITUDE) ? p.AltitudeMeters : FAKEGPS_UNAVAILABLE_VALUE;
    fix.BasicData.Speed =
        (p.Flags & FAKEGPS_POS_HAS_SPEED) ? p.SpeedMetersPerSecond : FAKEGPS_UNAVAILABLE_VALUE;
    fix.BasicData.Heading =
        (p.Flags & FAKEGPS_POS_HAS_HEADING) ? p.HeadingDegrees : FAKEGPS_UNAVAILABLE_VALUE;

    fix.AccuracyData.Size = sizeof(GNSS_FIXDATA_ACCURACY);
    fix.AccuracyData.Version = GNSS_DRIVER_DDK_VERSION;
    fix.AccuracyData.HorizontalAccuracy =
        (p.Flags & FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY)
            ? FakeGps::AccuracyMetersToUlong(p.HorizontalAccuracyMeters)
            : FAKEGPS_DEFAULT_HORIZONTAL_ACCURACY_METERS;

    *Fix = fix;
    return STATUS_SUCCESS;
}
