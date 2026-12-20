using System;
using System.IO;
using System.Linq;
using FlaxEditor;
using FlaxEditor.Content;
using FlaxEditor.GUI.ContextMenu;
using FlaxEditor.Windows;
using FlaxEngine;

namespace VoidScript.Editor
{
    // One managed proxy owns the file format. Native registrations own type-specific behavior.
    // Flax AddProxy replaces proxies of the same managed type, so per-type instances would lose registrations.
    internal static class NativeContentHost
    {
        private static FlaxEditor.Editor _editor;
        internal static NativeAssetProxy Proxy { get; private set; }
        internal static void Initialize(FlaxEditor.Editor editor)
        {
            if(Proxy!=null)return;
            if(editor.ContentDatabase.GetProxy("voidasset")!=null)
                throw new InvalidOperationException("The .VoidAsset content extension is already registered by another proxy.");
            _editor=editor;Proxy=new NativeAssetProxy();
            editor.ContentDatabase.AddProxy(Proxy,true);
            editor.Windows.ContentWin.ContextMenuShow+=BuildMenu;
            VEEditorContentBridge.RegistrationsChanged+=Refresh;
            VEEditorContentBridge.CreateItemRequested+=BeginCreate;
            VEEditorContentBridge.SetHostAvailable(true);
        }
        internal static void Dispose()
        {
            VEEditorContentBridge.SetHostAvailable(false);
            VEEditorContentBridge.RegistrationsChanged-=Refresh;
            VEEditorContentBridge.CreateItemRequested-=BeginCreate;
            if(_editor!=null)
            {
                _editor.Windows.ContentWin.ContextMenuShow-=BuildMenu;
                if(Proxy!=null){_editor.ContentDatabase.RemoveProxy(Proxy,true);Proxy.Dispose();}
            }
            Proxy=null;_editor=null;
        }
        private static void Refresh(){_editor?.ContentDatabase.Rebuild();}
        private static void BeginCreate(int handle)
        {
            var registration=VEEditorContentBridge.Find(handle);
            if(_editor==null||Proxy==null||registration==null||!registration.CanCreate())return;
            _editor.Windows.ContentWin.NewItem(Proxy,handle,initialName:registration.GetNewItemName());
        }
        private static void BuildMenu(ContextMenu menu,ContentItem item)
        {
            var folder=item as ContentFolder;
            if(folder==null||!folder.CanHaveAssets)return;
            var registrations=VEEditorContentBridge.GetRegistrations().Where(x=>x!=null&&x.CanCreate()).OrderBy(x=>x.GetDisplayName(),StringComparer.Ordinal).ToArray();
            if(registrations.Length==0)return;
            var parent=menu.GetOrAddChildMenu("New").ContextMenu.GetOrAddChildMenu("VoidScript Asset").ContextMenu;
            foreach(var registration in registrations)
            {
                // UI blueprints have their own extension and creation proxy.
                if(registration.GetTypeTag()==UIAssetHost.TypeTag)continue;
                int handle=registration.GetHandle();string label=registration.GetDisplayName();
                if(registrations.Count(x=>x.GetDisplayName()==label)>1)label+=" ("+registration.GetTypeTag()+")";
                parent.AddButton(label,()=>{_editor.Windows.ContentWin.Navigate(folder.Node);BeginCreate(handle);});
            }
        }
    }

    /// <summary>Registers source-record assets and exposes UI asset creation in the content browser.</summary>
    public sealed class NativeAssetProxy : ContentProxy
    {
        /// <inheritdoc />
        public override string Name=>"VoidScript asset";
        /// <inheritdoc />
        public override string NewItemName=>"NewUI";
        /// <inheritdoc />
        public override string FileExtension=>"voidasset";
        /// <inheritdoc />
        public override Color AccentColor=>Color.FromRGB(0x7542f5);
        /// <inheritdoc />
        public override bool IsProxyFor(ContentItem item)=>item is NativeAssetItem;
        /// <inheritdoc />
        public override ContentItem ConstructItem(string path)=>new NativeAssetItem(path);
        /// <inheritdoc />
        public override bool CanCreate(ContentFolder location)=>location!=null&&location.CanHaveAssets&&VEEditorContentBridge.GetRegistrations().Any(x=>x!=null&&x.CanCreate());
        /// <inheritdoc />
        public override bool CanReimport(ContentItem item)=>false;
        /// <inheritdoc />
        public override void Create(string outputPath,object arg)
        {
            var registration=arg is int handle?VEEditorContentBridge.Find(handle):VEEditorContentBridge.FindType(UIAssetHost.TypeTag);
            if(registration==null)throw new InvalidOperationException("Select a registered native content type before creating an asset.");
            if(!registration.CreateFile(outputPath))throw new IOException(registration.GetLastError());
        }
        /// <inheritdoc />
        public override EditorWindow Open(FlaxEditor.Editor editor,ContentItem item)
        {
            var tag=VEEditorContentBridge.GetFileTypeTag(item.Path);
            var registration=VEEditorContentBridge.FindType(tag);
            if(registration==null)Debug.LogWarning("No native content editor is registered for '"+(string.IsNullOrEmpty(tag)?"invalid snapshot":tag)+"': "+item.Path);
            else if(!registration.OpenFile(item.Path))Debug.LogWarning(registration.GetLastError());
            // The native callback may create its own native or dockable editor window.
            return null;
        }
    }

    internal sealed class NativeAssetItem : FileItem
    {
        private readonly string _tag;
        internal NativeAssetItem(string path):base(path){_tag=VEEditorContentBridge.GetFileTypeTag(path);}
        /// <inheritdoc />
        public override string TypeDescription
        {
            get
            {
                var registration=VEEditorContentBridge.FindType(_tag);
                return registration!=null?registration.GetDisplayName():string.IsNullOrEmpty(_tag)?"Invalid VoidScript asset":"VoidScript asset ("+_tag+")";
            }
        }
        /// <inheritdoc />
        public override SpriteHandle DefaultThumbnail=>FlaxEditor.Editor.Instance.Icons.Document128;
    }
}