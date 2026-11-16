#pragma once

// Process-wide crash handling. Writes a minidump when the app hits an unhandled
// structured exception (access violation, stack overflow, ...) so a field crash
// can be diagnosed instead of vanishing. Windows-only; a no-op elsewhere.
namespace cs
{
    void installCrashHandler();
}
