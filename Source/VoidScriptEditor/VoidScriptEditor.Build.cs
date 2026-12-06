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
    }
}
