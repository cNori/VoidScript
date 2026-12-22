using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace VoidScript.Editor
{
    // Keep engine-managed string and object marshalling off analysis workers.
    internal static class CodeEditorTransport
    {
        private enum Request
        {
            SourceSymbols,
            NativeSymbols,
            Instructions,
            NativeSource,
            ProjectFiles,
            Diagnostics,
            Compile
        }

        [DllImport("VoidScriptEditor", EntryPoint = "VE_EditorCodeRequest", ExactSpelling = true,
            CallingConvention = CallingConvention.Cdecl)]
        private static extern unsafe IntPtr GetResponse(Request request, byte* source, byte* path, int* length);

        [DllImport("VoidScriptEditor", EntryPoint = "VE_EditorCodeFree", ExactSpelling = true,
            CallingConvention = CallingConvention.Cdecl)]
        private static extern void FreeResponse(IntPtr response);

        private static byte[] EncodeUtf8(string text)
        {
            var bytes = new byte[Encoding.UTF8.GetByteCount(text) + 1];
            Encoding.UTF8.GetBytes(text.AsSpan(), bytes.AsSpan());
            return bytes;
        }

        private static unsafe string Read(Request request, string source = "", string path = "")
        {
            // Flax disables runtime marshalling. Pass only native pointers at this boundary.
            var sourceBytes = EncodeUtf8(source);
            var pathBytes = EncodeUtf8(path);
            IntPtr response;
            int length;
            fixed (byte* sourcePtr = sourceBytes)
            fixed (byte* pathPtr = pathBytes)
                response = GetResponse(request, sourcePtr, pathPtr, &length);
            try
            {
                if (response == IntPtr.Zero || length <= 0)
                    throw new InvalidOperationException("VoidScript editor request failed: " + request);
                return Marshal.PtrToStringUTF8(response, length);
            }
            finally
            {
                if (response != IntPtr.Zero)
                    FreeResponse(response);
            }
        }

        internal static string Symbols(string source, int kind) => Read((Request)kind, source);
        internal static string NativeSource() => JsonSerializer.Deserialize<string>(Read(Request.NativeSource)) ?? "";
        internal static string[] ProjectFiles() =>
            JsonSerializer.Deserialize<string[]>(Read(Request.ProjectFiles)) ?? Array.Empty<string>();
        internal static string[] Diagnostics(string source) =>
            JsonSerializer.Deserialize<string[]>(Read(Request.Diagnostics, source)) ?? Array.Empty<string>();

        internal static VECodeCompileResult Compile(string source, string path)
        {
            using var document = JsonDocument.Parse(Read(Request.Compile, source, path));
            var value = document.RootElement;
            return new VECodeCompileResult
            {
                Success = value.GetProperty("Success").GetBoolean(),
                Error = value.GetProperty("Error").GetString(),
                Assembly = value.GetProperty("Assembly").GetString(),
                NativeSources = value.GetProperty("NativeSources").GetString(),
                Milliseconds = value.GetProperty("Microseconds").GetUInt64() / 1000.0
            };
        }
    }
}
