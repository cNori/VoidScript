#pragma once
#include "Core/Text/SourceReader.h"
#include "Core/Text/SourceBuilder.h"
static bool ValidateTagDefinitions(const Source& source)
{
    using Text=AssemblyProgram::Text;
    auto& editable=const_cast<Source&>(source);VE_SourceReflect reflect(editable);
    auto asset=reflect.GetTag("ValidationTags.Asset"),savable=reflect.GetTag("ValidationTags.Savable"),hint=reflect.GetTag("ValidationTags.EditorHint");
    const auto* declaration=asset?dynamic_cast<TagDeclaration*>(asset.Declaration()):nullptr;
    if(!ValidationRequire(declaration&&declaration->Allows("struct")&&declaration->Allows("graph")&&!declaration->Allows("field"),"tag.allowed_targets"))return false;
    if(!ValidationRequire(asset.GetField("IsBinary").IsConst()&&asset.GetField("IsBinary").GetType().Name.Equals(Text("bool"))&&asset.GetField("metadata_header").GetType().Name.Equals(Text("Wildcard")),"tag.typed_metadata_parameters"))return false;
    if(!ValidationRequire(savable&&savable.Declaration()->Fields.Count()==0&&hint&&hint.Declaration()->Fields.Count()==2&&hint.GetField("Labels").GetType().IsArray(),"tag.shared_nested_parameter_grammar"))return false;
    SourceBuilder::Declaration builder;builder.Kind=IContainer::ContainerKind::Tag;builder.Name=Text("BuiltTag");builder.AllowedTargets.Add(Text("field"));SourceBuilder::Field field;field.Type=Text("bool");field.Name=Text("Enabled");field.IsConst=true;builder.Parameters.Add(field);
    Source built;const auto generated=builder.Generate();built.Parshe(generated);
    if(!ValidationRequire(!built.HasErrors()&&built.Generate().Equals(generated)&&VE_SourceReflect(built).GetTag("BuiltTag"),"tag.builder_roundtrip"))return false;
    puts("PASS tag definitions: shared parameters, source reflection, target metadata and builder");return true;
}
