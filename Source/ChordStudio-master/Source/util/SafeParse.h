#pragma once

#include <JuceHeader.h>

#include <string>

// Guards for parsing untrusted text. JUCE's XML and JSON parsers recurse once
// per nesting level with no depth limit, so a small adversarial document
// (<a><a><a>...) can overflow the stack before any of the byte-size caps in the
// callers matter. These helpers reject an over-deep document by scanning the
// raw bytes first; the parsers themselves are left untouched.
//
// The scans work on a UTF-8 byte copy and never index a juce::String in a loop:
// String::operator[] walks from the start of the string, so index-based
// scanning would be O(n^2) on a multi-megabyte file. The delimiters are ASCII,
// which UTF-8 never encodes inside a multi-byte sequence, so byte scanning is
// equivalent.
namespace cs::safe
{
    // Nesting seen in real documents: .cstudio ~6, .xpm ~8, .progression ~8.
    constexpr int kMaxXmlDepth = 64;
    constexpr int kMaxJsonDepth = 64;

    inline bool xmlDepthExceeds (const juce::String& text, int maxDepth)
    {
        const auto bytes = text.toStdString();
        const char* const d = bytes.data();
        const int length = (int) bytes.size();
        int depth = 0;

        for (int i = 0; i < length;)
        {
            if (d[i] != '<')
            {
                ++i;
                continue;
            }

            if (i + 3 < length && d[i + 1] == '!' && d[i + 2] == '-' && d[i + 3] == '-')
            {
                const auto end = bytes.find ("-->", (size_t) i + 4);
                i = end == std::string::npos ? length : (int) end + 3;
                continue;
            }

            if (i + 8 < length && bytes.compare ((size_t) i, 9, "<![CDATA[") == 0)
            {
                const auto end = bytes.find ("]]>", (size_t) i + 9);
                i = end == std::string::npos ? length : (int) end + 3;
                continue;
            }

            if (i + 1 < length && d[i + 1] == '?')
            {
                const auto end = bytes.find ("?>", (size_t) i + 2);
                i = end == std::string::npos ? length : (int) end + 2;
                continue;
            }

            if (i + 1 < length && d[i + 1] == '!')
            {
                const auto end = bytes.find ('>', (size_t) i + 2);
                i = end == std::string::npos ? length : (int) end + 1;
                continue;
            }

            if (i + 1 < length && d[i + 1] == '/')
            {
                if (depth > 0)
                    --depth;

                const auto end = bytes.find ('>', (size_t) i + 2);
                i = end == std::string::npos ? length : (int) end + 1;
                continue;
            }

            // Opening tag: find its '>' while skipping quoted attribute values
            // (a '>' is legal inside an attribute). Both quote characters have
            // to be tracked: XML allows '...', and a ">" (or "/>") inside a
            // single-quoted value would otherwise be mistaken for the tag end
            // and could hide an arbitrarily deep element.
            char quoteChar = 0;
            bool selfClosing = false;
            int j = i + 1;

            for (; j < length; ++j)
            {
                const char c = d[j];

                if (quoteChar != 0)
                {
                    if (c == quoteChar)
                        quoteChar = 0;

                    continue;
                }

                if (c == '"' || c == '\'')
                {
                    quoteChar = c;
                    continue;
                }

                if (c == '>')
                {
                    selfClosing = d[j - 1] == '/';
                    break;
                }
            }

            if (! selfClosing && ++depth > maxDepth)
                return true;

            i = j < length ? j + 1 : length;
        }

        return false;
    }

    inline bool jsonDepthExceeds (const juce::String& text, int maxDepth)
    {
        const auto bytes = text.toStdString();
        const char* const d = bytes.data();
        const int length = (int) bytes.size();
        int depth = 0;
        bool inString = false;
        bool escaped = false;

        for (int i = 0; i < length; ++i)
        {
            const char c = d[i];

            if (inString)
            {
                if (escaped)
                    escaped = false;
                else if (c == '\\')
                    escaped = true;
                else if (c == '"')
                    inString = false;

                continue;
            }

            if (c == '"')
                inString = true;
            else if (c == '{' || c == '[')
            {
                if (++depth > maxDepth)
                    return true;
            }
            else if (c == '}' || c == ']')
            {
                if (depth > 0)
                    --depth;
            }
        }

        return false;
    }

    // Reads a file and parses it as XML, enforcing the byte cap before the read
    // and the depth cap before the parser. Exactly mirrors XmlDocument::parse's
    // return contract (nullptr + `error` on failure).
    inline std::unique_ptr<juce::XmlElement> parseXmlFile (const juce::File& file,
                                                           juce::int64 maxBytes,
                                                           int maxDepth,
                                                           juce::String& error)
    {
        error.clear();

        if (! file.existsAsFile())
        {
            error = "File not found: " + file.getFullPathName();
            return {};
        }

        if (maxBytes > 0 && file.getSize() > maxBytes)
        {
            error = "File too large";
            return {};
        }

        const auto text = file.loadFileAsString();

        if (xmlDepthExceeds (text, maxDepth))
        {
            error = "File nesting is too deep";
            return {};
        }

        auto doc = juce::XmlDocument::parse (text);

        if (doc == nullptr)
            error = "Malformed XML";

        return doc;
    }
}
