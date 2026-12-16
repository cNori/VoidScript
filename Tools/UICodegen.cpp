#include "Core/Graph/CppGenerator.h"
#include "ProjectCompiler.h"
#include "Core/StandardLibrary.h"
#include <stdio.h>
using Text=AssemblyProgram::Text;
static bool Read(const char* path,Text& text)
{auto* f=fopen(path,"rb");if(!f)return false;char block[4096];size_t n;while((n=fread(block,1,sizeof(block),f)))text.Append(block,n);const bool okay=!ferror(f);fclose(f);return okay;}
int main(int argc,char** argv)
{
    if(argc>=3&&!strcmp(argv[1],"--project")){bool full=false,nativeModule=false;for(int n=3;n<argc;++n){full=full||!strcmp(argv[n],"--full");nativeModule=nativeModule||!strcmp(argv[n],"--native-module");}return ProjectCompiler::Run(argv[2],full,nativeModule);}
    if(argc!=5){fputs("Usage: UICodegen --project Project.VoidProject [--full]\n",stderr);return 2;}
    Text source,editor,standard;if(!Read(argv[1],source)||!Read(argv[2],editor)||!Read(argv[3],standard))return 3;
    source.Append("\n");source.Append(editor);Source parsed;parsed.Parshe(source);if(parsed.HasErrors())return 4;
    auto combined=StandardLibrary::Compose(parsed,standard);auto module=NodeLowerer::LowerModule(combined);
    if(!module.Success){puts(module.Error.CStr());return 5;}
    CppGenerator::Options options;options.EmitProgramMain=false;auto generated=CppGenerator::Generate(module,combined,options);
    if(!generated.Success){puts(generated.Error.CStr());return 6;}
    auto* out=fopen(argv[4],"wb");if(!out)return 7;fwrite(generated.Source.CStr(),1,generated.Source.Length(),out);fclose(out);puts("UI_CPP_GENERATED");
}
