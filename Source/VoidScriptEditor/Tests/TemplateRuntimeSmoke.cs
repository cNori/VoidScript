using System;
using System.IO;
using FlaxEngine;
namespace VoidScript.Editor
{
    internal static class TemplateRuntimeSmoke
    {
        internal static void RunIfRequested()
        {
            var folder=Environment.GetEnvironmentVariable("VOID_SCRIPT_TEMPLATE_TEST");if(string.IsNullOrEmpty(folder))return;
            VESourceDocument settings=null;VEInterpreter script=null;int status=1;
            try
            {
                Directory.CreateDirectory(folder);
                var standard=Path.Combine(Globals.ProjectFolder,"Content/Standard").Replace('\\','/');
                var dependencies=Path.Combine(folder,"Dependencies");Directory.CreateDirectory(dependencies);
                File.WriteAllText(Path.Combine(dependencies,"ISlot.VoidScript"),"namespace Contracts;\ninterface ISlot { event SetBounds(in float x,in float y,in float width,in float height); }");
                File.WriteAllText(Path.Combine(dependencies,"Component.VoidScript"),@"using Contracts;
namespace UI;
graph Component<ISlot T>
{
 T Slot;
 node Make() { Slot.Make(); }
 node Copy(in const Component<T>& source) {}
 node Destroy() { Slot.Destroy(); }
 node Set(in float x) { Slot.SetBounds(x,0.0f,10.0f,20.0f); }
}");
                settings=new VESourceDocument();Need(settings.CreateDefaultProjectSettings(),settings.GetLastError());
                var library=new VE_SourceReflect(settings).GetLibrary("VoidProjectInfo");
                Need(library.GetField("SourceFolders").SetInitializer("[u\""+standard+"\",u\""+dependencies.Replace('\\','/')+"\"]"),settings.GetLastError());
                Need(library.GetField("OutputCasheFolder").SetInitializer("u\""+Path.Combine(folder,"Cache").Replace('\\','/')+"\""),settings.GetLastError());
                Need(library.GetField("PreferedCppCompile").SetInitializer("true"),settings.GetLastError());
                Need(library.GetField("JustInTimeCompile").SetInitializer("true"),settings.GetLastError());
                Need(settings.ActivateProjectSettings(Path.Combine(folder,"TemplateProject.VoidProject")),settings.GetLastError());
                var path=Path.Combine(folder,"Templates.VoidScript");
                File.WriteAllText(path,@"using Contracts;
using UI;
namespace RuntimeTest;
library Trace { int called; }
graph TestSlot : ISlot
{
 node Make() {} node Copy(in const TestSlot& source) {} node Destroy() {}
 node SetBounds(in float x,in float y,in float width,in float height) { int.Assign(Trace.called,7); }
}
interface IValue<Wildcard V> { event Read(out V value); }
graph IntValue : IValue<int>
{
 node Make() {} node Copy(in const IntValue& source) {} node Destroy() {}
 asm Read(out int value) { move r0,11; store r0,value; ret; }
}
graph Reader<IValue<int> T>
{
 T value;
 node Make() { value.Make(); }
 node Copy(in const Reader<T>& source) {}
 node Destroy() { value.Destroy(); }
 node Read(out int result) { node read=value.Read(); int.Assign(result,read.value); }
}
struct Holder<Wildcard T> { T item; }
library Entry
{
 Reader<IntValue> reader;
 Holder<int> pair;
 UI.Component<TestSlot> child;
 Array<int> values;
 Array<int> initialized = [1,2,3];
 Array<int> defaults=int[2,2];
 node main(out int errorcode)
 {
  child.Make(); child.Set(3.0f); reader.Make();
  node indirect=reader.Read(); int.Assign(pair.item,5);
  node initial=initialized.Get(1ul);
  node defaultValue=defaults.Get(3ul);
  values.Make(); values.AddItem(42);
  node read=values.Get(0ul);
  int.Assign(errorcode,int.Add(int.Add(read.value,Trace.called),int.Add(int.Add(initial.value,defaultValue.value),int.Add(indirect.result,pair.item))));
  values.Destroy(); child.Destroy(); reader.Destroy();
 }
}");
                var frontend=VECodeTools.CompileBuffer(File.ReadAllText(path),path);Need(frontend.Success,"Template frontend: "+frontend.Error);
                script=new VEInterpreter {SourcePath=path};Need(script.Reload(),script.LastError);
                Need(!script.UsingNative,"Cold template test unexpectedly used native cache.");
                File.WriteAllText(Path.Combine(folder,"BeforeExecute.VoidAssembly"),script.GetCompiledSource());
                Need(script.Execute("RuntimeTest.Entry.main")&&script.ExitCode==67,"VM template/Array result: "+script.ExitCode+" "+script.LastError);
                File.WriteAllText(Path.Combine(folder,"Templates.cpp"),script.GetCppSource());
                File.WriteAllText(Path.Combine(folder,"Templates.VoidAssembly"),script.GetCompiledSource());
                var deadline=DateTime.UtcNow.AddSeconds(50);script.UpdateCompilation();
                while(script.IsCompiling&&DateTime.UtcNow<deadline){System.Threading.Thread.Sleep(10);script.UpdateCompilation();}
                Need(!script.IsCompiling,"Native template compilation did not finish: "+script.NativeDiagnostic);
                Need(!script.NativeDiagnostic.Contains("compilation failed"),script.NativeDiagnostic);
                if(!script.UsingNative)Need(script.Reload(),"Native template reload: "+script.NativeDiagnostic+" "+script.LastError);
                Need(script.UsingNative,"Native template compilation: "+script.NativeDiagnostic+" "+script.LastError);
                Need(script.Execute("RuntimeTest.Entry.main")&&script.ExitCode==67,"C++ template/Array result: "+script.ExitCode+" "+script.LastError);
                File.WriteAllText(Path.Combine(folder,"result.txt"),"TEMPLATE_RUNTIME_PASS independent file-scoped namespaces/usings, restricted graph/struct/interface specializations, Array defaults/lifecycle and same result 67 in interpreter/generated C++");status=0;
            }
            catch(Exception exception){File.WriteAllText(Path.Combine(folder,"result.txt"),exception.ToString());}
            finally{if(script!=null)FlaxEngine.Object.Destroy(script);if(settings!=null)FlaxEngine.Object.Destroy(settings);VoidScriptProject.Apply();Engine.RequestExit(status);}
        }
        private static void Need(bool condition,string message){if(!condition)throw new InvalidOperationException(message);}
    }
}