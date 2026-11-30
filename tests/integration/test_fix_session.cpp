// Host-side tests of the real FixSession / FixHandler / PositionState /
// PositionConverter sources against a fake WDF queue (tests/shim/wdf.h).
//
// They check the properties the driver depends on:
//   * a GET_FIXDATA request is completed exactly once, whatever the order of
//     Start / GetFix / Set / Stop / Reset;
//   * the newest position always wins (pending request or cache);
//   * stop / location-service-off purge pending requests;
//   * GNSS_FIXDATA fields are filled as documented;
//   * the locking holds up under concurrent updates.

#include "precomp.h"
#include "Defaults.h"
#include "FakeGpsIoctl.h"
#include "PositionState.h"
#include "PositionConverter.h"
#include "FixSession.h"
#include "FixHandler.h"

#include <atomic>
#include <cstdio>
#include <thread>

static std::atomic<int> g_failures{0};
static std::atomic<int> g_checks{0};

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

// ------------------------------------------------------------------ helpers

static FakeRequest* NewRequest(size_t inBytes, size_t outBytes)
{
    FakeRequest* r = new FakeRequest();   // intentionally leaked (test process)
    r->in.assign(inBytes, 0);
    r->out.assign(outBytes, 0xCD);        // poison: the driver must clear it
    return r;
}

static FakeRequest* StartRequest(ULONG id)
{
    FakeRequest* r = NewRequest(sizeof(GNSS_FIXSESSION_PARAM), 0);
    GNSS_FIXSESSION_PARAM p = {};
    p.Size = sizeof(p);
    p.Version = GNSS_DRIVER_DDK_VERSION;
    p.FixSessionID = id;
    p.SessionType = GNSS_FixSession_SingleShot;
    std::memcpy(r->in.data(), &p, sizeof(p));
    return r;
}

static FakeRequest* StopRequest(ULONG id)
{
    FakeRequest* r = NewRequest(sizeof(GNSS_STOPFIXSESSION_PARAM), 0);
    GNSS_STOPFIXSESSION_PARAM p = {};
    p.Size = sizeof(p);
    p.Version = GNSS_DRIVER_DDK_VERSION;
    p.FixSessionID = id;
    std::memcpy(r->in.data(), &p, sizeof(p));
    return r;
}

static FakeRequest* GetFixRequest(ULONG id, size_t outBytes = sizeof(GNSS_EVENT))
{
    FakeRequest* r = NewRequest(sizeof(ULONG), outBytes);
    std::memcpy(r->in.data(), &id, sizeof(id));
    return r;
}

static FAKEGPS_POSITION_V1 Pos(double lat, double lon, ULONG flags = 0)
{
    FAKEGPS_POSITION_V1 p = {};
    p.Size = sizeof(p);
    p.Version = FAKEGPS_PROTOCOL_VERSION;
    p.Flags = flags;
    p.LatitudeDegrees = lat;
    p.LongitudeDegrees = lon;
    return p;
}

static const GNSS_EVENT* EventOf(FakeRequest* r)
{
    return reinterpret_cast<const GNSS_EVENT*>(r->out.data());
}

struct Rig
{
    FakeDevice device;
    WDFQUEUE mainQueue = nullptr;
    CPositionState state;
    CFixHandler handler;

    Rig()
    {
        WDF_IO_QUEUE_CONFIG cfg;
        WDF_IO_QUEUE_CONFIG_INIT(&cfg, WdfIoQueueDispatchSequential);
        WdfIoQueueCreate(&device, &cfg, nullptr, &mainQueue);
        CHECK(NT_SUCCESS(handler.Initialize(mainQueue, &state)));
    }

    // What CQueue::SetFakeGpsPosition does.
    NTSTATUS Set(const FAKEGPS_POSITION_V1& p)
    {
        NTSTATUS s = state.SetPosition(p, nullptr);
        if (NT_SUCCESS(s)) { handler.OnPositionUpdated(); }
        return s;
    }
    // What CQueue::ResetFakeGpsPosition does.
    void Reset()
    {
        state.Reset(nullptr);
        handler.OnPositionReset();
    }
    NTSTATUS Start(ULONG id, BOOL serviceEnabled = TRUE)
    {
        return handler.StartFix(StartRequest(id), serviceEnabled);
    }
    NTSTATUS Stop(ULONG id) { return handler.StopFix(StopRequest(id)); }
};

// -------------------------------------------------------------------- tests

static void TestPendingThenSet()
{
    Rig rig;
    CHECK(rig.Start(7) == STATUS_SUCCESS);
    CHECK(rig.handler.IsFixSessionActive());

    FakeRequest* req = GetFixRequest(7);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    CHECK(req->completions == 0);                  // no position yet: waits

    CHECK(rig.Set(Pos(12.5, -45.25)) == STATUS_SUCCESS);
    CHECK(req->completions == 1);
    CHECK(req->status == STATUS_SUCCESS);

    const GNSS_EVENT* ev = EventOf(req);
    CHECK(ev->EventType == GNSS_Event_FixAvailable);
    CHECK(ev->EventDataSize == sizeof(GNSS_FIXDATA));
    CHECK(ev->Size == FIELD_OFFSET(GNSS_EVENT, FixData) + sizeof(GNSS_FIXDATA));
    CHECK(ev->FixData.FixSessionID == 7);
    CHECK(ev->FixData.IsFinalFix == TRUE);
    CHECK(ev->FixData.FixStatus == STATUS_SUCCESS);
    CHECK(ev->FixData.FixLevelOfDetails == (GNSS_FIXDETAIL_BASIC | GNSS_FIXDETAIL_ACCURACY));
    CHECK(ev->FixData.BasicData.Latitude == 12.5);
    CHECK(ev->FixData.BasicData.Longitude == -45.25);
    CHECK(ev->FixData.AccuracyData.HorizontalAccuracy == FAKEGPS_DEFAULT_HORIZONTAL_ACCURACY_METERS);
    // unavailable optional fields are NaN (FAKEGPS_REPORT_UNAVAILABLE_AS_NAN)
    CHECK(std::isnan(ev->FixData.BasicData.Altitude));
    CHECK(std::isnan(ev->FixData.BasicData.Speed));
    CHECK(std::isnan(ev->FixData.BasicData.Heading));
    // timestamp is "now": after 2020-01-01
    const uint64_t ts = ((uint64_t)ev->FixData.FixTimeStamp.dwHighDateTime << 32) | ev->FixData.FixTimeStamp.dwLowDateTime;
    CHECK(ts > 132223104000000000ULL);

    // single shot: a second update must not produce a second event...
    CHECK(rig.Set(Pos(1, 2)) == STATUS_SUCCESS);
    CHECK(req->completions == 1);

    // ...and must not leave a cached fix behind for a stray extra request
    FakeRequest* extra = GetFixRequest(7);
    CHECK(rig.handler.GetFixRequest(extra) == STATUS_PENDING);
    CHECK(extra->completions == 0);
}

static void TestSetBeforeRequest()
{
    Rig rig;
    CHECK(rig.Set(Pos(30, 40)) == STATUS_SUCCESS);
    CHECK(rig.Start(1) == STATUS_SUCCESS);

    FakeRequest* req = GetFixRequest(1);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);   // "handled"
    CHECK(req->completions == 1);                              // ...immediately
    CHECK(EventOf(req)->FixData.BasicData.Latitude == 30);
    CHECK(EventOf(req)->FixData.BasicData.Longitude == 40);
}

static void TestNewestPositionWinsInCache()
{
    Rig rig;
    CHECK(rig.Start(2) == STATUS_SUCCESS);
    CHECK(rig.Set(Pos(1, 1)) == STATUS_SUCCESS);   // cached
    CHECK(rig.Set(Pos(2, 2)) == STATUS_SUCCESS);   // cache refreshed
    CHECK(rig.Set(Pos(3, 3)) == STATUS_SUCCESS);

    FakeRequest* req = GetFixRequest(2);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    CHECK(req->completions == 1);
    CHECK(EventOf(req)->FixData.BasicData.Latitude == 3);

    // The cache was consumed: a further request waits (and is purged on Stop)
    FakeRequest* again = GetFixRequest(2);
    CHECK(rig.handler.GetFixRequest(again) == STATUS_PENDING);
    CHECK(again->completions == 0);
    CHECK(rig.Stop(2) == STATUS_SUCCESS);
    CHECK(again->completions == 1);
    CHECK(again->status == STATUS_CANCELLED);
}

static void TestOptionalFieldsAndAccuracy()
{
    Rig rig;
    FAKEGPS_POSITION_V1 p = Pos(48.8584, 2.2945,
        FAKEGPS_POS_HAS_ALTITUDE | FAKEGPS_POS_HAS_SPEED | FAKEGPS_POS_HAS_HEADING |
        FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY | FAKEGPS_POS_HAS_VERTICAL_ACCURACY | FAKEGPS_POS_HAS_TIMESTAMP);
    p.AltitudeMeters = 35.5;
    p.SpeedMetersPerSecond = 1.25;
    p.HeadingDegrees = -90;                 // -> 270
    p.HorizontalAccuracyMeters = 4.2;       // -> 5
    p.VerticalAccuracyMeters = 2.0;
    p.TimestampUtc100ns = 133800000000000000ULL;
    CHECK(rig.Set(p) == STATUS_SUCCESS);
    CHECK(rig.Start(3) == STATUS_SUCCESS);

    FakeRequest* req = GetFixRequest(3);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    const GNSS_FIXDATA& f = EventOf(req)->FixData;
    CHECK(f.BasicData.Altitude == 35.5);
    CHECK(f.BasicData.Speed == 1.25);
    CHECK(f.BasicData.Heading == 270.0);
    CHECK(f.AccuracyData.HorizontalAccuracy == 5);
    const uint64_t ts = ((uint64_t)f.FixTimeStamp.dwHighDateTime << 32) | f.FixTimeStamp.dwLowDateTime;
    CHECK(ts == 133800000000000000ULL);     // pinned timestamp is honoured
    // vertical accuracy is stored, readable, but not part of the GNSS fix
    FAKEGPS_POSITION_V1 back = {};
    CHECK(NT_SUCCESS(rig.state.GetPosition(&back)));
    CHECK(back.VerticalAccuracyMeters == 2.0);
}

static void TestStopPurgesAndRejectsLateRequests()
{
    Rig rig;
    CHECK(rig.Start(4) == STATUS_SUCCESS);
    FakeRequest* req = GetFixRequest(4);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    CHECK(req->completions == 0);

    CHECK(rig.Stop(4) == STATUS_SUCCESS);
    CHECK(req->completions == 1);
    CHECK(req->status == STATUS_CANCELLED);
    CHECK(!rig.handler.IsFixSessionActive());

    // After the stop a GetFix is rejected and NOT completed by the driver
    // (the caller completes it with the returned failure status).
    FakeRequest* late = GetFixRequest(4);
    CHECK(rig.handler.GetFixRequest(late) == STATUS_UNSUCCESSFUL);
    CHECK(late->completions == 0);

    // Position updates without a session are harmless
    CHECK(rig.Set(Pos(5, 5)) == STATUS_SUCCESS);
    CHECK(late->completions == 0);
}

static void TestLocationServiceOff()
{
    Rig rig;
    // Never start a session while the master switch is off
    CHECK(rig.Start(5, FALSE) == STATUS_UNSUCCESSFUL);
    CHECK(!rig.handler.IsFixSessionActive());

    CHECK(rig.Start(5, TRUE) == STATUS_SUCCESS);
    FakeRequest* req = GetFixRequest(5);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);

    // GNSS_SetLocationServiceEnabled(FALSE) -> driver stops the session
    CHECK(rig.handler.StopExistingSingleShotFix() == STATUS_SUCCESS);
    CHECK(req->completions == 1);
    CHECK(req->status == STATUS_CANCELLED);
    CHECK(!rig.handler.IsFixSessionActive());

    // The adapter's own stop afterwards is not an error
    CHECK(rig.Stop(5) == STATUS_SUCCESS);
    // and stopping when nothing runs is fine too
    CHECK(rig.handler.StopExistingSingleShotFix() == STATUS_SUCCESS);
}

static void TestResetClearsCachedFix()
{
    Rig rig;
    CHECK(rig.Start(6) == STATUS_SUCCESS);
    CHECK(rig.Set(Pos(9, 9)) == STATUS_SUCCESS);      // fix cached
    rig.Reset();                                      // position gone

    FakeRequest* req = GetFixRequest(6);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    CHECK(req->completions == 0);                     // must wait, not serve stale data

    FAKEGPS_POSITION_V1 p = {};
    CHECK(rig.state.GetPosition(&p) == STATUS_NOT_FOUND);

    CHECK(rig.Set(Pos(10, 10)) == STATUS_SUCCESS);
    CHECK(req->completions == 1);
    CHECK(EventOf(req)->FixData.BasicData.Latitude == 10);
}

static void TestSessionIdChecks()
{
    Rig rig;
    CHECK(rig.Start(10) == STATUS_SUCCESS);

    // GetFix for another session
    FakeRequest* wrong = GetFixRequest(11);
    CHECK(rig.handler.GetFixRequest(wrong) == STATUS_UNSUCCESSFUL);
    CHECK(wrong->completions == 0);

    // Stop for another session must not touch the running one
    CHECK(rig.Stop(11) == STATUS_UNSUCCESSFUL);
    CHECK(rig.handler.IsFixSessionActive());

    // A second start while acquiring is refused
    CHECK(rig.Start(12) == STATUS_DEVICE_BUSY);

    // Modify checks the id as well
    FakeRequest* mod = NewRequest(sizeof(GNSS_FIXSESSION_PARAM), 0);
    GNSS_FIXSESSION_PARAM mp = {};
    mp.Size = sizeof(mp);
    mp.FixSessionID = 99;
    mp.SessionType = GNSS_FixSession_SingleShot;
    std::memcpy(mod->in.data(), &mp, sizeof(mp));
    CHECK(rig.handler.ModifyFix(mod) == STATUS_UNSUCCESSFUL);
    mp.FixSessionID = 10;
    std::memcpy(mod->in.data(), &mp, sizeof(mp));
    CHECK(rig.handler.ModifyFix(mod) == STATUS_SUCCESS);

    // Tracking sessions are not supported (capability says so)
    FakeRequest* trk = NewRequest(sizeof(GNSS_FIXSESSION_PARAM), 0);
    GNSS_FIXSESSION_PARAM tp = {};
    tp.Size = sizeof(tp);
    tp.FixSessionID = 13;
    tp.SessionType = GNSS_FixSession_Tracking;
    std::memcpy(trk->in.data(), &tp, sizeof(tp));
    CHECK(rig.handler.StartFix(trk, TRUE) == STATUS_UNSUCCESSFUL);
}

static void TestNewSessionAfterFinalFixDoesNotServeStaleCache()
{
    Rig rig;
    CHECK(rig.Set(Pos(1, 1)) == STATUS_SUCCESS);
    CHECK(rig.Start(20) == STATUS_SUCCESS);
    FakeRequest* first = GetFixRequest(20);
    CHECK(rig.handler.GetFixRequest(first) == STATUS_PENDING);
    CHECK(first->completions == 1);

    // Adapter starts the next session without an explicit stop: allowed,
    // because the final fix was already delivered.
    CHECK(rig.Set(Pos(2, 2)) == STATUS_SUCCESS);
    CHECK(rig.Start(21) == STATUS_SUCCESS);

    FakeRequest* oldId = GetFixRequest(20);
    CHECK(rig.handler.GetFixRequest(oldId) == STATUS_UNSUCCESSFUL);
    CHECK(oldId->completions == 0);

    FakeRequest* second = GetFixRequest(21);
    CHECK(rig.handler.GetFixRequest(second) == STATUS_PENDING);
    CHECK(second->completions == 1);
    CHECK(EventOf(second)->FixData.FixSessionID == 21);
    CHECK(EventOf(second)->FixData.BasicData.Latitude == 2);
}

static void TestBufferProblems()
{
    Rig rig;
    CHECK(rig.Start(30) == STATUS_SUCCESS);

    // output buffer too small at request time: failure returned, not completed
    FakeRequest* small = GetFixRequest(30, 16);
    CHECK(rig.handler.GetFixRequest(small) == STATUS_BUFFER_TOO_SMALL);
    CHECK(small->completions == 0);

    // input buffer too small
    FakeRequest* noInput = NewRequest(1, sizeof(GNSS_EVENT));
    CHECK(rig.handler.GetFixRequest(noInput) == STATUS_BUFFER_TOO_SMALL);
    CHECK(noInput->completions == 0);

    // Buffer breaks while the request is parked: it is still completed
    // exactly once (with the error), never leaked.
    FakeRequest* shrinking = GetFixRequest(30);
    CHECK(rig.handler.GetFixRequest(shrinking) == STATUS_PENDING);
    shrinking->out.resize(8);
    CHECK(rig.Set(Pos(1, 1)) == STATUS_SUCCESS);
    CHECK(shrinking->completions == 1);
    CHECK(shrinking->status == STATUS_BUFFER_TOO_SMALL);
}

static void TestOutputBufferIsFullyCleared()
{
    Rig rig;
    CHECK(rig.Set(Pos(1, 1)) == STATUS_SUCCESS);
    CHECK(rig.Start(40) == STATUS_SUCCESS);
    FakeRequest* req = GetFixRequest(40, sizeof(GNSS_EVENT) + 64);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);
    // no poison byte (0xCD) may survive in the tail the driver did not fill
    bool leaked = false;
    for (size_t i = sizeof(GNSS_EVENT); i < req->out.size(); ++i) { if (req->out[i] == 0xCD) { leaked = true; } }
    CHECK(!leaked);
    CHECK(req->information == req->out.size());
}

static void TestInvalidPositionNeverReachesWindows()
{
    Rig rig;
    CHECK(rig.Start(50) == STATUS_SUCCESS);

    FakeRequest* req = GetFixRequest(50);
    CHECK(rig.handler.GetFixRequest(req) == STATUS_PENDING);

    // rejected by the state: no fix, the request keeps waiting
    FAKEGPS_POSITION_V1 bad = Pos(95, 0);
    CHECK(rig.Set(bad) == STATUS_INVALID_PARAMETER);
    bad = Pos(std::nan(""), 0);
    CHECK(rig.Set(bad) == STATUS_INVALID_PARAMETER);
    FAKEGPS_POSITION_V1 wrongVersion = Pos(1, 1);
    wrongVersion.Version = 2;
    CHECK(rig.Set(wrongVersion) == STATUS_REVISION_MISMATCH);
    CHECK(req->completions == 0);

    FAKEGPS_POSITION_V1 none = {};
    CHECK(rig.state.GetPosition(&none) == STATUS_NOT_FOUND);

    FAKEGPS_STATUS_V1 st = {};
    rig.state.GetStatus(&st);
    CHECK(st.IsPositionValid == 0);
    CHECK(st.LastError == (ULONG)STATUS_REVISION_MISMATCH);
    CHECK(st.PositionSequence == 0);

    // converter refuses garbage on its own as well
    GNSS_FIXDATA fix = {};
    fix.Size = 0xDEAD;
    CHECK(CPositionConverter::ToGnssFix(bad, 1, TRUE, &fix) == STATUS_INVALID_PARAMETER);
    CHECK(fix.Size == 0xDEAD);                      // untouched
}

static void TestStatusAndSequence()
{
    Rig rig;
    FAKEGPS_STATUS_V1 st = {};
    rig.state.GetStatus(&st);
    CHECK(st.Size == sizeof(st) && st.Version == FAKEGPS_PROTOCOL_VERSION);
    CHECK(st.IsPositionValid == 0 && st.PositionSequence == 0);
    // per the DDI the driver assumes "disabled" until the adapter says otherwise
    CHECK(st.IsLocationServiceEnabled == 0);
    CHECK(!rig.state.IsLocationServiceEnabled());

    ULONGLONG s1 = 0, s2 = 0;
    CHECK(rig.state.SetPosition(Pos(1, 1), &s1) == STATUS_SUCCESS);
    CHECK(rig.state.SetPosition(Pos(2, 2), &s2) == STATUS_SUCCESS);
    CHECK(s1 == 1 && s2 == 2);

    FAKEGPS_POSITION_V1 p = {};
    CHECK(NT_SUCCESS(rig.state.GetPosition(&p)));
    CHECK(p.LatitudeDegrees == 2);
    CHECK(p.TimestampUtc100ns != 0);               // stamped by the driver

    rig.state.SetLocationServiceEnabled(true);
    rig.state.GetStatus(&st);
    CHECK(st.IsPositionValid == 1 && st.IsLocationServiceEnabled == 1 && st.PositionSequence == 2);

    ULONGLONG s3 = 0;
    rig.state.Reset(&s3);
    CHECK(s3 == 3);
    rig.state.GetStatus(&st);
    CHECK(st.IsPositionValid == 0 && st.PositionSequence == 3);
}

// Concurrency: updaters hammer the position while one thread cycles sessions.
// Every request the session reported as handled (STATUS_PENDING) must end up
// completed exactly once; every rejected one must stay untouched.
static void TestConcurrentStress()
{
    Rig rig;
    std::atomic<bool> stop{false};
    std::atomic<int> setCount{0};

    auto updater = [&](int seed) {
        double v = seed;
        while (!stop.load())
        {
            v = std::fmod(v + 0.37, 80.0);
            FAKEGPS_POSITION_V1 p = Pos(v, -v);
            if (rig.Set(p) == STATUS_SUCCESS) { ++setCount; }
            if ((int)(v * 100) % 13 == 0) { rig.Reset(); }
        }
    };
    std::thread t1(updater, 1), t2(updater, 2), t3(updater, 3);

    std::vector<FakeRequest*> handled, rejected;
    for (ULONG id = 1000; id < 3000; ++id)
    {
        rig.handler.StartFix(StartRequest(id), TRUE);
        FakeRequest* r = GetFixRequest(id);
        const NTSTATUS s = rig.handler.GetFixRequest(r);
        (s == STATUS_PENDING ? handled : rejected).push_back(r);
        if (id % 3 == 0) { std::this_thread::yield(); }
        rig.Stop(id);
    }
    stop = true;
    t1.join(); t2.join(); t3.join();
    rig.handler.StopExistingSingleShotFix();

    int badHandled = 0, badRejected = 0, delivered = 0, cancelled = 0;
    for (FakeRequest* r : handled)
    {
        if (r->completions != 1) { ++badHandled; }
        else if (r->status == STATUS_SUCCESS) { ++delivered; }
        else if (r->status == STATUS_CANCELLED) { ++cancelled; }
        else { ++badHandled; }
    }
    for (FakeRequest* r : rejected) { if (r->completions != 0) { ++badRejected; } }

    CHECK(badHandled == 0);
    CHECK(badRejected == 0);
    CHECK(!handled.empty());
    std::printf("  stress: %zu handled (%d delivered, %d cancelled), %zu rejected, %d updates\n",
                handled.size(), delivered, cancelled, rejected.size(), setCount.load());
}

int main()
{
    TestPendingThenSet();
    TestSetBeforeRequest();
    TestNewestPositionWinsInCache();
    TestOptionalFieldsAndAccuracy();
    TestStopPurgesAndRejectsLateRequests();
    TestLocationServiceOff();
    TestResetClearsCachedFix();
    TestSessionIdChecks();
    TestNewSessionAfterFinalFixDoesNotServeStaleCache();
    TestBufferProblems();
    TestOutputBufferIsFullyCleared();
    TestInvalidPositionNeverReachesWindows();
    TestStatusAndSequence();
    TestConcurrentStress();

    std::printf("fix session: %d checks, %d failures\n", g_checks.load(), g_failures.load());
    return g_failures == 0 ? 0 : 1;
}
