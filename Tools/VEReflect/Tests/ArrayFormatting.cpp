#include "../../../Source/VoidScript/Core/Text/SourceBuilder.h"
#include "../../../Source/VoidScript/Core/Text/SourceReader.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
using Text=SourceModel::Text;
int main()
{
    Source source;Text error;
    source.Parshe(Text("library Settings\r\n{\r\n\tconst int[,] Numbers = [1,2,3]; // keep\r\n\tconst char[,] Names = [\"A,B\", \"C\"];\r\n\tconst int scalar = 9;\r\n}\r\n"));
    assert(!source.HasErrors());VE_SourceReflect reflection(source);auto library=reflection.GetLibrary("Settings");
    SourceModel::ArrayFormat format;format.ElementsPerLine=3;
    auto numbers=library.GetField("Numbers");assert(numbers.FormatArray(format,error));
    assert(strstr(source.Generate().CStr(),"Numbers = [1, 2, 3]; // keep"));
    format.ElementsPerLine=2;assert(numbers.FormatArray(format,error));
    auto generated=source.Generate();
    assert(strstr(generated.CStr(),"Numbers =\r\n\t[\r\n\t\t1,\r\n\t\t2,\r\n\t\t3\r\n\t]; // keep"));
    assert(numbers.FormatArray(format,error)&&source.Generate().Equals(generated));
    format.Mode=SourceModel::ArrayLayout::Force1ElementLayout;
    assert(library.GetField("Names").FormatArray(format,error));
    generated=source.Generate();assert(strstr(generated.CStr(),"\"A,B\",\r\n\t\t\"C\""));
    assert(!library.GetField("scalar").FormatArray(format,error)&&source.Generate().Equals(generated));
    format.ElementsPerLine=0;assert(!numbers.FormatArray(format,error)&&source.Generate().Equals(generated));
    format.ElementsPerLine=4;
    Text output;
    assert(SourceModel::FormatArrayInitializer(Text("[Pair(1,2), [3,4], {5,6}]"),output,error,format,Text(),Text("\n")));
    assert(strstr(output.CStr(),"Pair(1,2),\n\t[3,4],\n\t{5,6}"));
    assert(SourceModel::FormatArrayInitializer(Text("[1, // comment with comma,\n 2, /* final */]"),output,error,format,Text(),Text("\n")));
    assert(strstr(output.CStr(),"// comment with comma,")&&strstr(output.CStr(),"/* final */"));
    Text wrapper("library Check { int[,] data =");wrapper.Append(output);wrapper.Append("; }");
    Source checked;checked.Parshe(wrapper);assert(!checked.HasErrors());
    assert(SourceModel::FormatArrayInitializer(Text("/* before */ [1 // trailing\n ,2] /* after */"),output,error,format,Text(),Text("\n")));
    assert(strstr(output.CStr(),"/* before */")&&strstr(output.CStr(),"/* after */"));
    Text comments("library Comments { int[,] data =");comments.Append(output);comments.Append("; }");
    checked.Parshe(comments);assert(!checked.HasErrors());
    SourceBuilder::Field field;field.Type=Text("int[,]");field.Name=Text("Built");field.HasInitializer=true;field.Initializer=Text("[1,2]");
    field.ArrayFormatting.Mode=SourceModel::ArrayLayout::Force1ElementLayout;
    assert(strstr(field.Generate().CStr(),"Built =\n[\n\t1,\n\t2\n];"));
    Source parsed;parsed.Parshe(source.Generate());assert(!parsed.HasErrors()&&parsed.Generate().Equals(source.Generate()));
    puts("ARRAY_FORMAT_PASS automatic/forced layout, element threshold, CRLF/tabs, nested commas, comments, builder, idempotence and invalid options");
    SourceBuilder::Field publicField;publicField.Name=Text("Value");publicField.Type=Text("int");publicField.Access=VariableDeclaration::Access::Public;publicField.Attributes=Text("[Custom]");
    Source::Anchor publicAnchor;assert(publicField.Build(publicAnchor,error));
    Text publicSource("graph AccessFields { ");publicSource.Append(publicField.Generate());publicSource.Append(" }");Source publicGraph;publicGraph.Parshe(publicSource);assert(!publicGraph.HasErrors());
    assert(strstr(publicSource.CStr(),"public: [Custom] int Value;"));
    puts("SOURCE_BUILDER_ACCESS_PASS access section precedes attributed field");
    Source namespaced;namespaced.Parshe(Text("using Tools;\nnamespace UI;\ngraph First {}\n"));assert(!namespaced.HasErrors());
    const auto* firstGraph=SourceModel::FindContainer(namespaced,Text("UI.First"));assert(firstGraph);
    assert(SourceModel::AddRoot(namespaced,Text("library Helpers { const int Value=5; node Run() {} }"),error));
    assert(SourceModel::FindContainer(namespaced,Text("UI.First"))==firstGraph);
    auto* helper=SourceModel::FindContainer(namespaced,Text("UI.Helpers"));assert(helper&&helper->LexicalUsings.Count()==1);
    VE_SourceReflect reflected(namespaced);assert(reflected.GetLibrary("UI.Helpers")&&reflected.GetNode("UI.Helpers.Run"));
    Source roundTrip;roundTrip.Parshe(namespaced.Generate());assert(!roundTrip.HasErrors()&&SourceModel::FindContainer(roundTrip,Text("UI.Helpers")));
    Source blocks;blocks.Parshe(Text("namespace One { graph Same {} } namespace Two { graph Same {} }"));assert(!blocks.HasErrors());
    assert(!SourceModel::FindContainer(blocks,Text("Same"))&&SourceModel::FindContainer(blocks,Text("One.Same"))&&SourceModel::FindContainer(blocks,Text("Two.Same")));
    assert(SourceModel::AddRoot(blocks,Text("namespace Three { graph Same {} }"),error));Source blockRoundTrip;blockRoundTrip.Parshe(blocks.Generate());assert(!blockRoundTrip.HasErrors()&&SourceModel::FindContainer(blockRoundTrip,Text("Three.Same")));
    puts("SOURCE_NAMESPACE_API_PASS qualified reader lookup, ambiguous bare names, stable anchors and namespace-aware additions");
}