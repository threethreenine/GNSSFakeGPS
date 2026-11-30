// Host-side unit tests for PositionValidation.h (the code shared by the
// driver, the CLI and these tests).  Covers the validation matrix of the
// FakeGPS 2.0 manual: boundaries, NaN/Inf, flags, heading normalisation,
// timestamps and the wire-format sizes.

#include "PositionValidation.h"

#include <cstdio>
#include <limits>

using namespace FakeGps;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

static FAKEGPS_POSITION_V1 Make(double lat, double lon, ULONG flags = 0)
{
    FAKEGPS_POSITION_V1 p = {};
    p.Size = sizeof(p);
    p.Version = FAKEGPS_PROTOCOL_VERSION;
    p.Flags = flags;
    p.LatitudeDegrees = lat;
    p.LongitudeDegrees = lon;
    return p;
}

static PositionCheck Run(const FAKEGPS_POSITION_V1& in, FAKEGPS_POSITION_V1* out = nullptr)
{
    FAKEGPS_POSITION_V1 tmp = {};
    return ValidateAndNormalize(in, out ? out : &tmp);
}

int main()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    // ---- wire format
    CHECK(sizeof(FAKEGPS_POSITION_V1) == 80);
    CHECK(sizeof(FAKEGPS_STATUS_V1) == 32);

    // ---- coordinates: boundaries
    CHECK(Run(Make(0, 0)) == PositionCheck::Ok);
    CHECK(Run(Make(90.0, 180.0)) == PositionCheck::Ok);
    CHECK(Run(Make(-90.0, -180.0)) == PositionCheck::Ok);
    CHECK(Run(Make(90.0001, 0)) == PositionCheck::BadLatitude);
    CHECK(Run(Make(-90.0001, 0)) == PositionCheck::BadLatitude);
    CHECK(Run(Make(0, 180.0001)) == PositionCheck::BadLongitude);
    CHECK(Run(Make(0, -180.0001)) == PositionCheck::BadLongitude);

    // ---- coordinates: NaN / Inf
    CHECK(Run(Make(nan, 0)) == PositionCheck::BadLatitude);
    CHECK(Run(Make(inf, 0)) == PositionCheck::BadLatitude);
    CHECK(Run(Make(-inf, 0)) == PositionCheck::BadLatitude);
    CHECK(Run(Make(0, nan)) == PositionCheck::BadLongitude);
    CHECK(Run(Make(0, inf)) == PositionCheck::BadLongitude);

    // ---- size / version / reserved / flags
    {
        FAKEGPS_POSITION_V1 p = Make(1, 1);
        p.Size = sizeof(p) - 1;
        CHECK(Run(p) == PositionCheck::BadSizeOrVersion);
        p = Make(1, 1);
        p.Size = sizeof(p) + 16;                 // larger (newer) struct is accepted
        CHECK(Run(p) == PositionCheck::Ok);
        p = Make(1, 1);
        p.Version = 2;
        CHECK(Run(p) == PositionCheck::BadSizeOrVersion);
        p = Make(1, 1);
        p.Reserved = 1;
        CHECK(Run(p) == PositionCheck::BadFlagsOrReserved);
        p = Make(1, 1, 0x80000000UL);
        CHECK(Run(p) == PositionCheck::BadFlagsOrReserved);
        CHECK(ValidateAndNormalize(p, nullptr) == PositionCheck::BadSizeOrVersion);
    }

    // ---- optional fields are only checked (and kept) when flagged
    {
        FAKEGPS_POSITION_V1 p = Make(10, 20);
        p.AltitudeMeters = nan;                  // garbage in an unflagged field is ignored...
        p.SpeedMetersPerSecond = -5;
        p.HorizontalAccuracyMeters = inf;
        FAKEGPS_POSITION_V1 out = {};
        CHECK(Run(p, &out) == PositionCheck::Ok);
        CHECK(out.AltitudeMeters == 0.0);        // ...and cleared in the normalised copy
        CHECK(out.SpeedMetersPerSecond == 0.0);
        CHECK(out.HorizontalAccuracyMeters == 0.0);
        CHECK(out.Flags == 0);
    }

    // ---- altitude
    {
        FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_ALTITUDE);
        p.AltitudeMeters = -430.5;               // Dead Sea: negative is fine
        CHECK(Run(p) == PositionCheck::Ok);
        p.AltitudeMeters = nan;
        CHECK(Run(p) == PositionCheck::BadAltitude);
        p.AltitudeMeters = inf;
        CHECK(Run(p) == PositionCheck::BadAltitude);
    }

    // ---- accuracy
    {
        FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY);
        p.HorizontalAccuracyMeters = 0.0;
        CHECK(Run(p) == PositionCheck::Ok);
        p.HorizontalAccuracyMeters = -0.1;
        CHECK(Run(p) == PositionCheck::BadHorizontalAccuracy);
        p.HorizontalAccuracyMeters = nan;
        CHECK(Run(p) == PositionCheck::BadHorizontalAccuracy);

        FAKEGPS_POSITION_V1 v = Make(1, 1, FAKEGPS_POS_HAS_VERTICAL_ACCURACY);
        v.VerticalAccuracyMeters = -1;
        CHECK(Run(v) == PositionCheck::BadVerticalAccuracy);
        v.VerticalAccuracyMeters = 3;
        CHECK(Run(v) == PositionCheck::Ok);
    }

    // ---- speed
    {
        FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_SPEED);
        p.SpeedMetersPerSecond = 0.0;
        CHECK(Run(p) == PositionCheck::Ok);
        p.SpeedMetersPerSecond = -0.001;
        CHECK(Run(p) == PositionCheck::BadSpeed);
        p.SpeedMetersPerSecond = inf;
        CHECK(Run(p) == PositionCheck::BadSpeed);
    }

    // ---- heading normalisation
    {
        const double inputs[]   = { 0.0, 359.9, 360.0, 720.0, -90.0, -360.0, 450.0, -0.0000000000000001 };
        const double expected[] = { 0.0, 359.9,   0.0,   0.0, 270.0,   0.0,  90.0,   0.0 };
        for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i)
        {
            FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_HEADING);
            p.HeadingDegrees = inputs[i];
            FAKEGPS_POSITION_V1 out = {};
            CHECK(Run(p, &out) == PositionCheck::Ok);
            CHECK(std::fabs(out.HeadingDegrees - expected[i]) < 1e-9);
            CHECK(out.HeadingDegrees >= 0.0 && out.HeadingDegrees < 360.0);
        }
        FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_HEADING);
        p.HeadingDegrees = nan;
        CHECK(Run(p) == PositionCheck::BadHeading);
    }

    // ---- timestamp
    {
        FAKEGPS_POSITION_V1 p = Make(1, 1, FAKEGPS_POS_HAS_TIMESTAMP);
        p.TimestampUtc100ns = 0;
        CHECK(Run(p) == PositionCheck::BadTimestamp);
        p.TimestampUtc100ns = 0x8000000000000000ULL;
        CHECK(Run(p) == PositionCheck::BadTimestamp);
        p.TimestampUtc100ns = 133800000000000000ULL;
        FAKEGPS_POSITION_V1 out = {};
        CHECK(Run(p, &out) == PositionCheck::Ok);
        CHECK(out.TimestampUtc100ns == 133800000000000000ULL);

        // unflagged timestamp is dropped (the driver stamps the time itself)
        FAKEGPS_POSITION_V1 q = Make(1, 1);
        q.TimestampUtc100ns = 12345;
        CHECK(Run(q, &out) == PositionCheck::Ok);
        CHECK(out.TimestampUtc100ns == 0);
    }

    // ---- *out is untouched on failure
    {
        FAKEGPS_POSITION_V1 out = Make(7, 8);
        FAKEGPS_POSITION_V1 bad = Make(95, 0);
        CHECK(ValidateAndNormalize(bad, &out) == PositionCheck::BadLatitude);
        CHECK(out.LatitudeDegrees == 7.0 && out.LongitudeDegrees == 8.0);
    }

    // ---- idempotence: normalising a normalised copy changes nothing
    {
        FAKEGPS_POSITION_V1 p = Make(-33.8688, 151.2093,
            FAKEGPS_POS_HAS_ALTITUDE | FAKEGPS_POS_HAS_HEADING | FAKEGPS_POS_HAS_SPEED | FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY);
        p.AltitudeMeters = 58;
        p.HeadingDegrees = -45;
        p.SpeedMetersPerSecond = 1.4;
        p.HorizontalAccuracyMeters = 4.2;
        FAKEGPS_POSITION_V1 a = {}, b = {};
        CHECK(Run(p, &a) == PositionCheck::Ok);
        CHECK(Run(a, &b) == PositionCheck::Ok);
        CHECK(std::memcmp(&a, &b, sizeof(a)) == 0);
    }

    // ---- accuracy -> GNSS ULONG meters
    CHECK(AccuracyMetersToUlong(0.0) == 1);
    CHECK(AccuracyMetersToUlong(0.4) == 1);
    CHECK(AccuracyMetersToUlong(1.0) == 1);
    CHECK(AccuracyMetersToUlong(1.01) == 2);
    CHECK(AccuracyMetersToUlong(10.0) == 10);
    CHECK(AccuracyMetersToUlong(10.2) == 11);
    CHECK(AccuracyMetersToUlong(1e300) == 0xFFFFFFFFUL);
    CHECK(AccuracyMetersToUlong(4294967295.0) == 0xFFFFFFFFUL);
    CHECK(AccuracyMetersToUlong(nan) == 1);

    std::printf("position validation: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
