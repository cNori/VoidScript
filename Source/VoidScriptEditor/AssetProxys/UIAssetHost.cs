using System;
using System.IO;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Type-specific adapter for the shared .VoidAsset content proxy. UI behavior stays in VoidScript.
    internal static class UIAssetHost
    {
        internal const string TypeTag = "UIEditor.Document";
        private const string Program = "UIEditor.UIEditorProgram";
        private static VEContentFileProxy _registration;
        private static UIBlueprintProxy _proxy;
        private static VEInterpreter _program;
        private static FlaxEditor.Editor _editor;
        private static string _reportedError;

        internal static string ContentPath(string relative)
        {
            var plugin = Path.Combine(Globals.ProjectFolder, "Plugins", "VoidScript", "Content", relative);
            return File.Exists(plugin) ? plugin : Path.Combine(Globals.ProjectFolder, "Content", relative);
        }

        internal static void Initialize(FlaxEditor.Editor editor)
        {
            if (_registration != null) return;
            var registration = new VEContentFileProxy();
            try
            {
                if (!registration.Register(TypeTag, "UI Blueprint", "NewUI"))
                    throw new InvalidOperationException(registration.GetLastError());
                var template = ContentPath("Editor/UI/Templates/UI.VoidAsset");
                if (!registration.SetDefaultSnapshot(File.ReadAllBytes(template)))
                    throw new InvalidOperationException(registration.GetLastError());
                registration.OpenRequested += Open;
                _registration = registration;
                _editor = editor;
                _proxy = new UIBlueprintProxy();
                editor.ContentDatabase.AddProxy(_proxy, true);
                editor.EditorUpdate += Update;
            }
            catch (Exception error)
            {
                registration.Unregister();
                FlaxEngine.Object.Destroy(registration);
                Debug.LogError("VoidScript UI asset registration: " + error.Message);
            }
        }

        internal static void Open(string path)
        {
            try
            {
                path = Path.GetFullPath(path);
                if (VEEditorContentBridge.GetFileTypeTag(path) != TypeTag)
                    throw new InvalidDataException("The file is not a UI document asset: " + path);
                if (_program == null)
                {
                    _program = new VEInterpreter
                    {
                        SourcePath = ContentPath("Editor/UI/Designer.VoidScript"),
                        StandardLibraryPath = ContentPath("Standard/Standard.VoidScript"),
                        AutoReload = true
                    };
                    if (!_program.Reload()) throw new InvalidOperationException(_program.LastError);
                    _program.PrepareNative();
                }
                if (!_program.ExecuteText(Program + ".OpenAsset", path))
                    throw new InvalidOperationException(_program.LastError);
            }
            catch (Exception error)
            {
                Debug.LogError("VoidScript UI asset: " + error.Message);
                if (_program != null && !_program.Running) Stop();
            }
        }

        private static void Update()
        {
            if (_program == null) return;
            _program.UpdateCompilation();
            var error = _program.LastError;
            if (error == _reportedError) return;
            _reportedError = error;
            if (!string.IsNullOrEmpty(error)) Debug.LogError("VoidScript UI asset: " + error);
        }

        private static void Stop()
        {
            if (_program == null) return;
            if (_program.Running) _program.Execute(Program + ".Close");
            _program.OnDisable();
            FlaxEngine.Object.Destroy(_program);
            _program = null;
            _reportedError = null;
        }

        internal static void Dispose()
        {
            if (_editor != null) _editor.EditorUpdate -= Update;
            _editor = null;
            Stop();
            if (_registration == null) return;
            _registration.OpenRequested -= Open;
            _registration.Unregister();
            FlaxEngine.Object.Destroy(_registration);
            _registration = null;
        }
    }
}