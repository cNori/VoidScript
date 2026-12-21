using System.IO;
using Flax.Build;
using Flax.Build.NativeCpp;

public class VoidScriptEditor : GameEditorModule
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
        options.PrivateDependencies.Add("VoidScript");
        options.ScriptingAPI.SystemReferences.Add("System.Text.Json");
        options.ScriptingAPI.SystemReferences.Add("System.IO.Pipes");
        options.ScriptingAPI.SystemReferences.Add("System.Text.Encoding.Extensions");
        options.ScriptingAPI.SystemReferences.Add("System.Security.Cryptography");
        options.PrivateIncludePaths.Add(Path.GetFullPath(Path.Combine(FolderPath, "..", "VoidScript")));
    }
}
