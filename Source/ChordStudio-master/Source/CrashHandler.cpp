#include "CrashHandler.h"

#include <JuceHeader.h>

#include <atomic>
#include <cstdio>
#include <string>

#if JUCE_WINDOWS && defined(_MSC_VER)
    #include <windows.h>
    #include <dbghelp.h>

    #pragma comment(lib, "dbghelp.lib")

    namespace
    {
        std::atomic<bool> handling { false };
        // Precomputed on a healthy thread by installCrashHandler(), so the
        // filter below does no allocation or filesystem discovery.
        std::wstring dumpDirectory;

        LONG WINAPI unhandledExceptionFilter (EXCEPTION_POINTERS* info)
        {
            // A fault raised inside the handler must not re-enter it.
            bool expected = false;

            if (! handling.compare_exchange_strong (expected, true))
                return EXCEPTION_EXECUTE_HANDLER;

            if (! dumpDirectory.empty())
            {
                SYSTEMTIME st {};
                GetLocalTime (&st);

                wchar_t name[160] = {};
                swprintf_s (name, L"chordstudio-%04d%02d%02d-%02d%02d%02d-%lu.dmp",
                            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                            (unsigned long) GetCurrentProcessId());

                const std::wstring path = dumpDirectory + L"\\" + name;

                // MiniDumpWriteDump needs a Win32 HANDLE, not a CRT FILE*.
                HANDLE file = CreateFileW (path.c_str(), GENERIC_WRITE,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

                if (file != INVALID_HANDLE_VALUE)
                {
                    MINIDUMP_EXCEPTION_INFORMATION mei {};
                    mei.ThreadId = GetCurrentThreadId();
                    mei.ExceptionPointers = info;
                    mei.ClientPointers = FALSE;

                    MiniDumpWriteDump (GetCurrentProcess(), GetCurrentProcessId(), file,
                                       MiniDumpNormal, info != nullptr ? &mei : nullptr,
                                       nullptr, nullptr);
                    CloseHandle (file);
                }
            }

            return EXCEPTION_EXECUTE_HANDLER;
        }
    }
#endif

namespace cs
{
    void installCrashHandler()
    {
    #if JUCE_WINDOWS && defined(_MSC_VER)
        // Suppress the Windows fault dialog so the dump is written and the
        // process exits, rather than waiting on a modal box.
        SetErrorMode (SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);

        const auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                             .getChildFile ("Chord Studio")
                             .getChildFile ("crashes");
        dir.createDirectory();
        dumpDirectory = std::wstring (dir.getFullPathName().toWideCharPointer());

        SetUnhandledExceptionFilter (unhandledExceptionFilter);
    #endif
    }
}
