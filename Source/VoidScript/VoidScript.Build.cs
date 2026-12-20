using System;
using System.IO;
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
    /// <inheritdoc />
    public override void SetupEnvironment(BuildOptions options)
    {
        base.SetupEnvironment(options);
        VEReflectBuildContext.Export(options, Name, Path.Combine(FolderPath, "Host", "EngineBindings.cpp"));
    }
}
