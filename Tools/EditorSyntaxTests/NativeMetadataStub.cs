// Lexical tests use the real language/highlight code without loading Flax.
// Any accidental native reflection access fails rather than supplying fake data.
namespace VoidScript.Editor;
internal struct VECodeSymbol
{
    internal string Name,QualifiedName,Owner,Kind,Type,Direction,Signature,Bases,Imports,NativeInfo;
    internal int StartLine,EndLine;internal bool Global;
}
internal static class VECodeTools
{
    internal static VECodeSymbol[] GetInstructionSymbols()=>throw new NotSupportedException();
    internal static VECodeSymbol[] GetNativeSymbols()=>throw new NotSupportedException();
    internal static string[] GetProjectSourceFiles()=>throw new NotSupportedException();
    internal static VECodeSymbol[] ParseSymbols(string source)=>throw new NotSupportedException();
    internal static string[] ParseDiagnostics(string source)=>throw new NotSupportedException();
}