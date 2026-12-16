using System;
using System.IO;
using System.Diagnostics;
using System.Collections.Generic;
using System.Globalization;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Opt-in benchmark: executes the real example with only its Entry replaced by a deterministic test driver.
    internal static class HLTetrisBenchmark
    {
        private const int Frames = 1024;
        private const int Rounds = 7;
        private static readonly string Driver = @"
[ProgramEnttry, Export]
library Entry : global
{
    HLTetrisGame game;
    int initialized = 0;
    int frame = 0;
    int readIndex = -1;
    node main(out int errorcode)
    {
        Branch(execute,int.GreaterEqual(readIndex,0))
        { true: { int.Assign(errorcode,TetrisBuffer.Read(TetrisHost.colors.Data,readIndex)); return; } false: {} }
        Branch(execute,int.Equal(initialized,0))
        {
            true: { game.Make(); int.Assign(initialized,1); }
            false: {}
        }
        game.Draw();
        local { int hash = 7; }
        node cells = For(execute,0,199)
        {
            body: { int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisBuffer.Read(TetrisHost.colors.Data,cells.index)),1048575)); }
            completed: {}
        }
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.frameScore),1048575));
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.frameLines),1048575));
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.frameLevel),1048575));
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.frameNext),1048575));
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.framePaused),1048575));
        int.Assign(hash,int.And(int.Add(int.Mul(hash,31),TetrisHost.frameGameOver),1048575));
        int.Assign(errorcode,hash);
    }
    node BenchmarkRead(in float index) { int.Assign(readIndex,int.Cast(index)); }
    node BenchmarkReset()
    {
        TetrisHost.SetSeed(1234567);
        game.Start();
        int.Assign(frame,0);
    }
    node Tick(in float deltaTime)
    {
        local { int mask = 0; }
        Branch(execute,int.Equal(int.Mod(frame,3),0)) { true: { int.Assign(mask,1); } false: { int.Assign(mask,2); } }
        Branch(execute,int.Equal(int.Mod(frame,5),0)) { true: { int.Assign(mask,int.Or(mask,4)); } false: {} }
        Branch(execute,int.Equal(int.Mod(frame,7),0)) { true: { int.Assign(mask,int.Or(mask,16)); } false: {} }
        Branch(execute,int.Equal(int.Mod(frame,128),100)) { true: { int.Assign(mask,32); } false: {} }
        Branch(execute,int.Equal(int.Mod(frame,128),110)) { true: { int.Assign(mask,32); } false: {} }
        Branch(execute,int.Equal(int.Mod(frame,128),0)) { true: { int.Assign(mask,64); } false: {} }
        TetrisHost.SetButtons(mask);
        game.Tick(deltaTime);
        TetrisHost.ConsumeButtons();
        int.Assign(frame,int.Add(frame,1));
    }
    node Draw() { game.Draw(); }
    node Destroy() { game.Destroy(); }
}
";
        private static void Need(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
        private static string Literal(string value) { return "u\"" + value.Replace("\\", "/").Replace("\"", "\\\"") + "\""; }
        private static double Median(List<double> values) { values.Sort(); return values[values.Count / 2]; }
        private static string Number(double value) { return value.ToString("F3", CultureInfo.InvariantCulture); }
        private static double Load(VEInterpreter script, bool native)
        {
            var timer = Stopwatch.StartNew();
            Need(script.Reload(), script.LastError);
            if(native&&!script.UsingNative)
            {
                var deadline=DateTime.UtcNow.AddSeconds(60);script.UpdateCompilation();
                while(script.IsCompiling&&DateTime.UtcNow<deadline){System.Threading.Thread.Sleep(10);script.UpdateCompilation();}
                if(!script.UsingNative)Need(script.Reload(),script.LastError);
            }
            timer.Stop();
            Need(script.UsingNative == native, "Backend mismatch: " + script.NativeDiagnostic);
            return timer.Elapsed.TotalMilliseconds;
        }
        private static int[] Trace(VEInterpreter script)
        {
            Need(script.Execute("BenchmarkReset"), script.LastError);
            var values = new List<int>();
            for (int i = 0; i < 1024; ++i)
            {
                Need(script.ExecuteFloat("Tick", 1.0f / 60), script.LastError);
                if ((i % 16) == 15) {
                    Need(script.Execute("main"), script.LastError); values.Add(script.ExitCode);
                    for(int cell=0;cell<200;++cell){Need(script.ExecuteFloat("BenchmarkRead",cell) && script.Execute("main"),script.LastError);values.Add(script.ExitCode);}
                    Need(script.ExecuteFloat("BenchmarkRead",-1),script.LastError);
                }
            }
            return values.ToArray();
        }
        private static void Measure(VEInterpreter script, List<double> updates, List<double> draws)
        {
            Need(script.Execute("BenchmarkReset"), script.LastError);
            var timer = Stopwatch.StartNew();
            for (int i = 0; i < Frames; ++i) if(!script.ExecuteFloat("Tick", 1.0f / 60)) throw new InvalidOperationException(script.LastError);
            timer.Stop(); updates.Add(timer.Elapsed.TotalMilliseconds * 1000 / Frames);
            timer.Restart();
            for (int i = 0; i < 256; ++i) if(!script.Execute("Draw")) throw new InvalidOperationException(script.LastError);
            timer.Stop(); draws.Add(timer.Elapsed.TotalMilliseconds * 1000 / 256);
        }
        internal static void RunIfRequested()
        {
            var folder = Environment.GetEnvironmentVariable("VOID_SCRIPT_TETRIS_BENCHMARK");
            if (string.IsNullOrEmpty(folder)) return;
            var scripts = new List<VEInterpreter>();
            VESourceDocument settings = null;
            int status = 1;
            var report = new List<string>();
            try
            {
                Directory.CreateDirectory(folder);
                var plugin = Path.Combine(Globals.ProjectFolder,"Plugins/VoidScript");
                var source = File.ReadAllText(Path.Combine(plugin,"Content/Examples/HL-Tetris.VoidScript"));
                int entry = source.LastIndexOf("[ProgramEnttry, Export]", StringComparison.Ordinal);
                Need(entry > 0,"Missing original Tetris Entry.");
                var input = Path.Combine(folder,"HL-Tetris-Benchmark.VoidScript");
                File.WriteAllText(input,source.Substring(0,entry) + Driver);
                settings = new VESourceDocument();
                Need(settings.Parse(VoidScriptProject.Document.Generate()),settings.GetLastError());
                var library = new VE_SourceReflect(settings).GetLibrary("VoidProjectInfo");
                Need(library.GetField("SourceFolders").SetInitializer("[" + Literal(Path.Combine(plugin,"Content/Standard")) + "]"),settings.GetLastError());
                Need(library.GetField("CppOutputFolder").SetInitializer(Literal(Path.Combine(folder,"Cpp"))),settings.GetLastError());
                Need(library.GetField("VASMOutputFolder").SetInitializer(Literal(Path.Combine(folder,"VASM"))),settings.GetLastError());
                Need(library.GetField("OutputCasheFolder").SetInitializer(Literal(Path.Combine(folder,"Cache"))),settings.GetLastError());
                Action<bool> configure = native => {
                    Need(library.GetField("PreferedCppCompile").SetInitializer(native ? "true" : "false"),settings.GetLastError());
                    Need(settings.ActivateProjectSettings(VoidScriptProject.FilePath),settings.GetLastError());
                };
                configure(false);
                var vm = new VEInterpreter { SourcePath = input }; scripts.Add(vm);
                double vmFirst = Load(vm,false);
                configure(true);
                var native = new VEInterpreter { SourcePath = input }; scripts.Add(native);
                double nativeCold = Load(native,true);
                report.Add("interpreter_first_load_ms=" + Number(vmFirst));
                report.Add("native_cold_load_ms=" + Number(nativeCold));
                File.WriteAllLines(Path.Combine(folder,"progress.txt"),report);
                var vmTimes = new List<double>(); var cachedTimes = new List<double>();
                for(int i=0;i<3;++i) {
                    configure(false); vmTimes.Add(Load(vm,false));
                    configure(true); cachedTimes.Add(Load(native,true));
                }
                report.Add("interpreter_warm_load_ms=" + Number(Median(vmTimes)));
                report.Add("native_cached_load_ms=" + Number(Median(cachedTimes)));
                var expected = Trace(vm); var actual = Trace(native);
                var distinct = new HashSet<int>(expected);
                Need(distinct.Count > 10,"Workload did not exercise enough distinct game states.");
                for(int i=0;i<expected.Length;++i) Need(expected[i] == actual[i],"State mismatch at frame " + ((i/201+1)*16) + ": VM=" + expected[i] + " native=" + actual[i]);
                report.Add("matching_checkpoints=" + (expected.Length/201) + "; compared_cells=" + (expected.Length/201*200));
                var vu = new List<double>(); var vd = new List<double>(); var nu = new List<double>(); var nd = new List<double>();
                Measure(vm,new List<double>(),new List<double>()); Measure(native,new List<double>(),new List<double>());
                for(int i=0;i<Rounds;++i) {
                    if((i%2)==0){Measure(vm,vu,vd);Measure(native,nu,nd);}else{Measure(native,nu,nd);Measure(vm,vu,vd);}
                }
                report.Add("interpreter_update_us=" + Number(Median(vu)));
                report.Add("native_update_us=" + Number(Median(nu)));
                report.Add("interpreter_snapshot_us=" + Number(Median(vd)));
                report.Add("native_snapshot_us=" + Number(Median(nd)));
                report.Add("update_samples_vm_us=" + string.Join(",",vu.ConvertAll(Number)));
                report.Add("update_samples_native_us=" + string.Join(",",nu.ConvertAll(Number)));
                report.Add("snapshot_samples_vm_us=" + string.Join(",",vd.ConvertAll(Number)));
                report.Add("snapshot_samples_native_us=" + string.Join(",",nd.ConvertAll(Number)));
                report.Add("update_speedup=" + Number(Median(vu)/Median(nu)));
                report.Add("snapshot_speedup=" + Number(Median(vd)/Median(nd)));
                report.Add("runtime_samples=" + Rounds + "; frames_per_sample=" + Frames + "; snapshots_per_sample=256");
                report.Add("Native uses the project's compiler options and -O2 host defaults; headless CPU timings include C# host dispatch, exclude GPU rendering.");
                // Also compile the unchanged playable frontend and resolve its generated Screen bindings.
                var screenPath = Path.Combine(plugin,"Content/Examples/HL-Tetris-Screen.VoidScript");
                var gamePath = Path.Combine(plugin,"Content/Examples/HL-Tetris.VoidScript");
                configure(false);
                var screenVm = new VEInterpreter { SourcePath = screenPath, ApplicationLibraryPath = gamePath }; scripts.Add(screenVm);
                report.Add("screen_interpreter_load_ms=" + Number(Load(screenVm,false)));
                Need(screenVm.ExecuteFloat("Tick",1.0f/60) && screenVm.Execute("Draw"),screenVm.LastError);
                configure(true);
                var screenNative = new VEInterpreter { SourcePath = screenPath, ApplicationLibraryPath = gamePath }; scripts.Add(screenNative);
                report.Add("screen_native_cold_load_ms=" + Number(Load(screenNative,true)));
                Need(screenNative.ExecuteFloat("Tick",1.0f/60) && screenNative.Execute("Draw"),screenNative.LastError);
                report.Add("screen_generated_bindings=PASS (headless Tick/Draw; no GPU output)");
                File.WriteAllLines(Path.Combine(folder,"results.txt"),report);
                File.WriteAllText(Path.Combine(folder,"result.txt"),"HL_TETRIS_BENCHMARK_PASS\n" + string.Join("\n",report));
                status=0;
            }
            catch(Exception exception) {
                File.WriteAllText(Path.Combine(folder,"result.txt"),"HL_TETRIS_BENCHMARK_FAIL\n" + string.Join("\n",report) + "\n" + exception);
                FlaxEngine.Debug.LogError(exception);
            }
            finally {
                foreach(var script in scripts) FlaxEngine.Object.Destroy(script);
                if(settings!=null) FlaxEngine.Object.Destroy(settings);
                VoidScriptProject.Apply();
                Engine.RequestExit(status);
            }
        }
    }
}
