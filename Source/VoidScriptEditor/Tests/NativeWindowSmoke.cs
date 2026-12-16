using System;
using System.IO;
using FlaxEngine;
namespace VoidScript.Editor
{
    internal static class NativeWindowSmoke
    {
        private static VEInterpreter _program;
        private static VESourceDocument _settings;
        private static string _folder,_path,_edited;
        private static int _frames,_stage,_draw,_updates;
        private static DateTime _deadline,_settle;
        private static uint _revision;
        private static bool _sawJob;
        internal static void RunIfRequested()
        {
            _folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_WINDOW_TEST");
            if(string.IsNullOrEmpty(_folder))return;
            try
            {
                Directory.CreateDirectory(_folder);
                var plugin=Path.Combine(Globals.ProjectFolder,"Plugins/VoidScript");
                _settings=new VESourceDocument();Need(_settings.CreateDefaultProjectSettings(),_settings.GetLastError());
                var library=new VE_SourceReflect(_settings).GetLibrary("VoidProjectInfo");
                Need(library.GetField("SourceFolders").SetInitializer("[u\""+Path.Combine(plugin,"Content/Standard").Replace('\\','/')+"\"]"),_settings.GetLastError());
                Need(library.GetField("PreferedCppCompile").SetInitializer("true"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"WindowProject.VoidProject")),_settings.GetLastError());
                var text=File.ReadAllText(Path.Combine(plugin,"Content/VE_UILayer/Window.VoidScript")).Replace("\r\n","\n");
                text=text.Replace("node main(out int errorcode)\n    {","node main(out int errorcode)\n    {\n        Branch(execute,window.IsValid) { true: { Branch(execute,int.Equal(_testReadUpdate,0)) { true: { int.Assign(errorcode,window.drawCount); return; } false: { int.Assign(errorcode,window.updateCount); return; } } } false: {} }");
                text=text.Replace("library UIProgram : global\n{","library UIProgram : global\n{\n int _testReadUpdate=0;\n node ReadUpdate(in float value){ int.Assign(_testReadUpdate,int.Cast(value)); }\n");
                _path=Path.Combine(_folder,"Window.VoidScript");File.WriteAllText(_path,text);
                var invalidPath=Path.Combine(_folder,"InvalidCallback.VoidScript");File.WriteAllText(invalidPath,text.Replace("BindUpdate(Update)","BindUpdate(Draw)"));
                var invalid=new VEInterpreter{SourcePath=invalidPath};
                try{Need(!invalid.Compile()&&invalid.LastError.Contains("callback signature mismatch"),"Mismatched callback was accepted: "+invalid.LastError);}finally{FlaxEngine.Object.Destroy(invalid);}
                _edited=text.Replace("int.Add(drawCount, 1)","int.Add(drawCount, 100)").Replace("int.Add(updateCount, 1)","int.Add(updateCount, 100)").Replace("base.Make(settings);","int.Assign(updateCount, -1000000); base.Make(settings);");
                _program=new VEInterpreter{SourcePath=_path,AutoReload=true};Need(_program.Reload(),_program.LastError);
                _deadline=DateTime.UtcNow.AddSeconds(40);
                FlaxEditor.Editor.Instance.EditorUpdate+=Update;
            }
            catch(Exception e){Finish(e.ToString());}
        }
        private static void Probe(out int draw,out int updates)
        {Need(_program.ExecuteFloat("ReadUpdate",0)&&_program.Execute("main"),_program.LastError);draw=_program.ExitCode;Need(_program.ExecuteFloat("ReadUpdate",1)&&_program.Execute("main"),_program.LastError);updates=_program.ExitCode;}
        private static void Update()
        {
            try
            {
                ++_frames;Need(DateTime.UtcNow<_deadline,"Live update timed out at stage "+_stage+": "+_program.LastError);
                _program.UpdateCompilation();_sawJob|=_program.IsCompiling;
                if(_stage==0)
                {
                    if(_frames<30)return;Probe(out _draw,out _updates);Need(_draw>0&&_updates>0,"Initial callbacks did not execute.");
                    _revision=_program.Revision;File.WriteAllText(_path,_edited);_stage=1;return;
                }
                if(_stage==1)
                {
                    if(_program.Revision==_revision){Need(string.IsNullOrEmpty(_program.LastError),_program.LastError);return;}
                    Need(_sawJob,"Saved edit did not start a compilation job.");Probe(out var draw,out var updates);Need(draw>=_draw&&updates>=_updates,"Live edit reconstructed/reset the window.");
                    _draw=draw;_updates=updates;_settle=DateTime.UtcNow.AddMilliseconds(100);_stage=2;return;
                }
                if(_stage==2)
                {
                    if(DateTime.UtcNow<_settle)return;Probe(out var draw,out var updates);Need(draw-_draw>=100&&updates-_updates>=100,"Native delegates still execute the previous code.");
                    _revision=_program.Revision;File.WriteAllText(_path,_edited+"\ngraph Broken {");_stage=3;return;
                }
                if(_stage==3)
                {
                    if(string.IsNullOrEmpty(_program.LastError))return;Need(_program.Revision==_revision&&_program.Running,"Failed compile replaced/stopped the live instance.");
                    Probe(out _draw,out _updates);_settle=DateTime.UtcNow.AddMilliseconds(100);_stage=4;return;
                }
                if(_stage==4)
                {
                    if(DateTime.UtcNow<_settle)return;Probe(out var draw,out var updates);Need(draw>_draw&&updates>_updates,"Callbacks stopped after a failed compile: "+draw+"/"+_draw+", "+updates+"/"+_updates);
                    File.WriteAllText(_path,_edited.Replace("int.Add(drawCount, 100)","int.Add(drawCount, 200)").Replace("int.Add(updateCount, 100)","int.Add(updateCount, 200)"));_stage=5;return;
                }
                if(_stage==5)
                {
                    if(_program.Revision==_revision)return;Need(string.IsNullOrEmpty(_program.LastError),_program.LastError);
                    Probe(out _draw,out _updates);_settle=DateTime.UtcNow.AddMilliseconds(100);_stage=6;return;
                }
                if(DateTime.UtcNow<_settle)return;Probe(out var finalDraw,out var finalUpdates);Need(finalDraw-_draw>=200&&finalUpdates-_updates>=200,"Recovered source was not installed.");
                Need(_program.Execute("Destroy"),_program.LastError);
                Finish("NATIVE_WINDOW_PASS raw native window, saved-edit compilation job, instance callback retargeting, preserved state, failed-edit fallback and recovery; revision="+_program.Revision);
            }
            catch(Exception e){Finish(e.ToString());}
        }
        private static void Need(bool condition,string error){if(!condition)throw new Exception(error);}
        private static void Finish(string result)
        {
            FlaxEditor.Editor.Instance.EditorUpdate-=Update;File.WriteAllText(Path.Combine(_folder,"result.txt"),result);Debug.Log(result);
            if(_program!=null){_program.OnDisable();FlaxEngine.Object.Destroy(_program);_program=null;}
            if(_settings!=null){FlaxEngine.Object.Destroy(_settings);_settings=null;}
            VoidScriptProject.Apply();Engine.RequestExit(result.StartsWith("NATIVE_WINDOW_PASS")?0:1);
        }
    }
}
