/*++

Module Name:

    FakeGpsClient.h

Abstract:

    Native client library for the FakeGPS private control interface.

    * Finds the FakeGPS device among the GNSS device interfaces by hardware
      ID (never by a hard-coded symbolic link or display name).
    * Speaks the shared protocol in FakeGpsIoctl.h - the very same header the
      driver is built with, so there is no second copy of the structures.

--*/

#pragma once

#include <windows.h>

#include <string>

#include "FakeGpsIoctl.h"

namespace FakeGps
{
    enum class ClientError
    {
        Ok = 0,
        DeviceNotFound,     // no FakeGPS device among the GNSS interfaces
        AccessDenied,       // device found, caller may not open / use it
        OpenFailed,         // device found but could not be opened
        IoctlFailed,        // DeviceIoControl failed for another reason
        Rejected,           // driver refused the data (range / size / version)
        DeviceNotReady,     // device present but not started / not connected
        NoPosition          // GET_POSITION: no position has been set yet
    };

    struct ClientResult
    {
        ClientError Error = ClientError::Ok;
        DWORD Win32Error = 0;

        bool Ok() const { return Error == ClientError::Ok; }
    };

    // Short English description of an error, for the CLI.
    const wchar_t* Describe(ClientError error);

    // A zero-initialised position with Size / Version filled in.
    FAKEGPS_POSITION_V1 MakePosition(double latitude, double longitude);

    class Client
    {
    public:
        Client() = default;
        ~Client();
        Client(const Client&) = delete;
        Client& operator=(const Client&) = delete;

        // Needs write access for Set / Reset; read access is enough for Get /
        // Status.  Ordinary users are denied by the device ACL: run elevated.
        ClientResult Open(bool needWrite);
        void Close();
        bool IsOpen() const { return _Handle != INVALID_HANDLE_VALUE; }
        const std::wstring& DevicePath() const { return _Path; }

        ClientResult SetPosition(const FAKEGPS_POSITION_V1& position, FAKEGPS_STATUS_V1* status = nullptr);
        ClientResult GetPosition(FAKEGPS_POSITION_V1* position);
        ClientResult GetStatus(FAKEGPS_STATUS_V1* status);
        ClientResult Reset(FAKEGPS_STATUS_V1* status = nullptr);

    private:
        ClientResult Ioctl(DWORD code, void* in, DWORD inSize, void* out, DWORD outSize, DWORD* returned);

        HANDLE _Handle = INVALID_HANDLE_VALUE;
        std::wstring _Path;
    };
}
