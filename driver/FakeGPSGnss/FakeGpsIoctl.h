/*++

Module Name:

    FakeGpsIoctl.h

Abstract:

    FakeGPS private control protocol (version 1).

    This header is shared by the UMDF 2 driver and the user-mode client.
    It must stay free of C++ library types, pointers and compiler-specific
    layouts: it is an ABI between two separately built binaries.

    These IOCTLs are NOT part of the Windows GNSS DDI.  The standard
    IOCTL_GNSS_* interface is untouched and keeps working next to them.

--*/

#pragma once

#include <windows.h>
#include <winioctl.h>
#include <wtypesbase.h>

// -------------------------------------------------------------------------
// IOCTL codes.  Device types >= 0x8000 are reserved for customers.
// Access bits are enforced by the I/O manager against the handle's granted
// access: Set/Reset need FILE_WRITE_DATA, Get/Status need FILE_READ_DATA.
// -------------------------------------------------------------------------

#define FILE_DEVICE_FAKEGPS 0x8337

#define IOCTL_FAKEGPS_SET_POSITION \
    CTL_CODE(FILE_DEVICE_FAKEGPS, 0x800, METHOD_BUFFERED, FILE_WRITE_DATA)

#define IOCTL_FAKEGPS_GET_POSITION \
    CTL_CODE(FILE_DEVICE_FAKEGPS, 0x801, METHOD_BUFFERED, FILE_READ_DATA)

#define IOCTL_FAKEGPS_GET_STATUS \
    CTL_CODE(FILE_DEVICE_FAKEGPS, 0x802, METHOD_BUFFERED, FILE_READ_DATA)

#define IOCTL_FAKEGPS_RESET_POSITION \
    CTL_CODE(FILE_DEVICE_FAKEGPS, 0x803, METHOD_BUFFERED, FILE_WRITE_DATA)

#define FAKEGPS_PROTOCOL_VERSION 1

// Hardware ID of the software-enumerated device (must match the INF).
#define FAKEGPS_HARDWARE_ID L"Root\\FakeGPSGnss"

// -------------------------------------------------------------------------
// FAKEGPS_POSITION_V1::Flags
//
// Optional fields are only meaningful when their flag is set.  The driver
// never infers "present" from "value happens to be zero".  Latitude and
// longitude are mandatory and have no flag.
// -------------------------------------------------------------------------

#define FAKEGPS_POS_HAS_ALTITUDE            0x00000001UL
#define FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY 0x00000002UL
#define FAKEGPS_POS_HAS_VERTICAL_ACCURACY   0x00000004UL
#define FAKEGPS_POS_HAS_SPEED               0x00000008UL
#define FAKEGPS_POS_HAS_HEADING             0x00000010UL
#define FAKEGPS_POS_HAS_TIMESTAMP           0x00000020UL

#define FAKEGPS_POS_FLAGS_ALL \
    (FAKEGPS_POS_HAS_ALTITUDE | FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY | \
     FAKEGPS_POS_HAS_VERTICAL_ACCURACY | FAKEGPS_POS_HAS_SPEED |      \
     FAKEGPS_POS_HAS_HEADING | FAKEGPS_POS_HAS_TIMESTAMP)

typedef struct _FAKEGPS_POSITION_V1
{
    ULONG Size;                 // sizeof(FAKEGPS_POSITION_V1)
    ULONG Version;              // FAKEGPS_PROTOCOL_VERSION
    ULONG Flags;                // FAKEGPS_POS_*
    ULONG Reserved;             // must be 0

    DOUBLE LatitudeDegrees;     // [-90, 90]
    DOUBLE LongitudeDegrees;    // [-180, 180]
    DOUBLE AltitudeMeters;
    DOUBLE HorizontalAccuracyMeters;
    DOUBLE VerticalAccuracyMeters;
    DOUBLE SpeedMetersPerSecond;
    DOUBLE HeadingDegrees;      // normalised by the driver to [0, 360)

    // UTC FILETIME: 100 ns intervals since 1601-01-01 UTC.
    // Client-supplied only with FAKEGPS_POS_HAS_TIMESTAMP; otherwise the
    // driver stamps the time of the update (and reports "now" in each fix).
    ULONGLONG TimestampUtc100ns;
} FAKEGPS_POSITION_V1, *PFAKEGPS_POSITION_V1;

typedef struct _FAKEGPS_STATUS_V1
{
    ULONG Size;
    ULONG Version;
    ULONG IsPositionValid;
    ULONG IsLocationServiceEnabled;   // as last told by the GNSS adapter
    ULONG IsFixSessionActive;
    ULONG LastError;                  // NTSTATUS of the last rejected request
    ULONGLONG PositionSequence;       // +1 on every accepted Set / Reset
} FAKEGPS_STATUS_V1, *PFAKEGPS_STATUS_V1;

#ifdef __cplusplus
static_assert(sizeof(FAKEGPS_POSITION_V1) == 80, "FAKEGPS_POSITION_V1 ABI changed");
static_assert(sizeof(FAKEGPS_STATUS_V1) == 32, "FAKEGPS_STATUS_V1 ABI changed");
#endif

//
// IOCTL buffer contract (all METHOD_BUFFERED):
//
//   SET_POSITION    in : FAKEGPS_POSITION_V1
//                   out: optional FAKEGPS_STATUS_V1 (Sequence of this update)
//   GET_POSITION    out: FAKEGPS_POSITION_V1       (STATUS_NOT_FOUND if none set)
//   GET_STATUS      out: FAKEGPS_STATUS_V1
//   RESET_POSITION  out: optional FAKEGPS_STATUS_V1
//
