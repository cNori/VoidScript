using System;
using System.IO;
using System.Linq;
using System.Text;
using FlaxEditor;
using FlaxEngine;

namespace VoidScript.Editor
{
    // BuildStarted is raised before CompileScriptsStep. Publication of the
    // manifest is last, so a failed generation cannot compile stale output.
    internal static class CookCompilation
    {
        internal static void Initialize() => GameCooker.Event += OnBuild;
        internal static void Dispose() => GameCooker.Event -= OnBuild;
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
        private static void OnBuild(GameCooker.EventType type)
        {
            if (type != GameCooker.EventType.BuildStarted) return;
            string root = Path.GetFullPath(Globals.ProjectFolder);
            string folder = Path.Combine(root, "Cache", "VoidScript", "Cooked");
            string manifest = Path.Combine(folder, "Project.inputs");
            try
            {
                Directory.CreateDirectory(folder);
                File.Delete(manifest);
                GameCooker.GetCurrentPlatform(out var platform, out var buildPlatform, out var configuration);
                // Native reflection is captured from the active editor ABI.
                if (platform != PlatformType.Windows || IntPtr.Size != 8 || buildPlatform.ToString() != "Windows64")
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
                Debug.Log("VoidScript final C++ generated for cooking: " + cpp);
            }
            catch (Exception error)
            {
                File.Delete(manifest);
                Debug.LogError("VoidScript cooking failed: " + error.Message);
                GameCooker.Cancel(false);
            }
        }
    }
}
