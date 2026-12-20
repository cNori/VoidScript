using System;
using System.IO;
using FlaxEditor;
using FlaxEditor.Content;
using FlaxEditor.Windows;
using FlaxEngine;

namespace VoidScript.Editor
{
    /// <summary>UI blueprint files contain ordinary VoidAsset snapshot data and open the VoidScript designer.</summary>
    [ContentContextMenu("New/UI Blueprint")]
    public sealed class UIBlueprintProxy : ContentProxy
    {
        /// <inheritdoc />
        public override string Name => "UI Blueprint";
        /// <inheritdoc />
        public override string NewItemName => "NewUI";
        /// <inheritdoc />
        public override string FileExtension => "veuiblueprint";
        /// <inheritdoc />
        public override Color AccentColor => Color.FromRGB(0x7542f5);
        /// <inheritdoc />
        public override bool IsProxyFor(ContentItem item) => item is UIBlueprintItem;
        /// <inheritdoc />
        public override ContentItem ConstructItem(string path) => new UIBlueprintItem(path);
        /// <inheritdoc />
        public override bool CanCreate(ContentFolder location) => location != null && location.CanHaveAssets && VEEditorContentBridge.FindType(UIAssetHost.TypeTag)?.CanCreate() == true;
        /// <inheritdoc />
        public override bool CanReimport(ContentItem item) => false;
        /// <inheritdoc />
        public override void Create(string outputPath, object arg)
        {
            var registration = VEEditorContentBridge.FindType(UIAssetHost.TypeTag);
            if (registration == null || !registration.CreateFile(outputPath))
                throw new IOException(registration?.GetLastError() ?? "UI blueprint registration is unavailable.");
        }
        /// <inheritdoc />
        public override EditorWindow Open(FlaxEditor.Editor editor, ContentItem item)
        {
            UIAssetHost.Open(item.Path);
            return null;
        }
    }

    internal sealed class UIBlueprintItem : FileItem
    {
        internal UIBlueprintItem(string path) : base(path) { }
        public override string TypeDescription => "UI Blueprint";
        public override SpriteHandle DefaultThumbnail => FlaxEditor.Editor.Instance.Icons.Document128;
    }
}