#pragma once

#include <JuceHeader.h>

namespace cs
{
    // True when `path` is a plain relative path that cannot escape its base
    // directory. The check is deliberately host-independent: a `.csk`/`.xpj` is
    // cross-platform interchange, so a Windows drive path ("C:/x") and a UNC
    // root ("\\\\server\\share") have to be treated as absolute even when the
    // file is read on Linux, and a POSIX absolute path ("/etc/x") even when read
    // on Windows. Relying on juce::File::isAbsolutePath alone was host-dependent
    // and let the traversal guard be bypassed when the platform did not match
    // the path syntax.
    inline bool isSafeRelativePath (const juce::String& path)
    {
        if (path.isEmpty() || path.contains (".."))
            return false;

        // Host-appropriate absolute form (drive path on Windows, leading "/" on
        // POSIX). Note this is not sufficient by itself: on Windows a leading
        // "/" is not the separator char, so File::isAbsolutePath("/etc/passwd")
        // is false. The explicit checks below cover the other platform's syntax.
        if (juce::File::isAbsolutePath (path))
            return false;

        // A leading slash or backslash is a root/UNC path on every platform.
        if (path[0] == '/' || path[0] == '\\')
            return false;

        // Windows drive/ADS form, regardless of the host reading it.
        if (path.length() >= 2 && path[1] == ':')
            return false;

        return true;
    }

    // True when `candidate` is lexically inside `base` AND no path component
    // between them is a symbolic link/junction. A lexical check alone
    // (File::isAChildOf) is bypassed by a link placed inside the project/kit
    // folder that points anywhere on the machine.
    inline bool isContainedPath (const juce::File& base, const juce::File& candidate)
    {
        if (! candidate.isAChildOf (base))
            return false;

        auto f = candidate;

        for (int guard = 0; guard < 64; ++guard)
        {
            if (f == base)
                return true;

            const auto parent = f.getParentDirectory();

            if (parent == f)                       // reached a filesystem root
                return false;

            if (f.exists() && f.isSymbolicLink())  // link below the trusted base
                return false;

            f = parent;
        }

        return false;                              // pathologically deep: reject
    }
}
