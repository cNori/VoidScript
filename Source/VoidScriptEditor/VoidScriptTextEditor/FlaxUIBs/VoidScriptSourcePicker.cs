using System;
using System.IO;
using FlaxEditor.GUI.Drag;
using FlaxEngine;
using FlaxEngine.GUI;
namespace VoidScript.Editor
{
    internal sealed class VoidScriptSourcePicker : TextBox
    {
        private readonly DragItems _drag=new DragItems(item=>item is VoidScriptItem);
        internal Action<string> Selected;
        public VoidScriptSourcePicker():base(false,0,0)
        {MaxLength=-1;WatermarkText="Drop a VoidScript file or type a path";EditEnd+=()=>Selected?.Invoke(Text);}
        public override DragDropEffect OnDragEnter(ref Float2 location,DragData data)
        {_drag.OnDragEnter(data);return _drag.HasValidDrag?DragDropEffect.Copy:base.OnDragEnter(ref location,data);}
        public override DragDropEffect OnDragMove(ref Float2 location,DragData data)
        {return _drag.HasValidDrag?DragDropEffect.Copy:base.OnDragMove(ref location,data);}
        public override void OnDragLeave(){_drag.OnDragLeave();base.OnDragLeave();}
        public override DragDropEffect OnDragDrop(ref Float2 location,DragData data)
        {
            if(!_drag.HasValidDrag)return base.OnDragDrop(ref location,data);
            Text=_drag.Objects[0].Path;_drag.OnDragDrop();Selected?.Invoke(Text);return DragDropEffect.Copy;
        }
    }
}