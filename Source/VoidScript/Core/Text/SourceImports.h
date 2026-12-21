#pragma once
#include "SourceModel.h"
#include "SourceDiagnostics.h"
#include "../StandardLibrary.h"
#include "../../Diagnostic.h"
#include <stdio.h>
// File imports add declarations once, preserving each file's own source anchors.
struct SourceImports
{
    using Text = SourceModel::Text;
    template <class T> using Array = SourceModel::Array<T>;
    struct Host
    {
        void* Context = nullptr;
        bool (*Resolve)(void*, const Text&, const Text&, Text&) = nullptr;
        bool (*Read)(void*, const Text&, Text&) = nullptr;
        bool (*ResolveInclude)(void*, const Text&, const Source::Import&, Text&) = nullptr;
        bool (*ImportCpp)(void*, const Text&, Source&, Text&) = nullptr;
    };
    static void SetDeclarationPaths(Source& source, const Text& path)
    {
        const auto mark = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            if (auto* declaration = dynamic_cast<IContainer*>(anchor.Get()))
            {
                declaration->DiagnosticFile = path;
                for (const auto& child : declaration->Declarations)
                    self(self, child);
            }
        };
        for (const auto& anchor : source.Anchors)
            mark(mark, anchor);
    }
    static bool Load(const Text& input,
                     const Text& path,
                     const Host& host,
                     Source& result,
                     Array<Text>& files,
                     Text& error,
                     const Array<Text>* existing = nullptr)
    {
        files.Clear();
        Array<Source::Anchor> dependencies;
        Array<Source> nativeSources;
        const auto mark = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            if (!anchor)
                return;
            anchor->IsImportedSource = true;
            if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
                for (const auto& child : container->Declarations)
                    self(self, child);
        };
        const auto diagnostic =
            [](const Text& file, size_t line, size_t column, const char* message, const Text& detail)
        {
            char position[96];
            snprintf(position, sizeof(position), "(%zu,%zu): error VS0302: ", line, column);
            Text text(file);
            text.Append(position);
            text.Append(message);
            text.Append(detail);
            return text;
        };
        const auto samePath = [](const Text& a, const Text& b)
        {
            if (a.Length() != b.Length())
                return false;
            for (size_t n = 0; n < a.Length(); ++n)
            {
                char x = a[n], y = b[n];
#if defined(_WIN32)
                if (x >= 'A' && x <= 'Z')
                    x = char(x - 'A' + 'a');
                if (y >= 'A' && y <= 'Z')
                    y = char(y - 'A' + 'a');
                if (x == '\\')
                    x = '/';
                if (y == '\\')
                    y = '/';
#endif
                if (x != y)
                    return false;
            }
            return true;
        };
        const auto visit = [&](auto&& self, const Text& text, const Text& file, bool root) -> bool
        {
            files.Add(file);
            const size_t diagnosticStart = Diagnostic::Count();
            Source parsed;
            parsed.Parshe(text);
            if (parsed.HasErrors())
            {
                error = SourceDiagnostics::Format(SourceDiagnostics::FirstError(diagnosticStart), file, text);
                return false;
            }
            SetDeclarationPaths(parsed, file);
            if (root)
                result = parsed;
            else
                for (const auto& anchor : parsed.Anchors)
                {
                    mark(mark, anchor);
                    dependencies.Add(anchor);
                }
            for (const auto& import : parsed.Imports)
            {
                Text resolved;
                const bool found = host.ResolveInclude
                                       ? host.ResolveInclude(host.Context, file, import, resolved)
                                       : host.Resolve && host.Resolve(host.Context, file, import.Path, resolved);
                if (!found)
                {
                    error = diagnostic(file, import.Line, import.Column, "Cannot import file: ", import.Path);
                    return false;
                }
                bool seen = false;
                for (const auto& seenFile : files)
                    if (samePath(seenFile, resolved))
                    {
                        seen = true;
                        break;
                    }
                if (!seen && existing)
                    for (const auto& previous : *existing)
                        if (samePath(previous, resolved))
                        {
                            seen = true;
                            break;
                        }
                if (seen)
                    continue;
                if (import.IsCpp)
                {
                    Source native;
                    Text failure;
                    if (!host.ImportCpp || !host.ImportCpp(host.Context, resolved, native, failure) ||
                        native.HasErrors())
                    {
                        if (failure.IsEmpty())
                            failure = Text("A native reflection host is required for ");
                        error = diagnostic(file, import.Line, import.Column, "Cannot import C/C++ header: ", resolved);
                        error.Append("\n");
                        error.Append(failure);
                        return false;
                    }
                    files.Add(resolved);
                    result.CppIncludes.Add(resolved);
                    for (const auto& anchor : native.Anchors)
                        mark(mark, anchor);
                    nativeSources.Add(native);
                    continue;
                }
                Text imported;
                if (!host.Read || !host.Read(host.Context, resolved, imported))
                {
                    error = diagnostic(file, import.Line, import.Column, "Cannot read imported file: ", resolved);
                    return false;
                }
                if (!self(self, imported, resolved, false))
                    return false;
            }
            return true;
        };
        if (!visit(visit, input, path, true))
            return false;
        for (const auto& anchor : dependencies)
            result.Anchors.Add(anchor);
        for (const auto& native : nativeSources)
            result = StandardLibrary::Compose(result, native, false);
        return !result.HasErrors();
    }
};