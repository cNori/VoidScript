// Included inside NodeLowerer::Builder. Source scopes are compiled in continuation
// form; no callback opcode, indirect label selection, or execution stack is added.
    struct FlowSyntax
    {
        enum Kind { Scope,Call,Goto,Return,Entry,Local } Type=Scope;
        Text Name,Expression;
        VEUtils::Array<size_t> Children;
        size_t Line=0,Column=0; const NodeDeclaration* SourceNode=nullptr;
    };
    struct FlowExec
    {
        enum Kind { Input,Output,Signal } Type=Signal;
        Text Name,Pin,Label,Shape;
        bool Boundary=false;
        size_t Instance=SIZE_MAX;
    };
    struct FlowPure { Text Name,Expression; bool Evaluating=false; ErrorPosition Position; };
    struct FlowEnvironment
    {
        VEUtils::Array<Binding> Values;
        VEUtils::Array<FlowExec> Execs;
        VEUtils::Array<FlowPure> Pure;
        const NodeDeclaration* Scope=nullptr;
        VEUtils::Array<const NodeDeclaration*> Expansions;
        Text Return;
    };
    struct FlowPlacement
    {
        size_t Syntax=0,Environment=0;
        const NodeDeclaration* Declaration=nullptr;
        const NodeDeclaration* Original=nullptr;
        Text Name,After,RestAfter;
        size_t Rest=SIZE_MAX;bool RestScheduled=false;
        VEUtils::Array<Text> Arguments;
        VEUtils::Array<Argument> Values;
        size_t MacroEnvironment=SIZE_MAX,MacroSyntax=SIZE_MAX;
    };
    struct FlowTask
    {
        enum Kind { Invoke,Callback,Block } Type=Block;
        size_t Instance=SIZE_MAX,Environment=0,Syntax=SIZE_MAX;
        Text Pin,Label,After;
    };
    VEUtils::Array<FlowSyntax> _flowSyntax;
    const NodeDeclaration* _flowParseNode=nullptr;
    VEUtils::Array<FlowEnvironment> _flowEnvironments;
    VEUtils::Array<FlowPlacement> _flowPlacements;
    VEUtils::Array<FlowTask> _flowTasks;
    size_t _flowSerial=0,_flowActive=SIZE_MAX;
    Text FlowFresh() { return NumberName("__vs_flow_",_flowSerial++); }
    static bool FlowIsExec(const TypeInfo& type) { return type.Name.Equals(Text("exec")); }
    void FlowActivate(size_t environment)
    { _bindings=_flowEnvironments[environment].Values;_sourceRoot=_flowEnvironments[environment].Scope;_flowActive=environment; }
    void FlowSave(size_t environment) { _flowEnvironments[environment].Values=_bindings; }
    size_t FlowClone(size_t environment)
    {auto copy=_flowEnvironments[environment];const auto index=_flowEnvironments.Count();_flowEnvironments.Add(copy);return index;}
    void FlowValue(size_t environment,const Binding& value)
    {
        for(auto& old:_flowEnvironments[environment].Values)if(old.Name.Equals(value.Name)){old=value;return;}
        _flowEnvironments[environment].Values.Add(value);
    }
    void FlowExecValue(size_t environment,const FlowExec& value)
    {
        for(auto& old:_flowEnvironments[environment].Execs)if(old.Name.Equals(value.Name)){old=value;return;}
        _flowEnvironments[environment].Execs.Add(value);
    }
    void FlowJump(const Text& target,const AssemblyProgram::Origin& origin)
    {Text line("jump ");line.Append(target.CStr());line.Append(";");Emit(line.CStr(),origin);}
    size_t FlowParseScope(const decltype(Tokenizer::Tokenize(Text()))& tokens,size_t& cursor)
    {
        const size_t root=_flowSyntax.Count();_flowSyntax.Add(FlowSyntax{});
        while(cursor<tokens.Count() && !tokens[cursor].text.Equals(Text("}")))
        {
            if(tokens[cursor].text.Equals(Text(";"))){++cursor;continue;}
            if(tokens[cursor].text.Equals(Text("[")))
            {int depth=1;++cursor;while(cursor<tokens.Count() && depth){if(tokens[cursor].text.Equals(Text("[")))++depth;else if(tokens[cursor].text.Equals(Text("]")))--depth;++cursor;}continue;}
            FlowSyntax item;item.Line=size_t(tokens[cursor].line)+1;item.Column=size_t(tokens[cursor].col)+1;item.SourceNode=_flowParseNode;_cursorPosition={item.SourceNode,item.Line,item.Column};
            if(tokens[cursor].text.Equals(Text("local")))
            {
                item.Type=FlowSyntax::Local;int depth=0;
                do {const auto& t=tokens[cursor++].text;item.Expression.Append(t.CStr());item.Expression.Append(" ");if(t.Equals(Text("{")))++depth;else if(t.Equals(Text("}")))--depth;}
                while(cursor<tokens.Count() && (depth || !item.Expression.Length() || !tokens[cursor-1].text.Equals(Text("}"))));
            }
            else if(tokens[cursor].text.Equals(Text("return")) || tokens[cursor].text.Equals(Text("goto")))
            {
                item.Type=tokens[cursor++].text.Equals(Text("return")) ? FlowSyntax::Return : FlowSyntax::Goto;
                while(cursor<tokens.Count() && !tokens[cursor].text.Equals(Text(";")))item.Expression.Append(tokens[cursor++].text.CStr());
                if(cursor==tokens.Count()){Fail("Expected ';' after flow transfer.");return SIZE_MAX;}++cursor;
                if(item.Type==FlowSyntax::Return && item.Expression.Length()){Fail("Return values must be wired to output pins.");return SIZE_MAX;}
            }
            else
            {
                size_t colon=cursor;while(colon<tokens.Count() && !tokens[colon].text.Equals(Text(":")) && !tokens[colon].text.Equals(Text("(")) && !tokens[colon].text.Equals(Text("=")) && !tokens[colon].text.Equals(Text(";")))++colon;
                if(colon<tokens.Count() && tokens[colon].text.Equals(Text(":")))
                {
                    item.Type=FlowSyntax::Entry;
                    while(cursor<colon)
                    {
                        if(tokens[cursor].kind==Tokenizer::Token::Number && cursor>0 && !tokens[cursor-1].text.Equals(Text("[")))
                        {item.Name.Append("[");item.Name.Append(tokens[cursor++].text.CStr());item.Name.Append("]");}
                        else item.Name.Append(tokens[cursor++].text.CStr());
                    }
                    ++cursor;
                    if(cursor>=tokens.Count() || !tokens[cursor++].text.Equals(Text("{"))){Fail("Flow entry needs its source scope: ",item.Name);return SIZE_MAX;}
                    const auto nested=FlowParseScope(tokens,cursor);if(nested==SIZE_MAX)return SIZE_MAX;item.Children.Add(nested);
                }
                else
                {
                    item.Type=FlowSyntax::Call;
                    if(tokens[cursor].text.Equals(Text("node")))
                    {if(cursor+2>=tokens.Count() || !tokens[cursor+2].text.Equals(Text("="))){Fail("Expected node name = call(...).");return SIZE_MAX;}item.Name=tokens[cursor+1].text;cursor+=3;}
                    if(cursor<tokens.Count()){item.Line=size_t(tokens[cursor].line)+1;item.Column=size_t(tokens[cursor].col)+1;_cursorPosition={item.SourceNode,item.Line,item.Column};}
                    int round=0,square=0;
                    while(cursor<tokens.Count())
                    {
                        const auto& t=tokens[cursor].text;
                        if(!round && !square && (t.Equals(Text("{")) || t.Equals(Text(";")) || t.Equals(Text("}"))))break;
                        if(t.Equals(Text("(")))++round;else if(t.Equals(Text(")")))--round;
                        if(t.Equals(Text("[")))++square;else if(t.Equals(Text("]")))--square;
                        item.Expression.Append(t.CStr());++cursor;
                    }
                    if(cursor<tokens.Count() && tokens[cursor].text.Equals(Text("{")))
                    {++cursor;const auto callbacks=FlowParseScope(tokens,cursor);if(callbacks==SIZE_MAX)return SIZE_MAX;item.Children.Add(callbacks);}
                    else if(cursor<tokens.Count() && tokens[cursor].text.Equals(Text(";")))++cursor;
                    else {Fail("Expected ';' or callback scope after call: ",item.Expression);return SIZE_MAX;}
                }
            }
            const auto index=_flowSyntax.Count();_flowSyntax.Add(item);_flowSyntax[root].Children.Add(index);
        }
        if(cursor<tokens.Count())++cursor;
        return root;
    }
    size_t FlowParse(const NodeDeclaration& declaration)
    {
        decltype(Tokenizer::Tokenize(Text())) tokens;
        const auto* previousParse=_flowParseNode;_flowParseNode=&declaration;
        struct RestoreParse {const NodeDeclaration*& Value;const NodeDeclaration* Previous;~RestoreParse(){Value=Previous;}} restoreParse{_flowParseNode,previousParse};
        for(const auto& token:Tokenizer::Tokenize(declaration.Generate()))if(!token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile)tokens.Add(token);
        size_t cursor=0;int round=0,square=0;
        while(cursor<tokens.Count())
        {const auto& t=tokens[cursor++].text;if(t.Equals(Text("[")))++square;else if(t.Equals(Text("]")))--square;else if(!square && t.Equals(Text("(")))++round;else if(!square && t.Equals(Text(")")))--round;else if(!round && !square && t.Equals(Text("{"))){const auto body=FlowParseScope(tokens,cursor);if(body==SIZE_MAX||!FlowValidateEntries(body,declaration)||!FlowValidateAccess(body,declaration))return SIZE_MAX;return body;}}
        Fail("Source declaration has no body: ",declaration.Name);return SIZE_MAX;
    }
    bool FlowSplit(const Text& expression,Text& name,VEUtils::Array<Text>& arguments)
    {
        const auto tokens=Tokenizer::Tokenize(expression);size_t i=0;
        while(i<tokens.Count() && !tokens[i].text.Equals(Text("("))){if(!tokens[i].IsTrivia())name.Append(tokens[i].text.CStr());++i;}
        if(!name.Length() || i==tokens.Count())return Fail("Expected a source call: ",expression);
        ++i;int depth=0;Text value;
        for(;i<tokens.Count();++i)
        {const auto& token=tokens[i];if(token.IsTrivia())continue;const auto& t=token.text;
            if(!depth && (t.Equals(Text(",")) || t.Equals(Text(")")))){if(value.Length())arguments.Add(value);else if(t.Equals(Text(",")))return Fail("Missing argument in ",name);value.Clear();if(t.Equals(Text(")")))return true;continue;}
            if(t.Equals(Text("(")) || t.Equals(Text("[")))++depth;else if(t.Equals(Text(")")) || t.Equals(Text("]")))--depth;value.Append(t.CStr());}
        return Fail("Unclosed source call: ",name);
    }
    // Exec names are resolved from pins, never from a suffix or a partial match.
    bool FlowPinMatch(const Text& name,const Text& shape,const Text& target,Text& pin)
    {
        if(target.Equals(name))
        {if(shape.Length())return Fail("Exec array requires an element index: ",target);pin=name;return true;}
        Text prefix=name;prefix.Append("[");
        if(target.Length()<=prefix.Length()||!target.Substring(0,prefix.Length()).Equals(prefix))return false;
        if(!shape.Length())return Fail("Scalar exec pin cannot be indexed: ",target);
        if(target[target.Length()-1]!=']')return Fail("Invalid exec array index: ",target);
        size_t index=0;
        for(size_t n=prefix.Length();n+1<target.Length();++n)
        {if(!VEUtils::IsDigit(target[n])||index>(SIZE_MAX-size_t(target[n]-'0'))/10)return Fail("Invalid exec array index: ",target);index=index*10+size_t(target[n]-'0');}
        if(target.Length()==prefix.Length()+1)return Fail("Exec array index is empty: ",target);
        size_t count=0;if(shape.Length()<3)return Fail("Exec array extent must be specialized: ",name);
        for(size_t n=1;n+1<shape.Length();++n)
        {if(!VEUtils::IsDigit(shape[n])||count>(SIZE_MAX-size_t(shape[n]-'0'))/10)return Fail("Exec array extent must be specialized: ",name);count=count*10+size_t(shape[n]-'0');}
        if(index>=count)return Fail("Exec array index is out of bounds: ",target);
        pin=target;return true;
    }
    bool FlowFindExec(size_t environment,const Text& target,FlowExec& result)
    {
        for(const auto& item:_flowEnvironments[environment].Execs)
        {
            Text pin;if(FlowPinMatch(item.Name,item.Shape,target,pin))
            {result=item;result.Pin.Append(target.Substring(item.Name.Length()));return true;}
            if(_error.Length())return false;
        }
        return false;
    }
    bool FlowExecSource(size_t environment,const Text& expression)
    {
        FlowExec pin;if(!FlowFindExec(environment,expression,pin))return _error.Length()?false:Fail("Unknown exec source: ",expression);
        if((pin.Boundary&&pin.Type!=FlowExec::Input)||(!pin.Boundary&&pin.Type!=FlowExec::Output))
            return Fail("Exec source must be a containing input or a node output: ",expression);
        return true;
    }
    bool FlowValidateEntries(size_t syntax,const NodeDeclaration& declaration)
    {
        VEUtils::Array<Text> used;
        for(auto index:_flowSyntax[syntax].Children)
        {
            const auto& item=_flowSyntax[index];if(item.Type!=FlowSyntax::Entry)continue;
            _cursorPosition={item.SourceNode,item.Line,item.Column};
            for(const auto& old:used)if(old.Equals(item.Name))return Fail("Duplicate exec input entry: ",item.Name);used.Add(item.Name);
            bool found=false;
            for(size_t n=0;n<declaration.Pins.Count();++n)
            {
                const auto* pin=declaration.GetPin(n);if(pin->Flow!=VariableDeclaration::Direction::In||!FlowIsExec(pin->DeclaredType))continue;
                Text selected;if(FlowPinMatch(pin->Name,pin->DeclaredType.ArrayShape,item.Name,selected)){found=true;break;}if(_error.Length())return false;
            }
            if(!found)return Fail("Entry does not name a declared exec input: ",item.Name);
        }
        return true;
    }
    const NodeDeclaration* FlowControl(size_t syntax,size_t environment)
    {
        Text name;VEUtils::Array<Text> arguments;if(!FlowSplit(_flowSyntax[syntax].Expression,name,arguments))return nullptr;
        const auto named=FunctionLookup(*_symbols,_flowEnvironments[environment].Scope).Collect(name.CStr());
        const NodeDeclaration* result=nullptr;
        for(const auto& candidate:named)
            if(candidate.GetNode()->GetExecutionKind()==NodeDeclaration::ExecutionKind::Explicit)
            {if(result){Fail("Resolve overloaded explicit flow before binding: ",name);return nullptr;}result=candidate.GetNode();}
        if(!result&&_flowSyntax[syntax].Name.Length()&&named.Count()==1&&named[0].GetNode()->NeedsImplicitExecutionPins())result=named[0].GetNode();
        return result;
    }
    size_t FlowCallbackSyntax(size_t placement,const Text& pin) const
    {
        const auto& syntax=_flowSyntax[_flowPlacements[placement].Syntax];
        if(!syntax.Children.Count())return SIZE_MAX;
        for(auto index:_flowSyntax[syntax.Children[0]].Children)
            if(_flowSyntax[index].Name.Equals(pin))return _flowSyntax[index].Children[0];
        return SIZE_MAX;
    }
    #include "FlowAccessValidation.inc"
    bool FlowRegister(size_t syntax,size_t environment,const Text& after)
    {
        for(size_t i=0;i<_flowPlacements.Count();++i)if(_flowPlacements[i].Syntax==syntax && _flowPlacements[i].Environment==environment)return true;
        const auto* declaration=FlowControl(syntax,environment);if(_error.Length())return false;if(!declaration)return true;
        FlowPlacement placement;placement.Syntax=syntax;placement.Environment=environment;placement.Declaration=declaration;placement.Original=declaration;placement.After=after;
        placement.Name=_flowSyntax[syntax].Name.Length() ? _flowSyntax[syntax].Name : FlowFresh();
        Text name;if(!FlowSplit(_flowSyntax[syntax].Expression,name,placement.Arguments))return false;
        // Callback array extents are known before ASM preprocessing. Sparse
        // connections still reserve every element through the highest index.
        FunctionLookup::ArrayBindings counts;
        for(size_t p=0;p<declaration->Pins.Count();++p)
        {
            const auto* pin=declaration->GetPin(p);if(!FlowIsExec(pin->DeclaredType) || !pin->DeclaredType.IsArray())continue;
            size_t extent=0;
            if(_flowSyntax[syntax].Children.Count())for(auto callback:_flowSyntax[_flowSyntax[syntax].Children[0]].Children)
            {
                const auto& label=_flowSyntax[callback].Name;Text prefix=pin->Name;prefix.Append("[");
                if(label.Length()>prefix.Length()+1 && label.Substring(0,prefix.Length()).Equals(prefix) && label[label.Length()-1]==']')
                {size_t index=0;for(size_t n=prefix.Length();n+1<label.Length();++n){if(!VEUtils::IsDigit(label[n]) || index>(SIZE_MAX-size_t(label[n]-'0'))/10)return Fail("Invalid callback array index: ",label);index=index*10+size_t(label[n]-'0');}if(index==SIZE_MAX)return Fail("Callback extent overflow.");if(index+1>extent)extent=index+1;}
            }
            auto shape=pin->DeclaredType.ArrayShape;
            if(shape.Length()>2 && (VEUtils::IsLetter(shape[1]) || shape[1]=='_'))
            {FunctionLookup::ArrayBinding binding;binding.Name=shape.Substring(1,shape.Length()-2);binding.Count=extent;bool known=false;for(const auto& old:counts)if(old.Name.Equals(binding.Name)){if(old.Count!=extent)return Fail("Conflicting shared exec array extent: ",binding.Name);known=true;}if(!known)counts.Add(binding);}
        }
        if(counts.Count())
        {Text error;const auto generated=FunctionLookup::SpecializeArrays(*declaration,counts,error);if(!generated)return Fail("Cannot specialize exec array: ",error);_program.DeclarationOwners.Add(generated);placement.Declaration=static_cast<NodeDeclaration*>(generated.Get());}
        const auto id=_flowPlacements.Count();_flowPlacements.Add(placement);
        if(placement.Declaration->NeedsImplicitExecutionPins())
        {
            FlowExec input;input.Name=placement.Name;input.Name.Append(".exec");input.Pin=Text("exec");input.Instance=id;input.Type=FlowExec::Input;FlowExecValue(environment,input);
            FlowExec output;output.Name=placement.Name;output.Name.Append(".then");output.Pin=Text("then");output.Instance=id;output.Type=FlowExec::Output;FlowExecValue(environment,output);
        }
        else for(size_t p=0;p<placement.Declaration->Pins.Count();++p)
        {
            const auto* pin=placement.Declaration->GetPin(p);Text display=placement.Name;display.Append(".");display.Append(pin->Name.CStr());
            if(FlowIsExec(pin->DeclaredType))
            {FlowExec exec;exec.Type=pin->Flow==VariableDeclaration::Direction::In ? FlowExec::Input : FlowExec::Output;exec.Name=display;exec.Pin=pin->Name;exec.Shape=pin->DeclaredType.ArrayShape;exec.Instance=id;FlowExecValue(environment,exec);}
            else if(pin->Flow==VariableDeclaration::Direction::Out)
            {Binding binding;binding.Name=display;binding.Type=FunctionLookup(*_symbols,declaration).ResolveType(pin->DeclaredType);binding.Operand=Slot(*pin,display,false,false,declaration);binding.Writable=false;FlowValue(environment,binding);
                Argument value;value.Name=pin->Name;value.Operand=binding.Operand;value.Output=true;_flowPlacements[id].Values.Add(value);}
        }
        if(_flowSyntax[syntax].Children.Count())
        {
            VEUtils::Array<Text> used;
            for(auto callback:_flowSyntax[_flowSyntax[syntax].Children[0]].Children)
            {
                if(_flowSyntax[callback].Type!=FlowSyntax::Entry)return Fail("Expected named output callback.");
                const auto& callbackSyntax=_flowSyntax[callback];_cursorPosition={callbackSyntax.SourceNode,callbackSyntax.Line,callbackSyntax.Column};
                const auto& label=callbackSyntax.Name;for(const auto& old:used)if(old.Equals(label))return Fail("Duplicate callback: ",label);used.Add(label);
                bool found=false;for(size_t p=0;p<placement.Declaration->Pins.Count();++p)
                {const auto* pin=placement.Declaration->GetPin(p);Text selected;if(pin->Flow==VariableDeclaration::Direction::Out && FlowIsExec(pin->DeclaredType) && FlowPinMatch(pin->Name,pin->DeclaredType.ArrayShape,label,selected))found=true;if(_error.Length())return false;}
                if(!found)return Fail("Callback does not name a declared exec output: ",label);
            }
        }
        return true;
    }
    size_t FlowPlacementFor(size_t syntax,size_t environment) const
    {for(size_t i=0;i<_flowPlacements.Count();++i)if(_flowPlacements[i].Syntax==syntax && _flowPlacements[i].Environment==environment)return i;return SIZE_MAX;}
    Text FlowInvoke(size_t instance,const Text& pin,const Text& after)
    {
        for(const auto& task:_flowTasks)if(task.Type==FlowTask::Invoke && task.Instance==instance && task.Pin.Equals(pin) && task.After.Equals(after))return task.Label;
        FlowTask task;task.Type=FlowTask::Invoke;task.Instance=instance;task.Pin=pin;task.After=after;task.Label=FlowFresh();_flowTasks.Add(task);return task.Label;
    }
    Text FlowBlock(size_t syntax,size_t environment,const Text& after)
    {FlowTask task;task.Syntax=syntax;task.Environment=environment;task.After=after;task.Label=FlowFresh();const auto label=task.Label;_flowTasks.Add(task);return label;}
    Text FlowCallback(size_t instance,const Text& pin,const Text& after)
    {
        for(const auto& task:_flowTasks)if(task.Type==FlowTask::Callback && task.Instance==instance && task.Pin.Equals(pin) && task.After.Equals(after))return task.Label;
        FlowTask task;task.Type=FlowTask::Callback;task.Instance=instance;task.Pin=pin;task.After=after;task.Label=FlowFresh();const auto label=task.Label;_flowTasks.Add(task);return label;
    }
    void FlowScheduleRest(size_t instance)
    {
        auto& placement=_flowPlacements[instance];if(placement.Rest==SIZE_MAX||placement.RestScheduled)return;
        FlowTask task;task.Syntax=placement.Rest;task.Environment=placement.Environment;task.After=placement.RestAfter;task.Label=placement.After;placement.RestScheduled=true;_flowTasks.Add(task);
    }    bool FlowTransfer(size_t environment,Text target,const Text& after,const AssemblyProgram::Origin& origin)
    {
        Text own=_flowEnvironments[environment].Scope->Name;own.Append(".");if(target.Length()>own.Length() && target.Substring(0,own.Length()).Equals(own))target=target.Substring(own.Length());
        FlowExec resolved;bool found=false;
        found=FlowFindExec(environment,target,resolved);if(_error.Length())return false;
        if(!found)return Fail("Unresolved exec connection: ",target);
        if(!resolved.Boundary&&resolved.Type==FlowExec::Output)return Fail("Cannot enter a node through an exec output: ",target);
        if(resolved.Type==FlowExec::Input)
        {
            if(resolved.Instance==SIZE_MAX){FlowJump(resolved.Label,origin);return true;}
            const auto& placement=_flowPlacements[resolved.Instance];Text first;
            for(size_t p=0;p<placement.Declaration->Pins.Count();++p){const auto* pin=placement.Declaration->GetPin(p);if(pin->Flow==VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType)){first=pin->Name;break;}}
            if(placement.Declaration->NeedsImplicitExecutionPins())first=Text("exec");
            const Text continuation=resolved.Pin.Equals(first) ? placement.After : after;

            FlowJump(FlowInvoke(resolved.Instance,resolved.Pin,continuation),origin);FlowScheduleRest(resolved.Instance);return true;
        }
        if(resolved.Instance==SIZE_MAX)
        {Text line("link ");line.Append(resolved.Pin.CStr());line.Append(";");Emit(line.CStr(),origin);FlowJump(after,origin);return true;}
        FlowJump(FlowCallback(resolved.Instance,resolved.Pin,after),origin);return true;
    }
    bool FlowLocals(size_t syntax,size_t environment,const AssemblyProgram::Origin& origin)
    {
        Text source("node __vs_locals() { ");source.Append(_flowSyntax[syntax].Expression.CStr());source.Append(" }");Source parsed;parsed.Parshe(source);
        if(parsed.HasErrors() || parsed.Anchors.Count()!=1)return Fail("Cannot parse local declarations.");
        const auto anchor=parsed.Anchors[0];_program.DeclarationOwners.Add(anchor);const auto* node=static_cast<NodeDeclaration*>(anchor.Get());
        const auto initialize=[&](const VariableDeclaration& parsedLocal)->bool
        {
            const VariableDeclaration* metadata=&parsedLocal;
            if(const auto* scope=_flowEnvironments[environment].Scope)for(const auto& field:scope->Fields)
            {const auto* original=static_cast<const VariableDeclaration*>(field.Get());
                if(original->Type!=VariableDeclaration::Kind::Local||!original->Name.Equals(parsedLocal.Name))continue;
                Text expected,actual;for(const auto& token:original->TypeTokens)if(!token.IsTrivia())expected.Append(token.text);for(const auto& token:parsedLocal.TypeTokens)if(!token.IsTrivia())actual.Append(token.text);
                if(original->Construct||expected.Equals(actual)){metadata=original;break;}}
            const auto& local=*metadata;
            Binding binding;binding.Name=local.Name;binding.Type=FunctionLookup(*_symbols,_flowEnvironments[environment].Scope).ResolveType(local.DeclaredType);binding.Operand=Slot(local,local.Name,false,false,_flowEnvironments[environment].Scope);binding.Writable=!local.IsConst;FlowValue(environment,binding);
            if(local.HasDefault&&local.Default&&(local.Default->IsArray||local.Default->IsGroup)&&(binding.Type.IsArray()||binding.Type.Format||binding.Type.Type==TypeInfo::Kind::Struct))return true;
            if(local.HasDefault && local.Default){FlowActivate(environment);Text value;FunctionLookup::Argument type;if(!SourceValue(Tokens(local.Default->Tokens),value,type))return false;Text operand;VariableDeclaration formal=local;formal.IsReference=false;if(!Operand(value,formal,operand))return false;CopyValue(operand,binding.Operand,origin);FlowSave(environment);}
            return true;
        };
        for(size_t i=0;i<node->Fields.Count();++i)if(node->GetField(i)->Type==VariableDeclaration::Kind::Local && !initialize(*node->GetField(i)))return false;
        for(const auto& local:node->Locals)if(!initialize(local))return false;
        return true;
    }
    bool FlowPureValue(const Text& expression,Text& value,FunctionLookup::Argument& type,bool& handled)
    {
        handled=false;if(_flowActive==SIZE_MAX)return true;
        const auto environment=_flowActive;
        for(size_t p=0;p<_flowEnvironments[environment].Pure.Count();++p)
        {
            const auto pure=_flowEnvironments[environment].Pure[p];Text prefix=pure.Name;prefix.Append(".");
            if(!expression.Equals(pure.Name) && !(expression.Length()>prefix.Length() && expression.Substring(0,prefix.Length()).Equals(prefix)))continue;
            handled=true;
            if(pure.Evaluating)return Fail("Cyclic pure data dependency: ",pure.Name);
            _flowEnvironments[environment].Pure[p].Evaluating=true;
            Text call=pure.Expression;if(expression.Length()>pure.Name.Length())call.Append(expression.Substring(pure.Name.Length()).CStr());
            const auto previousPosition=_cursorPosition;_cursorPosition=pure.Position;
            const bool result=SourceCall(call,Text(),true,value);_cursorPosition=previousPosition;
            _flowEnvironments[environment].Pure[p].Evaluating=false;
            if(!result)return false;
            for(const auto& binding:_bindings)if(binding.Name.Equals(value)){type.Type=binding.Type;type.IsLValue=true;type.IsReadOnly=!binding.Writable;return true;}
            return Fail("Pure output has no typed storage: ",value);
        }
        return true;
    }
    bool FlowDeferPure(size_t syntax,size_t environment)
    {
        const auto& item=_flowSyntax[syntax];if(!item.Name.Length())return false;
        Text name;VEUtils::Array<Text> arguments;if(!FlowSplit(item.Expression,name,arguments))return false;
        size_t dot=name.Length();while(dot&&name[dot-1]!='.')--dot;
        if(dot){const auto base=name.Substring(0,dot-1);for(const auto& binding:_bindings)if(binding.Name.Equals(base)){auto type=FunctionLookup(*_symbols,_flowEnvironments[environment].Scope).ResolveType(binding.Type);if(type.Type==TypeInfo::Kind::Graph){Text member=type.Name;member.Append(".");member.Append(name.Substring(dot));name=member;}break;}}
        const auto candidates=FunctionLookup(*_symbols,_flowEnvironments[environment].Scope).Collect(name.CStr());if(!candidates.Count())return false;
        for(const auto& candidate:candidates)if(candidate.GetNode()->GetExecutionKind()!=NodeDeclaration::ExecutionKind::Pure || candidate.GetNode()->Name.Equals(Text("Make")))return false;
        for(const auto& old:_flowEnvironments[environment].Pure)if(old.Name.Equals(item.Name))return true;
        FlowPure value;value.Name=item.Name;value.Expression=item.Expression;value.Position={item.SourceNode,item.Line,item.Column};_flowEnvironments[environment].Pure.Add(value);return true;
    }
    bool FlowScope(size_t syntax,size_t environment,const Text& after,bool definitionsOnly=false)
    {
        const auto children=_flowSyntax[syntax].Children;
        for(size_t position=0;position<children.Count();++position)
        {
            const auto index=children[position];if(_flowSyntax[index].Type!=FlowSyntax::Call)continue;
            const auto item=_flowSyntax[index];_cursorPosition={item.SourceNode,item.Line,item.Column};if(!FlowRegister(index,environment,after))return false;
            const auto id=FlowPlacementFor(index,environment);
            if(id!=SIZE_MAX&&_flowPlacements[id].Declaration->NeedsImplicitExecutionPins()&&_flowPlacements[id].Rest==SIZE_MAX&&position+1<children.Count())
            {
                FlowSyntax rest;for(size_t n=position+1;n<children.Count();++n)rest.Children.Add(children[n]);
                _flowPlacements[id].Rest=_flowSyntax.Count();_flowSyntax.Add(rest);_flowPlacements[id].RestAfter=after;_flowPlacements[id].After=FlowFresh();
            }
            FlowActivate(environment);FlowDeferPure(index,environment);if(_error.Length())return false;
        }
        AssemblyProgram::Origin origin;origin.Node=_flowEnvironments[environment].Scope->Name;
        for(size_t position=0;position<children.Count();++position)
        {
            const auto index=children[position];const auto item=_flowSyntax[index];origin.Line=item.Line;_cursorPosition={item.SourceNode,item.Line,item.Column};
            if(item.Type==FlowSyntax::Entry)continue;
            if(item.Type==FlowSyntax::Return){FlowJump(_flowEnvironments[environment].Return,origin);return true;}
            if(item.Type==FlowSyntax::Goto)return FlowTransfer(environment,item.Expression,after,origin);
            if(item.Type==FlowSyntax::Local){if(!FlowLocals(index,environment,origin))return false;continue;}
            if(item.Type!=FlowSyntax::Call)continue;
            const auto placement=FlowPlacementFor(index,environment);
            if(placement!=SIZE_MAX)
            {
                if(definitionsOnly)continue;
                if(_flowPlacements[placement].Declaration->NeedsImplicitExecutionPins())
                {FlowJump(FlowInvoke(placement,Text("exec"),_flowPlacements[placement].After),origin);FlowScheduleRest(placement);return true;}
                // Explicit flow owns its callbacks. Only implicit functions
                // attach the next statement to their output chain.
                _flowPlacements[placement].After=after;Text first;
                for(size_t p=0;p<_flowPlacements[placement].Declaration->Pins.Count();++p){const auto* pin=_flowPlacements[placement].Declaration->GetPin(p);if(pin->Flow==VariableDeclaration::Direction::In&&FlowIsExec(pin->DeclaredType)){first=pin->Name;break;}}
                FlowJump(FlowInvoke(placement,first,after),origin);return true;
            }            if(item.Children.Count())return Fail("Callback scopes require declared exec outputs: ",item.Expression);
            if(FlowDeferPure(index,environment))continue;
            FlowActivate(environment);Text ignored;if(!SourceCall(item.Expression,item.Name,false,ignored))return false;FlowSave(environment);
        }
        if(!definitionsOnly)FlowJump(after,origin);
        return !_error.Length();
    }
    bool FlowPrepareValues(size_t placement,size_t environment)
    {
        auto call=_flowPlacements[placement];size_t argument=0;
        VEUtils::Array<Argument> values=call.Values;
        for(size_t p=0;p<call.Declaration->Pins.Count();++p)
        {
            const auto* pin=call.Declaration->GetPin(p);if(pin->Flow!=VariableDeclaration::Direction::In)continue;
            if(FlowIsExec(pin->DeclaredType))
            {
                if(argument<call.Arguments.Count())
                {FlowExec source;if(FlowFindExec(environment,call.Arguments[argument],source)){if(!FlowExecSource(environment,call.Arguments[argument]))return false;++argument;}else if(_error.Length())return false;else if(!p&&!_flowSyntax[call.Syntax].Name.Length())return Fail("Unknown exec source: ",call.Arguments[argument]);}
                else if(!p&&!_flowSyntax[call.Syntax].Name.Length())return Fail("Missing exec source for input: ",pin->Name);
                continue;
            }
            Text expression;
            if(argument<call.Arguments.Count())expression=call.Arguments[argument++];else if(pin->HasDefault && pin->Default)expression=Tokens(pin->Default->Tokens);else return Fail("Missing data argument: ",pin->Name);
            FlowActivate(environment);Text value;FunctionLookup::Argument type;if(!SourceValue(expression,value,type))return false;
            Text bound;if(!Operand(value,*pin,bound,call.Declaration))return false;FlowSave(environment);
            Argument input;input.Name=pin->Name;
            if(pin->IsReference)input.Operand=bound;
            else
            {input.Operand=Slot(*pin,call.Name,false,false,call.Declaration);AssemblyProgram::Origin origin;origin.Node=call.Declaration->Name;origin.Instance=call.Name;CopyValue(bound,input.Operand,origin);}
            values.Add(input);
        }
        if(argument!=call.Arguments.Count())return Fail("Too many data/exec arguments in ",call.Name);
        _flowPlacements[placement].Values=values;return true;
    }
    bool FlowAsm(const FlowTask& task)
    {
        const auto call=_flowPlacements[task.Instance];AssemblyProgram assembly;
        if(!ReadAsm(*call.Declaration,call.Name,assembly))return false;
        for(size_t p=0;p<call.Declaration->Pins.Count();++p){const auto* pin=call.Declaration->GetPin(p);if(pin->Flow==VariableDeclaration::Direction::Out && FlowIsExec(pin->DeclaredType))assembly.ExecOutputs.Add(pin->Name);}
        Text error;if(!AssemblyOptimizer::ExpandLinks(assembly,error))return Fail("Cannot expand local ASM links: ",error);
        const auto label=[&](const Text& name){Text value=task.Label;value.Append("_asm_");value.Append(name.CStr());return value;};
        bool entry=false;for(const auto& op:assembly.Code)if(op.Kind==I::Label && op.Paramiters[0].ParamiterText.Equals(task.Pin))entry=true;
        if(!entry)return Fail("ASM entry has no matching label: ",task.Pin);
        AssemblyProgram::Origin origin;origin.Node=call.Declaration->Name;origin.Instance=call.Name;
        FlowJump(label(task.Pin),origin);
        for(size_t i=0;i<assembly.Code.Count();++i)
        {
            auto op=assembly.Code[i];const auto source=assembly.Origins[i];
            if(op.Kind==I::Return){FlowJump(task.After,source);continue;}
            if((op.Kind==I::Jump || op.Kind==I::Link) && assembly.IsExecOutput(op.Paramiters[op.Paramiters.Count()-1].ParamiterText))
            {
                const auto target=op.Paramiters[op.Paramiters.Count()-1].ParamiterText;
                const Text continuation=op.Kind==I::Link ? FlowFresh() : task.After;
                const Text callback=FlowCallback(task.Instance,target,continuation);
                if(op.Kind==I::Jump && op.Paramiters.Count()==2){op.Paramiters[1].ParamiterText=callback;_program.Code.Add(op);_program.Origins.Add(source);}
                else FlowJump(callback,source);
                if(op.Kind==I::Link)EmitLabel(continuation,source);
                continue;
            }
            bool immediate=false;
            for(size_t p=0;p<op.Paramiters.Count();++p)
            {
                auto& text=op.Paramiters[p].ParamiterText;bool mapped=false;
                for(const auto& local:assembly.Code)if(local.Kind==I::Label && text.Equals(local.Paramiters[0].ParamiterText)){text=label(text);mapped=true;break;}
                if(mapped)continue;
                for(const auto& value:call.Values)
                {
                    if(text.Equals(value.Name)){if(op.Kind==I::Load && p==1 && Immediate(value.Operand))immediate=true;text=value.Operand;break;}
                    if(text.Length()>value.Name.Length() && text[value.Name.Length()]=='.' && text.Substring(0,value.Name.Length()).Equals(value.Name))
                    {Text member=value.Operand;member.Append(text.Substring(value.Name.Length()).CStr());text=member;break;}
                }
            }
            if(immediate)op.Kind=I::Move;
            _program.Code.Add(op);_program.Origins.Add(source);
        }
        return !_error.Length();
    }
    bool FlowMacro(const FlowTask& task)
    {
        auto call=_flowPlacements[task.Instance];
        if(call.MacroEnvironment==SIZE_MAX)
        {
            for(const auto* active:_flowEnvironments[call.Environment].Expansions)if(active==call.Original)return Fail("Recursive macro/node expansion is not allowed: ",call.Original->Name);
            const auto syntax=FlowParse(*call.Declaration);if(syntax==SIZE_MAX)return false;
            const auto environment=FlowClone(call.Environment);_flowEnvironments[environment].Values.Clear();_flowEnvironments[environment].Execs.Clear();_flowEnvironments[environment].Pure.Clear();_flowEnvironments[environment].Scope=call.Declaration;_flowEnvironments[environment].Return=call.After;_flowEnvironments[environment].Expansions.Add(call.Original);
            // Rebind only fields declared by this macro's owner, not arbitrary
            // caller locals, parameters or fields.
            if(const auto* owner=NodeLowerer::FindOwner(*_symbols,*call.Original))
            {
                const auto qualified=QualifiedContainer(_symbols,*owner);
                for(size_t n=0;n<owner->Fields.Count();++n)
                {
                    const auto* field=owner->GetField(n);const bool global=owner->GetKind()==IContainer::ContainerKind::Library;
                    if(!global&&!qualified.Equals(_program.Owner))continue;
                    AssemblyProgram::Field storage;storage.Owner=qualified;storage.IsGlobal=global;storage.Name=global?AssemblyProgram::GlobalName(qualified,field->Name):field->Name;storage.Type=FunctionLookup(*_symbols,owner).ResolveType(field->DeclaredType);storage.IsReadOnly=field->IsConst;storage.Declaration=field;
                    bool known=false;for(const auto& old:_program.Fields)if(old.Owner.Equals(storage.Owner)&&old.Name.Equals(storage.Name))known=true;if(!known)_program.Fields.Add(storage);
                    Binding binding;binding.Name=field->Name;binding.Operand=global?storage.Name:Text("this.");if(!global)binding.Operand.Append(field->Name);binding.Type=storage.Type;binding.Writable=!field->IsConst;FlowValue(environment,binding);
                }
            }            for(const auto& value:_flowPlacements[task.Instance].Values)
            {
                const VariableDeclaration* pin=nullptr;for(size_t p=0;p<call.Declaration->Pins.Count();++p)if(call.Declaration->GetPin(p)->Name.Equals(value.Name))pin=call.Declaration->GetPin(p);
                Binding binding;binding.Name=value.Name;binding.Operand=value.Operand;binding.Type=FunctionLookup(*_symbols,call.Declaration).ResolveType(pin->DeclaredType);binding.Writable=!pin->IsConst;FlowValue(environment,binding);
            }
            for(size_t p=0;p<call.Declaration->Pins.Count();++p)
            {
                const auto* pin=call.Declaration->GetPin(p);if(!FlowIsExec(pin->DeclaredType))continue;
                FlowExec exec;exec.Name=exec.Pin=pin->Name;exec.Shape=pin->DeclaredType.ArrayShape;exec.Boundary=true;exec.Instance=task.Instance;exec.Type=pin->Flow==VariableDeclaration::Direction::Out ? FlowExec::Output : FlowExec::Input;FlowExecValue(environment,exec);
            }
            _flowPlacements[task.Instance].MacroEnvironment=environment;_flowPlacements[task.Instance].MacroSyntax=syntax;
            call=_flowPlacements[task.Instance];
        }
        auto environment=call.MacroEnvironment;size_t body=SIZE_MAX;
        for(auto child:_flowSyntax[call.MacroSyntax].Children)if(_flowSyntax[child].Type==FlowSyntax::Entry && _flowSyntax[child].Name.Equals(task.Pin))body=_flowSyntax[child].Children[0];
        if(body==SIZE_MAX)return FlowScope(call.MacroSyntax,environment,task.After);
        Text first;for(size_t p=0;p<call.Declaration->Pins.Count();++p){const auto* pin=call.Declaration->GetPin(p);if(pin->Flow==VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType)){first=pin->Name;break;}}
        if(!task.Pin.Equals(first)){environment=FlowClone(environment);_flowEnvironments[environment].Return=task.After;}
        if(task.Pin.Equals(first) && !FlowScope(call.MacroSyntax,environment,call.After,true))return false;
        return FlowScope(body,environment,task.After);
    }
    bool BuildSourceFlow()
    {
        struct RestoreScope {const NodeDeclaration*& Value;const NodeDeclaration* Original;~RestoreScope(){Value=Original;}} restore{_sourceRoot,_sourceRoot};
        const auto syntax=FlowParse(_root);if(syntax==SIZE_MAX)return false;
        FlowEnvironment environment;environment.Values=_bindings;environment.Scope=_sourceRoot;environment.Expansions.Add(_sourceRoot);environment.Return=FlowFresh();_flowEnvironments.Add(environment);
        const bool explicitFlow=_root.GetExecutionKind()==NodeDeclaration::ExecutionKind::Explicit;
        if(explicitFlow)
        {
            for(size_t p=0;p<_root.Pins.Count();++p)
            {
                const auto* pin=_root.GetPin(p);if(!FlowIsExec(pin->DeclaredType))continue;
                FlowExec exec;exec.Name=exec.Pin=pin->Name;exec.Shape=pin->DeclaredType.ArrayShape;exec.Boundary=true;exec.Label=pin->Name;exec.Type=pin->Flow==VariableDeclaration::Direction::In ? FlowExec::Input : FlowExec::Output;FlowExecValue(0,exec);
                if(pin->Flow==VariableDeclaration::Direction::In)_program.Entries.Add(pin->Name);else _program.ExecOutputs.Add(pin->Name);
            }
        }
        else
        {FlowExec exec;exec.Boundary=true;exec.Name=Text("execute");exec.Label=Text("__vs_entry");exec.Type=FlowExec::Input;FlowExecValue(0,exec);_program.Entries.Add(exec.Label);FlowExec output;output.Boundary=true;output.Name=output.Pin=Text("then");output.Type=FlowExec::Output;FlowExecValue(0,output);}
        AssemblyProgram::Origin origin;origin.Node=_root.Name;
        const auto rootReturn=environment.Return;
        if(explicitFlow)
        {
            for(size_t e=0;e<_program.Entries.Count();++e)
            {
                const auto entry=_program.Entries[e];EmitLabel(entry,origin);size_t body=SIZE_MAX;
                for(auto child:_flowSyntax[syntax].Children)if(_flowSyntax[child].Type==FlowSyntax::Entry && _flowSyntax[child].Name.Equals(entry))body=_flowSyntax[child].Children[0];
                if(body==SIZE_MAX){if(!FlowScope(syntax,0,rootReturn))return false;}
                else {if(!e && !FlowScope(syntax,0,rootReturn,true))return false;FlowJump(FlowBlock(body,0,rootReturn),origin);}
            }
        }
        else {EmitLabel(Text("__vs_entry"),origin);if(!FlowScope(syntax,0,rootReturn))return false;}
        for(size_t i=0;i<_flowTasks.Count();++i)
        {
            const auto task=_flowTasks[i];EmitLabel(task.Label,origin);
            if(task.Type==FlowTask::Block)
            {if(!FlowScope(task.Syntax,task.Environment,task.After))return false;continue;}
            const auto call=_flowPlacements[task.Instance];
            if(task.Type==FlowTask::Callback)
            {
                const auto body=FlowCallbackSyntax(task.Instance,task.Pin);
                if(body==SIZE_MAX){FlowJump(task.After,origin);continue;}
                const auto scope=FlowClone(call.Environment);if(!FlowScope(body,scope,task.After))return false;
                continue;
            }
            if(call.Declaration->NeedsImplicitExecutionPins())
            {
                FlowActivate(call.Environment);Text ignored;const auto& source=_flowSyntax[call.Syntax];_cursorPosition={source.SourceNode,source.Line,source.Column};
                if(!SourceCall(source.Expression,call.Name,false,ignored))return false;FlowSave(call.Environment);FlowJump(task.After,origin);continue;
            }
            bool primary=true;Text first;
            for(size_t p=0;p<call.Declaration->Pins.Count();++p){const auto* pin=call.Declaration->GetPin(p);if(pin->Flow==VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType)){first=pin->Name;break;}}
            primary=task.Pin.Equals(first);
            if((primary || call.MacroEnvironment==SIZE_MAX) && !FlowPrepareValues(task.Instance,call.Environment))return false;
            if(call.Declaration->Type==NodeDeclaration::Assembly){if(!FlowAsm(task))return false;}
            else if(call.Declaration->Type==NodeDeclaration::Macro || call.Declaration->Type==NodeDeclaration::Node){if(!FlowMacro(task))return false;}
            else return Fail("An event has no body to bind as an explicit control node.");
        }
        EmitLabel(rootReturn,origin);Emit("ret;",origin);return !_error.Length();
    }
