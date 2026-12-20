using System;
using System.IO;
using FlaxEngine;
namespace VoidScript.Editor
{
    // Opt-in live test host. Input is supplied by the actual OS mouse, never synthesized here.
    internal static class UILiveSmoke
    {
        private static string _folder, _last;
        private static VEInterpreter _program;
        private static VESourceDocument _settings;
        internal static void RunIfRequested()
        {
            _folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_UI_LIVE");
            if(string.IsNullOrEmpty(_folder))return;
            FlaxEditor.Editor.Instance.EditorUpdate+=Update;
            File.WriteAllText(Path.Combine(_folder,"state.txt"),"HOST_READY");
        }
        private static void Update()
        {
            var path=Path.Combine(_folder,"command.txt");if(!File.Exists(path))return;
            string command;try{command=File.ReadAllText(path).Trim();}catch(IOException){return;}if(command==_last)return;_last=command;
            try
            {
                var action=command.Split(' ')[0];
                if(action=="open")
                {
                    Stop();
                    _settings=new VESourceDocument();Need(_settings.CreateDefaultProjectSettings(),_settings.GetLastError());
                    var library=new VE_SourceReflect(_settings).GetLibrary("VoidProjectInfo");
                    var plugin=Path.Combine(Globals.ProjectFolder,"Plugins/VoidScript");if(!Directory.Exists(plugin))plugin=Globals.ProjectFolder;
                    Need(library.GetField("SourceFolders").SetInitializer("[u\""+Path.Combine(plugin,"Content/Standard").Replace('\\','/')+"\"]"),_settings.GetLastError());
                    Need(library.GetField("PreferedCppCompile").SetInitializer("false"),_settings.GetLastError());
                    Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"LiveProject.VoidProject")),_settings.GetLastError());
                    _program=new VEInterpreter{SourcePath=Path.Combine(_folder,"DesignerLive.VoidScript"),StandardLibraryPath=Path.Combine(plugin,"Content/Standard/Standard.VoidScript"),AutoReload=false};
                    File.WriteAllText(Path.Combine(_folder,"state.txt"),"COMPILING");
                    Need(_program.Reload(),_program.LastError);Need(_program.Execute("UIEditorProgram.Open"),_program.LastError);
                    Probe();
                }
                else if(action=="probe")Probe();
                else if(action=="close"){Stop();File.WriteAllText(Path.Combine(_folder,"state.txt"),"CLOSED");}
                else if(action=="exit"){Stop();Engine.RequestExit(0);}
            }
            catch(Exception e){File.WriteAllText(Path.Combine(_folder,"state.txt"),"ERROR "+e);Debug.LogError(e);}
        }
        private static void Probe()
        {
            Need(_program!=null,"No live program");
            string result="OPEN";
            var names=new[]{"LiveCount","LiveSelected","LiveFrames","LivePresses"};
            for(int index=0;index<names.Length;++index)
            {Need(_program.ExecuteFloat("UIEditorProgram.LiveSet",index)&&_program.Execute("UIEditorProgram.main"),_program.LastError);result+=" "+names[index]+"="+_program.ExitCode;}
            File.WriteAllText(Path.Combine(_folder,"state.txt"),result);
        }
        private static void Need(bool condition,string error){if(!condition)throw new Exception(error);}
        private static void Stop()
        {
            if(_program!=null){if(_program.Running)_program.Execute("UIEditorProgram.Close");_program.OnDisable();FlaxEngine.Object.Destroy(_program);_program=null;}
            if(_settings!=null){FlaxEngine.Object.Destroy(_settings);_settings=null;VoidScriptProject.Apply();}
        }
        internal static void Dispose(){if(!string.IsNullOrEmpty(_folder))FlaxEditor.Editor.Instance.EditorUpdate-=Update;Stop();}
    }
}
