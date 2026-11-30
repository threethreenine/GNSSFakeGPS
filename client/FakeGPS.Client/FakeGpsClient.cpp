/*++

Module Name:

    FakeGpsClient.cpp

Abstract:

    See FakeGpsClient.h.

--*/

#include "FakeGpsClient.h"

#include <setupapi.h>

#include <vector>

#pragma comment(lib, "setupapi.lib")

namespace
{
    using FakeGps::ClientError;

    // GUID_DEVINTERFACE_GNSS {3336E5E4-018A-4669-84C5-BD05F3BD368B}
    // (same value as in the WDK's gnssdriver.h; repeated here so that the
    // client builds without the WDK).
    const GUID kGnssInterfaceGuid =
        { 0x3336e5e4, 0x018a, 0x4669, { 0x84, 0xc5, 0xbd, 0x05, 0xf3, 0xbd, 0x36, 0x8b } };

    bool HasFakeGpsHardwareId(HDEVINFO set, SP_DEVINFO_DATA* devInfo)
    {
        DWORD type = 0;
        DWORD bytes = 0;
        SetupDiGetDeviceRegistryPropertyW(set, devInfo, SPDRP_HARDWAREID, &type, nullptr, 0, &bytes);
        if (bytes == 0)
        {
            return false;
        }

        std::vector<BYTE> buffer(bytes + sizeof(wchar_t) * 2, 0);
        if (!SetupDiGetDeviceRegistryPropertyW(set, devInfo, SPDRP_HARDWAREID, &type,
                                               buffer.data(), bytes, nullptr))
        {
            return false;
        }

        // REG_MULTI_SZ: strings separated by NUL, terminated by an empty string.
        for (const wchar_t* p = reinterpret_cast<const wchar_t*>(buffer.data()); *p != L'\0'; p += wcslen(p) + 1)
        {
            if (_wcsicmp(p, FAKEGPS_HARDWARE_ID) == 0)
            {
                return true;
            }
        }
        return false;
    }

    ClientError ClassifyOpenError(DWORD error)
    {
        switch (error)
        {
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
            return ClientError::AccessDenied;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_NOT_READY:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_GEN_FAILURE:
            return ClientError::DeviceNotReady;
        default:
            return ClientError::OpenFailed;
        }
    }

    ClientError ClassifyIoctlError(DWORD error)
    {
        switch (error)
        {
        case ERROR_ACCESS_DENIED:
            return ClientError::AccessDenied;
        case ERROR_NOT_FOUND:                 // STATUS_NOT_FOUND from GET_POSITION
            return ClientError::NoPosition;
        case ERROR_INVALID_PARAMETER:         // STATUS_INVALID_PARAMETER
        case ERROR_REVISION_MISMATCH:         // STATUS_REVISION_MISMATCH
        case ERROR_INSUFFICIENT_BUFFER:
            return ClientError::Rejected;
        case ERROR_NOT_READY:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_INVALID_STATE:
            return ClientError::DeviceNotReady;
        default:
            return ClientError::IoctlFailed;
        }
    }
}

namespace FakeGps
{
    const wchar_t* Describe(ClientError error)
    {
        switch (error)
        {
        case ClientError::Ok:             return L"success";
        case ClientError::DeviceNotFound: return L"FakeGPS device not found (is the driver installed and started?)";
        case ClientError::AccessDenied:   return L"access denied (run from an elevated prompt)";
        case ClientError::OpenFailed:     return L"could not open the FakeGPS device";
        case ClientError::IoctlFailed:    return L"communication with the driver failed";
        case ClientError::Rejected:       return L"the driver rejected the data";
        case ClientError::DeviceNotReady: return L"the device is present but not started";
        case ClientError::NoPosition:     return L"no position has been set yet";
        }
        return L"unknown error";
    }

    FAKEGPS_POSITION_V1 MakePosition(double latitude, double longitude)
    {
        FAKEGPS_POSITION_V1 p = {};
        p.Size = sizeof(p);
        p.Version = FAKEGPS_PROTOCOL_VERSION;
        p.LatitudeDegrees = latitude;
        p.LongitudeDegrees = longitude;
        return p;
    }

    Client::~Client()
    {
        Close();
    }

    void Client::Close()
    {
        if (_Handle != INVALID_HANDLE_VALUE)
        {
            CloseHandle(_Handle);
            _Handle = INVALID_HANDLE_VALUE;
        }
        _Path.clear();
    }

    ClientResult Client::Open(bool needWrite)
    {
        Close();

        HDEVINFO set = SetupDiGetClassDevsW(&kGnssInterfaceGuid, nullptr, nullptr,
                                            DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE)
        {
            return { ClientError::OpenFailed, GetLastError() };
        }

        const DWORD access = needWrite ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;

        bool foundDevice = false;
        DWORD openError = ERROR_SUCCESS;

        for (DWORD index = 0; ; ++index)
        {
            SP_DEVICE_INTERFACE_DATA interfaceData = {};
            interfaceData.cbSize = sizeof(interfaceData);
            if (!SetupDiEnumDeviceInterfaces(set, nullptr, &kGnssInterfaceGuid, index, &interfaceData))
            {
                break; // ERROR_NO_MORE_ITEMS (or a failure: nothing more to look at)
            }

            DWORD required = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &interfaceData, nullptr, 0, &required, nullptr);
            if (required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W))
            {
                continue;
            }

            std::vector<BYTE> storage(required, 0);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

            SP_DEVINFO_DATA devInfo = {};
            devInfo.cbSize = sizeof(devInfo);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &interfaceData, detail, required, nullptr, &devInfo))
            {
                continue;
            }

            // The GNSS interface class is shared with real receivers: pick
            // our device by hardware ID.
            if (!HasFakeGpsHardwareId(set, &devInfo))
            {
                continue;
            }
            foundDevice = true;

            HANDLE handle = CreateFileW(detail->DevicePath,
                                        access,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr,
                                        OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL,
                                        nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                openError = GetLastError();
                continue;
            }

            _Handle = handle;
            _Path = detail->DevicePath;
            break;
        }

        SetupDiDestroyDeviceInfoList(set);

        if (IsOpen())
        {
            return {};
        }
        if (!foundDevice)
        {
            return { ClientError::DeviceNotFound, ERROR_NOT_FOUND };
        }
        return { ClassifyOpenError(openError), openError };
    }

    ClientResult Client::Ioctl(DWORD code, void* in, DWORD inSize, void* out, DWORD outSize, DWORD* returned)
    {
        if (!IsOpen())
        {
            return { ClientError::DeviceNotReady, ERROR_INVALID_HANDLE };
        }

        DWORD bytes = 0;
        if (!DeviceIoControl(_Handle, code, in, inSize, out, outSize, &bytes, nullptr))
        {
            const DWORD error = GetLastError();
            return { ClassifyIoctlError(error), error };
        }

        if (returned != nullptr)
        {
            *returned = bytes;
        }
        return {};
    }

    ClientResult Client::SetPosition(const FAKEGPS_POSITION_V1& position, FAKEGPS_STATUS_V1* status)
    {
        FAKEGPS_POSITION_V1 request = position;
        FAKEGPS_STATUS_V1 reply = {};
        DWORD returned = 0;

        ClientResult result = Ioctl(IOCTL_FAKEGPS_SET_POSITION, &request, sizeof(request),
                                    &reply, sizeof(reply), &returned);
        if (result.Ok() && status != nullptr)
        {
            *status = {};
            if (returned >= sizeof(reply))
            {
                *status = reply;
            }
        }
        return result;
    }

    ClientResult Client::GetPosition(FAKEGPS_POSITION_V1* position)
    {
        FAKEGPS_POSITION_V1 reply = {};
        DWORD returned = 0;

        ClientResult result = Ioctl(IOCTL_FAKEGPS_GET_POSITION, nullptr, 0, &reply, sizeof(reply), &returned);
        if (result.Ok())
        {
            if (returned < sizeof(reply))
            {
                return { ClientError::IoctlFailed, ERROR_INVALID_DATA };
            }
            *position = reply;
        }
        return result;
    }

    ClientResult Client::GetStatus(FAKEGPS_STATUS_V1* status)
    {
        FAKEGPS_STATUS_V1 reply = {};
        DWORD returned = 0;

        ClientResult result = Ioctl(IOCTL_FAKEGPS_GET_STATUS, nullptr, 0, &reply, sizeof(reply), &returned);
        if (result.Ok())
        {
            if (returned < sizeof(reply))
            {
                return { ClientError::IoctlFailed, ERROR_INVALID_DATA };
            }
            *status = reply;
        }
        return result;
    }

    ClientResult Client::Reset(FAKEGPS_STATUS_V1* status)
    {
        FAKEGPS_STATUS_V1 reply = {};
        DWORD returned = 0;

        ClientResult result = Ioctl(IOCTL_FAKEGPS_RESET_POSITION, nullptr, 0, &reply, sizeof(reply), &returned);
        if (result.Ok() && status != nullptr)
        {
            *status = {};
            if (returned >= sizeof(reply))
            {
                *status = reply;
            }
        }
        return result;
    }
}
