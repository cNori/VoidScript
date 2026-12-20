using System;
using System.IO;
using System.Linq;
using System.Reflection;
using FlaxEngine;
namespace VoidScript.Editor
{
    // Opt-in end-to-end file proxy check. Uses one existing editor process and one designer window.
    internal static class UIAssetOpenSmoke
    {
        private static string _folder,_asset;
        private static int _frames;
        private static bool _opened;
        private static DateTime _deadline;
        internal static void RunIfRequested()
        {
            _folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_UI_ASSET_TEST");
            if(string.IsNullOrEmpty(_folder))return;
            Directory.CreateDirectory(_folder);_deadline=DateTime.UtcNow.AddSeconds(150);
            FlaxEditor.Editor.Instance.EditorUpdate+=Update;
        }
        private static void Need(bool condition,string error){if(!condition)throw new Exception(error);}
        private static void Update()
        {
            if(++_frames<15)return;
            try
            {
                Need(DateTime.UtcNow<_deadline,"UI asset open test timed out.");
                var editor=FlaxEditor.Editor.Instance;
                if(!_opened)
                {
                    _asset=Path.Combine(Globals.ProjectFolder,"Content","__UIOpen_"+Guid.NewGuid().ToString("N")+".VEUIBlueprint");
                    var proxy=editor.ContentDatabase.Proxy.OfType<UIBlueprintProxy>().Single();
                    proxy.Create(_asset,null);editor.ContentDatabase.Rebuild(true);
                    var item=editor.ContentDatabase.Find(_asset);Need(item is UIBlueprintItem,"UI blueprint file item was not constructed.");
                    Need(ReferenceEquals(editor.ContentDatabase.GetProxy(item),proxy),"The dedicated UI blueprint proxy was not selected.");
                    proxy.Open(editor,item);
                    var program=(VEInterpreter)typeof(UIAssetHost).GetField("_program",BindingFlags.NonPublic|BindingFlags.Static).GetValue(null);
                    Need(program!=null&&program.Running&&string.IsNullOrEmpty(program.LastError),program?.LastError??"No UI interpreter was created.");
                    Need(program.UsingNative,"Preferred C++ was not selected: "+program.NativeDiagnostic);
                    _opened=true;File.WriteAllText(Path.Combine(_folder,"result.txt"),"UI_ASSET_OPEN");return;
                }
                var command=Path.Combine(_folder,"command.txt");
                string action=null;
                try{if(File.Exists(command))action=File.ReadAllText(command).Trim();}catch(IOException){return;}
                if(action=="close")Finish("UI_ASSET_OPEN_PASS file creation, content item, dedicated proxy, compiled designer and shutdown");
            }
            catch(Exception error){Finish(error.ToString());}
        }
        private static void Finish(string result)
        {
            FlaxEditor.Editor.Instance.EditorUpdate-=Update;UIAssetHost.Dispose();
            if(!string.IsNullOrEmpty(_asset)&&File.Exists(_asset))File.Delete(_asset);
            FlaxEditor.Editor.Instance.ContentDatabase.Rebuild(true);
            File.WriteAllText(Path.Combine(_folder,"result.txt"),result);Debug.Log(result);
            Engine.RequestExit(result.StartsWith("UI_ASSET_OPEN_PASS")?0:1);
        }
    }
}