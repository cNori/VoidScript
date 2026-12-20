#pragma once
#include "Source.h"
#include "../../Diagnostic.h"
#include <stdio.h>
#include <string.h>

// Convert a parser diagnostic at its file boundary, before combining declarations.
struct SourceDiagnostics
{
    using Text = decltype(Source().Generate());
    static Text FirstError(size_t begin = 0)
    {
        for (size_t n = begin; n < Diagnostic::Count(); ++n)
            if (strncmp(Diagnostic::Get(n).CStr(), "error ", 6) == 0)
                return Diagnostic::Get(n);
        return begin < Diagnostic::Count() ? Diagnostic::Get(begin) : Text("Source has parse errors.");
    }
    static Text Format(const Text& message, const Text& file, const Text& source, bool located = true)
    {
        const char* raw = message.CStr();
        if (strstr(raw, "): error ") || strstr(raw, "): warning "))
            return message;
        const bool warning = strncmp(raw, "warning ", 8) == 0;
        const char* severity = warning ? "warning" : "error";
        const char* code = warning ? "VS0302" : "VS0301";
        char suppliedCode[64]{};
        const char* header = strchr(raw, ':');
        const char* begin = raw + (warning ? 8 : strncmp(raw, "error ", 6) == 0 ? 6 : 0);
        if (header && begin > raw && header > begin && size_t(header - begin) < sizeof(suppliedCode))
        {
            memcpy(suppliedCode, begin, size_t(header - begin));
            code = suppliedCode;
        }
        const char* marker = strstr(raw, "line ");
        unsigned long long line = 0, column = 0;
        const char* body = header && begin > raw ? header + 1 : raw;
        if (marker && sscanf(marker, "line %llu, column %llu:", &line, &column) == 2)
        {
            const char* colon = strchr(marker, ':');
            if (colon)
                body = colon + 1;
            // Parser columns count UTF-8 bytes; editors count UTF-16 code units.
            size_t start = 0, row = 1;
            for (size_t n = 0; n < source.Length() && row < line; ++n)
            {
                if (source[n] == '\r')
                {
                    if (n + 1 < source.Length() && source[n + 1] == '\n')
                        ++n;
                    start = n + 1;
                    ++row;
                }
                else if (source[n] == '\n')
                {
                    start = n + 1;
                    ++row;
                }
            }
            size_t stop = start + (column ? size_t(column - 1) : 0), units = 0;
            for (size_t n = start; n < source.Length() && n < stop && source[n] != '\r' && source[n] != '\n'; ++n)
            {
                unsigned char byte = static_cast<unsigned char>(source[n]);
                if ((byte & 0xc0) == 0x80)
                    continue;
                units += (byte & 0xf8) == 0xf0 ? 2 : 1;
            }
            column = units + 1;
        }
        while (*body == ' ' || *body == '\t')
            ++body;
        Text result(file);
        char prefix[192];
        if (located && line && column)
            snprintf(prefix, sizeof(prefix), "(%llu,%llu): %s %s: ", line, column, severity, code);
        else
            snprintf(prefix, sizeof(prefix), ": %s %s: ", severity, code);
        result.Append(prefix);
        result.Append(body);
        return result;
    }
};
