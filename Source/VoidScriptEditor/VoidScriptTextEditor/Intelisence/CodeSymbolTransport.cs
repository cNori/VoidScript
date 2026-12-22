using System;
using System.Text.Json;

namespace VoidScript.Editor
{
    // Avoid Flax custom-struct array marshalling on analysis workers, especially
    // while managed type metadata is being recreated after a script reload.
    internal static class CodeSymbolTransport
    {
        internal static VECodeSymbol[] Source(string source) => Decode(CodeEditorTransport.Symbols(source, 0));
        internal static VECodeSymbol[] Native() => Decode(CodeEditorTransport.Symbols("", 1));
        internal static VECodeSymbol[] Instructions() => Decode(CodeEditorTransport.Symbols("", 2));
        internal static VECodeSymbol[] Decode(string json)
        {
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Array) throw new FormatException("Expected a symbol array.");
            var result = new VECodeSymbol[root.GetArrayLength()]; int index = 0;
            foreach (var item in root.EnumerateArray())
            {
                string Text(string name) => item.TryGetProperty(name, out var value) ? value.GetString() ?? "" : "";
                int Number(string name) => item.TryGetProperty(name, out var value) ? value.GetInt32() : 0;
                result[index++] = new VECodeSymbol {
                    Name=Text("Name"), QualifiedName=Text("QualifiedName"), Owner=Text("Owner"), Kind=Text("Kind"),
                    Type=Text("Type"), Direction=Text("Direction"), Signature=Text("Signature"), Bases=Text("Bases"),
                    Imports=Text("Imports"), NativeInfo=Text("NativeInfo"), StartLine=Number("StartLine"), EndLine=Number("EndLine"),
                    Global=item.TryGetProperty("Global", out var global) && global.GetBoolean()
                };
            }
            return result;
        }
    }
}
