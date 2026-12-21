#pragma once
#include "Engine/Scripting/ScriptingType.h"
#include "Engine/Core/Types/String.h"
#include "Engine/Core/Collections/Array.h"

/// <summary>A declaration from the shared VoidScript parser, not a native C++ completion.</summary>
API_STRUCT(Namespace = "VoidScript.Editor") struct VOIDSCRIPTEDITOR_API VECodeSymbol
{
    DECLARE_SCRIPTING_TYPE_STRUCTURE(VECodeSymbol);
    /// <summary>Declared spelling.</summary>
    API_FIELD() String Name;
    /// <summary>Logical qualified name, including lexical namespaces.</summary>
    API_FIELD() String QualifiedName;
    /// <summary>Containing declaration.</summary>
    API_FIELD() String Owner;
    /// <summary>Declaration kind.</summary>
    API_FIELD() String Kind;
    /// <summary>Field or parameter type.</summary>
    API_FIELD() String Type;
    /// <summary>Parameter data flow, or empty for a field.</summary>
    API_FIELD() String Direction;
    /// <summary>Declaration signature.</summary>
    API_FIELD() String Signature;
    /// <summary>Base types declared by the source.</summary>
    API_FIELD() String Bases;
    /// <summary>Logical Using imports on this declaration.</summary>
    API_FIELD() String Imports;
    /// <summary>Compiler-reflected native layout and declaration information.</summary>
    API_FIELD() String NativeInfo;
    /// <summary>First zero-based source line.</summary>
    API_FIELD() int StartLine = 0;
    /// <summary>Last zero-based source line.</summary>
    API_FIELD() int EndLine = 0;
    /// <summary>Member of a global library.</summary>
    API_FIELD() bool Global = false;
};

/// <summary>A side-effect-free compiler result for an unsaved editor buffer.</summary>
API_STRUCT(Namespace = "VoidScript.Editor") struct VOIDSCRIPTEDITOR_API VECodeCompileResult
{
    DECLARE_SCRIPTING_TYPE_STRUCTURE(VECodeCompileResult);
    /// <summary>Whether parsing, type resolution, lowering and validation succeeded.</summary>
    API_FIELD() bool Success = false;
    /// <summary>Compiler diagnostic on failure.</summary>
    API_FIELD() String Error;
    /// <summary>Typed optimized VoidAssembly from this source snapshot.</summary>
    API_FIELD() String Assembly;
    /// <summary>Newline-separated generated source paths for native dependencies of the compiled buffer.</summary>
    API_FIELD() String NativeSources;
    /// <summary>Elapsed compiler time.</summary>
    API_FIELD() double Milliseconds = 0;
};
/// <summary>Read-only parser services for the bootstrap editor. Safe to use on an analysis worker.</summary>
API_CLASS(Static, Namespace = "VoidScript.Editor") class VOIDSCRIPTEDITOR_API VECodeTools
{
    DECLARE_SCRIPTING_TYPE_NO_SPAWN(VECodeTools);

public:
    /// <summary>Extracts declarations from complete or partially written source without lowering or execution.</summary>
    API_FUNCTION() static Array<VECodeSymbol> ParseSymbols(const String& source);
    /// <summary>Worker-safe symbol transport: 0 source, 1 native bindings, 2 instructions. Returns JSON without marshalling custom managed structs.</summary>
    API_FUNCTION() static String GetSymbolsJson(const String& source, int kind);
    /// <summary>Returns parser diagnostics for source without executing it.</summary>
    API_FUNCTION() static Array<String> ParseDiagnostics(const String& source);
    /// <summary>Returns source files selected by the loaded VoidProjectInfo.</summary>
    API_FUNCTION() static Array<String> GetProjectSourceFiles();
    /// <summary>Returns generated native declarations in VoidScript form.</summary>
    API_FUNCTION() static String GetNativeSource();
    /// <summary>Indexes generated native declarations with actual VE_Reflect layouts.</summary>
    API_FUNCTION() static Array<VECodeSymbol> GetNativeSymbols();
    /// <summary>Returns mnemonics and operand roles from the locked VASM instruction contracts.</summary>
    API_FUNCTION() static Array<VECodeSymbol> GetInstructionSymbols();
    /// <summary>Compiles an unsaved buffer without executing VoidScript; native includes may generate cached binding files.</summary>
    API_FUNCTION() static VECodeCompileResult CompileBuffer(const String& source, const String& path);
};
