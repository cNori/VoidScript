using System;
using System.IO;
using FlaxEditor;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Only launches the generic interpreter. The window and its callbacks are source code.
    internal static class UIWindowRunner
    {
        private static VEInterpreter _program;
        private static FlaxEditor.Editor _editor;
        private static string _reportedError, _library;
        private static FlaxEditor.GUI.ContextMenu.ContextMenuButton _open, _openDocked, _close;
        internal static void Initialize(FlaxEditor.Editor editor)
        {
            _editor = editor;
            editor.EditorUpdate += UpdateCompilation;
            if (editor.UI.MenuTools == null) return;
            _open = editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Open UI Window", Open);
            _openDocked = editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Open Dockable UI Window", OpenDocked);
            _close = editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Close UI Window", Stop);
            if(Environment.GetEnvironmentVariable("VOID_SCRIPT_OPEN_DOCK_UI")=="1") OpenDocked();
            else if(Environment.GetEnvironmentVariable("VOID_SCRIPT_OPEN_UI")=="1") Open();
        }
        internal static void Dispose() { if(_editor!=null)_editor.EditorUpdate-=UpdateCompilation;_editor=null;Stop(); _open?.Dispose(); _openDocked?.Dispose(); _close?.Dispose(); _open = _openDocked = _close = null; }

        public static void Open()=>OpenSource("Window.VoidScript");
        public static void OpenDocked()=>OpenSource("EditorWindow.VoidScript");
        private static void OpenSource(string source)
        {
            Stop();
            _library=source=="Window.VoidScript"?"UIProgram":"DockUIProgram";
            var sourcePath=Path.Combine(Globals.ProjectFolder,"Plugins/VoidScript/Content/VE_UILayer/"+source);
            if(!File.Exists(sourcePath))sourcePath=Path.Combine(Globals.ProjectFolder,"Content/VE_UILayer/"+source);
            _program = new VEInterpreter
            {
                SourcePath = sourcePath,
                AutoReload = true
            };
            if (!_program.Reload() || !_program.Execute(_library+".main")) Debug.LogError("VoidScript UI: " + _program.LastError);
        }

        private static void UpdateCompilation()
        {
            if(_program==null)return;
            _program.UpdateCompilation();
            var error=_program.LastError;
            if(error==_reportedError)return;
            _reportedError=error;
            if(!string.IsNullOrEmpty(error))Debug.LogError("VoidScript UI: "+error);
        }

        public static void Stop()
        {
            if (_program == null) return;
            if(_program.Running)_program.Execute(_library+".Destroy");
            _program.OnDisable();
            FlaxEngine.Object.Destroy(_program);
            _program = null;
            _reportedError = null;
        }
    }
}
