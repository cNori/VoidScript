using System.Collections.Generic;
using FlaxEditor;
using FlaxEditor.GUI.Docking;
using FlaxEditor.Windows;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    // Docking is owned by Flax's managed editor. The native model owns its events.
    internal static class EditorDockHost
    {
        private static readonly Dictionary<int,Shell> Windows=new Dictionary<int,Shell>();
        internal static int Count=>Windows.Count;
        internal static Shell Find(int handle)=>Windows.TryGetValue(handle,out var window)?window:null;
        internal static void Initialize()
        {
            VEEditorWindowBridge.ShowRequested+=Show;
            VEEditorWindowBridge.CloseRequested+=Close;
            VEEditorWindowBridge.SetHostAvailable(FlaxEditor.Editor.Instance.UI.MasterPanel!=null);
        }
        internal static void Dispose()
        {
            VEEditorWindowBridge.SetHostAvailable(false);
            foreach(var window in new List<Shell>(Windows.Values))window.Dispose();
            Windows.Clear();
            VEEditorWindowBridge.ShowRequested-=Show;
            VEEditorWindowBridge.CloseRequested-=Close;
        }
        private static void Show(int handle)
        {
            if(!VEEditorWindowBridge.IsOpen(handle))return;
            if(!Windows.TryGetValue(handle,out var window))
            {window=new Shell(handle);Windows.Add(handle,window);}
            if(VEEditorWindowBridge.GetMode(handle)==0)window.Show(DockState.Float);
            else window.Show(DockState.DockFill,FlaxEditor.Editor.Instance.Windows.EditWin);
        }
        private static void Close(int handle){if(Windows.TryGetValue(handle,out var window))window.Close(ClosingReason.CloseEvent);}
        internal sealed class Shell : EditorWindow
        {
            private int _handle;
            private long _lastTick=System.Diagnostics.Stopwatch.GetTimestamp();
            internal Shell(int handle):base(FlaxEditor.Editor.Instance,false,ScrollBars.None)
            {_handle=handle;Title=VEEditorWindowBridge.GetTitle(handle);Size=new Float2(VEEditorWindowBridge.GetWidth(handle),VEEditorWindowBridge.GetHeight(handle));}
            public override Float2 DefaultSize=>new Float2(1000,700);
            // Session-owned runtime panels are recreated by their VoidScript program.
            public override string SerializationTypename=>string.Empty;
            public override void Draw(){base.Draw();if(_handle!=0)VEEditorWindowBridge.Render(_handle,Width,Height);}
            public override void OnUpdate(){base.OnUpdate();var now=System.Diagnostics.Stopwatch.GetTimestamp();float dt=(float)((now-_lastTick)/(double)System.Diagnostics.Stopwatch.Frequency);_lastTick=now;if(_handle!=0)VEEditorWindowBridge.Tick(_handle,dt);}
            public override void OnDestroy()
            {
                int handle=_handle;_handle=0;
                if(handle!=0){Windows.Remove(handle);VEEditorWindowBridge.NotifyClosed(handle);}
                base.OnDestroy();
            }
        }
    }
}
