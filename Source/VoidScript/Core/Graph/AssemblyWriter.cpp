#include "Internal/LoweringSupport.h"
using namespace VoidScriptLoweringDetail;

#include "../Runtime/TypeRegistry.h"

AssemblyProgram::Text AssemblyProgram::GenerateStructured(bool includeData) const
{
    if (IsDeferred)
    {
        Text error("Function body has not been compiled yet."); Diagnostic::Write(error); return {};
    }
    auto storage = AssemblyValidator::ValidateFinalStorage(*this);
    if (!storage.Success)
    {
        Diagnostic::Write(storage.Failure.Message);
        return {};
    }
    Text result;
    if (includeData)
    {
        for (const auto& field : Fields)
            if (field.IsGlobal)
                AppendGlobalField(result, field);
        if (ReceiverType.Length())
        {
            result.Append("struct ");
            result.Append(CName(Owner).CStr());
            result.Append("Data\n{\n");
            for (const auto& field : Fields)
                if (!field.IsGlobal)
                {
                    result.Append("    ");
                    if (field.IsReadOnly && !field.Type.IsLiteralType)
                        result.Append("const ");
                    result.Append(TypeName(field.Type).CStr());
                    result.Append(" ");
                    result.Append(field.Name.CStr());
                    result.Append(";\n");
                }
            result.Append("};\n\n");
        }
        else if (Fields.Count())
            result.Append("\n");
    }
    for (const auto& attribute : Attributes)
    {
        for (const auto& token : attribute.Tokens)
            result.Append(token.text.CStr());
        result.Append("\n");
    }
    if (IsExported)
        result.Append("[Export] ");
    if (IsExternal)
        result.Append("event ");
    else
        result.Append("asm ");
    if (Owner.Length())
    {
        result.Append(CName(Owner).CStr());
        result.Append("_");
    }
    result.Append(CName(Name).CStr());
    if (SpecializationKey.Length())
    {
        result.Append("__");
        result.Append(CName(SpecializationKey).CStr());
    }
    result.Append("(");
    bool comma = false;
    if (ReceiverType.Length())
    {
        result.Append("in ");
        result.Append(CName(Owner).CStr());
        result.Append("& this");
        comma = true;
    }
    for (const auto& parameter : Parameters)
    {
        if (comma)
            result.Append(", ");
        comma = true;
        for (const auto& attribute : parameter.Attributes)
            for (const auto& token : attribute.Tokens)
                result.Append(token.text.CStr());
        result.Append(parameter.IsOutput ? "out " : "in ");
        if (parameter.IsReadOnly && !parameter.Type.IsLiteralType)
            result.Append("const ");
        result.Append(TypeName(parameter.Type).CStr());
        if (parameter.IsReference)
            result.Append("&");
        result.Append(" ");
        result.Append(parameter.Name.CStr());
        if (parameter.HasDefault)
        {
            result.Append(" = ");
            result.Append(parameter.Default.CStr());
        }
    }
    result.Append(")");
    if (Declaration && Declaration->IsPure)
        result.Append(" pure");
    if (IsAsync)
        result.Append(" async");
    if (Target.Length())
    {
        result.Append(" ");
        result.Append(Target.CStr());
    }
    if (IsExternal)
    {
        result.Append(";\n");
        return result;
    }
    result.Append("\n{\n");
    size_t referenceIndex = 0;
    for (size_t index = 0; index < Code.Count(); ++index)
    {
        auto display = Code[index];
        while (referenceIndex < Operands.Count() && Operands[referenceIndex].Instruction < index)
            ++referenceIndex;
        while (referenceIndex < Operands.Count() && Operands[referenceIndex].Instruction == index)
        {
            const auto& reference = Operands[referenceIndex++];
            if (reference.Kind == StorageKind::Parameter && reference.Index < Parameters.Count())
                display.Paramiters[reference.Argument].ParamiterText = Parameters[reference.Index].Name;
            else if (reference.Kind == StorageKind::LibraryField && reference.Index < Fields.Count())
            {
                auto& operand = display.Paramiters[reference.Argument].ParamiterText;
                operand = Fields[reference.Index].IsGlobal
                              ? Fields[reference.Index].Name
                              : AssemblyProgram::GlobalName(Owner, Fields[reference.Index].Name);
            }
        }
        for (auto& parameter : display.Paramiters)
            for (const auto& slot : Slots)
                if (slot.IsInput || slot.IsOutput)
                    if (parameter.ParamiterText.Length() > slot.Name.Length() &&
                        parameter.ParamiterText.Substring(0,slot.Name.Length()).Equals(slot.Name) &&
                        (parameter.ParamiterText[slot.Name.Length()] == '.' || parameter.ParamiterText[slot.Name.Length()] == '['))
                        for (const auto& formal : Parameters)
                            if (formal.Name.Equals(slot.SourceName))
                            {
                                Text named = formal.Name;
                                named.Append(parameter.ParamiterText.Substring(slot.Name.Length()));
                                parameter.ParamiterText = static_cast<Text&&>(named);
                                break;
                            }
        for (auto& parameter : display.Paramiters)
            for (const auto& callback : Callbacks)
                if (parameter.ParamiterText.Equals(callback.Symbol))
                {
                    parameter.ParamiterText = callback.Receiver.Length() ? callback.Receiver : callback.Owner;
                    parameter.ParamiterText.Append(".");
                    parameter.ParamiterText.Append(callback.Name);
                }
        if (display.Kind != AssemblyInstruction::Label)
            result.Append("    ");
        result.Append(display.Generate().CStr());
        result.Append("\n");
    }
    result.Append("}\n");
    return result;
}
AssemblyProgram::Text NodeLowerer::Module::Generate() const
{
    for (const auto& function : Functions)
        if (function.IsDeferred)
        {
            AssemblyProgram::Text error("Compile deferred function bodies before exporting VASM.");
            Diagnostic::Write(error); return {};
        }
    Text output;
    if (!Success)
        return output;
    for (const auto& function : Functions)
    {
        auto storage = AssemblyValidator::ValidateFinalStorage(function);
        if (!storage.Success)
        {
            Diagnostic::Write(storage.Failure.Message);
            return {};
        }
    }
    Source layoutSource;
    layoutSource.Anchors = SourceOwners;
    VoidScriptRuntime::RuntimeTypeRegistry layouts(*this, layoutSource);
    output.Append(VoidScriptRuntime::RuntimeTypeRegistry::CoreDeclarations());
    if (ProgramEntryOwner.Length())
    {
        output.Append("// Program entry: ");
        output.Append(ProgramEntryOwner.CStr());
        output.Append(".main(out int errorcode)\n");
    }
    else
        output.Append("// Library module; no automatic program entry.\n");
    for (const auto& data : Containers)
    {
        if (data.Kind == IContainer::ContainerKind::Enum || data.Kind == IContainer::ContainerKind::Interface)
        {
            output.Append(data.Declaration->Generate().CStr());
            output.Append("\n");
            continue;
        }
        if (data.Kind == IContainer::ContainerKind::Library)
        {
            for (const auto& field : data.Fields)
                AppendGlobalField(output, field);
            if (data.Fields.Count())
                output.Append("\n");
            continue;
        }
        if (data.Declaration && data.Declaration->NativeLayout.NativeSymbol)
        {
            output.Append("// native C++ record; size ");
            output.Append(NumberName("", data.Declaration->NativeLayout.NativeSize).CStr());
            output.Append(", alignment ");
            output.Append(NumberName("", data.Declaration->NativeLayout.NativeAlignment).CStr());
            output.Append("\nstruct ");
            output.Append(CName(data.Name).CStr());
            output.Append("; // storage defined by native reflection\n\n");
            continue;
        }
        const auto* runtimeType = layouts.Find(data.Name.CStr());
        if (runtimeType && (runtimeType->Flags & VE_TypeInfo::LayoutKnown))
            output.Append(VoidScriptRuntime::RuntimeTypeRegistry::LayoutAttribute(
                data.Kind == IContainer::ContainerKind::Graph ? "payload" : "struct",
                data.Kind == IContainer::ContainerKind::Graph ? runtimeType->PayloadSize : runtimeType->Size,
                data.Kind == IContainer::ContainerKind::Graph ? runtimeType->PayloadAlignment
                                                              : runtimeType->Alignment));
        output.Append("// source container: ");
        for (size_t i = 0; i < data.Header.Length(); ++i)
        {
            const char ch = data.Header[i] == '\n' || data.Header[i] == '\r' ? ' ' : data.Header[i];
            output.Append(&ch, 1);
        }
        output.Append("\nstruct ");
        output.Append(CName(data.Name).CStr());
        if (data.Kind != IContainer::ContainerKind::Struct)
            output.Append("Data");
        for (size_t i = 0; data.Kind != IContainer::ContainerKind::Struct && i < data.Bases.Count(); ++i)
        {
            output.Append(i ? ", " : " : ");
            const auto& base = data.Bases[i];
            output.Append(base.Name.CStr());
            for (const auto& candidate : Containers)
                if (candidate.Name.Equals(base.Name) && candidate.Kind == IContainer::ContainerKind::Graph)
                    output.Append("Data");
        }
        output.Append("\n{\n");
        for (const auto& field : data.Fields)
        {
            // Field source retains initializers, access/attributes and array shape.
            if (field.Declaration && field.Declaration->HasExplicitAccessibility)
            {
                const char* access =
                    field.Declaration->Accessibility == VariableDeclaration::Access::Public      ? "public"
                    : field.Declaration->Accessibility == VariableDeclaration::Access::Private   ? "private"
                    : field.Declaration->Accessibility == VariableDeclaration::Access::Protected ? "protected"
                                                                                                 : "internal";
                output.Append(access);
                output.Append(":\n");
            }
            output.Append("    ");
            output.Append(layouts.FieldAttribute(
                runtimeType, field.Declaration ? field.Declaration->Name.CStr() : field.Name.CStr()));
            if (field.Declaration)
                output.Append(field.Declaration->Generate().CStr());
            else
            {
                output.Append(TypeName(field.Type).CStr());
                output.Append(" ");
                output.Append(field.Name.CStr());
                output.Append("; // implicit literal storage");
            }
            output.Append("\n");
        }
        output.Append("};\n");
        if (data.Kind == IContainer::ContainerKind::Graph)
        {
            Text payload = CName(data.Name);
            payload.Append("Data");
            output.Append(layouts.GraphDeclarations(CName(data.Name), payload, runtimeType));
        }
        output.Append("\n");
    }
    for (const auto& event : Events)
    {
        output.Append("// function-pointer declaration; owner: ");
        output.Append(event.Owner.CStr());
        output.Append("\n");
        output.Append(event.Declaration->Generate().CStr());
        output.Append("\n");
    }
    for (const auto& function : Functions)
    {
        output.Append(function.GenerateStructured(false).CStr());
        output.Append("\n");
    }
    return output;
}
