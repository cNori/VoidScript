#include "Core/Graph/Lowering.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include <stdio.h>
#include <string.h>
using Text=AssemblyProgram::Text;
int main()
{
    TypeInfo pointer;if(!TypeInfo::TryBuiltin("pointer",pointer)||pointer.Type!=TypeInfo::Kind::Pointer||TypeInfo::TryBuiltin("MemoryAddress",pointer)){fputs("FAIL builtin pointer spelling\n",stderr);return 1;}
    struct Test{const char* Code;bool Valid;};
    const Test tests[]={
        {"library L { const char[] Text = u8\"\\u00ae\"; }",true},
        {"library L { const char16[] Text = u\"\\U0001f680\"; }",true},
        {"library L { byte I = 0b; }",true},
        {"library L { bit A = true; bit B = false; bit C = 0; bit D = 1; }",true},
        {"library L { bit A = 2; }",false},
        {"library L { bit A = -1; }",false},
        {"library L { bit A = 1.0; }",false},
        {"library L { bit A = [1]; }",false},
        {"library L { bit[1] A = [true]; bit[5] B = [false, 0, 1, true]; bit[65] C = [1]; }",true},
        {"library L { bit[9] A = 1; }",false},
        {"library L { bit[2] A = [1, false, 0]; }",false},
        {"library L { bit[65] A = [true, 2]; }",false},
        {"library L { bit[2] A = [[1]]; }",false},
        {"struct S { bit A; bit[9] B; } library L { S State = {true,[1,0]}; }",true},
        {"struct S { bit A; } library L { S State = {2}; }",false},
        {"library L { node N() { local {bit A = true; bit[5] B = [0, true, 1];} } }",true},
        {"library L { node N() { local {bit A = 2;} } }",false},
        {"library L { int I = 0b1010; }",true},
        {"library L { const char[] Text = \"false\"; }",true},
        {"library L { bool B = \"true\"; }",false},
        {"library L { bool B = u8\"true\"; }",false},
        {"library L { bool B = (\"true\"); }",false},
        {"library L { bool B = null; }",false},
        {"library L { bool B = true; }",true},
        {"library L { bool B = false; }",true},
        {"library L { const char[] Text = \"true\"; bool B = Text; }",false},
        {"library L { const bool A = true; bool B = A; }",true},
        {"library L { int I = \"1\"; }",false},
        {"library L { int I = false; }",false},
        {"library L { int I = null; }",false},
        {"library L { int I = 1.5f; }",false},
        {"library L { float F = 1; }",true},
        {"library L { float F = 1.5f; }",true},
        {"library L { pointer P = null; }",true},
        {"library L { pointer P = 42; }",false},
        {"library L { pointer P = \"ptr\"; }",false},
        {"struct B : const bool {} library L { B Value = \"true\"; }",false},
        {"struct B : const bool {} library L { B Value = true; }",true},
        {"struct S { bool Value; } library L { S Value = {\"true\"}; }",false},
        {"struct S { bool Value; } library L { S Value = {true}; }",true},
        {"struct S { bool Value; } library L { S[2] Values = [{true},{\"bad\"}]; }",false},
        {"struct S { bool Value; } library L { S[2] Values = [{true},{false}]; }",true},
        {"graph G { bool Value = \"bad\"; }",false},
        {"graph G { node Make() {} } library L { G Value = true; }",false},
        {"graph G { node Make() {} } library L { G Value = null; }",true},
        {"library L { node N(in bool Value = \"bad\") {} }",false},
        {"library L { node N(in bool Value = (\"bad\")) {} }",false},
        {"library L { node N(in bool Value = false) {} }",true},
        {"library L { node N() { local {bool Value = \"bad\";} } }",false},
        {"library L { node N() { local {bool Value = (\"bad\");} } }",false},
        {"library L { node N() { local {const char[] Text = \"bad\"; bool Value = Text;} } }",false},
        {"library L { node N() { local {bool Value = false;} } }",true},
        {"library L { bool B = Missing; }",false},
        {"library L { int I = (1); }",true},
        {"library L { bool[] B = [true, false]; }",true},
        {"library L { byte I = 127; }",true},
        {"library L { byte I = -128; }",true},
        {"library L { byte I = 128; }",false},
        {"library L { byte I = -129; }",false},
        {"library L { ubyte I = 255; }",true},
        {"library L { ubyte I = 256; }",false},
        {"library L { uint I = -1; }",false},
        {"library L { int I = 2147483648l; }",false},
        {"library L { int I = -2147483648l; }",true},
        {"library L { ulong I = 18446744073709551615ul; }",true},
        {"library L { long I = 18446744073709551615ul; }",false},
        {"library L { float F = (1); }",true},
        {"library L { float F = 1e100; }",false},
        {"library L { half F = 70000.0; }",false},
        {"library L { half F = 1.0h; }",true},
        {"library L { byte I = (127); }",true},
        {"library L { const int I = 1; bool B = I; }",false},
        {"struct S { char[] Text; } library L { S Data = {\"bad\"}; bool B = Data.Text; }",false},
        {"library L { int I = \"x\".Count; }",false},
        {"library L { int I = 1 + 2; }",false},
        {"struct S { bool Value; } library L { node N() { local {S Data = {\"bad\"};} } }",false},
        {"struct S { bool Value; } library L { node N() { local {S Data = {true};} } }",true},
        {"struct S { bool Value; } library L { node N() { local {S[2] Data = [{true},{\"bad\"}];} } }",false},
        {"library L { Event E = null; }",true},
        {"library L { Event E = \"bad\"; }",false},
        {"enum E : int { A=0 } library L { E Value = \"bad\"; }",false},
        {"library L { bool B = 42bogus; }",false},
        {"library L { node N(in pointer P = 42) {} }",false}
    };
    Source standard;{FILE* file=fopen("Content/Standard/Standard.VoidScript","rb");if(!file)return 2;Text text;char bytes[4096];size_t n;while((n=fread(bytes,1,sizeof(bytes),file)))text.Append(bytes,n);fclose(file);standard.Parshe(text);if(standard.HasErrors())return 2;}
    for(int withStandard=0;withStandard<2;++withStandard)for(int optimized=0;optimized<2;++optimized)for(const auto& test:tests)
    {
        Diagnostic::Clear();Source parsed;parsed.Parshe(Text(test.Code));bool valid=!parsed.HasErrors();Text error;
        if(valid){auto source=withStandard?StandardLibrary::Compose(parsed,standard):parsed;auto module=NodeLowerer::LowerModule(source,optimized!=0);valid=module.Success;error=module.Error;}
        if(valid!=test.Valid){fprintf(stderr,"FAIL standard=%d optimized=%d expected=%d: %s\n%s\n",withStandard,optimized,int(test.Valid),test.Code,error.CStr());for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 1;}
    }
    printf("INITIALIZER_TYPES_PASS %zu cases in raw and optimized lowering, with and without standard library\n",sizeof(tests)/sizeof(tests[0]));return 0;
}