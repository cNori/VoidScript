#include "Core/Text/Source.h"
#include "Core/Graph/Containers.h"
#include "Diagnostic.h"
#include <stdio.h>
#include <string.h>
using Text=decltype(TypeInfo().Name);
int main()
{
    struct Test{const char* Body;bool Valid;const char* Message;};
    const Test tests[]={
        {"const bool[,] _arr2Dbool = false;",false,"Array initializer must use"},
        {"const bool[] Values = false;",false,"Array initializer must use"},
        {"const bool[2,2] Values = false;",false,"Array initializer must use"},
        {"const bool[,] Values = [true,false];",false,"rectangular array rank"},
        {"const bool[2] Values = [[true],[false]];",false,"Scalar initializer"},
        {"const bool[] Values = [true,1];",false,"bool value"},
        {"const bool[] Values = [u8\"bad\"];",false,"bool value"},
        {"const int[] Values = [1,false];",false,"scalar element type"},
        {"const bool[1] Values = [true,false];",false,"declared array dimension"},
        {"const bool[x,y] Values = [[true],[false,true]];",false,"equal row lengths"},
        {"const bool[,] Values = [[true],[false,true]];",false,"equal row lengths"},
        {"const bool[,,] Values = [[true]];",false,"rectangular array rank"},
        {"const bool[,] Values = [];",false,"Empty inferred arrays"},
        {"const char[,] Text = [\"A\",\"Longer\"];",true,""},
        {"const char16[,] Text = [u\"A\",u\"Longer\"];",true,""},
        {"const char[2,8] Text = [\"A\",\"Longer\"];",true,""},
        {"const bool[,] Values = [[true,false],[false,true]];",true,""},
        {"const bool[,,] Values = [[[true,false]],[[false,true]]];",true,""},
        {"const bool[2,2] Values = [true,false,false,true];",true,""},
        {"const bool[2,3] Values = [[true],[false,true]];",true,""},
        {"const bool[] Values = [true,false];",true,""},
        {"const bool[][] Values = [[true],[false,true]];",true,""},
        {"const bool[2] Values = [];",true,""},
        {"const char[] Text = \"abc\";",true,""},
        {"const char16[] Text = u\"abc\";",true,""},
        {"const {const char[count] Value}[count] Text = {\"A\",\"BB\"};",true,""},
        {"const {bool A,bool B}[] Values = [{true,false},{false,true}];",true,""},
        {"const {bool A,bool B}[] Values = [{true,1}];",false,"bool value"}
    };
    for(const auto& test:tests)
    {
        Diagnostic::Clear();Source source;Text input("library InitializerCases\n{\n    ");input.Append(test.Body);input.Append("\n}\n");source.Parshe(input);
        Text messages;for(size_t n=0;n<Diagnostic::Count();++n)messages.Append(Diagnostic::Get(n));
        if(source.HasErrors()==test.Valid||(!test.Valid&&!strstr(messages.CStr(),test.Message))){fprintf(stderr,"FAIL %s\n%s\n",test.Body,messages.CStr());return 1;}
        if(test.Valid&&!source.Generate().Equals(input)){fprintf(stderr,"FAIL source changed during validation\n");return 2;}
    }
    Source shapes;shapes.Parshe(Text("library Sizes { const bool[,] Bits = [[true,false],[false,true]]; const char[,] Names = [\"A\",\"Longer\"]; }"));
    if(shapes.HasErrors())return 10;
    auto* owner=dynamic_cast<IContainer*>(shapes.Anchors[0].Get());if(!owner||owner->Fields.Count()!=2)return 11;
    const auto& bits=owner->GetField(0)->DeclaredType;const auto& names=owner->GetField(1)->DeclaredType;
    const auto& bitShape=bits.Format->Nodes[bits.Format->Root];const auto& nameShape=names.Format->Nodes[names.Format->Root];
    if(bitShape.Dimensions.Count()!=2||bitShape.Dimensions[0].Value!=2||bitShape.Dimensions[1].Value!=2||nameShape.Dimensions.Count()!=2||nameShape.Dimensions[0].Value!=2||nameShape.Dimensions[1].Value!=7)return 12;
    FILE* file=fopen("VoidScriptProject.VoidProject","rb");if(!file)return 8;Text project;char bytes[4096];size_t size;while((size=fread(bytes,1,sizeof(bytes),file)))project.Append(bytes,size);fclose(file);Diagnostic::Clear();Source parsedProject;parsedProject.Parshe(project);if(parsedProject.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 9;}
    puts("INITIALIZER_FORMAT_PASS 28 cases, inferred sizes and project descriptor");return 0;
}