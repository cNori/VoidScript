#include "Lookup.h"
#include "../Text/TypeFormatParser.h"
#include <stdio.h>
#include "../ASM/AssemblyIndex.h"

struct FunctionLookup::CompilationScope::Index
{
    using N=DeclarationNames;
    struct Group { Candidates Values; };
    struct Context { const IContainer* Owner=nullptr;N::Strings Scopes,Imports; };
    struct Declaration {const IContainer* Node=nullptr;const IContainer* Owner=nullptr;Text Qualified;};
    VEUtils::Array<Declaration> Declarations;
    const Source* Symbols;
    VEUtils::Array<Group> Groups;
    VEUtils::Array<Context> Contexts;
    AssemblyNameIndex Names;
    static size_t Count(const Source& source)
    {
        size_t count=0;
        const auto visit=[&](auto&& self,const Source::Anchor& anchor)->void
        {
            const auto* c=dynamic_cast<const IContainer*>(anchor.Get());if(!c)return;
            ++count;for(const auto& child:c->Declarations)self(self,child);
            for(const auto& a:c->Properties){const auto* p=static_cast<const PropertyDeclaration*>(a.Get());if(p){if(p->Getter)self(self,p->Getter);if(p->Setter)self(self,p->Setter);}}
        };
        for(const auto& anchor:source.Anchors)visit(visit,anchor);
        return count*2;
    }
    explicit Index(const Source& source):Symbols(&source),Names(Count(source))
    {
        const auto add=[&](const Text& name,const Source::Anchor& declaration,const Text& qualified)
        {
            size_t group=Names.Find(name);
            if(group==SIZE_MAX){group=Groups.Count();Names.Add(name,group);Groups.Add(Group{});}
            for(const auto& old:Groups[group].Values)if(old.Declaration.Get()==declaration.Get())return;
            Candidate value;value.Declaration=declaration;value.QualifiedName=qualified;Groups[group].Values.Add(static_cast<Candidate&&>(value));
        };
        const auto visit=[&](auto&& self,const Source::Anchor& anchor,const Text& prefix,const Text& parentNamespace,bool imported,const Text& aliasPrefix,const IContainer* parent)->void
        {
            const auto* c=dynamic_cast<const IContainer*>(anchor.Get());if(!c)return;
            const Text path=N::Qualify(*c,prefix);Text ns=parentNamespace;N::Namespace(*c,ns);
            bool known=false;for(auto& old:Declarations)if(old.Node==c){old.Owner=parent;known=true;break;}
            if(!known){Declaration value;value.Node=c;value.Owner=parent;value.Qualified=path;Declarations.Add(static_cast<Declaration&&>(value));}
            if(const auto* node=dynamic_cast<const NodeDeclaration*>(c))
            {
                add(path,anchor,path);Text explicitNamespace;
                const Text alias=N::Namespace(*c,explicitNamespace) ? N::Join(explicitNamespace,c->Name) : N::Join(aliasPrefix,c->Name);
                if(imported && node->Accessibility!=VariableDeclaration::Access::Private && node->Accessibility!=VariableDeclaration::Access::Protected)add(alias,anchor,path);
            }
            const auto* library=dynamic_cast<const LibraryDeclaration*>(c);
            for(const auto& child:c->Declarations)self(self,child,path,ns,library && library->IsGlobal,ns,c);
            for(const auto& a:c->Properties){const auto* p=static_cast<const PropertyDeclaration*>(a.Get());if(!p)continue;const Text scope=N::Join(path,p->Name);if(p->Getter)self(self,p->Getter,scope,ns,false,Text(),c);if(p->Setter)self(self,p->Setter,scope,ns,false,Text(),c);}
        };
        for(const auto& anchor:source.Anchors)visit(visit,anchor,Text(),Text(),false,Text(),nullptr);
    }
    const Context& Lexical(const IContainer* owner)
    {
        for(const auto& c:Contexts)if(c.Owner==owner)return c;
        Context value;value.Owner=owner;value.Scopes=N::Scopes(*Symbols,owner);value.Imports=N::Imports(*Symbols,owner);Contexts.Add(static_cast<Context&&>(value));return Contexts[Contexts.Count()-1];
    }
};
thread_local FunctionLookup::CompilationScope::Index* FunctionLookup::CompilationScope::Current=nullptr;
FunctionLookup::CompilationScope::CompilationScope(const Source& source):_previous(Current)
{if(!Current || Current->Symbols!=&source){_owned=new Index(source);Current=_owned;}}
FunctionLookup::CompilationScope::~CompilationScope(){if(_owned){Current=_previous;delete _owned;}}

bool FunctionLookup::CachedOwner(const Source& source,const NodeDeclaration& node,const IContainer*& owner)
{
    auto* cache=CompilationScope::Current;if(!cache || cache->Symbols!=&source)return false;
    owner=nullptr;for(const auto& declaration:cache->Declarations)if(declaration.Node==&node){owner=declaration.Owner;break;}
    return true;
}
bool FunctionLookup::CachedQualified(const Source& source,const IContainer& node,Text& name)
{
    auto* cache=CompilationScope::Current;if(!cache || cache->Symbols!=&source)return false;
    for(const auto& declaration:cache->Declarations)if(declaration.Node==&node){name=declaration.Qualified;return true;}
    return false;
}
void FunctionLookup::Visit(const Source::Anchor& anchor,const VEUtils::String& prefix,
    const VEUtils::String& target,const VEUtils::String& parentNamespace,bool imported,const VEUtils::String& aliasPrefix,Candidates& output) const
{
    using N=DeclarationNames; using Text=N::Text;
    const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if(!container) return;
    const Text path=N::Qualify(*container,prefix);
    Text nameSpace=parentNamespace; N::Namespace(*container,nameSpace);
    if(const auto* node=dynamic_cast<const NodeDeclaration*>(container))
    {
        const bool accessible=node->Accessibility!=VariableDeclaration::Access::Private && node->Accessibility!=VariableDeclaration::Access::Protected;
        Text explicitNamespace;
        const Text alias=N::Namespace(*container,explicitNamespace) ? N::Join(explicitNamespace,container->Name) : N::Join(aliasPrefix,container->Name);
        if(path.Equals(target) || (imported && accessible && alias.Equals(target)))
        {
            for(const auto& candidate:output) if(candidate.Declaration.Get()==anchor.Get()) return;
            Candidate candidate; candidate.Declaration=anchor; candidate.QualifiedName=path; output.Add(static_cast<Candidate&&>(candidate));
        }
    }
    const auto* library=dynamic_cast<const LibraryDeclaration*>(container);
    for(const auto& child:container->Declarations)
        Visit(child,path,target,nameSpace,library && library->IsGlobal,nameSpace,output);
    for(const auto& propertyAnchor:container->Properties)
    {
        const auto* property=static_cast<const PropertyDeclaration*>(propertyAnchor.Get()); if(!property) continue;
        const Text scope=N::Join(path,property->Name);
        if(property->Getter) Visit(property->Getter,scope,target,nameSpace,false,Text(),output);
        if(property->Setter) Visit(property->Setter,scope,target,nameSpace,false,Text(),output);
    }
}
FunctionLookup::Candidates FunctionLookup::Exact(const VEUtils::String& target) const
{
    if(_sources.Count()==1 && CompilationScope::Current && CompilationScope::Current->Symbols==_sources[0])
    {const auto& cache=*CompilationScope::Current;const auto group=cache.Names.Find(target);return group==SIZE_MAX ? Candidates{} : cache.Groups[group].Values;}
    Candidates result;
    for(const auto* source:_sources) for(const auto& anchor:source->Anchors)
        Visit(anchor,VEUtils::String(),target,VEUtils::String(),false,VEUtils::String(),result);
    return result;
}
FunctionLookup::Candidates FunctionLookup::Collect(const char* name) const
{
    using N=DeclarationNames; using Text=N::Text;
    if(!name || !*name) return {};
    const Text target(name);
    CompilationScope::Index* cache=_sources.Count()==1 && CompilationScope::Current && CompilationScope::Current->Symbols==_sources[0] ? CompilationScope::Current : nullptr;
    // An existing fully-qualified name is authoritative.
    auto direct=Exact(target); if(strchr(name,'.') && direct.Count()) return direct;
    if(_context) for(const auto* source:_sources)
        for(const auto& scope:cache ? cache->Lexical(_context).Scopes : N::Scopes(*source,_context))
        { auto scoped=Exact(N::Join(scope,target)); if(scoped.Count()) return scoped; }
    if(direct.Count()) return direct;
    Candidates imported;
    if(_context) for(const auto* source:_sources) for(const auto& scope:cache ? cache->Lexical(_context).Imports : N::Imports(*source,_context))
        for(const auto& candidate:Exact(N::Join(scope,target)))
        {
            if(candidate.GetNode()->Accessibility==VariableDeclaration::Access::Private || candidate.GetNode()->Accessibility==VariableDeclaration::Access::Protected) continue;
            bool exists=false; for(const auto& old:imported) if(old.Declaration.Get()==candidate.Declaration.Get()) exists=true;
            if(!exists) imported.Add(candidate);
        }
    return imported;
}
bool FunctionLookup::TryResolveType(const TypeInfo& input,TypeInfo& output,Text& error,const IContainer* context) const
{
    error=Text();
    if(!input.Format)
    {
        auto resolved=ResolveNamedType(input,context);
        if(resolved.Type==TypeInfo::Kind::Unresolved && !resolved.Name.Equals(Text("exec")))
        {error=Text("Unknown or ambiguous type: ");error.Append(input.Name);return false;}
        output=resolved;return true;
    }
    if(!input.Format->ValidateNaming(error))return false;
    if(input.Format->ContextIndependent && input.Format->TypesResolved){output=input;return true;}
    auto format=VEUtils::SharedObject<TypeFormat>(new TypeFormat(*input.Format));
    for(auto& node:format->Nodes)if(node.Form==TypeFormat::Kind::Named)
    {
        node.Type=ResolveNamedType(TypeInfo::FromName(node.SourceName.CStr()),context);
        if(node.Type.Type==TypeInfo::Kind::Unresolved && !node.Type.Name.Equals(Text("exec")))
        {
            error=Text("Unknown or ambiguous type in format: ");error.Append(node.SourceName);
            if(node.FirstToken<format->SourceTokens.Count()){const auto& token=format->SourceTokens[node.FirstToken];error.Append(" (line ");error.Append(TypeFormat::Index(size_t(token.line)+1));error.Append(", column ");error.Append(TypeFormat::Index(size_t(token.col)+1));error.Append(")");}
            return false;
        }
    }
    format->Rebuild();
    output=format->Nodes[format->Root].Type;output.Format=format;
    output.NativeSize=input.NativeSize;output.NativeAlignment=input.NativeAlignment;return true;
}
TypeInfo FunctionLookup::ResolveType(const TypeInfo& input,const IContainer* context) const
{
    if(!input.Format)return ResolveNamedType(input,context);
    TypeInfo output;Text error;if(TryResolveType(input,output,error,context))return output;
    output=input;output.Type=TypeInfo::Kind::Unresolved;output.SymbolId=0;return output;
}
TypeInfo FunctionLookup::ResolveNamedType(const TypeInfo& input,const IContainer* context) const
{
    using N=DeclarationNames; using Text=N::Text;
    if(input.IsBuiltin() || input.IsGenericCategory() || input.SymbolId || input.Name.IsEmpty()) return input;
    const IContainer* scope=context ? context : _context;
    const auto exact=[&](const Text& target,TypeInfo& result)->size_t
    {
        size_t matches=0;
        const auto visit=[&](auto&& self,const Source::Anchor& anchor,const Text& prefix)->void
        {
            const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if(!container) return;
            const auto name=N::Qualify(*container,prefix); TypeInfo type;
            if(name.Equals(target) && container->TryGetTypeInfo(type,reinterpret_cast<size_t>(container)))
            { result=type; result.Name=name; result.ArrayShape=input.ArrayShape; ++matches; }
            for(const auto& child:container->Declarations) self(self,child,name);
        };
        for(const auto* source:_sources) for(const auto& anchor:source->Anchors) visit(visit,anchor,Text());
        return matches;
    };
    TypeInfo result=input; size_t matches=exact(input.Name,result);
    if(strchr(input.Name.CStr(),'.') && matches) return matches==1 ? result : input;
    if(scope) for(const auto* source:_sources) for(const auto& prefix:N::Scopes(*source,scope))
    { const size_t count=exact(N::Join(prefix,input.Name),result); if(count) return count==1 ? result : input; }
    if(matches) return matches==1 ? result : input;
    matches=0; size_t symbol=0;
    if(scope) for(const auto* source:_sources) for(const auto& prefix:N::Imports(*source,scope))
    {
        TypeInfo imported; const size_t count=exact(N::Join(prefix,input.Name),imported);
        if(count && imported.SymbolId!=symbol) { matches+=count; result=imported; symbol=imported.SymbolId; }
    }
    return matches==1 ? result : input;
}

namespace
{
using ArrayText=FunctionLookup::Text;
bool ArrayShape(const ArrayText& pattern,const ArrayText& actual,FunctionLookup::ArrayBindings& captures)
{
    auto expected=Tokenizer::Tokenize(pattern),given=Tokenizer::Tokenize(actual);
    size_t i=0,j=0;
    const auto skip=[](const decltype(expected)& tokens,size_t& n){while(n<tokens.Count() && (tokens[n].IsTrivia() || tokens[n].kind==Tokenizer::Token::EndOfFile))++n;};
    for(;;)
    {
        skip(expected,i);skip(given,j);
        if(i==expected.Count() || j==given.Count())return i==expected.Count() && j==given.Count();
        const auto& e=expected[i++];const auto& a=given[j++];
        if(e.kind!=Tokenizer::Token::Identifier){if(!e.text.Equals(a.text))return false;continue;}
        if(a.kind!=Tokenizer::Token::Number || !a.text.Length())return false;
        size_t count=0;
        for(size_t n=0;n<a.text.Length();++n)
        {if(!VEUtils::IsDigit(a.text[n]) || count>(SIZE_MAX-size_t(a.text[n]-'0'))/10)return false;count=count*10+size_t(a.text[n]-'0');}
        bool known=false;
        for(const auto& old:captures)if(old.Name.Equals(e.text)){if(old.Count!=count)return false;known=true;}
        if(!known){FunctionLookup::ArrayBinding value;value.Name=e.text;value.Count=count;captures.Add(value);}
    }
}
}
FunctionLookup::Text FunctionLookup::ApplyArrayBindings(const Text& source,const ArrayBindings& bindings)
{
    Text output,previous;const auto tokens=Tokenizer::Tokenize(source);
    VEUtils::Array<unsigned char> protectedNames;protectedNames.Resize(tokens.Count());
    // Extent constants and stored member names occupy different namespaces.
    // Protect names/types in compositional formats before substituting counts.
    VEUtils::Array<size_t> matches,stack;matches.Resize(tokens.Count());for(auto& match:matches)match=SIZE_MAX;
    for(size_t n=0;n<tokens.Count();++n)
    {
        const auto& text=tokens[n].text;
        if(text.Equals(Text("["))||text.Equals(Text("{"))||text.Equals(Text("(")))stack.Add(n);
        else if((text.Equals(Text("]"))||text.Equals(Text("}"))||text.Equals(Text(")")))&&stack.Count())
        {const size_t open=stack[stack.Count()-1];stack.RemoveAt(stack.Count()-1);matches[open]=n;}
    }
    const auto skip=[&](size_t n){while(n<tokens.Count()&&tokens[n].IsTrivia())++n;return n;};
    for(size_t first=0;first<tokens.Count();++first)
    {
        if(!tokens[first].text.Equals(Text("Wildcard"))&&!tokens[first].text.Equals(Text("wildcard")))continue;
        size_t end=skip(first+1);bool format=false;
        while(end<tokens.Count()&&(tokens[end].text.Equals(Text("["))||tokens[end].text.Equals(Text("{"))))
        {if(matches[end]==SIZE_MAX)break;format=true;end=skip(matches[end]+1);}
        if(!format)continue;
        TypeFormat::Tokens fragment;for(size_t n=first;n<end;++n)fragment.Add(tokens[n]);TypeInfo type;Text error;
        if(!TypeFormatParser::Parse(fragment,type,error)||!type.Format)continue;
        for(const auto& node:type.Format->Nodes)
        {
            if(node.Form==TypeFormat::Kind::Named)
                for(size_t n=node.FirstToken;n<node.EndToken && first+n<tokens.Count();++n)if(fragment[n].kind==Tokenizer::Token::Identifier)protectedNames[first+n]=1;
            if(node.Form==TypeFormat::Kind::Group)for(const auto& member:node.Members)
            {size_t n=member.EndToken;while(n>member.FirstToken&&fragment[n-1].IsTrivia())--n;if(n>member.FirstToken)protectedNames[first+n-1]=1;}
        }
        first=end-1;
    }
    for(size_t n=0;n<tokens.Count();++n)
    {
        const auto& token=tokens[n];bool replaced=false;
        if(!protectedNames[n] && token.kind==Tokenizer::Token::Identifier && !previous.Equals(Text(".")) && !previous.Equals(Text("node")) && !previous.Equals(Text("asm")) && !previous.Equals(Text("event")) && !previous.Equals(Text("macro")))
            for(const auto& value:bindings)if(token.text.Equals(value.Name))
            {char count[32];snprintf(count,sizeof(count),"%llu",static_cast<unsigned long long>(value.Count));output.Append(count);replaced=true;break;}
        if(!replaced)output.Append(token.text.CStr());
        if(!token.IsTrivia())previous=token.text;
    }
    return output;
}
Source::Anchor FunctionLookup::SpecializeArrays(const NodeDeclaration& node,const ArrayBindings& bindings,Text& error)
{
    for(const auto& value:bindings)for(size_t i=0;i<node.Pins.Count();++i)
        if(node.GetPin(i)->Name.Equals(value.Name)){error=Text("Compile-time array extent collides with a runtime parameter: ");error.Append(value.Name.CStr());return {};}
    Source source;source.Parshe(ApplyArrayBindings(node.Generate(),bindings));
    if(source.HasErrors() || source.Anchors.Count()!=1 || !dynamic_cast<NodeDeclaration*>(source.Anchors[0].Get()))
    {error=Text("Cannot parse specialized array declaration.");return {};}
    auto result=source.Anchors[0];auto* specialized=static_cast<NodeDeclaration*>(result.Get());
    specialized->IsReadOnlySource=node.IsReadOnlySource;
    for(size_t i=0;i<specialized->Pins.Count();++i)
    {
        auto* pin=specialized->GetPin(i);const auto* original=node.GetPin(i);
        // Preserve the newly parsed format tree, including substituted nested
        // extents. Nominal identity will be rebound in the caller's context.
        if(!pin->DeclaredType.Format)
        {const auto shape=pin->DeclaredType.ArrayShape;pin->DeclaredType=original->DeclaredType;pin->DeclaredType.ArrayShape=shape;}
        pin->Binding=original->Binding;
    }
    return result;
}

bool FunctionLookup::Match(const NodeDeclaration& node, const Arguments& arguments, size_t& wildcardCount,ArrayBindings* captured) const
{
    ArrayBindings arrays;
    wildcardCount = 0;
    size_t index = 0;
    for (size_t i = 0; i < node.InputPins.Count(); ++i)
    {
        const auto* pin = node.GetInputPin(i);
        if (!pin) return false;
        // Exec wiring and out pins are not data arguments/overload selectors.
        if (pin->DeclaredType.Name.Equals(VEUtils::String("exec"))) continue;
        if (index >= arguments.Count())
        {
            if (!pin->HasDefault) return false;
            continue;
        }
        const auto& argument = arguments[index++];
        if (pin->IsReference && !pin->IsConst && (!argument.IsLValue || argument.IsReadOnly)) return false;
        TypeInfo expected,actual;Text error;
        if(!TryResolveType(pin->DeclaredType,expected,error,&node) || !TryResolveType(argument.Type,actual,error))return false;
        if(expected.Format && (expected.Format->HasGroups() || (expected.Format->Nodes[expected.Format->Root].Form==TypeFormat::Kind::Array && expected.Format->Nodes[expected.Format->Nodes[expected.Format->Root].Element].Form==TypeFormat::Kind::Array)))
        {
            if(!actual.Format)return false;
            const auto& pattern=*expected.Format;const auto& value=*actual.Format;
            const auto match=[&](auto&& self,size_t p,size_t a)->bool
            {
                const auto& e=pattern.Nodes[p];const auto& v=value.Nodes[a];
                if(pin->IsReference && !pin->IsConst && !e.ReadOnly && v.ReadOnly)return false;
                if(e.Form==TypeFormat::Kind::Named && e.Type.IsWildcard()){wildcardCount+=2;return true;}
                if(e.Form!=v.Form)return false;
                if(e.Form==TypeFormat::Kind::Array)
                {
                    const auto eShape=pattern.Shape(e),aShape=value.Shape(v);
                    if(!eShape.Equals(aShape)){if(!ArrayShape(eShape,aShape,arrays))return false;++wildcardCount;}
                    return self(self,e.Element,v.Element);
                }
                if(e.Form==TypeFormat::Kind::Group)
                {
                    if(e.Members.Count()!=v.Members.Count())return false;
                    for(size_t n=0;n<e.Members.Count();++n)
                    {
                        const auto& em=e.Members[n];const auto& vm=v.Members[n];
                        if(em.HasName!=vm.HasName || (em.HasName && !em.Name.Equals(vm.Name)) || !self(self,em.Type,vm.Type))return false;
                    }
                    return true;
                }
                if(e.Type.IsGenericCategory()){++wildcardCount;return e.Type.AcceptsCategory(v.Type);}
                return e.Type.Type==v.Type.Type && e.Type.Name.Equals(v.Type.Name) &&
                    (!e.Type.SymbolId || !v.Type.SymbolId || e.Type.SymbolId==v.Type.SymbolId);
            };
            if(!match(match,pattern.Root,value.Root))return false;
            continue;
        }
        if (expected.IsWildcard() && expected.ArrayShape.IsEmpty()) { wildcardCount+=2; continue; }
        if (!expected.ArrayShape.Equals(actual.ArrayShape))
        { if(!ArrayShape(expected.ArrayShape,actual.ArrayShape,arrays))return false; expected.ArrayShape=actual.ArrayShape; ++wildcardCount; }
        if (expected.IsWildcard()) { wildcardCount+=2; continue; }
        if (expected.IsGenericCategory()) { if (!expected.AcceptsCategory(actual)) return false; ++wildcardCount; continue; }
        if (expected.SymbolId && actual.SymbolId && expected.IsUserDefined() && actual.IsUserDefined())
        {
            if (expected.Type != actual.Type || expected.SymbolId != actual.SymbolId) return false;
        }
        else if (!expected.Name.Equals(actual.Name) || actual.Name.IsEmpty()) return false;
    }
    if(index!=arguments.Count())return false;
    if(captured)*captured=arrays;
    return true;
}

FunctionLookup::Result FunctionLookup::Resolve(const char* name, const Arguments& arguments) const
{
    Result result;
    result.Named = Collect(name);
    if (result.Named.Count() == 0) return result;
    size_t bestWildcards = static_cast<size_t>(-1);
    for (const auto& candidate : result.Named)
    {
        size_t wildcards = 0;
        if (!Match(*candidate.GetNode(), arguments, wildcards)) continue;
        if (wildcards < bestWildcards) { bestWildcards = wildcards; result.Viable.Clear(); }
        if (wildcards == bestWildcards) result.Viable.Add(candidate);
    }
    if (result.Viable.Count() == 0) result.State = Status::NoMatchingOverload;
    else if (result.Viable.Count() > 1) result.State = Status::Ambiguous;
    else
    {
        result.State = Status::Found; result.Match = result.Viable[0];
        const auto* node=result.Match.GetNode(); size_t input=0,rank=0;
        Match(*node,arguments,rank,&result.Arrays);
        for (size_t i=0;i<node->InputPins.Count();++i)
        {
            const auto* pin=node->GetInputPin(i);
            if (pin->DeclaredType.Name.Equals(VEUtils::String("exec"))) continue;
            if (input>=arguments.Count()) break;
            const auto actual=ResolveType(arguments[input++].Type);
            if (!pin->DeclaredType.IsWildcard()) continue;
            WildcardBinding binding; binding.Pin=pin->Name;
            auto formal=pin->DeclaredType;formal.ArrayShape=ApplyArrayBindings(formal.ArrayShape,result.Arrays);
            if (WildcardBinding::Resolve(formal,actual,binding)) result.Wildcards.Add(binding);
        }
    }
    return result;
}
