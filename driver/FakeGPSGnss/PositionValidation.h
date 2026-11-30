/*++

Module Name:

    PositionValidation.h

Abstract:

    Pure, header-only validation / normalisation of FAKEGPS_POSITION_V1.

    No WDK dependency on purpose: the driver, the CLI and the host-side unit
    tests all use exactly this code.  The driver always re-validates what it
    receives - the CLI check is only for friendlier error messages.

--*/

#pragma once

#include "FakeGpsIoctl.h"

#include <cmath>

namespace FakeGps
{
    constexpr double kMinLatitude  = -90.0;
    constexpr double kMaxLatitude  =  90.0;
    constexpr double kMinLongitude = -180.0;
    constexpr double kMaxLongitude =  180.0;

    // A FILETIME must stay below 2^63 to be convertible by the Win32 time APIs.
    constexpr ULONGLONG kFileTimeLimit = 0x8000000000000000ULL;

    enum class PositionCheck
    {
        Ok = 0,
        BadSizeOrVersion,
        BadFlagsOrReserved,
        BadLatitude,
        BadLongitude,
        BadAltitude,
        BadHorizontalAccuracy,
        BadVerticalAccuracy,
        BadSpeed,
        BadHeading,
        BadTimestamp
    };

    inline const char* ToString(PositionCheck check)
    {
        switch (check)
        {
        case PositionCheck::Ok:                    return "ok";
        case PositionCheck::BadSizeOrVersion:      return "bad size or version";
        case PositionCheck::BadFlagsOrReserved:    return "bad flags or reserved";
        case PositionCheck::BadLatitude:           return "latitude out of range";
        case PositionCheck::BadLongitude:          return "longitude out of range";
        case PositionCheck::BadAltitude:           return "altitude invalid";
        case PositionCheck::BadHorizontalAccuracy: return "horizontal accuracy invalid";
        case PositionCheck::BadVerticalAccuracy:   return "vertical accuracy invalid";
        case PositionCheck::BadSpeed:              return "speed invalid";
        case PositionCheck::BadHeading:            return "heading invalid";
        case PositionCheck::BadTimestamp:          return "timestamp invalid";
        }
        return "unknown";
    }

    inline bool IsFiniteNumber(double value)
    {
        return std::isfinite(value);
    }

    // Maps any finite angle into [0, 360).
    inline double NormalizeHeading(double degrees)
    {
        double h = std::fmod(degrees, 360.0);
        if (h < 0.0)
        {
            h += 360.0;
        }
        // (-1e-20 + 360.0) rounds to exactly 360.0.
        if (h >= 360.0)
        {
            h = 0.0;
        }
        return h;
    }

    // GNSS_FIXDATA_ACCURACY::HorizontalAccuracy is a ULONG in metres.
    // Rounds up (never promises better accuracy than requested), at least 1.
    inline ULONG AccuracyMetersToUlong(double meters)
    {
        if (!(meters > 1.0))            // also catches NaN
        {
            return 1UL;
        }
        if (meters >= 4294967295.0)
        {
            return 0xFFFFFFFFUL;
        }
        return static_cast<ULONG>(std::ceil(meters));
    }

    //
    // Validates |in| and writes a normalised copy to |out|:
    //   * Size/Version/Reserved/Flags are checked;
    //   * fields whose flag is not set are cleared to 0;
    //   * heading is normalised to [0, 360);
    //   * TimestampUtc100ns is kept only with FAKEGPS_POS_HAS_TIMESTAMP
    //     (the caller stamps the time otherwise).
    // |out| is only written when the result is PositionCheck::Ok.
    //
    inline PositionCheck ValidateAndNormalize(const FAKEGPS_POSITION_V1& in,
                                              FAKEGPS_POSITION_V1* out)
    {
        if (out == nullptr)
        {
            return PositionCheck::BadSizeOrVersion;
        }

        if (in.Size < sizeof(FAKEGPS_POSITION_V1) ||
            in.Version != FAKEGPS_PROTOCOL_VERSION)
        {
            return PositionCheck::BadSizeOrVersion;
        }

        if (in.Reserved != 0 || (in.Flags & ~FAKEGPS_POS_FLAGS_ALL) != 0)
        {
            return PositionCheck::BadFlagsOrReserved;
        }

        if (!IsFiniteNumber(in.LatitudeDegrees) ||
            in.LatitudeDegrees < kMinLatitude || in.LatitudeDegrees > kMaxLatitude)
        {
            return PositionCheck::BadLatitude;
        }

        if (!IsFiniteNumber(in.LongitudeDegrees) ||
            in.LongitudeDegrees < kMinLongitude || in.LongitudeDegrees > kMaxLongitude)
        {
            return PositionCheck::BadLongitude;
        }

        const ULONG f = in.Flags;

        if ((f & FAKEGPS_POS_HAS_ALTITUDE) && !IsFiniteNumber(in.AltitudeMeters))
        {
            return PositionCheck::BadAltitude;
        }
        if ((f & FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY) &&
            (!IsFiniteNumber(in.HorizontalAccuracyMeters) || in.HorizontalAccuracyMeters < 0.0))
        {
            return PositionCheck::BadHorizontalAccuracy;
        }
        if ((f & FAKEGPS_POS_HAS_VERTICAL_ACCURACY) &&
            (!IsFiniteNumber(in.VerticalAccuracyMeters) || in.VerticalAccuracyMeters < 0.0))
        {
            return PositionCheck::BadVerticalAccuracy;
        }
        if ((f & FAKEGPS_POS_HAS_SPEED) &&
            (!IsFiniteNumber(in.SpeedMetersPerSecond) || in.SpeedMetersPerSecond < 0.0))
        {
            return PositionCheck::BadSpeed;
        }
        if ((f & FAKEGPS_POS_HAS_HEADING) && !IsFiniteNumber(in.HeadingDegrees))
        {
            return PositionCheck::BadHeading;
        }
        if ((f & FAKEGPS_POS_HAS_TIMESTAMP) &&
            (in.TimestampUtc100ns == 0 || in.TimestampUtc100ns >= kFileTimeLimit))
        {
            return PositionCheck::BadTimestamp;
        }

        FAKEGPS_POSITION_V1 result = {};
        result.Size = sizeof(FAKEGPS_POSITION_V1);
        result.Version = FAKEGPS_PROTOCOL_VERSION;
        result.Flags = f;
        result.LatitudeDegrees = in.LatitudeDegrees;
        result.LongitudeDegrees = in.LongitudeDegrees;

        if (f & FAKEGPS_POS_HAS_ALTITUDE)            result.AltitudeMeters = in.AltitudeMeters;
        if (f & FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY) result.HorizontalAccuracyMeters = in.HorizontalAccuracyMeters;
        if (f & FAKEGPS_POS_HAS_VERTICAL_ACCURACY)   result.VerticalAccuracyMeters = in.VerticalAccuracyMeters;
        if (f & FAKEGPS_POS_HAS_SPEED)               result.SpeedMetersPerSecond = in.SpeedMetersPerSecond;
        if (f & FAKEGPS_POS_HAS_HEADING)             result.HeadingDegrees = NormalizeHeading(in.HeadingDegrees);
        if (f & FAKEGPS_POS_HAS_TIMESTAMP)           result.TimestampUtc100ns = in.TimestampUtc100ns;

        *out = result;
        return PositionCheck::Ok;
    }
}
