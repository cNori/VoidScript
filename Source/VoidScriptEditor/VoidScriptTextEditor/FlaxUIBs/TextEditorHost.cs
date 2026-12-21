using System;
using System.IO;
using FlaxEditor;
using FlaxEditor.GUI.ContextMenu;
using FlaxEngine;

namespace VoidScript.Editor
{
    internal static class TextEditorHost
    {
        private static ContextMenuButton _open, _targets;
        private static FlaxEditor.Editor _editor;
        internal static void Initialize(FlaxEditor.Editor editor)
        {
            _editor = editor;
            EditorBackgroundWork.Initialize();
            _open = editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Open Source Editor", Open);
            _targets = editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Compiler Targets", () => MessageBox.Show(CompilerTargetInfo.Query().Display, "VoidScript Compiler Targets"));
            ScriptsBuilder.ScriptsReloadBegin += VoidScriptCodeWindow.CaptureReloadSession;
            VoidScriptCodeWindow.RestoreReloadSession();
            TextEditorSmoke.RunIfRequested();
            TextEditorReloadSmoke.RunIfRequested();
        }
        private static void RestoreWindows()
        {
            _editor.EditorUpdate-=RestoreWindows;
            VoidScriptCodeWindow.RestoreReloadSession();
            TextEditorSmoke.RunIfRequested();
            TextEditorReloadSmoke.RunIfRequested();
        }
        private static void Open()
        {
            var path = Path.Combine(Globals.ProjectFolder, "Content/MyScript.VoidScript");
            if (!File.Exists(path)) path = Path.Combine(Globals.ProjectFolder, "Plugins/VoidScript/Content/Standard/Standard.VoidScript");
            if (!File.Exists(path)) path = Path.Combine(Globals.ProjectFolder, "Content/Standard/Standard.VoidScript");
            try { VoidScriptCodeWindow.Open(path); } catch (Exception e) { Debug.LogException(e); }
        }
        internal static void BeginShutdown() { CodeLanguage.BeginShutdown(); }
        internal static void Dispose()
        {
            BeginShutdown();
            try
            {
                if (_editor != null) _editor.EditorUpdate -= RestoreWindows;
                TextEditorSmoke.Shutdown();
                ScriptsBuilder.ScriptsReloadBegin -= VoidScriptCodeWindow.CaptureReloadSession;
                TextEditorReloadSmoke.Shutdown();
                VoidScriptCodeWindow.DisposeAll();
            }
            finally
            {
                // UI cleanup failure must not bypass the native worker drain.
                CodeLanguage.Shutdown(message => Debug.LogWarning(message));
                _open?.Dispose(); _open = null;
                _targets?.Dispose(); _targets = null;
                _editor = null;
            }
        }
    }
}
