using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using Flax.Build;
using Flax.Build.Graph;
using Flax.Build.NativeCpp;

// Runs inside Flax.Build, after dependency include paths and definitions are merged.
// Records a compiler task, then copies options through the native source parser.
// It never executes that compiler task or runs reflection during the build.
internal static class VEReflectBuildContext
{
    public static void Export(BuildOptions options, string module, string source)
    {
        var capture = (BuildOptions)options.Clone();
        var pch = capture.CompileEnv.PrecompiledHeaderUsage == PrecompiledHeaderFileUsage.None ? null : capture.CompileEnv.PrecompiledHeaderSource;
        capture.CompileEnv.PrecompiledHeaderUsage = PrecompiledHeaderFileUsage.None;
        var graph = new TaskGraph(options.WorkingDirectory);
        capture.Toolchain.CompileCppFiles(graph, capture, new List<string> { source }, options.OutputFolder);
        var command = graph.Tasks.LastOrDefault(t => t.PrerequisiteFiles.Contains(source));
        if (command == null) throw new Exception("VE_Reflect: Flax did not produce a compiler task for " + source);
        var output = new StringBuilder("{\n\"format\":1");
        Action<string, string> field = (name, value) => output.Append(",\n").Append(Quote(name)).Append(':').Append(Quote(value ?? ""));
        field("engine_root", Globals.EngineRoot); field("project_root", options.WorkingDirectory);
        field("module", module); field("target", options.Target.Name); field("platform", options.Platform.Target.ToString());
        field("architecture", options.Architecture.ToString()); field("configuration", options.Configuration.ToString());
        field("directory", options.WorkingDirectory); field("source", source); field("compiler_kind", options.Toolchain.Compiler.ToString());
        field("compiler", command.CommandPath); field("command_arguments", command.CommandArguments); field("pch_header", pch);
        output.Append("\n}\n");
        var path = Path.Combine(options.WorkingDirectory, "Cache", "VE_Reflect", "Build", options.Target.Name,
            options.Platform.Target.ToString(), options.Architecture.ToString(), options.Configuration.ToString(), module, "compile.json");
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        var text = output.ToString();
        if (!File.Exists(path) || File.ReadAllText(path) != text) File.WriteAllText(path, text, new UTF8Encoding(false));
        // Persist only parser options and definitions in the source-backed project.
        // The intermediate JSON retains the complete native task for diagnostics.
        var plugin = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(source), "..", "..", ".."));
        var tool = Path.Combine(plugin, "Binaries", "Tools", "VE_Reflect.exe");
        var descriptors = Directory.GetFiles(options.WorkingDirectory, "*Project.VoidProject", SearchOption.TopDirectoryOnly);
        if (descriptors.Length > 1)
            throw new Exception("VE_Reflect: Multiple project descriptors in " + options.WorkingDirectory);
        if (descriptors.Length == 1)
        {
            if (!File.Exists(tool))
                throw new Exception("Build Tools/BuildVEReflect.cmd before capturing Flax compiler arguments.");
            var stamp = path + ".settings";
            var toolVersion = File.GetLastWriteTimeUtc(tool).Ticks + ":" + new FileInfo(tool).Length;
            var input = toolVersion + "\n" + text + "\n" + descriptors[0] + "\n" + File.ReadAllText(descriptors[0]);
            if (File.Exists(stamp) && File.ReadAllText(stamp) == input) return;
            var args = "capture-build-context --project \"" + descriptors[0] + "\" --flax-build-context \"" + path + "\"";
            if (Flax.Build.Utilities.Run(tool, args, workspace: options.WorkingDirectory) != 0)
                throw new Exception("VE_Reflect: Could not capture Flax arguments into " + descriptors[0]);
            File.WriteAllText(stamp, toolVersion + "\n" + text + "\n" + descriptors[0] + "\n" + File.ReadAllText(descriptors[0]), new UTF8Encoding(false));
        }
    }
    private static string Quote(string value)
    {
        var text = new StringBuilder("\"");
        foreach (var c in value) switch (c)
        {
            case '\\': text.Append("\\\\"); break;
            case '"': text.Append("\\\""); break;
            case '\r': text.Append("\\r"); break;
            case '\n': text.Append("\\n"); break;
            case '\t': text.Append("\\t"); break;
            default: if (c < 32) text.Append("\\u").Append(((int)c).ToString("x4")); else text.Append(c); break;
        }
        return text.Append('"').ToString();
    }
}