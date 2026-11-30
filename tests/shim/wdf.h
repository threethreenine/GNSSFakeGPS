// Host-side test shim: a tiny fake of the WDF queue / request APIs that the
// portable FakeGPS sources call.  It models the behaviours the driver logic
// depends on:
//   * a request can be completed only once (the test counts completions);
//   * WdfIoQueuePurgeSynchronously cancels everything parked in the queue
//     and leaves the queue in a purged state until WdfIoQueueStart;
//   * forwarding to / retrieving from a purged queue fails.
#pragma once
#include "windows.h"
#include <deque>
#include <vector>
#include <mutex>

struct FakeRequest
{
    std::vector<uint8_t> in;
    std::vector<uint8_t> out;
    int completions = 0;
    NTSTATUS status = STATUS_PENDING;
    size_t information = 0;
    std::mutex m;
};
struct FakeQueue;
struct FakeDevice { int dummy = 0; };
struct FakeQueue
{
    std::mutex m;
    std::deque<FakeRequest*> parked;
    bool purged = false;
    FakeDevice* device = nullptr;
};

typedef FakeRequest* WDFREQUEST;
typedef FakeQueue*   WDFQUEUE;
typedef FakeDevice*  WDFDEVICE;

enum WdfIoQueueDispatchType { WdfIoQueueDispatchSequential = 1, WdfIoQueueDispatchManual = 3 };
enum WdfSynchronizationScope { WdfSynchronizationScopeQueue = 3 };
enum WdfExecutionLevel { WdfExecutionLevelPassive = 2 };

struct WDF_IO_QUEUE_CONFIG { int Dispatch; };
struct WDF_OBJECT_ATTRIBUTES { int SynchronizationScope; int ExecutionLevel; };

inline void WDF_IO_QUEUE_CONFIG_INIT(WDF_IO_QUEUE_CONFIG* c, int d) { c->Dispatch = d; }
inline void WDF_OBJECT_ATTRIBUTES_INIT(WDF_OBJECT_ATTRIBUTES* a) { a->SynchronizationScope = 0; a->ExecutionLevel = 0; }

inline WDFDEVICE WdfIoQueueGetDevice(WDFQUEUE q) { return q->device; }

inline NTSTATUS WdfIoQueueCreate(WDFDEVICE d, WDF_IO_QUEUE_CONFIG*, WDF_OBJECT_ATTRIBUTES*, WDFQUEUE* out)
{
    FakeQueue* q = new FakeQueue();   // leaked on purpose: test process only
    q->device = d;
    *out = q;
    return STATUS_SUCCESS;
}

inline void WdfIoQueueStart(WDFQUEUE q)
{
    std::lock_guard<std::mutex> g(q->m);
    q->purged = false;
}

inline void WdfRequestComplete(WDFREQUEST r, NTSTATUS status)
{
    std::lock_guard<std::mutex> g(r->m);
    r->completions++;
    r->status = status;
}

inline void WdfRequestCompleteWithInformation(WDFREQUEST r, NTSTATUS status, size_t info)
{
    std::lock_guard<std::mutex> g(r->m);
    r->completions++;
    r->status = status;
    r->information = info;
}

inline void WdfIoQueuePurgeSynchronously(WDFQUEUE q)
{
    std::deque<FakeRequest*> victims;
    {
        std::lock_guard<std::mutex> g(q->m);
        q->purged = true;
        victims.swap(q->parked);
    }
    for (FakeRequest* r : victims)
    {
        WdfRequestComplete(r, STATUS_CANCELLED);
    }
}

inline NTSTATUS WdfIoQueueRetrieveNextRequest(WDFQUEUE q, WDFREQUEST* out)
{
    std::lock_guard<std::mutex> g(q->m);
    if (q->purged) { return STATUS_INVALID_DEVICE_STATE; }
    if (q->parked.empty()) { return STATUS_NO_MORE_ENTRIES; }
    *out = q->parked.front();
    q->parked.pop_front();
    return STATUS_SUCCESS;
}

inline NTSTATUS WdfRequestForwardToIoQueue(WDFREQUEST r, WDFQUEUE q)
{
    std::lock_guard<std::mutex> g(q->m);
    if (q->purged) { return STATUS_INVALID_DEVICE_STATE; }
    q->parked.push_back(r);
    return STATUS_SUCCESS;
}

inline NTSTATUS WdfRequestRetrieveInputBuffer(WDFREQUEST r, size_t minimum, void** buffer, size_t* length)
{
    std::lock_guard<std::mutex> g(r->m);
    if (r->in.size() < minimum) { return STATUS_BUFFER_TOO_SMALL; }
    *buffer = r->in.data();
    if (length) { *length = r->in.size(); }
    return STATUS_SUCCESS;
}

inline NTSTATUS WdfRequestRetrieveOutputBuffer(WDFREQUEST r, size_t minimum, void** buffer, size_t* length)
{
    std::lock_guard<std::mutex> g(r->m);
    if (r->out.size() < minimum) { return STATUS_BUFFER_TOO_SMALL; }
    *buffer = r->out.data();
    if (length) { *length = r->out.size(); }
    return STATUS_SUCCESS;
}
