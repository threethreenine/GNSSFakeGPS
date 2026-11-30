/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

Module Name:

    Defaults.h

Abstract:

    Defaults and constants used within the FakeGPS UMDF 2 GNSS driver.

Environment:

    driver

--*/

#pragma once

#define GNSS_DRIVER_DDK_VERSION GNSS_DRIVER_VERSION_4
#define INVALID_SESSION_ID (0xFFFFFFFF)

//
// Horizontal accuracy reported when the client did not supply one.
// (The Microsoft sample reports 10 m as well.)
//
#define FAKEGPS_DEFAULT_HORIZONTAL_ACCURACY_METERS 10UL

//
// How "not provided" optional values (altitude, speed, heading) are reported
// in GNSS_FIXDATA_BASIC.  The DDI documents NaN as "unavailable"; the
// Microsoft sample reports 0.0.  Set to 0 to mimic the sample exactly
// (note that heading 0.0 then reads as "true north").
//
#define FAKEGPS_REPORT_UNAVAILABLE_AS_NAN 1

#if FAKEGPS_REPORT_UNAVAILABLE_AS_NAN
    #define FAKEGPS_UNAVAILABLE_VALUE (std::numeric_limits<double>::quiet_NaN())
#else
    #define FAKEGPS_UNAVAILABLE_VALUE (0.0)
#endif

#define INIT_POD_GNSS_STRUCT(pName) \
    memset((pName), 0, sizeof(*(pName))); \
    (pName)->Size = sizeof(*(pName)); \
    (pName)->Version = GNSS_DRIVER_DDK_VERSION
