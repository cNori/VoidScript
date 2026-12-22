using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using FlaxEditor;
using FlaxEngine;

namespace VoidScript.Editor
{
    // The native cook-start delegate runs synchronously on the cooker thread.
    // The public C# event is dispatched to the main thread without waiting.
    internal static class CookCompilation
    {
        internal static unsafe void Initialize() => FinalCompiler.SetCookPreparation((IntPtr)(delegate* unmanaged<void>)&OnBuildStarted);
        internal static void Dispose() => FinalCompiler.SetCookPreparation(IntPtr.Zero);
        private static string Digest(string path, bool directory)
        {
            // Freshness fingerprint only; this is not an authenticity check.
            ulong hash = 14695981039346656037UL;
            Action<byte> add = b => { unchecked { hash = (hash ^ b) * 1099511628211UL; } };
            if (directory)
            {
                var files = Directory.GetFiles(path, "*", SearchOption.AllDirectories)
                    .Where(x => x.EndsWith(".VoidScript", StringComparison.OrdinalIgnoreCase))
                    .OrderBy(x => x, StringComparer.OrdinalIgnoreCase);
                foreach (var b in Encoding.UTF8.GetBytes(string.Join("\n", files))) add(b);
            }
            else using (var stream = File.OpenRead(path))
            {
                var buffer = new byte[16384]; int read;
                while ((read = stream.Read(buffer, 0, buffer.Length)) != 0)
                    for (int i = 0; i < read; ++i) add(buffer[i]);
            }
            return hash.ToString("X16");
        }
        [UnmanagedCallersOnly]
        private static void OnBuildStarted()
        {
            string manifest = null;
            try
            {
                string root = Path.GetFullPath(Globals.ProjectFolder);
                string folder = Path.Combine(root, "Cache", "VoidScript", "Cooked");
                manifest = Path.Combine(folder, "Project.inputs");
                Directory.CreateDirectory(folder);
                File.Delete(manifest);
                var cooking = GameCooker.CurrentData;
                if (cooking == null)
                    throw new InvalidOperationException("VoidScript cook preparation requires an active cooking job.");
                var buildPlatform = cooking.Platform;
                var configuration = cooking.Configuration;
                // Native reflection is captured from the active editor ABI.
                if (IntPtr.Size != 8 || buildPlatform != BuildPlatform.Windows64)
                    throw new InvalidOperationException("Final VoidScript cooking currently supports Windows x64 only; cross-target reflection must be generated for the requested ABI first.");
                if (!FinalCompiler.Prepare(folder, out var cpp, out var dependencies, out var error))
                    throw new InvalidOperationException(error);
                var inputs = dependencies.Concat(new[] { cpp });
                // Changes to the compiler/runtime or bindings invalidate a direct
                // game build until the cooker regenerates the final source.
                // The module source path is supplied by the compiler's own build script.
                var source = Path.Combine(root, "Source", "VoidScript");
                if (!Directory.Exists(source)) source = Path.Combine(root, "Plugins", "VoidScript", "Source", "VoidScript");
                if (Directory.Exists(source)) inputs = inputs.Concat(Directory.GetFiles(source, "*", SearchOption.AllDirectories)
                    .Where(x => x.EndsWith(".h") || x.EndsWith(".cpp") || x.EndsWith(".cs")));
                var lines = new[] { "VE_COOK_1", root, Path.GetFullPath(cpp), "Windows/x64/" + configuration }
                    .Concat(inputs.Select(Path.GetFullPath).Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(x => x, StringComparer.OrdinalIgnoreCase)
                        .Select(x => (Directory.Exists(x) ? "D" : "F") + "\t" + Digest(x, Directory.Exists(x)) + "\t" + x));
                File.WriteAllLines(manifest, lines);
                Debug.Write(LogType.Info, "VoidScript final C++ generated for cooking: " + cpp);
            }
            catch (Exception error)
            {
                GameCooker.Cancel(false);
                Debug.LogError("VoidScript cooking failed: " + error.Message);
                if (manifest != null)
                {
                    try { File.Delete(manifest); }
                    catch (Exception cleanupError) { Debug.LogError(cleanupError.Message); }
                }
            }
        }
    }
}
