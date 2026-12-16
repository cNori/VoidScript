// Native event targets use a checked thunk with a borrowed graph receiver.
    Text ReflectInvoker(size_t index)
    {
        const auto& f=Programs[index];if(GraphLifecycle(f)||f.IsAsync||(f.CompilerValueOperation==unsigned(IContainer::ValueOperation::Equals)&&f.Name.Equals(Text("Equles"))))return Text("nullptr");
        Text name("vs_event_target_");name.Append(Number(index));
        Text thunk("static bool ");thunk.Append(name);thunk.Append("(void* context,void* const* args,size_t count)\n{\n");
        size_t count=0;for(const auto& p:f.Parameters)if(!(Exec(p.Type)&&!p.IsOutput))++count;
        thunk.Append("    if(count!=");thunk.Append(Number(count));thunk.Append(" || (count&&!args))return false;\n    for(size_t n=0;n<count;++n)if(!args[n])return false;\n");
        if(f.ReceiverType.Length())
        {
            thunk.Append("    auto* nativeReceiver=static_cast<const VE_NativeReceiver*>(context);\n    if(!nativeReceiver || !nativeReceiver->Type || nativeReceiver->Type->Id!=");thunk.Append(RecordName(f.Owner));thunk.Append("::GetTypeInfo().Id)return false;\n    ");thunk.Append(RecordName(f.Owner));thunk.Append(" receiver(vs_null_graph);\n    receiver.__Object.__Data.__Sharded=static_cast<decltype(receiver.__Object.__Data.__Sharded)>(nativeReceiver->Data);\n    struct Borrow { ");thunk.Append(RecordName(f.Owner));thunk.Append("& Object;~Borrow(){Object.__Object.__Data.__Sharded=nullptr;} } borrow{receiver};\n    if(!VoidScriptRuntime::GraphObjectStorage::Valid(receiver.__Object))return false;\n    receiver.");thunk.Append(MemberNames[index]);
        }
        else{thunk.Append("    (void)context;\n    ");thunk.Append(Names[index]);}
        thunk.Append("(");size_t argument=0;
        for(const auto& p:f.Parameters)
        {
            if(Exec(p.Type)&&!p.IsOutput)continue;if(argument)thunk.Append(",");thunk.Append("*static_cast<");
            if(Exec(p.Type))thunk.Append("void(**)()");else{thunk.Append(QualifiedType(p.Type,p.IsReadOnly));thunk.Append("*");}
            thunk.Append(">(args[");thunk.Append(Number(argument++));thunk.Append("])");
        }
        thunk.Append(");\n    return true;\n}\n");ReflectionStorage.Append(thunk);return name;
    }
