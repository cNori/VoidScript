#include "Internal/CppBackend.h"

auto CppGenerator::Backend::EmitNativeModule(Text& output, const Text* cookedRoot) -> bool
{
    Text root = cookedRoot ? *cookedRoot : Module.ProgramEntryOwner.Length() ? Text() : Options.Graph;
    const auto* record = Container(root);
    bool receiver = record && record->Kind == IContainer::ContainerKind::Graph;
    Text type = receiver ? RecordName(root) : Text();
    output.Append("static void* ve_native_create(){try{");
    if (!Options.BorrowedNativeState && !NativeGlobalInitializers.IsEmpty())
    {
        if (cookedRoot)
            output.Append("ve_cooked_initialize();");
        else
        {
            output.Append("static bool initialized=false;if(!initialized){");
            output.Append(NativeGlobalInitializers);
            output.Append("initialized=true;}\n");
        }
    }
    if (receiver && cookedRoot)
        output.Append("return new " + type + "(vs_null_graph);");
    else if (receiver && !Options.BorrowedNativeState)
    {
        output.Append("auto* object=new " + type + "(vs_null_graph);vs_graph_storage.Prepare<typename " + type +
                      "::" + PayloadName(*record) + ">(object->__Object," + type + "::GetTypeInfo()," +
                      (Options.BorrowedNativeState ? Text("nullptr") : GraphDestroy(root)) +
                      ");VoidScriptRuntime::GraphObjectStorage::Make(object->__Object);return object;");
    }
    else
        output.Append("static int context;return &context;");
    output.Append("}catch(...){return nullptr;}}\nstatic void ve_native_release(void* context){");
    if (NeedsCallbacks && !cookedRoot)
        output.Append("vs_callbacks.Close();");
    if (receiver && !Options.BorrowedNativeState)
        output.Append("delete static_cast<" + type + "*>(context);");
    else
        output.Append("(void)context;");
    output.Append(
        "}\nstatic bool ve_native_can(const char* owner,const char* name,size_t count){if(!owner||!name)return false;\n");
    if (Options.BorrowedNativeState)
        output.Append("if(!ve_jit_bound)return false;\n");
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
    if (Options.BorrowedNativeState)
        output.Append("if(!ve_jit_bound)return false;\n");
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
    if (cookedRoot)
    {
        output.Append(
            "static const VE_NativeModule ve_descriptor={VE_NativeModule::Magic,VE_NativeModule::ABI,sizeof(VE_NativeModule),sizeof(void*),ve_native_create,ve_native_release,ve_native_can,ve_native_invoke,ve_native_state_count,ve_native_state,ve_native_memory};\n");
        return true;
    }
    output.Append(
        "}\nextern \"C\" VS_EXPORT const VE_NativeModule* VE_GetNativeModule_v2(){static const VE_NativeModule module={VE_NativeModule::Magic,VE_NativeModule::ABI,sizeof(VE_NativeModule),sizeof(void*),VoidScriptGenerated::ve_native_create,VoidScriptGenerated::ve_native_release,VoidScriptGenerated::ve_native_can,VoidScriptGenerated::ve_native_invoke,VoidScriptGenerated::ve_native_state_count,VoidScriptGenerated::ve_native_state,VoidScriptGenerated::ve_native_memory};return &module;}\nnamespace VoidScriptGenerated{\n");
    if (Options.BorrowedNativeState)
    {
        output.Append(
            "}\nextern \"C\" VS_EXPORT bool VE_BindFunctionState_v1(void* context,VE_ResolveFunctionState resolve){"
            "if(!resolve)return false;");
        if (!Options.OptimizeStorageAccess)
            output.Append("VoidScriptGenerated::vs_jit_context=context;VoidScriptGenerated::vs_jit_resolve=resolve;");
        for (const auto& container : Module.Containers)
            if (container.Kind == IContainer::ContainerKind::Library)
                for (const auto& field : container.Fields)
                {
                    const Text alias = Text("VoidScriptGenerated::ve_jit_global_") + Name(field.Name);
                    if (Options.OptimizeStorageAccess)
                    {
                        const Text local = Text("resolved_") + Name(field.Name);
                        output.Append("auto* " + local + "=static_cast<" + alias + "*>(resolve(context," +
                                      Quote(field.Name) + ",sizeof(" + alias + "),alignof(" + alias +
                                      ")));"
                                      "if(!" +
                                      local + ")return false;");
                    }
                    else
                        output.Append("if(!resolve(context," + Quote(field.Name) + ",sizeof(" + alias + "),alignof(" +
                                      alias + ")))return false;");
                }
        // Publish only after every address has passed the host's layout checks.
        // Rebinding runs at the same function-exit safe point as code replacement.
        if (Options.OptimizeStorageAccess)
            for (const auto& container : Module.Containers)
                if (container.Kind == IContainer::ContainerKind::Library)
                    for (const auto& field : container.Fields)
                        output.Append("VoidScriptGenerated::ve_jit_address_" + Name(field.Name) + "=resolved_" +
                                      Name(field.Name) + ";");
        output.Append("VoidScriptGenerated::ve_jit_bound=true;return true;}\nnamespace VoidScriptGenerated{\n");
    }
    return true;
}

// All owners share one generated translation unit and one set of globals.
auto CppGenerator::Backend::EmitCookedModule(Text& output) -> bool
{
    VEUtils::Array<Text> owners;
    for (size_t n = 0; n < Programs.Count(); ++n)
    {
        const auto& f = Programs[n];
        if (!Keep[n] || f.IsExternal || f.IsAsync || f.Owner.IsEmpty())
            continue;
        const auto* container = Container(f.Owner);
        if (!container || (container->Kind != IContainer::ContainerKind::Graph &&
                           container->Kind != IContainer::ContainerKind::Library))
            continue;
        bool exists = false;
        for (const auto& owner : owners)
            if (owner.Equals(f.Owner))
                exists = true;
        if (!exists)
            owners.Add(f.Owner);
    }
    output.Append("static void ve_cooked_initialize(){static const bool ready=[](){");
    output.Append(NativeGlobalInitializers);
    output.Append("return true;}();(void)ready;}\n");
    for (size_t i = 0; i < owners.Count(); ++i)
    {
        output.Append("namespace ve_cooked_" + Number(i) + "{\n");
        if (!EmitNativeModule(output, &owners[i]))
            return false;
        output.Append(
            "static const VoidScriptRuntime::CookedEntry entries[]={ {nullptr,VoidScriptRuntime::CookedEntry::Argument::None},\n");
        for (size_t n = 0; n < Programs.Count(); ++n)
        {
            const auto& f = Programs[n];
            if (!Keep[n] || f.IsExternal || f.IsAsync || !f.Owner.Equals(owners[i]))
                continue;
            Text argument("None");
            if (f.Parameters.Count() == 1)
            {
                const auto& p = f.Parameters[0];
                const auto kind = Resolve(p.Type).Type;
                if (p.Type.IsArray() || p.IsReference)
                    continue;
                if (p.IsOutput && kind == K::SignedInt)
                    argument = Text("Status");
                else if (!p.IsOutput && kind == K::Float)
                    argument = Text("Float");
                else if (!p.IsOutput && kind == K::Pointer)
                    argument = Text("Pointer");
                else
                    continue;
            }
            else if (f.Parameters.Count())
                continue;
            output.Append("{" + Quote(f.Name) + ",VoidScriptRuntime::CookedEntry::Argument::" + argument + "},\n");
        }
        output.Append("};}\n");
    }
    output.Append(
        "}\nnamespace VoidScriptRuntime{const CookedProgram* GetCookedPrograms(size_t& count){static const CookedProgram programs[]={ {nullptr,nullptr,nullptr,0,false},\n");
    for (size_t i = 0; i < owners.Count(); ++i)
    {
        const auto space = Text("VoidScriptGenerated::ve_cooked_") + Number(i) + "::";
        const auto* container = Container(owners[i]);
        output.Append("{" + Quote(owners[i]) + ",&" + space + "ve_descriptor," + space + "entries+1,sizeof(" + space +
                      "entries)/sizeof(CookedEntry)-1," +
                      (container->Kind == IContainer::ContainerKind::Graph ? "true" : "false") + "},\n");
    }
    output.Append(
        "};count=sizeof(programs)/sizeof(CookedProgram)-1;return programs+1;}}\nnamespace VoidScriptGenerated{\n");
    return true;
}
