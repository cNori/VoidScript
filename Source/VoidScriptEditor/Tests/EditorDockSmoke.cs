using System;
using System.IO;
using FlaxEngine;
using FlaxEditor.GUI.Docking;
namespace VoidScript.Editor
{
    internal static class EditorDockSmoke
    {
        private static VEInterpreter _program;
        private static VESourceDocument _settings;
        private static string _folder,_path,_text;
        private static DateTime _deadline,_settle;
        private static int _stage,_handle,_draw;
        private static uint _revision;
        private static EditorDockHost.Shell _shell;
        internal static void RunIfRequested()
        {
            _folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_DOCK_TEST");if(string.IsNullOrEmpty(_folder))return;
            try
            {
                Directory.CreateDirectory(_folder);var plugin=Path.Combine(Globals.ProjectFolder,"Plugins/VoidScript");
                _settings=new VESourceDocument();Need(_settings.CreateDefaultProjectSettings(),_settings.GetLastError());
                var library=new VE_SourceReflect(_settings).GetLibrary("VoidProjectInfo");
                Need(library.GetField("SourceFolders").SetInitializer("[u\""+Path.Combine(plugin,"Content/Standard").Replace('\\','/')+"\"]"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"DockProject.VoidProject")),_settings.GetLastError());
                _text=File.ReadAllText(Path.Combine(plugin,"Content/VE_UILayer/EditorWindow.VoidScript")).Replace("\r\n","\n");
                _text=_text.Replace("library DockUIProgram : global\n{","library DockUIProgram : global\n{\n int _query=0;\n node Query(in float value){int.Assign(_query,int.Cast(value));}\n");
                _text=_text.Replace("node main(out int errorcode)\n    {","node main(out int errorcode)\n    {\n Branch(execute,window.IsValid) { true: { Branch(execute,int.Equal(_query,0)) { true: {node id=window.GetHandle();int.Assign(errorcode,id.value);return;} false: {Branch(execute,int.Equal(_query,1)){true:{int.Assign(errorcode,window.drawCount);return;} false:{int.Assign(errorcode,window.updateCount);return;}}} } } false:{} }\n");
                _path=Path.Combine(_folder,"EditorWindow.VoidScript");File.WriteAllText(_path,_text);
                _program=new VEInterpreter{SourcePath=_path,AutoReload=true};Need(_program.Reload(),_program.LastError);
                _handle=Read(0);_shell=EditorDockHost.Find(_handle);
                Need(_shell!=null&&EditorDockHost.Count==1,"C++ did not create an editor shell.");
                Need(_shell.ParentDockPanel==FlaxEditor.Editor.Instance.Windows.EditWin.ParentDockPanel,"Window was not docked as an editor tab.");
                _settle=DateTime.UtcNow.AddMilliseconds(200);_deadline=DateTime.UtcNow.AddSeconds(35);
                FlaxEditor.Editor.Instance.EditorUpdate+=Update;
            }
            catch(Exception e){Finish(e.ToString());}
        }
        private static int Read(int query){Need(_program.ExecuteFloat("Query",query)&&_program.Execute("main"),_program.LastError);return _program.ExitCode;}
        private static void Update()
        {
            try
            {
                Need(DateTime.UtcNow<_deadline,"Dock test timed out: "+_program.LastError);_program.UpdateCompilation();
                if(DateTime.UtcNow<_settle)return;
                if(_stage==0)
                {
                    var draw=Read(1);var updates=Read(2);Need(draw>0&&updates>0,"Docked Draw/Update did not execute: draw="+draw+", update="+updates+", size="+_shell.Size+", visible="+_shell.Visible+", selected="+_shell.IsSelected+", hidden="+_shell.IsHidden);
                    Need(_program.Execute("Float"),_program.LastError);Need(_shell.ParentDockPanel is FloatWindowDockPanel,"Window did not float.");_stage=1;_settle=DateTime.UtcNow.AddMilliseconds(200);return;
                }
                if(_stage==1)
                {
                    Need(_program.Execute("Dock"),_program.LastError);Need(!(_shell.ParentDockPanel is FloatWindowDockPanel),"Window did not dock again.");
                    _draw=Read(1);_revision=_program.Revision;File.WriteAllText(_path,_text.Replace("int.Add(drawCount, 1)","int.Add(drawCount, 10)"));_stage=2;return;
                }
                if(_stage==2)
                {
                    if(_program.Revision==_revision){Need(string.IsNullOrEmpty(_program.LastError),_program.LastError);return;}
                    Need(Read(0)==_handle&&ReferenceEquals(EditorDockHost.Find(_handle),_shell),"Live edit recreated the dock shell.");_draw=Read(1);_stage=3;_settle=DateTime.UtcNow.AddMilliseconds(100);return;
                }
                Need(Read(1)-_draw>=10,"Dock callback did not switch to the new code.");
                Need(_program.Execute("Destroy"),_program.LastError);Need(EditorDockHost.Count==0&&!VEEditorWindowBridge.IsOpen(_handle),"Dock shell was not released.");
                VEEditorWindowBridge.Tick(_handle,1);VEEditorWindowBridge.NotifyClosed(_handle);
                Finish("EDITOR_DOCK_PASS C++/C# creation, docked Draw/Update, float/redock, saved-edit callback replacement without recreating the shell, cleanup and stale-handle rejection");
            }
            catch(Exception e){Finish(e.ToString());}
        }
        private static void Need(bool condition,string error){if(!condition)throw new Exception(error);}
        private static void Finish(string result)
        {
            FlaxEditor.Editor.Instance.EditorUpdate-=Update;File.WriteAllText(Path.Combine(_folder,"result.txt"),result);Debug.Log(result);
            if(_program!=null){_program.OnDisable();FlaxEngine.Object.Destroy(_program);_program=null;}
            if(_settings!=null){FlaxEngine.Object.Destroy(_settings);_settings=null;}
            VoidScriptProject.Apply();Engine.RequestExit(result.StartsWith("EDITOR_DOCK_PASS")?0:1);
        }
    }
}
