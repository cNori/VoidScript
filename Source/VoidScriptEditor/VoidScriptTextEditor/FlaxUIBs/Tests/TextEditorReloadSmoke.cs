using System;
using System.IO;
using System.Linq;
using FlaxEditor;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Two plugin lifetimes in one editor process; the checkpoint survives ALC unload.
    internal static class TextEditorReloadSmoke
    {
        private static string _folder, _checkpoint, _source;
        private static VoidScriptCodeWindow _window;
        private static DateTime _deadline;
        private static System.Threading.Tasks.Task<bool> _transport;
        private const string Edited = "library ReloadCheck { node Test() { local { int value = 2; } } }";
        internal static void RunIfRequested()
        {
            _folder = Environment.GetEnvironmentVariable("VOID_SCRIPT_TEXT_RELOAD_TEST");
            if (string.IsNullOrEmpty(_folder)) return;
            _checkpoint = Path.Combine(_folder, "reload-requested"); _source = Path.Combine(_folder, "Reload.VoidScript");
            _deadline = DateTime.UtcNow.AddSeconds(40);
            _window = File.Exists(_checkpoint)?VoidScriptCodeWindow.FindOpen(_source):VoidScriptCodeWindow.Open(_source);
            if(_window==null)throw new InvalidOperationException("The source window was not restored after assembly reload.");
            if (!File.Exists(_checkpoint))
            {
                _window.Code.Replace(0,_window.Code.Text.Length,Edited);
                _window.Code.GoTo(20);_window.Code.SetZoom(1.3f,Float2.Zero);
                _window.ShowFloating(new Float2(200,180),new Float2(980,700),WindowStartPosition.Manual);
            }
            _transport = EditorBackgroundWork.Run(() =>
            {
                if (!CodeSymbolTransport.Native().Any() || !CodeSymbolTransport.Instructions().Any() ||
                    !CodeSymbolTransport.Source(Edited).Any(s => s.Name == "ReloadCheck") ||
                    !CodeEditorTransport.Diagnostics("library {").Any() || CodeEditorTransport.ProjectFiles().Length == 0)
                    throw new InvalidOperationException("The editor worker returned incomplete symbol or diagnostic data.");
                var result = CodeEditorTransport.Compile(Edited, _source);
                if (!result.Success)
                    throw new InvalidOperationException("The editor worker could not compile source: " + result.Error);
                return true;
            }, operation: "editor transport smoke test");
            FlaxEditor.Editor.Instance.EditorUpdate += Update;
        }
        private static void Update()
        {
            try
            {
                if (DateTime.UtcNow > _deadline) throw new InvalidOperationException("Editor reload timed out.");
                if (!_transport.IsCompleted) return;
                _transport.GetAwaiter().GetResult();
                if (CodeLanguage.Libraries.IsFaulted) CodeLanguage.Libraries.GetAwaiter().GetResult();
                if (File.Exists(_checkpoint))
                {
                    if (_window.Analysis == null) return;
                    if (_window.Code.Text != Edited) throw new InvalidOperationException("Unsaved source did not survive script reload.");
                    if(_window.Code.Caret!=20||Math.Abs(_window.Code.Zoom-1.3f)>0.01f||_window.ParentDockPanel?.IsFloating!=true)throw new InvalidOperationException("Reload state: caret="+_window.Code.Caret+", zoom="+_window.Code.Zoom+", floating="+_window.ParentDockPanel?.IsFloating);
                    if(File.ReadAllText(_source)==Edited)throw new InvalidOperationException("Reload saved unsaved edits to the source file.");
                    _window.Code.UndoEdit();if(_window.Code.Text==Edited)throw new InvalidOperationException("Undo history was lost on reload.");
                    if (Environment.Version.Major != 10) throw new InvalidOperationException("Unexpected editor runtime: " + Environment.Version);
                    Finish("TEXT_EDITOR_RELOAD_PASS actual assembly reload on .NET " + Environment.Version + "; window restored automatically; unsaved source, caret, zoom, floating state and undo preserved");
                    return;
                }
                if (_window.Analysis == null || !CodeLanguage.Libraries.IsCompleted) return;
                _window.Code.GoTo(20);_window.Code.SetZoom(1.3f,Float2.Zero);
                File.WriteAllText(_checkpoint, "caret="+_window.Code.Caret+", zoom="+_window.Code.Zoom+", floating="+_window.ParentDockPanel?.IsFloating);
                Shutdown(); ScriptsBuilder.Compile();
            }
            catch (Exception e) { Finish(e.ToString()); }
        }
        internal static void Shutdown() { FlaxEditor.Editor.Instance.EditorUpdate -= Update; }
        private static void Finish(string message)
        {
            Shutdown(); if (_window != null) { _window.Dispose(); _window = null; }
            File.WriteAllText(Path.Combine(_folder, "result.txt"), message); Debug.Log(message);
            Engine.RequestExit(message.StartsWith("TEXT_EDITOR_RELOAD_PASS") ? 0 : 1);
        }
    }
}