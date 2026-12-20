using System;
using System.IO;
using System.Collections.Generic;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Opt-in headless integration check. Ordinary editor startup never enters it.
    internal static class NativeRuntimeSmoke
    {
        internal static void RunIfRequested()
        {
            var folder = Environment.GetEnvironmentVariable("VOID_SCRIPT_NATIVE_TEST");
            if (string.IsNullOrEmpty(folder)) return;
            var scripts = new List<VEInterpreter>();
            VESourceDocument settings = null;
            var status = 1;
            try
            {
                Directory.CreateDirectory(folder);
                var source = Path.Combine(folder, "NativeSmoke.VoidScript");
                File.WriteAllText(source, "library Entry : global { int counter=5; asm main(out int errorcode){load r0,counter;store r0,errorcode;ret;} asm Tick(in float dt){load r0,counter;add r1,r0,1;store r1,counter;ret;} }");
                settings = new VESourceDocument();
                Need(settings.CreateDefaultProjectSettings(), settings.GetLastError());
                var library = new VE_SourceReflect(settings).GetLibrary("VoidProjectInfo");
                Need(library.GetField("SourceFolders").SetInitializer("[]"), settings.GetLastError());
                Need(library.GetField("PreferedCppCompile").SetInitializer("true"), settings.GetLastError());
                var project = Path.Combine(folder, "NativeSmokeProject.VoidProject");
                Need(settings.ActivateProjectSettings(project), settings.GetLastError());
                var first = new VEInterpreter { SourcePath = source };
                scripts.Add(first);
                Need(first.Reload()&&!first.HasExitCode&&first.Execute("Entry.main"), first.LastError);
                Need(!first.UsingNative && first.ExitCode==5,"Cold JIT load should start in the interpreter.");
                first.UpdateCompilation();Need(first.IsCompiling&&!first.UsingNative,"Cold C++ compilation was not started asynchronously.");
                Need(first.ExecuteFloat("Entry.Tick",1)&&first.Execute("Entry.main")&&first.ExitCode==6,"Interpreter did not run while C++ was pending.");
                WaitIdle(first);
                Need(first.UsingNative, first.NativeDiagnostic);
                Need(first.Execute("Entry.main") && first.ExitCode == 6, "Native promotion lost interpreter state.");
                var nativeLogs = Directory.GetFiles(Path.Combine(folder, "Cache/VoidScript/Native"), "compiler.log", SearchOption.AllDirectories);
                Need(nativeLogs.Length == 1, "Expected one native build.");
                var buildStamp = File.GetLastWriteTimeUtc(nativeLogs[0]);
                var second = new VEInterpreter { SourcePath = source };
                scripts.Add(second);
                Need(second.Reload() && second.Execute("Entry.main") && second.UsingNative && second.ExitCode == 5, second.NativeDiagnostic + second.LastError);
                Need(File.GetLastWriteTimeUtc(nativeLogs[0]) == buildStamp, "Identical native build was not cached.");
                Need(first.Compile() && first.UsingNative && first.Execute("Entry.main") && first.ExitCode == 6, "Native hot swap lost scalar state: " + first.LastError);
                Need(library.GetField("CompilerArguments").SetInitializer("[\"--voidscript-invalid-native-option\"]"), settings.GetLastError());
                Need(settings.ActivateProjectSettings(project), settings.GetLastError());
                Need(first.Compile() && !first.UsingNative && first.Execute("Entry.main") && first.ExitCode == 6, "Native-to-VM fallback lost scalar state: " + first.LastError);
                WaitIdle(first);
                var fallback = new VEInterpreter { SourcePath = source };
                scripts.Add(fallback);
                Need(fallback.Reload()&&fallback.Execute("Entry.main"),fallback.LastError);WaitIdle(fallback);
                Need(!fallback.UsingNative && fallback.ExitCode == 5 && !string.IsNullOrEmpty(fallback.NativeDiagnostic), fallback.LastError);
                Need(fallback.ExecuteFloat("Entry.Tick", 1) && fallback.Execute("Entry.main") && fallback.ExitCode == 6, "Compiler failure did not execute VM fallback.");
                Need(library.GetField("CompilerArguments").SetInitializer("[]"), settings.GetLastError());
                Need(settings.ActivateProjectSettings(project), settings.GetLastError());
                Need(first.Compile() && first.UsingNative && first.Execute("Entry.main") && first.ExitCode == 6, "VM-to-native switch lost scalar state: " + first.LastError);
                Need(library.GetField("CompilerArguments").SetInitializer("[\"-DVE_GetNativeModule_v2=WrongExport\"]"), settings.GetLastError());
                Need(settings.ActivateProjectSettings(project), settings.GetLastError());
                var badAbi = new VEInterpreter { SourcePath = source };
                scripts.Add(badAbi);
                Need(badAbi.Reload(),badAbi.LastError);WaitIdle(badAbi);
                Need(!badAbi.UsingNative && badAbi.ExitCode == 5 && !string.IsNullOrEmpty(badAbi.NativeDiagnostic), badAbi.LastError);
                Need(library.GetField("CompilerArguments").SetInitializer("[]"),settings.GetLastError());
                Need(library.GetField("Enabled").SetInitializer("false"),settings.GetLastError());
                Need(library.GetField("JustInTimeCompile").SetInitializer("false"),settings.GetLastError());
                Need(settings.ActivateProjectSettings(project),settings.GetLastError());
                var codeOnly=new VEInterpreter{SourcePath=source};scripts.Add(codeOnly);
                Need(codeOnly.Reload()&&!codeOnly.Running&&!codeOnly.UsingNative&&!codeOnly.HasExitCode&&!string.IsNullOrEmpty(codeOnly.GetCppSource()),"Disabled interpreter did not generate C++ without execution: "+codeOnly.LastError);
                var revision=codeOnly.Revision;
                File.WriteAllText(source,File.ReadAllText(source).Replace("counter=5","counter=9"));
                WaitRevision(codeOnly,revision);
                Need(!codeOnly.Running&&!codeOnly.HasExitCode&&!codeOnly.UsingNative,"Code-only update executed a script.");
                Need(library.GetField("Enabled").SetInitializer("true"),settings.GetLastError());
                Need(library.GetField("PreferedCppCompile").SetInitializer("false"),settings.GetLastError());
                Need(settings.ActivateProjectSettings(project),settings.GetLastError());
                var manual=new VEInterpreter{SourcePath=source};scripts.Add(manual);
                Need(manual.Compile(),manual.LastError);manual.OnEnable();Need(manual.Running&&manual.ExitCode==9,"Prepared non-JIT code did not start: "+manual.LastError);
                revision=manual.Revision;File.WriteAllText(source,File.ReadAllText(source).Replace("counter=9","counter=12"));
                for(int n=0;n<40;++n){manual.UpdateCompilation();System.Threading.Thread.Sleep(10);}
                Need(!manual.IsCompiling&&manual.Revision==revision&&manual.Execute("Entry.main")&&manual.ExitCode==9,"JIT=false unexpectedly compiled or executed the edit.");
                File.WriteAllText(Path.Combine(folder, "result.txt"), "NATIVE_RUNTIME_PASS interpreter-first JIT, background native promotion, cache reuse, state transfer, compiler/loader fallback, code-only updates and non-JIT execution");
                Debug.Log("NATIVE_RUNTIME_PASS interpreter-first JIT, background native promotion, cache reuse, state transfer, compiler/loader fallback, code-only updates and non-JIT execution");
                status = 0;
            }
            catch (Exception exception)
            {
                File.WriteAllText(Path.Combine(folder, "result.txt"), exception.ToString());
                Debug.LogError("NATIVE_RUNTIME_FAIL " + exception);
            }
            finally
            {
                foreach (var script in scripts) FlaxEngine.Object.Destroy(script);
                if (settings != null) FlaxEngine.Object.Destroy(settings);
                VoidScriptProject.Apply();
                Engine.RequestExit(status);
            }
        }
        private static void WaitIdle(VEInterpreter script)
        {
            var deadline=DateTime.UtcNow.AddSeconds(35);script.UpdateCompilation();
            while(script.IsCompiling&&DateTime.UtcNow<deadline){System.Threading.Thread.Sleep(10);script.UpdateCompilation();}
            Need(!script.IsCompiling,"Background compilation did not finish: "+script.NativeDiagnostic);
        }
        private static void WaitRevision(VEInterpreter script,uint revision)
        {
            var deadline=DateTime.UtcNow.AddSeconds(15);
            while(script.Revision==revision&&DateTime.UtcNow<deadline){script.UpdateCompilation();System.Threading.Thread.Sleep(10);}
            Need(script.Revision>revision,"Saved-source job did not update output: "+script.LastError);
        }
        private static void Need(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}