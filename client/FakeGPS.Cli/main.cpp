/*++

Module Name:

    main.cpp  (FakeGPS.exe)

Abstract:

    Command line front end of the FakeGPS virtual GNSS device.

        FakeGPS status
        FakeGPS get
        FakeGPS set <lat> <lon> [--alt m] [--accuracy m] [--vaccuracy m]
                                [--speed m/s] [--heading deg]
        FakeGPS reset

    Exit codes:  0 ok | 2 bad arguments | 3 device not found
                 4 open failed / access denied | 5 IOCTL failed
                 6 driver rejected the data | 7 Windows Location Service off
                 8 device not ready | 9 no position set (get)

--*/

#include <windows.h>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#include <locale.h>

#include "FakeGpsClient.h"
#include "PositionValidation.h"

namespace
{
    enum ExitCode
    {
        kOk = 0,
        kBadArguments = 2,
        kDeviceNotFound = 3,
        kOpenFailed = 4,
        kIoctlFailed = 5,
        kRejected = 6,
        kLocationServiceOff = 7,
        kDeviceNotReady = 8,
        kNoPosition = 9
    };

    void PrintUsage()
    {
        std::fputws(
            L"FakeGPS - control the FakeGPS virtual GNSS device\n"
            L"\n"
            L"Usage:\n"
            L"  FakeGPS status\n"
            L"  FakeGPS get\n"
            L"  FakeGPS set <latitude> <longitude> [options]\n"
            L"  FakeGPS reset\n"
            L"  FakeGPS help\n"
            L"\n"
            L"Options for 'set' (decimal degrees / metres / metres per second):\n"
            L"  --alt <m>          altitude\n"
            L"  --accuracy <m>     horizontal accuracy (default reported to Windows: 10 m)\n"
            L"  --vaccuracy <m>    vertical accuracy (stored; not forwarded to Windows)\n"
            L"  --speed <m/s>      speed\n"
            L"  --heading <deg>    heading, normalised to [0, 360)\n"
            L"\n"
            L"set / reset / status need an elevated prompt (the device ACL allows\n"
            L"SYSTEM and Administrators only).\n"
            L"\n"
            L"Exit codes: 0 ok, 2 bad arguments, 3 device not found, 4 cannot open\n"
            L"(permissions), 5 IOCTL failed, 6 driver rejected the data, 7 Windows\n"
            L"Location Service is off, 8 device not ready, 9 no position set.\n",
            stdout);
    }

    int ExitCodeFor(FakeGps::ClientError error)
    {
        using FakeGps::ClientError;
        switch (error)
        {
        case ClientError::Ok:             return kOk;
        case ClientError::DeviceNotFound: return kDeviceNotFound;
        case ClientError::AccessDenied:   return kOpenFailed;
        case ClientError::OpenFailed:     return kOpenFailed;
        case ClientError::IoctlFailed:    return kIoctlFailed;
        case ClientError::Rejected:       return kRejected;
        case ClientError::DeviceNotReady: return kDeviceNotReady;
        case ClientError::NoPosition:     return kNoPosition;
        }
        return kIoctlFailed;
    }

    int Fail(const FakeGps::ClientResult& result)
    {
        std::fwprintf(stderr, L"Error: %ls", FakeGps::Describe(result.Error));
        if (result.Win32Error != 0)
        {
            std::fwprintf(stderr, L" (Win32 error %lu)", result.Win32Error);
        }
        std::fputws(L"\n", stderr);
        return ExitCodeFor(result.Error);
    }

    // Locale independent, strict: whole string consumed, finite result.
    bool ParseNumber(const wchar_t* text, double* value)
    {
        if (text == nullptr || *text == L'\0')
        {
            return false;
        }

        static _locale_t cLocale = _create_locale(LC_NUMERIC, "C");
        wchar_t* end = nullptr;
        errno = 0;
        const double parsed = _wcstod_l(text, &end, cLocale);
        if (end == text || *end != L'\0' || errno == ERANGE || !std::isfinite(parsed))
        {
            return false;
        }

        *value = parsed;
        return true;
    }

    std::wstring FormatFileTime(ULONGLONG ft)
    {
        FILETIME fileTime;
        fileTime.dwLowDateTime = static_cast<DWORD>(ft & 0xFFFFFFFFULL);
        fileTime.dwHighDateTime = static_cast<DWORD>(ft >> 32);

        SYSTEMTIME st = {};
        if (!FileTimeToSystemTime(&fileTime, &st))
        {
            return L"(invalid)";
        }

        wchar_t buffer[64];
        _snwprintf_s(buffer, _TRUNCATE, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        return buffer;
    }

    void PrintPosition(const FAKEGPS_POSITION_V1& p)
    {
        std::wprintf(L"Latitude:  %.6f\n", p.LatitudeDegrees);
        std::wprintf(L"Longitude: %.6f\n", p.LongitudeDegrees);
        if (p.Flags & FAKEGPS_POS_HAS_ALTITUDE)
            std::wprintf(L"Altitude:  %.2f m\n", p.AltitudeMeters);
        if (p.Flags & FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY)
            std::wprintf(L"Horizontal accuracy: %.2f m\n", p.HorizontalAccuracyMeters);
        if (p.Flags & FAKEGPS_POS_HAS_VERTICAL_ACCURACY)
            std::wprintf(L"Vertical accuracy:   %.2f m (stored only)\n", p.VerticalAccuracyMeters);
        if (p.Flags & FAKEGPS_POS_HAS_SPEED)
            std::wprintf(L"Speed:     %.2f m/s\n", p.SpeedMetersPerSecond);
        if (p.Flags & FAKEGPS_POS_HAS_HEADING)
            std::wprintf(L"Heading:   %.2f deg\n", p.HeadingDegrees);
        std::wprintf(L"Set at:    %ls\n", FormatFileTime(p.TimestampUtc100ns).c_str());
    }

    void PrintStatus(const FAKEGPS_STATUS_V1& s)
    {
        std::wprintf(L"Position valid:           %ls\n", s.IsPositionValid ? L"yes" : L"no");
        std::wprintf(L"Location service enabled: %ls\n", s.IsLocationServiceEnabled ? L"yes" : L"no");
        std::wprintf(L"Fix session active:       %ls\n", s.IsFixSessionActive ? L"yes" : L"no");
        std::wprintf(L"Position sequence:        %llu\n", s.PositionSequence);
        std::wprintf(L"Last error (NTSTATUS):    0x%08lX\n", s.LastError);
    }

    int CommandStatus()
    {
        FakeGps::Client client;
        FakeGps::ClientResult r = client.Open(false);
        if (!r.Ok()) { return Fail(r); }

        FAKEGPS_STATUS_V1 status = {};
        r = client.GetStatus(&status);
        if (!r.Ok()) { return Fail(r); }

        PrintStatus(status);
        if (!status.IsLocationServiceEnabled)
        {
            std::fputws(L"\nThe driver has not been told that the Windows Location Service is on.\n"
                        L"Turn on Settings > Privacy & security > Location (and the apps' access).\n", stderr);
            return kLocationServiceOff;
        }
        return kOk;
    }

    int CommandGet()
    {
        FakeGps::Client client;
        FakeGps::ClientResult r = client.Open(false);
        if (!r.Ok()) { return Fail(r); }

        FAKEGPS_POSITION_V1 position = {};
        r = client.GetPosition(&position);
        if (!r.Ok()) { return Fail(r); }

        PrintPosition(position);
        return kOk;
    }

    int CommandReset()
    {
        FakeGps::Client client;
        FakeGps::ClientResult r = client.Open(true);
        if (!r.Ok()) { return Fail(r); }

        FAKEGPS_STATUS_V1 status = {};
        r = client.Reset(&status);
        if (!r.Ok()) { return Fail(r); }

        std::wprintf(L"Virtual position cleared; the driver reports no fix until the next 'set'.\n");
        std::wprintf(L"Sequence:  %llu\n", status.PositionSequence);
        return kOk;
    }

    int CommandSet(const std::vector<std::wstring>& args)
    {
        // args: set <lat> <lon> [--opt value]...
        if (args.size() < 3)
        {
            std::fputws(L"Error: 'set' needs <latitude> <longitude>.\n", stderr);
            return kBadArguments;
        }

        double lat = 0.0, lon = 0.0;
        if (!ParseNumber(args[1].c_str(), &lat))
        {
            std::fwprintf(stderr, L"Error: '%ls' is not a valid latitude.\n", args[1].c_str());
            return kBadArguments;
        }
        if (!ParseNumber(args[2].c_str(), &lon))
        {
            std::fwprintf(stderr, L"Error: '%ls' is not a valid longitude.\n", args[2].c_str());
            return kBadArguments;
        }

        FAKEGPS_POSITION_V1 position = FakeGps::MakePosition(lat, lon);

        for (size_t i = 3; i < args.size(); i += 2)
        {
            const std::wstring& option = args[i];
            if (i + 1 >= args.size())
            {
                std::fwprintf(stderr, L"Error: option '%ls' needs a value.\n", option.c_str());
                return kBadArguments;
            }

            double value = 0.0;
            if (!ParseNumber(args[i + 1].c_str(), &value))
            {
                std::fwprintf(stderr, L"Error: '%ls' is not a valid number for %ls.\n", args[i + 1].c_str(), option.c_str());
                return kBadArguments;
            }

            if (option == L"--alt")
            {
                position.Flags |= FAKEGPS_POS_HAS_ALTITUDE;
                position.AltitudeMeters = value;
            }
            else if (option == L"--accuracy")
            {
                position.Flags |= FAKEGPS_POS_HAS_HORIZONTAL_ACCURACY;
                position.HorizontalAccuracyMeters = value;
            }
            else if (option == L"--vaccuracy")
            {
                position.Flags |= FAKEGPS_POS_HAS_VERTICAL_ACCURACY;
                position.VerticalAccuracyMeters = value;
            }
            else if (option == L"--speed")
            {
                position.Flags |= FAKEGPS_POS_HAS_SPEED;
                position.SpeedMetersPerSecond = value;
            }
            else if (option == L"--heading")
            {
                position.Flags |= FAKEGPS_POS_HAS_HEADING;
                position.HeadingDegrees = value;
            }
            else
            {
                std::fwprintf(stderr, L"Error: unknown option '%ls'.\n", option.c_str());
                return kBadArguments;
            }
        }

        // Courtesy check with the exact code the driver runs.  The driver
        // validates again: nothing here is a security boundary.
        FAKEGPS_POSITION_V1 normalized = {};
        const FakeGps::PositionCheck check = FakeGps::ValidateAndNormalize(position, &normalized);
        if (check != FakeGps::PositionCheck::Ok)
        {
            std::fwprintf(stderr, L"Error: %hs.\n", FakeGps::ToString(check));
            return kBadArguments;
        }

        FakeGps::Client client;
        FakeGps::ClientResult r = client.Open(true);
        if (!r.Ok()) { return Fail(r); }

        FAKEGPS_STATUS_V1 status = {};
        r = client.SetPosition(position, &status);
        if (!r.Ok()) { return Fail(r); }

        std::wprintf(L"Position update accepted by FakeGPS driver.\n");
        std::wprintf(L"Latitude:  %.6f\n", normalized.LatitudeDegrees);
        std::wprintf(L"Longitude: %.6f\n", normalized.LongitudeDegrees);
        if (status.Size != 0)
        {
            std::wprintf(L"Sequence:  %llu\n", status.PositionSequence);
            if (!status.IsLocationServiceEnabled)
            {
                std::fputws(L"Note: the driver reports the Windows Location Service as off (or not yet\n"
                            L"      announced); Windows will not use the position until it is on.\n", stderr);
            }
        }
        return kOk;
    }
}

int wmain(int argc, wchar_t** argv)
{
    std::vector<std::wstring> args;
    for (int i = 1; i < argc; ++i)
    {
        args.emplace_back(argv[i]);
    }

    if (args.empty() || args[0] == L"help" || args[0] == L"--help" || args[0] == L"-h" || args[0] == L"/?")
    {
        PrintUsage();
        return args.empty() ? kBadArguments : kOk;
    }

    const std::wstring& command = args[0];

    // status / get / reset take no further arguments.
    if (command == L"status" || command == L"get" || command == L"reset")
    {
        if (args.size() != 1)
        {
            PrintUsage();
            return kBadArguments;
        }
        if (command == L"status") { return CommandStatus(); }
        if (command == L"get")    { return CommandGet(); }
        return CommandReset();
    }
    if (command == L"set")
    {
        return CommandSet(args);
    }

    std::fwprintf(stderr, L"Error: unknown command '%ls'.\n\n", command.c_str());
    PrintUsage();
    return kBadArguments;
}
