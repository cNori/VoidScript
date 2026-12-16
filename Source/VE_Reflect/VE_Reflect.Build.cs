using Flax.Build;
using Flax.Build.NativeCpp;

// Native-only dependency. The implementation and scanner have no Flax API dependency.
public class VE_Reflect : Module
{
    public override void Init()
    {
        base.Init();
        BuildNativeCode = true;
        BuildCSharp = false;
    }
    public override void Setup(BuildOptions options)
    {
        base.Setup(options);
        options.PublicIncludePaths.Add(FolderPath);
    }
}
