// Lexical tests use the real language/highlight code without loading Flax.
// Any accidental native reflection access fails rather than supplying fake data.
namespace VoidScript.Editor;
internal struct VECodeSymbol
{
    internal string Name,QualifiedName,Owner,Kind,Type,Direction,Signature,Bases,Imports,NativeInfo;
    internal int StartLine,EndLine;internal bool Global;
}
internal struct VECodeCompileResult {internal bool Success;internal string Error,Assembly,NativeSources;internal double Milliseconds;}
internal static class VECodeTools
{
    internal static Func<VECodeSymbol[]> Instructions;
    internal static Func<VECodeSymbol[]> Native;
    internal static Func<string[]> Project;
    internal static string GetNativeSource()=>"";
    internal static string GetSymbolsJson(string source,int kind) => System.Text.Json.JsonSerializer.Serialize(
        (kind==1?GetNativeSymbols():kind==2?GetInstructionSymbols():ParseSymbols(source)).Select(s=>new {
            s.Name,s.QualifiedName,s.Owner,s.Kind,s.Type,s.Direction,s.Signature,s.Bases,s.Imports,s.NativeInfo,s.StartLine,s.EndLine,s.Global
        }));
    internal static Func<string,string,VECodeCompileResult> Compile;
    internal static VECodeSymbol[] GetInstructionSymbols()=>Instructions!=null?Instructions():throw new NotSupportedException();
    internal static VECodeSymbol[] GetNativeSymbols()=>Native!=null?Native():throw new NotSupportedException();
    internal static string[] GetProjectSourceFiles()=>Project!=null?Project():throw new NotSupportedException();
    internal static VECodeSymbol[] ParseSymbols(string source)=>throw new NotSupportedException();
    internal static string[] ParseDiagnostics(string source)=>throw new NotSupportedException();
    internal static VECodeCompileResult CompileBuffer(string source,string path)=>Compile!=null?Compile(source,path):throw new NotSupportedException();
}
internal static class CodeEditorTransport
{
    internal static string Symbols(string source, int kind) => VECodeTools.GetSymbolsJson(source, kind);
    internal static string NativeSource() => VECodeTools.GetNativeSource();
    internal static string[] ProjectFiles() => VECodeTools.GetProjectSourceFiles();
    internal static string[] Diagnostics(string source) => VECodeTools.ParseDiagnostics(source);
    internal static VECodeCompileResult Compile(string source, string path) => VECodeTools.CompileBuffer(source, path);
}
