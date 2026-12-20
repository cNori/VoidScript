#include "../FlaxBuildContext.h"
#include <assert.h>
using namespace ReflectTool;
static bool Has(const Array<Text>& args,const char* value){for(const auto& arg:args)if(Eq(arg,value))return true;return false;}
int main()
{
    auto words=SplitCompilerCommand(Text("/D \"TEXT=\\\"hello world\\\"\" /I\"C:\\folder with spaces\\include\" \"C:\\file name.cpp\""));
    assert(words.Count()==4&&Eq(words[0],"/D")&&Eq(words[1],"TEXT=\"hello world\"")&&Eq(words[2],"/IC:\\folder with spaces\\include")&&Eq(words[3],"C:\\file name.cpp"));
    Json context=Json::Obj();context["format"]=Json::Int(1);context["compiler"]=Json::Str(Text("cl.exe"));context["compiler_kind"]=Json::Str(Text("MSVC"));context["platform"]=Json::Str(Text("Windows"));context["architecture"]=Json::Str(Text("x64"));context["directory"]=Json::Str(Text("C:/project"));context["source"]=Json::Str(Text("C:/project/unit.cpp"));
    context["command_arguments"]=Json::Str(Text("/std:c++20 /D \"BUILD_DEBUG=1\" /I\"C:\\SDK path\\include\" /FI\"C:\\header.h\" /arch:SSE4.2 /MDd /GR- /EHsc /Fo\"unit.obj\" /Fd\"unit.pdb\" /c \"C:/project/unit.cpp\""));
    auto flags=FlaxParsingArguments(context);assert(Has(flags,"--target=x86_64-pc-windows-msvc")&&Has(flags,"--driver-mode=cl"));
    assert(Has(flags,"/std:c++20")&&Has(flags,"BUILD_DEBUG=1")&&Has(flags,"/IC:\\SDK path\\include")&&Has(flags,"/FIC:\\header.h")&&Has(flags,"/MDd")&&Has(flags,"/GR-")&&Has(flags,"/EHsc")&&Has(flags,"-msse4.2"));
    assert(!Has(flags,"/Founit.obj")&&!Has(flags,"/Fdunit.pdb")&&!Has(flags,"/c")&&!Has(flags,"C:/project/unit.cpp"));
    auto project=FlaxProjectArguments(context);
    assert(!Has(project,"--driver-mode=cl")&&Has(project,"-std=c++20")&&Has(project,R"(-IC:\SDK path\include)"));
    assert(Has(project,"-include")&&Has(project,R"(C:\header.h)")&&Has(project,"-fms-runtime-lib=dll_dbg")&&Has(project,"-fno-rtti"));
    assert(Has(project,"-fexceptions")&&Has(project,"BUILD_DEBUG=1"));
    context["architecture"]=Json::Str(Text("ARM64"));flags=FlaxParsingArguments(context);assert(Has(flags,"--target=aarch64-pc-windows-msvc"));
    context["architecture"]=Json::Str(Text("unknown"));bool failed=false;try{FlaxParsingArguments(context);}catch(const Text&){failed=true;}assert(failed);
    failed=false;try{SplitCompilerCommand(Text("/I\"unfinished"));}catch(const Text&){failed=true;}assert(failed);
    puts("FLAX_CONTEXT_ADAPTER_PASS quoting, definitions, includes, C++ standard, ABI flags, output removal and target selection");
}