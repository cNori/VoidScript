using System.IO;
using FlaxEditor;
using FlaxEditor.Content;
using FlaxEditor.Windows;
using FlaxEngine;

namespace VoidScript.Editor
{
    /// <summary>Registers plain-text VoidScript content files with the editor.</summary>
    public sealed class VoidScriptContentPlugin : EditorPlugin
    {
        private VoidScriptProxy _proxy;

        /// <inheritdoc />
        public override void InitializeEditor()
        {
            base.InitializeEditor();
            VoidScriptProject.Load(Globals.ProjectFolder, Editor.GameProject.Name);
            _proxy = new VoidScriptProxy();
            Editor.ContentDatabase.AddProxy(_proxy, true);
            NativeContentHost.Initialize(Editor);
            UIAssetHost.Initialize(Editor);
            EditorDockHost.Initialize();
            UIWindowRunner.Initialize(Editor);
            TextEditorHost.Initialize(Editor);
            UILiveSmoke.RunIfRequested();
            EditorDockSmoke.RunIfRequested();
            NativeWindowSmoke.RunIfRequested();
            TemplateRuntimeSmoke.RunIfRequested();
            NativeRuntimeSmoke.RunIfRequested();
            HLTetrisBenchmark.RunIfRequested();
            ContentProxySmoke.RunIfRequested();
            UIAssetOpenSmoke.RunIfRequested();
        }

        /// <inheritdoc />
        public override void DeinitializeEditor()
        {
            if (_proxy != null)
            {
                Editor.ContentDatabase.RemoveProxy(_proxy, true);
                _proxy.Dispose();
                _proxy = null;
            }
            UILiveSmoke.Dispose();
            UIAssetHost.Dispose();
            NativeContentHost.Dispose();
            TextEditorHost.Dispose();
            UIWindowRunner.Dispose();
            EditorDockHost.Dispose();
            VoidScriptProject.Unload();
            base.DeinitializeEditor();
        }
    }
    
    /// <summary>Content browser support for plain-text VoidScript source.</summary>
    [ContentContextMenu("New/VoidScript")]
    public sealed class VoidScriptProxy : ContentProxy
    {
        /// <inheritdoc />
        public override string Name => "VoidScript";
        /// <inheritdoc />
        public override string NewItemName => "MyScript";
        /// <inheritdoc />
        public override string FileExtension => "voidscript";
        /// <inheritdoc />
        public override Color AccentColor => Color.FromRGB(0x7542f5);

        /// <inheritdoc />
        public override bool IsProxyFor(ContentItem item) => item is VoidScriptItem;
        /// <inheritdoc />
        public override ContentItem ConstructItem(string path) => new VoidScriptItem(path);
        /// <inheritdoc />
        public override bool CanCreate(ContentFolder targetLocation) => targetLocation.CanHaveAssets;

        /// <inheritdoc />
        public override void Create(string outputPath, object arg)
        {
            File.WriteAllText(outputPath, "// VoidScript source\n");
        }

        /// <inheritdoc />
        public override EditorWindow Open(FlaxEditor.Editor editor, ContentItem item)
        {
            return VoidScriptCodeWindow.Open(item.Path);
        }
    }

    /// <summary>A plain-text VoidScript source file.</summary>
    public sealed class VoidScriptItem : FileItem
    {
        /// <summary>Creates a source item for the specified file path.</summary>
        public VoidScriptItem(string path) : base(path) { }
        /// <inheritdoc />
        public override string TypeDescription => "VoidScript source";
        /// <inheritdoc />
        public override SpriteHandle DefaultThumbnail
        {
            get
            {
                var contentfolder = System.IO.Path.Combine(Globals.ProjectFolder, "Content/GUI/VoidScript_256x256.flax");
                var pluginfolder = System.IO.Path.Combine("Plugins/VoidScript", contentfolder);

                string path = string.Empty;

                if(System.IO.Path.Exists(pluginfolder))
                    path = pluginfolder;

                if (System.IO.Path.Exists(contentfolder))
                    path = contentfolder;

                if(path == string.Empty)
                    return FlaxEditor.Editor.Instance.Icons.Document128;

                var tx = FlaxEngine.Content.Load<SpriteAtlas>(path);
                if (tx != null && tx.IsLoaded)
                {
                    return new SpriteHandle(tx, 0);
                }
                return FlaxEditor.Editor.Instance.Icons.Document128;
            }
        }
    }

    /// <summary>A plain-text VoidScript source file.</summary>
    public sealed class VoidAssemblyItem : FileItem
    {
        /// <summary>Creates a source item for the specified file path.</summary>
        public VoidAssemblyItem(string path) : base(path) { }
        /// <inheritdoc />
        public override string TypeDescription => "VoidAssembly source";
        /// <inheritdoc />
        public override SpriteHandle DefaultThumbnail
        {
            get
            {
                var contentfolder = System.IO.Path.Combine(Globals.ProjectFolder, "Content/GUI/VoidAssembly_256x256.flax");
                var pluginfolder = System.IO.Path.Combine("Plugins/VoidScript", contentfolder);

                string path = string.Empty;

                if (System.IO.Path.Exists(pluginfolder))
                    path = pluginfolder;

                if (System.IO.Path.Exists(contentfolder))
                    path = contentfolder;

                if (path == string.Empty)
                    return FlaxEditor.Editor.Instance.Icons.Document128;

                var tx = FlaxEngine.Content.Load<SpriteAtlas>(path);
                if (tx != null && tx.IsLoaded)
                {
                    return new SpriteHandle(tx, 0);
                }
                return FlaxEditor.Editor.Instance.Icons.Document128;
            }
        }
    }

    /// <summary>A plain-text VoidScript source file.</summary>
    public sealed class VoidProjectItem : FileItem
    {
        /// <summary>Creates a source item for the specified file path.</summary>
        public VoidProjectItem(string path) : base(path) { }
        /// <inheritdoc />
        public override string TypeDescription => "VoidProject source";
        /// <inheritdoc />
        public override SpriteHandle DefaultThumbnail
        {
            get
            {
                var contentfolder = System.IO.Path.Combine(Globals.ProjectFolder, "Content/GUI/VoidProject_256x256.flax");
                var pluginfolder = System.IO.Path.Combine("Plugins/VoidScript", contentfolder);

                string path = string.Empty;

                if (System.IO.Path.Exists(pluginfolder))
                    path = pluginfolder;

                if (System.IO.Path.Exists(contentfolder))
                    path = contentfolder;

                if (path == string.Empty)
                    return FlaxEditor.Editor.Instance.Icons.Document128;

                var tx = FlaxEngine.Content.Load<SpriteAtlas>(path);
                if (tx != null && tx.IsLoaded)
                {
                    return new SpriteHandle(tx, 0);
                }
                return FlaxEditor.Editor.Instance.Icons.Document128;
            }
        }
    }
}
