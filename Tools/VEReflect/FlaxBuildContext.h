#pragma once
#include "Support.h"
namespace ReflectTool
{
    // Flax's compiler task uses Windows command-line quoting (no shell evaluation).
    inline Array<Text> SplitCompilerCommand(const Text& command)
    {
        Array<Text> result;
        size_t at = 0;
        while (at < command.Length())
        {
            while (at < command.Length() && (unsigned char)command[at] <= 32)
                ++at;
            if (at == command.Length())
                break;
            Text argument;
            bool quoted = false;
            while (at < command.Length() && (quoted || (unsigned char)command[at] > 32))
            {
                size_t slashes = 0;
                while (at < command.Length() && command[at] == '\\')
                {
                    ++slashes;
                    ++at;
                }
                if (at < command.Length() && command[at] == '"')
                {
                    for (size_t n = 0; n < slashes / 2; ++n)
                        argument.Append("\\");
                    if (slashes % 2)
                        argument.Append("\"");
                    else
                        quoted = !quoted;
                    ++at;
                }
                else
                {
                    for (size_t n = 0; n < slashes; ++n)
                        argument.Append("\\");
                    if (at < command.Length() && (quoted || (unsigned char)command[at] > 32))
                    {
                        argument.Append(command.CStr() + at, 1);
                        ++at;
                    }
                }
            }
            if (quoted)
                throw Text("Unclosed quote in Flax compiler command");
            result.Add(argument);
        }
        return result;
    }
    inline Text FlaxWindowsTriple(const Text& architecture)
    {
        if (Eq(architecture, "x64"))
            return Text("x86_64-pc-windows-msvc");
        if (Eq(architecture, "x86"))
            return Text("i686-pc-windows-msvc");
        if (Eq(architecture, "ARM64"))
            return Text("aarch64-pc-windows-msvc");
        throw Text("Unsupported Flax Windows architecture: ") + architecture;
    }
    inline Array<Text> FlaxParsingArguments(const Json& context)
    {
        if (context.I("format") != 1)
            throw Text("Unsupported Flax compiler-context format");
        if (context.S("compiler").IsEmpty() || context.S("source").IsEmpty() || context.S("directory").IsEmpty() ||
            context.S("command_arguments").IsEmpty())
            throw Text("Incomplete Flax compiler context");
        const bool msvc = Eq(context.S("compiler_kind"), "MSVC");
        if (!msvc && !Eq(context.S("compiler_kind"), "Clang"))
            throw Text("Unsupported Flax compiler kind: ") + context.S("compiler_kind");
        Array<Text> result;
        if (msvc)
        {
            if (!Eq(context.S("platform"), "Windows") && !Eq(context.S("platform"), "UWP"))
                throw Text("MSVC compiler context requires a Windows target");
            result.Add(Text("--driver-mode=cl"));
            result.Add("--target=" + FlaxWindowsTriple(context.S("architecture")));
        }
        auto arguments = SplitCompilerCommand(context.S("command_arguments"));
        for (size_t n = 0; n < arguments.Count(); ++n)
        {
            const auto& argument = arguments[n];
            if (Normal(argument).Equals(Normal(context.S("source"))))
                continue;
            if (Starts(argument, "@"))
                throw Text("Expand compiler response files before exporting a Flax context: ") + argument;
            // Binary output/debug/PCH artifacts belong to the native compile, not parsing.
            if (msvc)
            {
                if (Eq(argument, "/c") || Eq(argument, "/nologo") || Eq(argument, "/FS") ||
                    Eq(argument, "/showIncludes"))
                    continue;
                bool output = false;
                const char* outputs[] = {"/Fo", "/Fd", "/Fe", "/Fp", "/Yu", "/Yc", "/Fi", "/doc"};
                for (const auto* prefix : outputs)
                    if (Starts(argument, prefix))
                    {
                        if (argument.Length() == strlen(prefix) && n + 1 < arguments.Count())
                            ++n;
                        output = true;
                        break;
                    }
                if (output)
                    continue;
                // Clang's cl driver has no SSE4.2 /arch spelling; preserve Flax's SIMD selection.
                if (Eq(argument, "/arch:SSE4.2"))
                {
                    result.Add(Text("-msse4.2"));
                    continue;
                }
            }
            else
            {
                if (Eq(argument, "-c"))
                    continue;
                if (Eq(argument, "-o") || Eq(argument, "-MF") || Eq(argument, "-MT") || Eq(argument, "-MQ") ||
                    Eq(argument, "-include-pch"))
                {
                    if (++n == arguments.Count())
                        throw Text("Missing compiler output argument");
                    continue;
                }
                if (Eq(argument, "-MD") || Eq(argument, "-MMD") || Eq(argument, "-MP"))
                    continue;
            }
            result.Add(argument);
        }
        if (!context.S("pch_header").IsEmpty())
        {
            result.Add(msvc ? Text("/FI") + context.S("pch_header") : Text("-include"));
            if (!msvc)
                result.Add(context.S("pch_header"));
        }
        return result;
    }
    // Project options are shared by libclang and the clang++ runtime compiler.
    // Translate source/ABI options from cl syntax; native diagnostic/output tuning
    // is not a property of the generated module.
    inline Array<Text> FlaxProjectArguments(const Json& context)
    {
        auto input = FlaxParsingArguments(context);
        if (!Eq(context.S("compiler_kind"), "MSVC"))
            return input;
        Array<Text> result;
        result.Add(Text("-fms-extensions"));
        result.Add(Text("-fms-compatibility"));
        for (size_t n = 0; n < input.Count(); ++n)
        {
            const auto& flag = input[n];
            if (Eq(flag, "--driver-mode=cl"))
                continue;
            if (Eq(flag, "/I") || Eq(flag, "/FI") || Eq(flag, "/D"))
            {
                if (n + 1 == input.Count())
                    throw Text("Missing compiler option value: ") + flag;
                result.Add(Eq(flag, "/I") ? Text("-I") : Eq(flag, "/FI") ? Text("-include") : Text("-D"));
                result.Add(input[++n]);
                continue;
            }
            if (Starts(flag, "/I"))
            {
                result.Add("-I" + flag.Substring(2));
                continue;
            }
            if (Starts(flag, "/FI"))
            {
                result.Add(Text("-include"));
                result.Add(flag.Substring(3));
                continue;
            }
            if (Starts(flag, "/D"))
            {
                result.Add("-D" + flag.Substring(2));
                continue;
            }
            if (Starts(flag, "/std:"))
            {
                result.Add("-std=" + flag.Substring(5));
                continue;
            }
            if (Eq(flag, "/GR"))
            {
                result.Add(Text("-frtti"));
                continue;
            }
            if (Eq(flag, "/GR-"))
            {
                result.Add(Text("-fno-rtti"));
                continue;
            }
            if (Eq(flag, "/EHsc"))
            {
                result.Add(Text("-fexceptions"));
                result.Add(Text("-fcxx-exceptions"));
                continue;
            }
            if (Eq(flag, "/MD") || Eq(flag, "/MDd") || Eq(flag, "/MT") || Eq(flag, "/MTd"))
            {
                result.Add(Text("-fms-runtime-lib=") + (Eq(flag, "/MD")    ? "dll"
                                                        : Eq(flag, "/MDd") ? "dll_dbg"
                                                        : Eq(flag, "/MT")  ? "static"
                                                                           : "static_dbg"));
                continue;
            }
            if (Eq(flag, "/Zc:wchar_t-"))
            {
                result.Add(Text("-fno-wchar"));
                continue;
            }
            if (Eq(flag, "/O2") || Eq(flag, "/Ox"))
            {
                result.Add(Text("-O2"));
                continue;
            }
            if (Eq(flag, "/O1"))
            {
                result.Add(Text("-Os"));
                continue;
            }
            if (Eq(flag, "/Od"))
            {
                result.Add(Text("-O0"));
                continue;
            }
            if (Eq(flag, "/fp:fast"))
            {
                result.Add(Text("-ffast-math"));
                continue;
            }
            if (Eq(flag, "/fp:precise"))
            {
                result.Add(Text("-fno-fast-math"));
                continue;
            }
            if (Eq(flag, "/fp:strict"))
            {
                result.Add(Text("-ffp-model=strict"));
                continue;
            }
            if (Eq(flag, "/GS"))
            {
                result.Add(Text("-fstack-protector-strong"));
                continue;
            }
            if (Eq(flag, "/GS-"))
            {
                result.Add(Text("-fno-stack-protector"));
                continue;
            }
            if (Eq(flag, "/Oy"))
            {
                result.Add(Text("-fomit-frame-pointer"));
                continue;
            }
            if (Eq(flag, "/Oy-"))
            {
                result.Add(Text("-fno-omit-frame-pointer"));
                continue;
            }
            if (Eq(flag, "/Gy"))
            {
                result.Add(Text("-ffunction-sections"));
                continue;
            }
            // These cl diagnostics/codegen switches do not alter source types or ABI.
            if (Starts(flag, "/W") || Starts(flag, "/wd") || Starts(flag, "/we") || Starts(flag, "/Zi") ||
                Eq(flag, "/Z7") || Eq(flag, "/Zo") || Eq(flag, "/FC") || Starts(flag, "/errorReport:") ||
                Starts(flag, "/analyze") || Eq(flag, "/Oi") || Eq(flag, "/Ot") || Starts(flag, "/Ob") ||
                Eq(flag, "/GF") || Eq(flag, "/Zc:__cplusplus") || Eq(flag, "/Zc:inline") || Eq(flag, "/Zc:wchar_t") ||
                Eq(flag, "/Zc:preprocessor") || Eq(flag, "/fp:except-"))
                continue;
            if (Starts(flag, "/"))
                throw Text("Unsupported MSVC project option: ") + flag;
            result.Add(flag);
        }
        return result;
    }
} // namespace ReflectTool