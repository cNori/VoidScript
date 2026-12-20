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
            var source=layout.Custom<VoidScriptSourcePicker>("Source file","Drop a VoidScript source from the Content Browser, or enter its path.").CustomControl;
            source.Text=interpreter.SourcePath;
            source.Selected=path=>
            {
                if(interpreter.SourcePath==path)return;
                if(Presenter.Undo!=null&&Presenter.Undo.Enabled)
                {using(new UndoBlock(Presenter.Undo,interpreter,"Select VoidScript source"))interpreter.SourcePath=path;}
                else interpreter.SourcePath=path;
                Presenter.OnModified();
            };
            layout.Label("Function");
            var functionName=layout.TextBox().TextBox;
            functionName.TooltipText="Qualified parameterless node or asm, for example Tools.OpenWindow.";
            functionName.MaxLength=-1;
            var choices=layout.ComboBox("Available functions").ComboBox;
            choices.SelectedIndexChanged+=_ => {if(choices.SelectedIndex>=0)functionName.Text=choices.SelectedItem;};
            layout.Button("Refresh functions","Compile and list callable parameterless library functions.").Button.Clicked+=() =>
            {
                if(!interpreter.Compile()){Debug.LogError(interpreter.LastError);return;}
                choices.Items.Clear();choices.Items.AddRange(interpreter.GetExecutableFunctions());
                if(choices.Items.Count>0)choices.SelectedIndex=0;
            };
            layout.Button("Run function","Explicitly load the library and execute the selected function.").Button.Clicked+=() =>
            {
                if(string.IsNullOrWhiteSpace(functionName.Text)){Debug.LogError("Select or enter a qualified library function.");return;}
                if(!interpreter.Running&&!interpreter.Reload()){Debug.LogError(interpreter.LastError);return;}
                if(!interpreter.Execute(functionName.Text))Debug.LogError(interpreter.LastError);
            };
            layout.Button("Compile", "Compile the script without running it in edit mode. Preserve compatible state during play.").Button.Clicked += () => interpreter.Compile();
            layout.Button("Compile C++", "Optimize each function while retaining every concrete source function.").Button.Clicked += () => interpreter.CompileCpp(false);
            layout.Button("Show C++ Source").Button.Clicked += () => ShowCpp(interpreter, false);
            layout.Button("Compile C++ Fully", "Optimize library code while retaining callable APIs and exports.").Button.Clicked += () => interpreter.CompileCpp(true);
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
        public override Float2 DefaultSize => new Float2(1000, 700);
        public InterpreterSourceWindow(string title, string source) : base(FlaxEditor.Editor.Instance, false, ScrollBars.None)
        {
            Title = title;
            var text = new CodeTextBox()
            {
                Parent = this,
                AnchorPreset = AnchorPresets.StretchAll,
                Offsets = Margin.Zero,
                MaxLength = -1,
                IsReadOnly = true,
                Syntax = title.StartsWith("C++") ? CodeSyntax.Cpp : title.StartsWith("Compiled") ? CodeSyntax.Assembly : CodeSyntax.VoidScript,
            };
            text.LoadText(source ?? string.Empty);
        }
    }
}
