// Host-side test shim: the subset of the WDK's gnssdriver.h used by the
// portable FakeGPS sources.  Field names/types follow the Microsoft DDI docs
// (GNSS_FIXDATA, GNSS_FIXDATA_BASIC, GNSS_FIXDATA_ACCURACY, GNSS_EVENT ...).
// Layout is NOT binary compatible with the real header; never use it for
// anything but these tests.
#pragma once
#include "windows.h"

enum { GNSS_DRIVER_VERSION_1 = 1, GNSS_DRIVER_VERSION_2 = 2, GNSS_DRIVER_VERSION_4 = 4 };

#define GNSS_FIXDETAIL_BASIC    0x00000001UL
#define GNSS_FIXDETAIL_ACCURACY 0x00000002UL
#define GNSS_FIXDETAIL_SATELLITE 0x00000004UL

typedef struct { ULONG Size; ULONG Version; DOUBLE Latitude; DOUBLE Longitude; DOUBLE Altitude; DOUBLE Speed; DOUBLE Heading; } GNSS_FIXDATA_BASIC;
typedef struct { ULONG Size; ULONG Version; ULONG HorizontalAccuracy; ULONG AltitudeAccuracy; DOUBLE PositionDilutionOfPrecision; } GNSS_FIXDATA_ACCURACY;
typedef struct { ULONG Size; ULONG Version; } GNSS_FIXDATA_SATELLITE;

typedef struct
{
    ULONG Size;
    ULONG Version;
    ULONG FixSessionID;
    FILETIME FixTimeStamp;
    BOOL IsFinalFix;
    NTSTATUS FixStatus;
    ULONG FixLevelOfDetails;
    GNSS_FIXDATA_BASIC BasicData;
    GNSS_FIXDATA_ACCURACY AccuracyData;
    GNSS_FIXDATA_SATELLITE SatelliteData;
} GNSS_FIXDATA, *PGNSS_FIXDATA;

typedef enum { GNSS_Event_FixAvailable = 1 } GNSS_EVENT_TYPE;

typedef struct
{
    ULONG Size;
    ULONG Version;
    GNSS_EVENT_TYPE EventType;
    ULONG EventDataSize;
    union
    {
        GNSS_FIXDATA FixData;
        BYTE Padding[1024];
    };
} GNSS_EVENT, *PGNSS_EVENT;

typedef enum { GNSS_FixSession_SingleShot = 0, GNSS_FixSession_Tracking = 1 } GNSS_FIXSESSION_TYPE;

typedef struct
{
    ULONG Size;
    ULONG Version;
    ULONG FixSessionID;
    GNSS_FIXSESSION_TYPE SessionType;
    ULONG Reserved[8];
} GNSS_FIXSESSION_PARAM, *PGNSS_FIXSESSION_PARAM;

typedef struct { ULONG Size; ULONG Version; ULONG FixSessionID; } GNSS_STOPFIXSESSION_PARAM, *PGNSS_STOPFIXSESSION_PARAM;
