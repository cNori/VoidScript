#pragma once
#include "Core/Graph/AttributeValidation.h"
static bool AttributeValidationChecks()
{
    using Text=AssemblyProgram::Text;
    struct Test {const char* Source;bool Valid;const char* Message;};
    const Test tests[]={
        {"#tag [graph] Flag(const bool Enabled)\n[Flag(true)] graph T {}\n",true,""},
        {"#tag [graph] Flag(const bool Enabled)\n[Flag(false)] graph T {}\n",true,""},
        {"#tag [graph] Flag(const bool Enabled)\n[Flag(1)] graph T {}\n",false,"expects bool"},
        {"#tag [field] Saved()\ngraph T {\n [Saved] int Value;\n}\n",true,""},
        {"namespace N { #tag [graph] Flag(const bool Enabled)\n}\nnamespace U { using N; [Flag(true)] graph T {} }\n",true,""},
        {"#tag [graph] Flag(const bool Enabled)\n[UnknownHostMetadata(1)] [Flag(true)] graph T {}\n",false,"Unknown attribute"},
        {"#tag [argument] Arg(const bool Enabled)\nlibrary T { int v; node F() { int.Assign(v,[Arg(true)] 1); } }\n",true,""},
        {"#tag [node_usage] Call(const bool Enabled)\nlibrary T { int v; node F() { int.Assign(v,[Call(true)] int.Add(1,2)); } }\n",true,""},
        {"#tag [node_usage] Call(const bool Enabled)\nlibrary T { int v; node F() { int.Assign(v,[Call(1)] int.Add(1,2)); } }\n",false,"expects bool"},
        {"#tag [node] Def()\n#tag [node_usage] Call()\nlibrary T { [Def] node F() { [Call] int.Assign(v,1); } int v; }\n",true,""},
        {"#tag [graph] Metadata(const wildcard Header)\n[Metadata(typeof(int))] graph T {}\n",true,""},
        {"#tag [graph] Metadata(const wildcard Header)\n[Metadata(typeof(NotAType))] graph T {}\n",false,"Unknown or ambiguous type"},
        {"#tag [type_usage] TypeNote()\nlibrary T { Wildcard{int X,[TypeNote] float Y} Data; }\n",false,"target 'field'"},
        {"#tag [group_field] FieldNote()\nlibrary T { Wildcard{int X,[FieldNote] float Y} Data; }\n",true,""},
        {"#tag [parameter] Note(const bool Enabled)\n#tag [graph] Flag([Note(true)] const bool Enabled)\n[Flag(true)] graph T {}\n",true,""}
    };
    for(const auto& test:tests)
    {
        Diagnostic::Clear();Source source;source.Parshe(Text(test.Source));
        if(!ValidationRequire(!source.HasErrors(),"attribute.fixture_parses"))return false;
        AttributeValidation::Issue issue;const bool valid=AttributeValidation::Validate(source,issue);
        if(valid!=test.Valid||(!valid&&!strstr(issue.Message.CStr(),test.Message)))
        {fprintf(stderr,"FAIL attribute fixture: %s\n%s\n",test.Source,issue.Message.CStr());return false;}
    }
    const Text sourceText("#tag [graph] Flag(const bool Enabled)\n[Flag(true)]\n[Flag(1)]\ngraph T {}\n");
    Source located;located.Parshe(sourceText);AttributeValidation::Issue issue;
    if(!ValidationRequire(!AttributeValidation::Validate(located,issue)&&issue.Declaration&&issue.Line==2&&issue.Column==1,"attribute.diagnostic_exact_repeated_use_location"))return false;
    puts("PASS declared attribute targets, argument counts/types, namespace lookup and use-site locations");return true;
}
