using FlaxEditor;
using FlaxEditor.CustomEditors;
using FlaxEditor.CustomEditors.Editors;
using FlaxEditor.GUI.Docking;
using FlaxEditor.Windows;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    /// <summary>Interpreter compile actions and source previews.</summary>
    [CustomEditor(typeof(VEInterpreter)), DefaultEditor]
    public sealed class VEInterpreterEditor : GenericEditor
    {
        /// <inheritdoc />
        public override void Initialize(LayoutElementsContainer layout)
        {
            base.Initialize(layout);
            if (!IsSingleObject || !(Values[0] is VEInterpreter interpreter)) return;
            layout.Button("Compile", "Compile the script without running it in edit mode. Preserve compatible state during play.").Button.Clicked += () => interpreter.Compile();
            layout.Button("Compile C++", "Optimize each function while retaining every concrete source function.").Button.Clicked += () => interpreter.CompileCpp(false);
            layout.Button("Show C++ Source").Button.Clicked += () => ShowCpp(interpreter, false);
            layout.Button("Compile C++ Fully", "Keep the marked program entry, exports and selected caller roots; library APIs remain callable when no roots are specified.").Button.Clicked += () => interpreter.CompileCpp(true);
            layout.Button("Show Fully Optimized C++").Button.Clicked += () => ShowCpp(interpreter, true);
            layout.Button("Show Source").Button.Clicked += () =>
                new InterpreterSourceWindow("VoidScript Source - " + interpreter.GraphName, interpreter.GetSourceText()).Show(DockState.Float);
            layout.Button("Show Compiled Source", "Show the optimized VoidAssembly from the last successful compile.").Button.Clicked += () =>
            {
                var text = interpreter.GetCompiledSource();
                if (string.IsNullOrEmpty(text))
                {
                    interpreter.Compile();
                    text = interpreter.GetCompiledSource();
                }
                if (!string.IsNullOrEmpty(interpreter.LastError))
                    text = "// Latest compile/execution error: " + interpreter.LastError + "\n// Below: last successful compilation, if available.\n\n" + text;
                new InterpreterSourceWindow("Compiled VoidAssembly - Last Successful Build", text).Show(DockState.Float);
            };
        }
        private static void ShowCpp(VEInterpreter interpreter, bool full)
        {
            var source = interpreter.GetCppSource(full);
            if (string.IsNullOrEmpty(source))
            {
                interpreter.CompileCpp(full);
                source = interpreter.GetCppSource(full);
            }
            if (!string.IsNullOrEmpty(interpreter.LastError))
                source = "// Latest error: " + interpreter.LastError + "\n// Last successful generated source, if available.\n\n" + source;
            new InterpreterSourceWindow(full ? "C++ - Fully Optimized" : "C++ - All Functions", source).Show(DockState.Float);
        }
    }

    // Both views share the same selectable, copyable, read-only viewer.
    internal sealed class InterpreterSourceWindow : EditorWindow
    {
        public InterpreterSourceWindow(string title, string source) : base(FlaxEditor.Editor.Instance, false, ScrollBars.None)
        {
            Title = title;
            Size = new Float2(1000, 700);
            var text = new TextBox(true, 0, 0)
            {
                Parent = this,
                AnchorPreset = AnchorPresets.StretchAll,
                Offsets = Margin.Zero,
                MaxLength = -1,
                IsReadOnly = true,
                Text = source ?? string.Empty,
            };
        }
    }
}
