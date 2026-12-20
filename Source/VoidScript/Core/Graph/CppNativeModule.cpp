#include "Internal/CppBackend.h"

auto CppGenerator::Backend::EmitNativeModule(Text& output) -> bool
{
    Text root = Module.ProgramEntryOwner.Length() ? Text() : Options.Graph;
    const auto* record = Container(root);
    bool receiver = record && record->Kind == IContainer::ContainerKind::Graph;
    Text type = receiver ? RecordName(root) : Text();
    output.Append("static void* ve_native_create(){try{");
    if (!NativeGlobalInitializers.IsEmpty())
    {
        output.Append("static bool initialized=false;if(!initialized){");
        output.Append(NativeGlobalInitializers);
        output.Append("initialized=true;}\n");
    }
    if (receiver)
    {
        output.Append("auto* object=new " + type + "(vs_null_graph);vs_graph_storage.Prepare<typename " + type + "::" +
                      PayloadName(*record) + ">(object->__Object," + type + "::GetTypeInfo()," + GraphDestroy(root) +
                      ");VoidScriptRuntime::GraphObjectStorage::Make(object->__Object);return object;");
    }
    else
        output.Append("static int context;return &context;");
    output.Append("}catch(...){return nullptr;}}\nstatic void ve_native_release(void* context){");
    if (NeedsCallbacks)
        output.Append("vs_callbacks.Close();");
    if (receiver)
        output.Append("delete static_cast<" + type + "*>(context);");
    else
        output.Append("(void)context;");
    output.Append(
        "}\nstatic bool ve_native_can(const char* owner,const char* name,size_t count){if(!owner||!name)return false;\n");
    for (size_t n = 0; n < Programs.Count(); ++n)
    {
        const auto& f = Programs[n];
        if (!Keep[n] || f.IsExternal || f.IsAsync || (f.ReceiverType.Length() && (!receiver || !f.Owner.Equals(root))))
            continue;
        bool supported = f.Parameters.Count() == 0;
        if (f.Parameters.Count() == 1)
        {
            const auto& p = f.Parameters[0];
            auto kind = Resolve(p.Type).Type;
            supported =
                !p.Type.IsArray() && !p.IsReference &&
                ((!p.IsOutput && (kind == K::Float || kind == K::Pointer)) || (p.IsOutput && kind == K::SignedInt));
        }
        if (!supported)
            continue;
        output.Append("if(count==" + Number(f.Parameters.Count()) + "&&VE_TypeInfo::Equal(owner," + Quote(f.Owner) +
                      ")&&VE_TypeInfo::Equal(name," + Quote(f.Name) + "))return true;\n");
    }
    output.Append(
        "return false;}\nstatic bool ve_native_invoke(void* context,const char* owner,const char* name,void* const* args,size_t count){if(!context||!ve_native_can(owner,name,count)||(count&&(!args||!args[0])))return false;try{\n");
    for (size_t n = 0; n < Programs.Count(); ++n)
    {
        const auto& f = Programs[n];
        if (!Keep[n] || f.IsExternal || f.IsAsync || (f.ReceiverType.Length() && (!receiver || !f.Owner.Equals(root))))
            continue;
        bool supported = f.Parameters.Count() == 0;
        if (f.Parameters.Count() == 1)
        {
            const auto& p = f.Parameters[0];
            auto kind = Resolve(p.Type).Type;
            supported =
                !p.Type.IsArray() && !p.IsReference &&
                ((!p.IsOutput && (kind == K::Float || kind == K::Pointer)) || (p.IsOutput && kind == K::SignedInt));
        }
        if (!supported)
            continue;
        output.Append("if(count==" + Number(f.Parameters.Count()) + "&&VE_TypeInfo::Equal(owner," + Quote(f.Owner) +
                      ")&&VE_TypeInfo::Equal(name," + Quote(f.Name) + ")){");
        if (f.ReceiverType.Length())
            output.Append("static_cast<" + type + "*>(context)->" + MemberNames[n]);
        else
            output.Append(Names[n]);
        output.Append("(");
        if (f.Parameters.Count())
            output.Append(f.Parameters[0].IsOutput                           ? "*static_cast<int32_t*>(args[0])"
                          : Resolve(f.Parameters[0].Type).Type == K::Pointer ? "*static_cast<void**>(args[0])"
                                                                             : "*static_cast<float*>(args[0])");
        output.Append(");return true;}\n");
    }
    output.Append("return false;}catch(...){return false;}}\nstatic size_t ve_native_state_count(void*){return ");
    size_t globals = 0;
    for (const auto& data : Module.Containers)
        if (data.Kind == IContainer::ContainerKind::Library && NativeName(data.Declaration).IsEmpty())
            globals += data.Fields.Count();
    output.Append(Number(globals));
    if (receiver)
        output.Append("+" + type + "::GetTypeInfo().Fields.Count");
    output.Append(
        ";}\nstatic bool ve_native_state(void* context,size_t index,VE_NativeState* out){if(!context||!out)return false;\n");
    size_t index = 0;
    for (const auto& data : Module.Containers)
        if (data.Kind == IContainer::ContainerKind::Library && NativeName(data.Declaration).IsEmpty())
            for (const auto& field : data.Fields)
            {
                output.Append(
                    "if(index==" + Number(index++) + "){out->Name=" + Quote(field.Name) +
                    ";out->Address=const_cast<void*>(static_cast<const void*>(&" + Name(field.Name) +
                    "));out->Size=sizeof(" + Name(field.Name) +
                    ");out->ReadOnly=" + (field.IsReadOnly ? "true" : "false") +
                    ";for(const auto* type:vs_reflection.Types)if(type&&type->Type==VE_TypeInfo::Kind::Library&&VE_TypeInfo::Equal(type->Name," +
                    Quote(data.Name) + ")){const auto* f=type->FindField(" +
                    Quote(field.Declaration ? field.Declaration->Name : field.Name) +
                    ");if(f)out->Type=f->Value.Type;}return out->Type!=nullptr;}\n");
            }
    if (receiver)
        output.Append(
            "index-=" + Number(globals) + ";const auto& type=" + type +
            "::GetTypeInfo();if(index<type.Fields.Count){const auto& f=type.Fields[index];if(!f.HasOffset||!f.Value.Type)return false;auto* object=static_cast<" +
            type +
            "*>(context);out->Name=f.Name;out->Type=f.Value.Type;out->Size=f.Value.Type->Size;out->ReadOnly=(f.Value.Qualifiers&VE_TypeInfo::Const)!=0;out->Address=reinterpret_cast<unsigned char*>(vs_graph_get(*object))+f.Offset;return true;}\n");
    output.Append("return false;}\nstatic void ve_native_memory(void* heap){");
    if (NeedsMemory)
        output.Append("vs_bind_memory_heap(static_cast<VoidScriptRuntime::MemoryHeap*>(heap));");
    else
        output.Append("(void)heap;");
    output.Append("}\n");
    output.Append(
        "}\nextern \"C\" VS_EXPORT const VE_NativeModule* VE_GetNativeModule_v2(){static const VE_NativeModule module={VE_NativeModule::Magic,2,sizeof(VE_NativeModule),sizeof(void*),VoidScriptGenerated::ve_native_create,VoidScriptGenerated::ve_native_release,VoidScriptGenerated::ve_native_can,VoidScriptGenerated::ve_native_invoke,VoidScriptGenerated::ve_native_state_count,VoidScriptGenerated::ve_native_state,VoidScriptGenerated::ve_native_memory};return &module;}\nnamespace VoidScriptGenerated{\n");
    return true;
}
