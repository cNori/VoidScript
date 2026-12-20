using System;
using System.IO;
using System.Linq;
using System.Text;
using FlaxEngine;
using System.Reflection;
using FlaxEditor.Content;
using FlaxEditor.GUI.ContextMenu;

namespace VoidScript.Editor
{
    // Opt-in check against real generated native bindings and Flax's content database.
    internal static class ContentProxySmoke
    {
        private static string _folder;
        private static int _frames;
        internal static void RunIfRequested()
        {
            _folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_CONTENT_PROXY_TEST");
            if(string.IsNullOrEmpty(_folder))return;
            FlaxEditor.Editor.Instance.EditorUpdate+=Update;
        }
        private static void Need(bool condition,string message){if(!condition)throw new Exception(message);}
        private static byte[] Source(string tag)=>Encoding.UTF8.GetBytes("{const char8[] Tag=u8\""+tag+"\"; const {int Value} Data={7};}");
        private static byte[] Binary(byte[] source)
        {
            var result=new byte[13+source.Length];result[0]=(byte)'V';result[1]=(byte)'S';result[2]=(byte)'R';result[3]=(byte)'C';result[4]=1;
            ulong size=(ulong)source.Length;for(int n=0;n<8;++n)result[5+n]=(byte)(size>>(8*n));Array.Copy(source,0,result,13,source.Length);return result;
        }
        private static void Update()
        {
            if(++_frames<15)return;
            FlaxEditor.Editor.Instance.EditorUpdate-=Update;
            var editor=FlaxEditor.Editor.Instance;
            var first=new VEContentFileProxy();var second=new VEContentFileProxy();var duplicate=new VEContentFileProxy();
            string suffix=Guid.NewGuid().ToString("N");
            string one=Path.Combine(Globals.ProjectFolder,"Content","__NativeProxy_"+suffix+"_A.VoidAsset");
            string two=Path.Combine(Globals.ProjectFolder,"Content","__NativeProxy_"+suffix+"_B.VoidAsset");
            string three=Path.Combine(Globals.ProjectFolder,"Content","__NativeProxy_"+suffix+"_Callback.VoidAsset");
            string ui=Path.Combine(Globals.ProjectFolder,"Content","__NativeProxy_"+suffix+"_UI.VEUIBlueprint");
            string status;
            try
            {
                Need(VEEditorContentBridge.IsHostAvailable()&&NativeContentHost.Proxy!=null,"Managed content adapter is unavailable.");
                var uiType=VEEditorContentBridge.FindType(UIAssetHost.TypeTag);
                Need(uiType!=null&&uiType.CanCreate(),"UI asset type or default template is missing.");
                Need(editor.CodeEditing.All.Get().Any(x=>x.Type==typeof(UIBlueprintProxy)),"The asset proxy is hidden from Flax's creation-menu type collection.");
                var folder=editor.ContentDatabase.Find(Path.Combine(Globals.ProjectFolder,"Content")) as ContentFolder;
                Need(folder!=null,"Project Content folder was not found.");
                var menu=new ContextMenu();
                try
                {
                    var build=editor.Windows.ContentWin.GetType().GetMethod("CreateNewContentItemMenu",BindingFlags.Instance|BindingFlags.NonPublic);
                    Need(build!=null,"Flax creation-menu builder was not found.");
                    build.Invoke(editor.Windows.ContentWin,new object[]{menu,folder,true,false});
                    var newMenu=menu.Items.OfType<ContextMenuChildMenu>().First(x=>x.Text=="New").ContextMenu;
                    var assetMenu=newMenu;
                    Need(assetMenu.Items.OfType<ContextMenuButton>().Any(x=>x.Text=="UI Blueprint"&&x.Enabled),"Empty-space New menu has no enabled User Interface entry.");
                }
                finally{menu.Dispose();}
                new UIBlueprintProxy().Create(ui,null);
                Need(VEEditorContentBridge.GetFileTypeTag(ui)==UIAssetHost.TypeTag,"Default creation did not produce a UI asset.");                Need(first.Register("ProxySmoke.A","Native snapshot A","NativeA"),first.GetLastError());
                Need(second.Register("ProxySmoke.B","Native snapshot B","NativeB"),second.GetLastError());
                Need(!duplicate.Register("ProxySmoke.A","Duplicate","Duplicate"),"Duplicate tag replaced the original registration.");
                int oldHandle=first.GetHandle();
                Need(VEEditorContentBridge.GetRegistrations().Count(x=>x!=null&&(x==first||x==second))==2,"Multiple native registrations did not survive.");
                Need(first.SetDefaultSnapshot(Source("ProxySmoke.A")),first.GetLastError());
                Need(!first.SetDefaultSnapshot(Source("ProxySmoke.B")),"Mismatched default template was accepted.");
                Need(second.SetDefaultSnapshot(Binary(Source("ProxySmoke.B"))),second.GetLastError());
                var proxy=NativeContentHost.Proxy;
                proxy.Create(one,first.GetHandle());proxy.Create(two,second.GetHandle());
                Need(!first.CreateFile(one),"Creation overwrote an existing file.");
                Need(VEEditorContentBridge.GetFileTypeTag(one)=="ProxySmoke.A"&&VEEditorContentBridge.GetFileTypeTag(two)=="ProxySmoke.B","Native text/binary Tag lookup failed.");
                editor.ContentDatabase.Rebuild(true);
                var firstItem=editor.ContentDatabase.Find(one);var secondItem=editor.ContentDatabase.Find(two);
                Need(firstItem is NativeAssetItem&&secondItem is NativeAssetItem,"Registered files are absent from the content database.");
                Need(firstItem.TypeDescription=="Native snapshot A"&&secondItem.TypeDescription=="Native snapshot B","Content type labels are wrong.");
                Need(ReferenceEquals(editor.ContentDatabase.GetProxy(firstItem),proxy)&&ReferenceEquals(editor.ContentDatabase.GetProxy(secondItem),proxy),"The shared proxy was not selected for both types.");
                int opened=0,created=0;
                second.OpenRequested+=path=>{Need(string.Equals(Path.GetFullPath(path).Replace('\\','/'),Path.GetFullPath(two).Replace('\\','/'),StringComparison.OrdinalIgnoreCase),"Wrong file reached the native Open callback.");++opened;};
                Need(!first.OpenFile(one),"An unbound editor callback reported success.");
                proxy.Open(editor,secondItem);Need(opened==1,"Content browser Open did not reach the native callback.");
                Need(!second.OpenFile(one)&&opened==1,"A different type reached the wrong editor.");
                second.CreateRequested+=path=>{++created;File.WriteAllBytes(path,Binary(Source("ProxySmoke.B")));};
                Need(second.CreateFile(three)&&created==1,"Native creation callback did not run.");
                NativeContentHost.Dispose();Need(!VEEditorContentBridge.IsHostAvailable()&&second.IsRegistered(),"Host detachment destroyed native registrations.");
                NativeContentHost.Initialize(editor);Need(second.IsRegistered()&&VEEditorContentBridge.Find(second.GetHandle())==second,"Host reattachment lost registrations.");
                Need(editor.ContentDatabase.Proxy.Count(x=>x is NativeAssetProxy)==1,"Adapter reattachment duplicated its proxy.");
                first.Unregister();Need(VEEditorContentBridge.Find(oldHandle)==null&&VEEditorContentBridge.FindType("ProxySmoke.A")==null,"Unregistered handles remain live.");
                Need(second.IsRegistered()&&second.OpenFile(two)&&opened==2,"Removing one registration broke another.");
                Need(first.Register("ProxySmoke.A","Native snapshot A","NativeA")&&first.GetHandle()!=oldHandle,"Registration identifiers were reused.");
                status="CONTENT_PROXY_PASS empty-space UI Blueprint creation menu, default UI asset creation, native registration, duplicate rejection, text/binary creation, no overwrite, content database items, native Open/Create callbacks, host detach/reattach, independent removal and stale handles";
            }
            catch(Exception e){status=e.ToString();}
            finally
            {
                first.Unregister();second.Unregister();duplicate.Unregister();
                FlaxEngine.Object.Destroy(first);FlaxEngine.Object.Destroy(second);FlaxEngine.Object.Destroy(duplicate);
                foreach(var path in new[]{one,two,three,ui})if(File.Exists(path))File.Delete(path);
                editor.ContentDatabase.Rebuild(true);
            }
            Directory.CreateDirectory(_folder);File.WriteAllText(Path.Combine(_folder,"result.txt"),status);Debug.Log(status);
            Engine.RequestExit(status.StartsWith("CONTENT_PROXY_PASS",StringComparison.Ordinal)?0:1);
        }
    }
}