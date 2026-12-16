#pragma once
#include "VEReflect/Support.h"
#include "../Source/VoidScript/Core/Project/Settings.h"
#include "../Source/VoidScript/Core/Graph/CppGenerator.h"

namespace ProjectCompiler
{
using namespace ReflectTool;
inline Text QuoteArgument(const Text& value){return Quote(value);}
inline int Run(const char* projectPath,bool full,bool nativeModule=false)
{
    try
    {
        Text path=Absolute(Text(projectPath)),root=Parent(path),error;VoidProjectSettings project;
        if(!project.Parse(Read(path),error))throw error;
        const auto text=[&](const char* name){auto* value=project.Find(name);return value?value->String:Text();};
        const auto resolve=[&](Text value){return Absolute(Replace(value,Text("$(ProjectPath)"),root),root);};
        Array<Text> files;
        if(auto* folders=project.Find("SourceFolders"))for(const auto& folder:folders->Strings)
        {
            Text directory=resolve(folder);if(!Directory(directory))throw Text("Source folder does not exist: ")+directory;
            Array<Text> found;Files(directory,found,true);for(const auto& file:found)if(Ends(file,".VoidScript")||Ends(file,".voidscript"))AddUnique(files,file);
        }
        if(!files.Count())throw Text("VoidProjectInfo.SourceFolders contains no VoidScript sources");
        for(size_t n=1;n<files.Count();++n)for(size_t m=n;m&&strcmp(files[m].CStr(),files[m-1].CStr())<0;--m){auto value=files[m];files[m]=files[m-1];files[m-1]=value;}
        Text source;for(const auto& file:files){source.Append("\n// Project source: "+file+"\n");source.Append(Read(file));source.Append("\n");}
        Source parsed;parsed.Parshe(source);if(parsed.HasErrors())throw Text("Project source has parse errors");
        auto module=NodeLowerer::LowerModule(parsed);if(!module.Success)throw module.Error;
        CppGenerator::Options options;options.FullyOptimize=full;options.EmitNativeModule=nativeModule;auto* info=project.Find("Info");options.EmitProgramMain=info&&info->Number==1;
        auto generated=CppGenerator::Generate(module,parsed,options);if(!generated.Success)throw generated.Error;
        Text cpp,rsp;
        if(auto* defines=project.Find("Defines"))for(const auto& define:defines->Pairs)
        {
            if(!Ident(define.Name)||strchr(define.Value.CStr(),'\n')||strchr(define.Value.CStr(),'\r'))throw Text("Invalid compiler define: ")+define.Name;
            cpp.Append("#ifndef "+define.Name+"\n#define "+define.Name+" "+define.Value+"\n#endif\n");rsp.Append(QuoteArgument("-D"+define.Name+"="+define.Value)+"\n");
        }
        cpp.Append(generated.Source);
        if(auto* arguments=project.Find("CompilerArguments"))for(const auto& argument:arguments->Strings)
        {if(strchr(argument.CStr(),'\n')||strchr(argument.CStr(),'\r'))throw Text("Compiler arguments must be single-line values");rsp.Append(QuoteArgument(Replace(argument,Text("$(ProjectPath)"),root))+"\n");}
        Text unit=Base(path);size_t dot=unit.Length();while(dot&&unit[dot-1]!='.')--dot;if(dot)unit=unit.Substring(0,dot-1);
        if(text("CppOutputFolder").IsEmpty())throw Text("VoidProjectInfo.CppOutputFolder is empty");
        Text cppPath=resolve(text("CppOutputFolder"))+"/"+unit+(full?".full.cpp":".cpp");rsp.Append(QuoteArgument(cppPath)+"\n");Write(cppPath,cpp);Write(cppPath+".rsp",rsp);
        if(!text("VASMOutputFolder").IsEmpty())Write(resolve(text("VASMOutputFolder"))+"/"+unit+".VoidScriptAssembly",module.Generate());
        if(!text("OutputCasheFolder").IsEmpty())
        {Text manifest=Read(path);for(const auto& file:files)manifest.Append("\n"+file+" "+Fingerprint(Read(file)));Write(resolve(text("OutputCasheFolder"))+"/"+unit+".compile-inputs",manifest);}
        printf("PROJECT_CPP_GENERATED %zu source files; %s\n",files.Count(),cppPath.CStr());return 0;
    }
    catch(const Text& error){fprintf(stderr,"VoidScript project compile: %s\n",error.CStr());return 1;}
}
}