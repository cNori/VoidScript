#include "../../../Source/VoidScript/Core/Graph/ProgramEntry.h"
#include "../../../Source/VoidScript/Core/Text/SourceImports.h"
#include "../../../Source/VoidScript/Diagnostic.h"
#include "../../../Source/VoidScript/Core/Graph/DeclarationValidation.h"
#include "../../../Source/VoidScript/Core/Graph/SourceMetadata.h"
#include "../../../Source/VoidScript/Core/Text/TypeFormatParser.h"
#include <initializer_list>
#include <assert.h>
#include <stdio.h>
#include <string.h>
using Text=ProgramEntry::Text;
int main()
{
    const char* first="// first file\n[ProgramEnttry]\nlibrary First : global { node main(out int errorcode) {} }";
    const char* second="\n// second file\n[ProgramEnttry]\nlibrary Second : global { node main(out int errorcode) {} }";
    Source source;source.Parshe(Text(first));assert(!source.HasErrors());
    Text owner,error;const IContainer* invalid=nullptr;
    assert(ProgramEntry::Find(source,owner,error,&invalid)&&owner.Equals(Text("First"))&&!invalid);
    Text combined(first);combined.Append(second);source.Parshe(combined);assert(!source.HasErrors());
    auto entries=ProgramEntry::Collect(source);assert(entries.Count()==2);
    assert(entries[0].Name.Equals(Text("First"))&&entries[1].Name.Equals(Text("Second")));
    assert(!ProgramEntry::Find(source,owner,error,&invalid));
    assert(invalid==entries[1].Declaration&&strstr(error.CStr(),"'First'")&&strstr(error.CStr(),"'Second'")&&strstr(error.CStr(),"SourceFolders"));
    source.Parshe(Text("[ProgramEnttry] graph Invalid {}"));assert(!ProgramEntry::Find(source,owner,error,&invalid)&&invalid);
    source.Parshe(Text("library Utility { node Nothing() {} }"));assert(ProgramEntry::Collect(source).Count()==0);
    SourceImports::Host host;
    host.Resolve=[](void*,const Text&,const Text& requested,Text& resolved)->bool
    {if(requested.Equals(Text("a.VoidScript"))||requested.Equals(Text("b.VoidScript"))){resolved=requested;return true;}return false;};
    host.Read=[](void*,const Text& path,Text& text)->bool
    {
        if(path.Equals(Text("a.VoidScript"))){text=Text("#include \"b.VoidScript\"\nlibrary A { node Run() {} }");return true;}
        if(path.Equals(Text("b.VoidScript"))){text=Text("#include \"a.VoidScript\"\nlibrary B { node Run() {} }");return true;}return false;
    };
    Source imported;SourceImports::Array<Text> files;
    const Text root("#include \"a.VoidScript\"\n#include \"a.VoidScript\"\nlibrary Root { node Run() {} }");
    assert(SourceImports::Load(root,Text("root"),host,imported,files,error)&&files.Count()==3&&!imported.HasErrors());
    assert(imported.Imports.Count()==2&&strstr(imported.Generate().CStr(),"#include \"a.VoidScript\""));
    assert(!SourceImports::Load(Text("#include \"missing\"\nlibrary Root {}"),Text("root"),host,imported,files,error));
    assert(strstr(error.CStr(),"root(1,1): error VS0302: Cannot import file: missing"));
    Source nativeIncludes;const Text mixedIncludes("#include <Native/Types.hpp>\n#include \"Shared.VoidScript\"\n#include \"Native.h\"\n");nativeIncludes.Parshe(mixedIncludes);
    assert(!nativeIncludes.HasErrors()&&nativeIncludes.Generate().Equals(mixedIncludes)&&nativeIncludes.Imports.Count()==3);
    assert(nativeIncludes.Imports[0].IsCpp&&nativeIncludes.Imports[0].IsSystem&&!nativeIncludes.Imports[1].IsCpp&&nativeIncludes.Imports[2].IsCpp);
    Source unclosedNative;unclosedNative.Parshe(Text("#include <Native.h\n"));assert(unclosedNative.HasErrors());
    Source malformed;malformed.Parshe(Text("#include missing\nlibrary Root {}"));assert(malformed.HasErrors());
    for (const char* kind : {"graph", "struct", "library", "blueprint"})
        for (const char* member : {"bo", "bo;", "bool value"})
        {
            Diagnostic::Clear();Text input(kind);input.Append(" Incomplete\n{\n\t");input.Append(member);input.Append("\n}\n");
            Source incomplete;incomplete.Parshe(input);
            assert(incomplete.HasErrors() && Diagnostic::Count());
            assert(strstr(Diagnostic::Get(0).CStr(),"line 3,"));
        }
    Source validFields;validFields.Parshe(Text("graph Good { bool value; node Work() {} } blueprint Generic<Wildcard T> { T data; }"));
    assert(!validFields.HasErrors());
    puts("INCOMPLETE_MEMBER_PASS graph/struct/library/blueprint members rejected with source locations; valid fields/functions retained");
    host.Read=[](void*,const Text&,Text& text)->bool {text=Text("graph UIPanel\n{\n\tbyte\n}\n");return true;};
    Diagnostic::Clear();assert(!SourceImports::Load(Text("#include \"a.VoidScript\"\nlibrary Root {}"),Text("Standard.VoidScript"),host,imported,files,error));
    assert(strstr(error.CStr(),"a.VoidScript(3,2): error VS0301: Expected a field declaration ending in ';'."));
    assert(!strstr(error.CStr(),"Standard.VoidScript(")&&!strstr(error.CStr(),"error VS0301: error"));
    Text formatted=SourceDiagnostics::Format(Text("error VS0301: line 1, column 18: Broken."),Text("Unicode.VoidScript"),Text("graph G { /*🚀*/ bo }"));
    assert(strstr(formatted.CStr(),"Unicode.VoidScript(1,16): error VS0301: Broken."));
    puts("SOURCE_DIAGNOSTIC_PASS imported file identity, local positions, UTF-16 columns and one VS-format header");
    for(const char* access : {"public", "private", "protected", "internal"})
    {
        Text prefixedDecl(access);prefixedDecl.Append(" enum Visibility : byte { Visible=0 }");
        Diagnostic::Clear();Source rejected;rejected.Parshe(prefixedDecl);
        assert(rejected.HasErrors()&&Diagnostic::Count()&&strstr(Diagnostic::Get(0).CStr(),"sections, not declaration prefixes"));
        Text nested("graph AccessTest { ");nested.Append(access);nested.Append(" int value; }");
        Diagnostic::Clear();rejected.Parshe(nested);assert(rejected.HasErrors());
        nested=Text("graph AccessTest { ");nested.Append(access);nested.Append(" node Work() {} }");
        Diagnostic::Clear();rejected.Parshe(nested);assert(rejected.HasErrors());
    }
    Source accessSections;accessSections.Parshe(Text("enum Visibility : byte { Visible=0 } graph AccessTest { public: int value; enum Nested : byte { A=0 } node Work() {} private: int hidden; }"));
    assert(!accessSections.HasErrors());
    puts("ACCESS_SECTION_PASS inline access prefixes rejected; section syntax and enum byte base retained");
    for(const char* body : {"m_rect.Location = value;", "m_LastRect = m_rect;", "float.Assign(value, A + B);", "value++;", "float.Assign(value, A < B);", "float.Assign(value, A & B);"})
    {
        Diagnostic::Clear();Text input("blueprint Component<T> { node Make(in float value) { ");input.Append(body);input.Append(" } }");Source invalidBody;invalidBody.Parshe(input);
        if(!invalidBody.HasErrors()||!Diagnostic::Count())fprintf(stderr,"MISSED_BODY: %s\n",body);assert(invalidBody.HasErrors()&&Diagnostic::Count());
    }
    Source initializers;initializers.Parshe(Text("graph Initializers { int field = 1; node Run(in int value = 2) { local { int stored = 3; } node sum = int.Add(value, stored); int.Assign(stored, -1); node generic = Generic<float>(value); } }"));
    assert(!initializers.HasErrors());
    Source lowLevel;lowLevel.Parshe(Text("library LowLevel { asm Run() { move r0, -1; store r0, value.Member; ret; } }"));assert(!lowLevel.HasErrors());
    puts("HIGH_LEVEL_OPERATOR_PASS assignments/operators rejected inside unused blueprints; declaration defaults, node initializers and ASM preserved");
    DeclarationValidation::Issue issue;Source unknownType;
    unknownType.Parshe(Text("blueprint Component<T> { T Slot; node Make(in Vector2 size) {} }"));assert(!unknownType.HasErrors());
    assert(!DeclarationValidation::Validate(unknownType,issue)&&strstr(issue.Message.CStr(),"Vector2"));
    Source unknownField;unknownField.Parshe(Text("blueprint Component<T> { node Make(in float x) { float.Assign(m_rect.X,x); } }"));assert(!unknownField.HasErrors());
    assert(!DeclarationValidation::Validate(unknownField,issue)&&strstr(issue.Message.CStr(),"m_rect"));
    Source knownNames;knownNames.Parshe(Text("using UI; namespace UI { struct Vector2 { float X; } } blueprint Component<T> { T Slot; Vector2 m_rect; node Make(in float x) { float.Assign(m_rect.X,x); } node Set(in Vector2 size) {} }"));assert(!knownNames.HasErrors());
    assert(DeclarationValidation::Validate(knownNames,issue));
    puts("DECLARATION_VALIDATION_PASS unknown Vector2/m_rect rejected in unused blueprints; type parameters, declared fields and Using resolution retained");
    Source restricted;restricted.Parshe(Text("interface ISlot { event SetBounds(in float x,in float y,in float width,in float height); } graph Slot : ISlot { node SetBounds(in float x,in float y,in float width,in float height) {} } graph Other {} graph Component<ISlot T> { T Slot; node Make(in float x) { Slot.SetBounds(x,x,x,x); } } blueprint PanelComponent<ISlot T> { Component<T> Child; } struct Box<ISlot T> { T Value; } interface IBox<ISlot T> { event Read(out T value); }"));
    assert(!restricted.HasErrors());assert(DeclarationValidation::Validate(restricted,issue));
    FunctionLookup restrictedLookup(restricted);Text constraintError;
    assert(restrictedLookup.AcceptsRestriction(TypeInfo::FromName("ISlot"),TypeInfo::FromName("Slot"),constraintError));
    assert(!restrictedLookup.AcceptsRestriction(TypeInfo::FromName("ISlot"),TypeInfo::FromName("Other"),constraintError));
    assert(strstr(constraintError.CStr(),"does not satisfy restriction"));
    Source missingRestriction;missingRestriction.Parshe(Text("graph Invalid<Missing.Type T> { T value; }"));assert(!missingRestriction.HasErrors());assert(!DeclarationValidation::Validate(missingRestriction,issue));
    Source synthetic;synthetic.Parshe(Text("graph Alias<T type> { T a; type b; }"));assert(!synthetic.HasErrors()&&DeclarationValidation::Validate(synthetic,issue));
    FunctionLookup::RestrictionBindings syntheticBindings;assert(FunctionLookup(synthetic).AcceptsRestriction(TypeInfo::FromName("T"),TypeInfo::FromName("int"),constraintError,nullptr,&syntheticBindings));assert(syntheticBindings.Count()==1&&syntheticBindings[0].Value.Equals(Text("int")));
    puts("TEMPLATE_RESTRICTION_PASS graph/blueprint/struct/interface restrictions, nominal interface acceptance and unrelated type rejection");
    for(const char* kind:{"blueprint","graph","struct","interface"})
    {
        Text input("namespace UI { interface ISlot {} } ");input.Append(kind);input.Append(" Component<UI.ISlot T> {}");
        Source qualified;qualified.Parshe(input);assert(!qualified.HasErrors());
        const IContainer* declaration=nullptr;for(const auto& anchor:qualified.Anchors)if(const auto* item=dynamic_cast<const IContainer*>(anchor.Get()))if(item->Name.Equals(Text("Component")))declaration=item;assert(declaration&&declaration->TemplateParameters.Count()==1);
        const auto& parameter=declaration->TemplateParameters[0];assert(parameter.Type.Name.Equals(Text("UI.ISlot"))&&parameter.Name.Equals(Text("T"))&&!parameter.IsPack);
        assert(DeclarationValidation::Validate(qualified,issue));
    }
    Source packs;packs.Parshe(Text("blueprint Explicit<Wildcard ... Args> {} blueprint Legacy<Args...> {} blueprint Qualified<UI.ISlot ... Args> {}"));assert(!packs.HasErrors());
    for(const auto& anchor:packs.Anchors)assert(dynamic_cast<const IContainer*>(anchor.Get())->TemplateParameters[0].IsPack);
    puts("QUALIFIED_TEMPLATE_RESTRICTION_PASS namespace dots are not ellipses; explicit/legacy/qualified packs retained");
    Source typoNamespace;typoNamespace.Parshe(Text("namespace UI { interface ISlot {} } namespace Wrong { blueprint Component<UI.ISlot T> { T Slot; } } namespace UI { blueprint PanelComponent<UI.ISlot T> { Array<UI.Component<T>[]> Components; } } graph Array<const T[count] Element> {}"));assert(!typoNamespace.HasErrors());
    assert(!DeclarationValidation::Validate(typoNamespace,issue));assert(issue.Token.Equals(Text("UI.Component"))&&strstr(issue.Message.CStr(),"Wrong.Component")&&strstr(issue.Message.CStr(),"UI.PanelComponent.Components"));
    Source blueprintArray;blueprintArray.Parshe(Text("namespace UI { interface ISlot {} } namespace UI { blueprint Component<UI.ISlot T> { T Slot; } } namespace UI { blueprint PanelComponent<UI.ISlot T> { Array<UI.Component<T>[]> Components; } } graph Array<const T[count] Element> {}"));assert(!blueprintArray.HasErrors());
    assert(!DeclarationValidation::Validate(blueprintArray,issue)&&strstr(issue.Message.CStr(),"cannot be stored as array elements"));
    puts("TYPE_DIAGNOSTIC_PASS lexical namespace mismatch, qualified owner/field and blueprint-array value restriction");
    Source arrayAlias;arrayAlias.Parshe(Text("graph Buffer<const T[count] Element> { T item; node Make(in Element& buffer) {} }"));assert(!arrayAlias.HasErrors());
    const auto* arrayDefinition=dynamic_cast<const IContainer*>(arrayAlias.Anchors[0].Get());assert(arrayDefinition&&arrayDefinition->TemplateParameters[0].IsType&&arrayDefinition->TemplateParameters[0].IsConst&&arrayDefinition->TemplateParameters[0].Name.Equals(Text("Element")));
    TypeInfo concreteArray;Text patternError;assert(TypeFormatParser::Parse(Tokenizer::Tokenize(Text("float[16]")),concreteArray,patternError,true));
    FunctionLookup::RestrictionBindings patternCaptures;assert(FunctionLookup(arrayAlias).AcceptsRestriction(arrayDefinition->TemplateParameters[0].Type,concreteArray,patternError,nullptr,&patternCaptures));
    assert(patternCaptures.Count()==2&&patternCaptures[0].Name.Equals(Text("T"))&&patternCaptures[0].Value.Equals(Text("float"))&&patternCaptures[1].Name.Equals(Text("count"))&&patternCaptures[1].Value.Equals(Text("16")));
    assert(DeclarationValidation::Validate(arrayAlias,issue));
    puts("TEMPLATE_ARRAY_PATTERN_PASS complete alias, captured element type/count, and declaration validation");
    Source fixedArrays;fixedArrays.Parshe(Text("graph Array<const T[count] Element> { T item; } library Entry { Array<int[3]> initialized=[1,2,3]; Array<int[2,2]> defaults; }"));assert(!fixedArrays.HasErrors());
    assert(DeclarationValidation::Validate(fixedArrays,issue));
    puts("TEMPLATE_FIXED_ARRAY_DECL_PASS arrays nested in type arguments retain their element names");
    const Text scopedText("// header\r\nusing Services;\r\nnamespace UI.Components;\r\n\r\n[Custom]\r\ngraph Widget { Data Value; }\r\n");
    Source scoped;scoped.Parshe(scopedText);assert(!scoped.HasErrors()&&scoped.Generate().Equals(scopedText));
    const IContainer* widget=nullptr;for(const auto& anchor:scoped.Anchors)if(const auto* declaration=dynamic_cast<const IContainer*>(anchor.Get()))widget=declaration;
    assert(widget&&DeclarationNames::Qualified(&scoped,*widget).Equals(Text("UI.Components.Widget"))&&scoped.FileNamespace.Equals(Text("UI.Components")));
    Source service;service.Parshe(Text("namespace Services; struct Data { int Value; }"));assert(!service.HasErrors());
    Source composedNamespaces;for(const auto& anchor:scoped.Anchors)composedNamespaces.Anchors.Add(anchor);for(const auto& anchor:service.Anchors)composedNamespaces.Anchors.Add(anchor);
    assert(FunctionLookup(composedNamespaces,widget).ResolveType(TypeInfo::FromName("Data")).Name.Equals(Text("Services.Data")));
    const Text blocksText("using Global; namespace UI { using Services; graph First {} namespace Layout { struct Cell { int X; } } } namespace Other { graph Second {} }");
    Source blocks;blocks.Parshe(blocksText);assert(!blocks.HasErrors()&&blocks.Generate().Equals(blocksText));
    bool foundFirst=false,cell=false,foundSecond=false;for(const auto& anchor:blocks.Anchors)if(const auto* declaration=dynamic_cast<const IContainer*>(anchor.Get())){const auto name=DeclarationNames::Qualified(&blocks,*declaration);if(name.Equals(Text("UI.First"))){foundFirst=true;assert(declaration->LexicalUsings.Count()==2);}if(name.Equals(Text("UI.Layout.Cell")))cell=true;if(name.Equals(Text("Other.Second"))){foundSecond=true;assert(declaration->LexicalUsings.Count()==1);}}
    assert(foundFirst&&cell&&foundSecond);
    for(const char* invalidDirective:{"namespace ; graph A {}","namespace UI..Parts; graph A {}","namespace UI graph A {}","namespace UI; namespace Other; graph A {}","namespace UI; namespace Other { graph A {} }","graph A {} using UI;","namespace UI { graph A {} using Other; }","namespace UI {} using Other;"}){Source bad;bad.Parshe(Text(invalidDirective));assert(bad.HasErrors());}
    puts("NAMESPACE_DIRECTIVE_PASS file/block/nested scopes, lexical using isolation, lossless CRLF and invalid directive diagnostics");
    Source commentsOnly;commentsOnly.Parshe(Text("// separate source file\n\n"));
    Source primitiveTypes;primitiveTypes.Parshe(Text("struct char16 : const char16 { asm Assign(in char16& target,in char16 value) { load r0,value;store r0,target;ret; } }\nstruct bool : const bool { asm Assign(in bool& target,in bool value) { load r0,value;store r0,target;ret; } }\n"));assert(!primitiveTypes.HasErrors());
    Source composed;for(const auto& item:commentsOnly.Anchors)composed.Anchors.Add(item);for(const auto& item:primitiveTypes.Anchors)composed.Anchors.Add(item);
    Source reparsed;reparsed.Parshe(composed.Generate());SourceMetadata::Copy(composed.Anchors,reparsed.Anchors);
    auto boolAssign=FunctionLookup(reparsed).Collect("bool.Assign");assert(boolAssign.Count()==1);
    const auto* boolTarget=boolAssign[0].GetNode()->GetInputPin(0);
    if(!boolTarget->DeclaredType.Name.Equals(Text("bool")))fprintf(stderr,"METADATA_REPRO: bool.Assign incorrectly has %s target after reparsing comment/file anchors\n",boolTarget->DeclaredType.Name.CStr());
    assert(boolTarget->DeclaredType.Name.Equals(Text("bool")));
    Source overloaded;overloaded.Parshe(Text("graph Overloads { asm Assign(in bool& target,in bool value) {} asm Assign(in char16& target,in char16 value) {} }"));
    auto* beforeOverloads=dynamic_cast<IContainer*>(overloaded.Anchors[0].Get());assert(beforeOverloads);
    beforeOverloads->Declarations[0]->IsReadOnlySource=true;
    Source reordered;reordered.Parshe(Text("// another file\ngraph Overloads { asm Assign(in char16& target,in char16 value) {} asm Assign(in bool& target,in bool value) {} }"));
    SourceMetadata::Copy(overloaded.Anchors,reordered.Anchors);
    auto overloads=FunctionLookup(reordered).Collect("Overloads.Assign");assert(overloads.Count()==2);
    for(const auto& item:overloads){auto* node=item.GetNode();assert(node->IsReadOnlySource==node->GetInputPin(0)->DeclaredType.Name.Equals(Text("bool")));}
    puts("TEMPLATE_METADATA_PASS bool.Assign retains bool parameters across file/comment anchor regrouping");
    puts("SOURCE_IMPORT_PASS lossless directives, transitive declarations, duplicates, cycles and located missing-file errors");
    puts("PROGRAM_ENTRY_DIAGNOSTICS_PASS conflicting names, declaration identity, single/missing entries and malformed entry location");
}