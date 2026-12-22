using System;
using System.IO;
using System.Linq;
using System.Text;
using Flax.Build;
using Flax.Build.NativeCpp;

public class VoidScript : GameModule
{
    /// <inheritdoc />
    public override void Init()
    {
        base.Init();
        BuildNativeCode = true;
    }

    /// <inheritdoc />
    public override void Setup(BuildOptions options)
    {
        base.Setup(options);
        if (!options.Target.IsEditor)
        {
            SetupCooked(options);
            return;
        }
        options.PrivateIncludePaths.Add(FolderPath);
        foreach (var file in new[] { "FlaxRender2D.reflect.cpp", "FlaxRender2D.source.cpp" })
        {
            var generated = Path.Combine(FolderPath, "Host", "Generated", file);
            if (!File.Exists(generated))
                throw new Exception("Missing VoidScript native binding source: " + generated +
                    ". Build Tools/BuildVEReflect.cmd, then run Binaries/Tools/VE_Reflect.exe bind --project VoidScriptProject.VoidProject explicitly before building; generation is not automatic.");
        }
        foreach (var file in new[] { "RuntimeReflection.reflect.cpp", "RuntimeReflection.source.cpp" })
        {
            var generated = Path.Combine(FolderPath, "Core", "Runtime", "Generated", file);
            if (!File.Exists(generated))
                throw new Exception("Missing VoidScript runtime reflection source: " + generated +
                    ". Run Tools/GenerateRuntimeReflection.cmd after building the native VE_Reflect tool.");
        }
        options.PublicDependencies.Add("VE_Reflect");
        options.PrivateDependencies.Add("Graphics");
        options.PrivateDependencies.Add("Render2D");
        options.PrivateDependencies.Add("Input");
    }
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
    private void SetupCooked(BuildOptions options)
    {
        // Explicit shipping source list: neither JIT, loaders, watchers nor the
        // high-level parser/compiler are linked into a game build.
        options.SourcePaths.Clear();
        options.SourceFiles.Clear();
        foreach (var file in new[] {
            "VoidScriptPlugin.h", "VoidScriptPlugin.cpp",
            "Host/VEInterpreter.h", "Host/VEInterpreterCooked.cpp",
            "Host/VEChipTestScript.h", "Host/VEChipTestScript.cpp",
            "Host/VoidScriptScreenScript.h", "Host/VoidScriptScreenScript.cpp",
            "Host/ScreenHost.h", "Host/ScreenHost.cpp",
            "Core/Runtime/AutomationProgram.cpp", "Core/Runtime/ScalarArithmetic.cpp",
            "Core/Runtime/ChipRuntime.cpp",
            "Core/Runtime/InterpreterValues.cpp", "Core/ASM/Instructions.cpp", "Diagnostic.cpp"
        }) options.SourceFiles.Add(Path.Combine(FolderPath, file));
        options.PrivateIncludePaths.Add(FolderPath);
        options.PublicDependencies.Add("VE_Reflect");
        options.PrivateDependencies.Add("Graphics");
        options.PrivateDependencies.Add("Render2D");
        options.PrivateDependencies.Add("Input");
        if ((options.Flags & BuildFlags.GenerateProject) != 0) return;
        var target = options.Target as ProjectTarget;
        if (target == null) throw new Exception("VoidScript cooked builds require a Flax project target.");
        string root = Path.GetFullPath(Globals.Root);
        string manifest = Path.Combine(root, "Cache", "VoidScript", "Cooked", "Project.inputs");
        const string remedy = " Run game cooking from the Flax editor to regenerate final VoidScript C++.";
        if (!File.Exists(manifest)) throw new Exception("Missing VoidScript cooking manifest." + remedy);
        var lines = File.ReadAllLines(manifest);
        if (lines.Length < 4 || lines[0] != "VE_COOK_1" || !string.Equals(Path.GetFullPath(lines[1]), root, StringComparison.OrdinalIgnoreCase) ||
            lines[3] != options.Platform.Target + "/" + options.Architecture + "/" + options.Configuration)
            throw new Exception("VoidScript cooked output belongs to another project or target." + remedy);
        foreach (var line in lines.Skip(4))
        {
            var parts = line.Split(new[] { '\t' }, 3);
            if (parts.Length != 3 || (parts[0] != "F" && parts[0] != "D") ||
                (parts[0] == "D" ? !Directory.Exists(parts[2]) : !File.Exists(parts[2])) ||
                Digest(parts[2], parts[0] == "D") != parts[1])
                throw new Exception("Stale or invalid VoidScript cooked input: " + (parts.Length == 3 ? parts[2] : manifest) + remedy);
        }
        if (!File.Exists(lines[2])) throw new Exception("Missing final VoidScript C++." + remedy);
        options.SourceFiles.Add(lines[2]);
    }
    /// <inheritdoc />
    public override void SetupEnvironment(BuildOptions options)
    {
        base.SetupEnvironment(options);
        if (options.Target.IsEditor) VEReflectBuildContext.Export(options, Name, Path.Combine(FolderPath, "Host", "EngineBindings.cpp"));
    }
}
