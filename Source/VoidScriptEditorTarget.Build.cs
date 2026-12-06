using Flax.Build;

public class VoidScriptEditorTarget : GameProjectEditorTarget
{
    /// <inheritdoc />
    public override void Init()
    {
        base.Init();

        // Reference the modules for editor
        Modules.Add("VoidScript");
        Modules.Add("VoidScriptEditor");
    }
}
