using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using FlaxEditor;
using FlaxEngine;

namespace VoidScript.Editor
{
    /// <summary>Active Flax build target and managed compiler/runtime compatibility information.</summary>
    public sealed class CompilerTargetInfo
    {
        /// <summary>Active Flax project target.</summary>
        public string Target { get; private set; }
        /// <summary>Selected Flax platform.</summary>
        public string Platform { get; private set; }
        /// <summary>Selected processor architecture.</summary>
        public string Architecture { get; private set; }
        /// <summary>Selected Debug, Development or Release configuration.</summary>
        public string Configuration { get; private set; }
        /// <summary>Build tool path reported by Flax.</summary>
        public string BuildToolPath { get; private set; }
        /// <summary>Runtime executing the editor.</summary>
        public string Runtime { get; private set; }
        /// <summary>Framework targeted by this loaded script assembly.</summary>
        public string ScriptFramework { get; private set; }
        /// <summary>Framework published by the installed engine runtime configuration.</summary>
        public string EngineFramework { get; private set; }
        /// <summary>SDK selection policy from the engine configuration; not an installed SDK inventory.</summary>
        public string SdkPolicy { get; private set; }
        /// <summary>Target, architecture and configuration used for binding generation.</summary>
        public string BindingsTarget { get; private set; }
        /// <summary>Actual native compiler executable selected by Flax.Build.</summary>
        public string NativeCompiler { get; private set; }
        /// <summary>Source-backed compiler arguments captured from Flax.Build; definitions live in Defines.</summary>
        public string NativeArguments { get; private set; }
        /// <summary>Metadata read error, if any.</summary>
        public string Error { get; private set; }
        /// <summary>Readable compiler and runtime target information.</summary>
        public string Display => "Flax target: " + Target + "\nPlatform: " + Platform + " / " + Architecture + " / " + Configuration +
            "\nEngine framework: " + EngineFramework + "\nScript framework: " + ScriptFramework + "\nRunning runtime: " + Runtime +
            "\nBuild SDK policy: " + SdkPolicy + "\nBuild tool: " + BuildToolPath + ("\nBindings target: " + BindingsTarget + "\nNative compiler: " + NativeCompiler) + (string.IsNullOrEmpty(Error) ? "" : "\n" + Error);

        /// <summary>Reads Flax's active build API, loaded assembly metadata and engine configuration. Does not launch a compiler.</summary>
        public static CompilerTargetInfo Query()
        {
            ScriptsBuilder.GetBinariesConfiguration(out var target, out var platform, out var architecture, out var configuration);
            var info = new CompilerTargetInfo { Target = target, Platform = platform, Architecture = architecture, Configuration = configuration,
                BuildToolPath = ScriptsBuilder.BuildToolPath, Runtime = RuntimeInformation.FrameworkDescription,
                ScriptFramework = typeof(VECodeTools).Assembly.GetCustomAttribute<TargetFrameworkAttribute>()?.FrameworkName ?? "Unknown",
                EngineFramework = "Unknown", SdkPolicy = "Automatic (Flax.Build)" };
            try
            {
                var runtime = JObject.Parse(File.ReadAllText(Path.Combine(Globals.BinariesFolder, "FlaxEngine.CSharp.runtimeconfig.json")));
                info.EngineFramework = (string)runtime["runtimeOptions"]?["tfm"] ?? "Unknown";
                var engine = JObject.Parse(File.ReadAllText(Path.Combine(Globals.StartupFolder, "Flax.flaxproj")));
                if (engine["Configuration"] is JObject options)
                    foreach (var option in options.Properties()) if (string.Equals(option.Name, "dotnet", StringComparison.OrdinalIgnoreCase)) info.SdkPolicy = (string)option.Value + " (Flax engine configuration)";
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is JsonReaderException)
            { info.Error = "Cannot read engine target metadata: " + e.Message; }
            info.BindingsTarget = target + " / " + platform + " / " + architecture + " / " + configuration;
            info.NativeCompiler = VoidScriptProject.Library?.GetField("CppCompiler")?.ReadString() ?? "Flax.Build";
            info.NativeArguments = VoidScriptProject.Library?.GetField("CompilerArguments")?.Initializer;
            return info;
        }
    }
}