// Project native reflection metadata into declarations and resolve native call targets.
#include "NativeBindings.h"
#include "../Graph/Lookup.h"
#include "../Graph/ExternalSignature.h"
#include <string.h>
#include <stdio.h>

namespace VoidScriptRuntime
{
    namespace
    {
        using Text = AssemblyProgram::Text;
        using K = VE_Reflect::Kind;
        struct Selector
        {
            Text Name, Signature;
            bool Valid = false, ExplicitName = false;
        };
        Text Dotted(const char* name)
        {
            Text result;
            for (size_t i = 0; name && name[i]; ++i)
            {
                if (name[i] == ':' && name[i + 1] == ':')
                {
                    result.Append(".");
                    ++i;
                }
                else
                    result.Append(name + i, 1);
            }
            return result;
        }
        Selector Select(const AssemblyProgram::Callee& callee)
        {
            Selector result;
            result.Name = callee.DisplayName;
            if (!callee.Declaration)
                return result;
            for (const auto& section : callee.Declaration->Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("External")))
                    {
                        NativeBindings::Strings strings;
                        for (const auto& token : attribute.Arguments)
                        {
                            if (token.IsTrivia() || token.text.Length() < 2 || token.text[0] != '"' ||
                                token.text[token.text.Length() - 1] != '"')
                                continue;
                            Text value;
                            for (size_t i = 1; i + 1 < token.text.Length(); ++i)
                            {
                                if (token.text[i] == '\\' && i + 2 < token.text.Length())
                                    ++i;
                                value.Append(token.text.CStr() + i, 1);
                            }
                            strings.Add(value);
                        }
                        if (strings.Count() != 2 || !strings[0].Equals(Text("C++")))
                        {
                            result.Valid = false;
                            continue;
                        }
                        result.Valid = true;
                        if (strchr(strings[1].CStr(), '('))
                            result.Signature = strings[1];
                        else
                        {
                            result.Name = strings[1];
                            result.ExplicitName = true;
                        }
                    }
            result.Name = Dotted(result.Name.CStr());
            return result;
        }
        Text SignatureTokens(const Text& value)
        {
            Text result;
            for (const auto& token : Tokenizer::Tokenize(value))
                if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                {
                    result.Append(token.text.CStr());
                    result.Append("|");
                }
            return result;
        }
        bool SignatureMatches(const Text& requested, const VE_Reflect::Function& function)
        {
            if (requested.Equals(Text(function.Signature)))
                return true;
            Text cpp(function.Result.Canonical);
            cpp.Append(" ");
            cpp.Append(function.QualifiedName);
            cpp.Append("(");
            for (size_t i = 0; i < function.Parameters.Count; ++i)
            {
                if (i)
                    cpp.Append(",");
                cpp.Append(function.Parameters[i].Type.Canonical);
            }
            cpp.Append(")");
            if (function.Flags & VE_Reflect::ConstMethod)
                cpp.Append(" const");
            if (function.Flags & VE_Reflect::VolatileMethod)
                cpp.Append(" volatile");
            if (function.RefQualifier)
                cpp.Append(function.RefQualifier == 1 ? " &" : " &&");
            if (function.Flags & VE_Reflect::Noexcept)
                cpp.Append(" noexcept");
            return SignatureTokens(cpp).Equals(SignatureTokens(requested));
        }
        bool Scalar(const TypeInfo& script, const VE_Reflect::TypeRef& native, size_t layer)
        {
            if (layer >= native.Layers.Count || native.Size <= 0)
                return false;
            if (script.IsArray())
                return false; // Native signatures never carry source arrays.
            const auto kind = native.Layers[layer].Type;
            if (kind == K::Pointer)
                return (script.Type == TypeInfo::Kind::Pointer || script.Type == TypeInfo::Kind::Event) &&
                       native.Size == sizeof(void*) && layer + 1 < native.Layers.Count &&
                       native.Layers[layer + 1].Type == K::Void && layer + 2 == native.Layers.Count;
            if (kind == K::Boolean)
                return script.Type == TypeInfo::Kind::Boolean && native.Size == 1;
            if (kind == K::Signed)
                return script.IsSignedInteger() && script.BitWidth() == native.Size * 8;
            if (kind == K::Unsigned)
                return (script.IsUnsignedInteger() || script.IsCharacter()) && script.BitWidth() == native.Size * 8;
            if (kind == K::Float)
                return script.IsFloatingPoint() && script.BitWidth() == native.Size * 8;
            if ((kind == K::Record || (kind == K::Enum && script.Type == TypeInfo::Kind::Enum)) &&
                script.NativeSymbol && script.NativeSize == static_cast<size_t>(native.Size) &&
                script.NativeAlignment == static_cast<size_t>(native.Alignment))
            {
                Text name(native.Canonical);
                while (name.Length() && (name[name.Length() - 1] == ' ' || name[name.Length() - 1] == '&'))
                    name = name.Substring(0, name.Length() - 1);
                if (name.Length() > 6 && name.Substring(0, 6).Equals(Text("const ")))
                    name = name.Substring(6);
                if (name.Length() > 5 && name.Substring(0, 5).Equals(Text("enum ")))
                    name = name.Substring(5);
                if (name.Length() > 7 && name.Substring(0, 7).Equals(Text("struct ")))
                    name = name.Substring(7);
                if (name.Length() > 6 && name.Substring(0, 6).Equals(Text("class ")))
                    name = name.Substring(6);
                return script.NativeSymbol == VE_Reflect::Hash("type:", name.CStr());
            }
            // Do not guess ABI compatibility of pointers, independently declared records,
            // Wildcards or tracked graph handles from matching names/byte counts.
            return false;
        }
        bool Parameter(const VariableDeclaration& script, const VE_Reflect::TypeRef& native, bool result)
        {
            if (!native.Layers.Count)
                return false;
            const bool reference = native.Layers[0].Type == K::LValueReference;
            if (native.Layers[0].Type == K::RValueReference)
                return false;
            if (reference != script.IsReference || (reference && native.Layers.Count < 2))
                return false;
            const size_t layer = reference ? 1 : 0;
            const bool readonly = (native.Layers[layer].Qualifiers & VE_Reflect::Const) != 0;
            if (native.Layers[layer].Qualifiers & VE_Reflect::Volatile)
                return false;
            if (reference && script.IsConst != readonly)
                return false;
            if (!Scalar(script.DeclaredType, native, layer))
                return false;
            if ((script.DeclaredType.Type == TypeInfo::Kind::Pointer ||
                 script.DeclaredType.Type == TypeInfo::Kind::Event) &&
                native.Layers[layer].Type == K::Pointer && (native.Layers[layer + 1].Qualifiers & VE_Reflect::Const) &&
                (reference || result || script.Flow == VariableDeclaration::Direction::Out))
                return false;
            if (result)
                return script.Flow == VariableDeclaration::Direction::Out && (!script.IsConst || reference);
            if (script.Flow == VariableDeclaration::Direction::Out)
                return reference && !readonly;
            return script.Flow == VariableDeclaration::Direction::In;
        }
        bool Match(const NodeDeclaration& declaration, const VE_Reflect::Function& function, size_t& distance)
        {
            NativeBindings::Pins pins;
            for (size_t i = 0; i < declaration.Pins.Count(); ++i)
            {
                const auto* pin = declaration.GetPin(i);
                if (pin && !pin->DeclaredType.Name.Equals(Text("exec")))
                    pins.Add(pin);
            }
            for (const auto* pin : pins)
                if (pin->DeclaredType.Type == TypeInfo::Kind::Event && !(function.Flags & VE_Reflect::DelegateBinding))
                {
                    distance = 1;
                    return false;
                }
            const bool result = function.Result.Layers.Count && function.Result.Layers[0].Type != K::Void;
            const bool receiver =
                function.Kind == VE_Reflect::FunctionKind::Method && !(function.Flags & VE_Reflect::Static);
            // A declaration with the extra address pin supplies its own receiver.
            // Existing low-level bindings may still obtain one from the host.
            const size_t first = receiver && pins.Count() == function.Parameters.Count + (result ? 1 : 0) + 1 ? 1 : 0;
            const size_t expected = first + function.Parameters.Count + (result ? 1 : 0);
            distance = pins.Count() > expected ? pins.Count() - expected : expected - pins.Count();
            if (first)
            {
                const auto& pin = *pins[0];
                const bool address = pin.DeclaredType.Type == TypeInfo::Kind::Pointer && !pin.IsReference;
                const bool typed = pin.IsReference &&
                                   pin.DeclaredType.NativeSymbol == VE_Reflect::Hash("type:", function.Owner) &&
                                   (!(function.Flags & VE_Reflect::ConstMethod) ? !pin.IsConst : true);
                if (pin.Flow != VariableDeclaration::Direction::In || pin.DeclaredType.IsArray() ||
                    (!address && !typed))
                    ++distance;
            }
            for (size_t i = first; i < pins.Count() && i < expected; ++i)
            {
                const auto& nativeType = i - first < function.Parameters.Count ? function.Parameters[i-first].Type : function.Result;
                const bool callbackPointer = (function.Flags & VE_Reflect::DelegateEvent) && i - first < function.Parameters.Count &&
                    pins[i]->DeclaredType.Type == TypeInfo::Kind::Pointer && !pins[i]->IsReference && nativeType.Layers.Count &&
                    nativeType.Layers[0].Type == K::Pointer && nativeType.Size == sizeof(void*);
                if (!callbackPointer && !Parameter(*pins[i],nativeType,i-first==function.Parameters.Count)) ++distance;
            }
            return distance == 0;
        }
        bool Callable(const VE_Reflect::Function& function)
        {
            return function.Invoke && function.Kind != VE_Reflect::FunctionKind::Destructor;
        }
    } // namespace
    AssemblyProgram::Text NativeBindings::Name(const Entry& entry, const VE_Reflect::Function& function) const
    {
        const char* native = function.QualifiedName;
        Text result = Dotted(native), owner = Dotted(entry.NativeOwner.CStr());
        if (owner.Length())
        {
            if (result.Length() <= owner.Length() || !result.Substring(0, owner.Length()).Equals(owner) ||
                result[owner.Length()] != '.')
                return {};
            Text mapped = entry.ScriptOwner;
            mapped.Append(result.Substring(owner.Length()).CStr());
            return mapped;
        }
        if (entry.GlobalNamespace.Length())
        {
            bool namedNamespace = function.CppNamespace && *function.CppNamespace;
            if (!function.CppNamespace)
                for (const auto& scope : entry.Module->Scopes)
                {
                    if (!scope.Name || !*scope.Name || !strcmp(scope.Name, "::"))
                        continue;
                    const size_t n = strlen(scope.Name);
                    if (!strncmp(native, scope.Name, n) && native[n] == ':' && native[n + 1] == ':')
                    {
                        namedNamespace = true;
                        break;
                    }
                }
            if (!namedNamespace)
                return DeclarationNames::Join(entry.GlobalNamespace, result);
        }
        return result;
    }
    void NativeBindings::AddModule(const VE_Reflect::Module& module,
                                   const char* nativeOwner,
                                   const char* scriptOwner,
                                   const char* cppGlobalDefaultNamespaceOverride)
    {
        Entry entry;
        entry.Module = &module;
        if (nativeOwner)
            entry.NativeOwner.Assign(nativeOwner);
        entry.ScriptOwner = Dotted(scriptOwner ? scriptOwner : nativeOwner);
        if (cppGlobalDefaultNamespaceOverride)
            entry.GlobalNamespace.Assign(cppGlobalDefaultNamespaceOverride);
        for (const auto& existing : _modules)
            if (existing.Module == &module && existing.NativeOwner.Equals(entry.NativeOwner) &&
                existing.ScriptOwner.Equals(entry.ScriptOwner) &&
                existing.GlobalNamespace.Equals(entry.GlobalNamespace))
                return;
        _modules.Add(entry);
    }
    const VE_Reflect::Function* NativeBindings::Find(const char* name) const
    {
        const Text target = Dotted(name);
        const VE_Reflect::Function* result = nullptr;
        for (const auto& entry : _modules)
            for (const auto& function : entry.Module->Functions)
                if (Name(entry, function).Equals(target) && Callable(function))
                {
                    if (result && result != &function)
                        return nullptr;
                    result = &function;
                }
        return result;
    }
    bool NativeBindings::Project(Source& source, Text& error) const
    {
        error.Clear();
        source.GeneratedContext = const_cast<NativeBindings*>(this);
        source.BindGenerated = [](void* context, Source& generated, Text& failure) -> bool
        { return static_cast<NativeBindings*>(context)->Project(generated, failure); };
        const auto visit = [&](auto&& self, const Source::Anchor& anchor, const NativeBindings* inherited) -> void
        {
            auto* container = dynamic_cast<IContainer*>(anchor.Get());
            if (!container)
                return;
            if (container->GetKind() == IContainer::ContainerKind::Blueprint)
                return;
            if (!container->NativeCatalogue && inherited != this)
                container->NativeCatalogue = inherited;
            const auto& registry =
                container->NativeCatalogue ? *static_cast<const NativeBindings*>(container->NativeCatalogue) : *this;
            container->NativeLayout = TypeInfo();
            container->NativeBases.Clear();
            container->NativeDescriptor = nullptr;
            for (const auto& section : container->Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("NativeCppType")))
                        for (const auto& token : attribute.Arguments)
                            if (token.text.Length() > 1 && token.text[0] == '"')
                            {
                                const auto name = token.text.Substring(1, token.text.Length() - 2);
                                const VE_Reflect::Type* found = nullptr;
                                for (const auto& module : registry._modules)
                                    for (const auto& type : module.Module->Types)
                                        if (name.Equals(Text(type.Name)))
                                        {
                                            if (found && found != &type)
                                            {
                                                error = Text("Ambiguous native type projection: ");
                                                error.Append(name.CStr());
                                                return;
                                            }
                                            found = &type;
                                        }
                                if (!found || found->Size <= 0 || found->Alignment <= 0)
                                {
                                    error = Text("Missing compiler native layout: ");
                                    error.Append(name.CStr());
                                    return;
                                }
                                if ((container->GetKind() == IContainer::ContainerKind::Enum) !=
                                    (found->Category == K::Enum))
                                {
                                    error = Text("Native type category does not match declaration: ");
                                    error.Append(name.CStr());
                                    return;
                                }
                                if (found->Category == K::Enum)
                                {
                                    const auto* enumeration = dynamic_cast<const EnumDeclaration*>(container);
                                    if (!enumeration || !Scalar(enumeration->UnderlyingType, found->Underlying, 0))
                                    {
                                        error = Text("Native enum underlying type does not match: ");
                                        error.Append(name.CStr());
                                        return;
                                    }
                                    container->NativeDescriptor = found;
                                    container->NativeLayout.NativeSymbol = found->Symbol;
                                    container->NativeLayout.NativeSize = static_cast<size_t>(found->Size);
                                    container->NativeLayout.NativeAlignment = static_cast<size_t>(found->Alignment);
                                }
                                if (found->Category == K::Record)
                                {
                                    container->NativeDescriptor = found;
                                    container->NativeLayout.NativeSymbol = found->Symbol;
                                    container->NativeLayout.NativeSize = static_cast<size_t>(found->Size);
                                    container->NativeLayout.NativeAlignment = static_cast<size_t>(found->Alignment);
                                    container->NativeLayout.NativeRequiresLifetime =
                                        !(found->Flags & VE_Reflect::TrivialStorage);
                                    const auto ancestors =
                                        [&](auto&& recurse, const VE_Reflect::Type& type, size_t depth) -> void
                                    {
                                        if (depth > 64)
                                            return;
                                        for (const auto& base : type.Bases)
                                            if (base.Accessibility == VE_Reflect::Access::Public)
                                            {
                                                Text name(base.Name);
                                                bool known = false;
                                                for (const auto& old : container->NativeBases)
                                                    if (old.Equals(name))
                                                        known = true;
                                                if (known)
                                                    continue;
                                                container->NativeBases.Add(name);
                                                for (const auto& entry : registry._modules)
                                                    for (const auto& parent : entry.Module->Types)
                                                        if (name.Equals(Text(parent.Name)))
                                                            recurse(recurse, parent, depth + 1);
                                            }
                                    };
                                    ancestors(ancestors, *found, 0);
                                }
                            }
            for (const auto& child : container->Declarations)
                self(self, child, &registry);
        };
        for (const auto& anchor : source.Anchors)
            visit(visit, anchor, this);
        if (error.Length())
            return false;
        FunctionLookup lookup(source);
        const auto resolve = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            auto* container = dynamic_cast<IContainer*>(anchor.Get());
            if (!container || container->GetKind() == IContainer::ContainerKind::Blueprint)
                return;
            const auto& registry =
                container->NativeCatalogue ? *static_cast<const NativeBindings*>(container->NativeCatalogue) : *this;
            for (auto& field : container->Fields)
            {
                auto* variable = static_cast<VariableDeclaration*>(field.Get());
                if (!variable)
                    continue;
                variable->HasNativeField = false;
                if (container->NativeLayout.NativeSymbol)
                    for (const auto& entry : registry._modules)
                        for (const auto& native : entry.Module->Types)
                            if (native.Symbol == container->NativeLayout.NativeSymbol)
                                for (const auto& member : native.Fields)
                                    if (variable->Name.Equals(Text(member.Name)))
                                    {
                                        variable->HasNativeField = true;
                                        variable->NativeFieldOffsetBits = member.OffsetBits;
                                        variable->NativeFieldBitWidth = member.BitWidth;
                                        variable->NativeFieldStatic = (member.Flags & VE_Reflect::Static) != 0;
                                        variable->NativeFieldBit = (member.Flags & VE_Reflect::BitField) != 0;
                                        variable->NativeFieldAccessible =
                                            member.Accessibility == VE_Reflect::Access::Public &&
                                            (member.Address || variable->NativeFieldBit);
                                    }
                auto requested = TypeInfo::FromName(variable->DeclaredType.Name.CStr());
                requested.ArrayShape = variable->DeclaredType.ArrayShape;
                const auto type = lookup.ResolveType(requested, container);
                if (type.NativeSymbol || variable->DeclaredType.NativeSymbol)
                    variable->DeclaredType = type;
            }
            for (const auto& child : container->Declarations)
                self(self, child);
            for (const auto& property : container->Properties)
            {
                auto* p = static_cast<PropertyDeclaration*>(property.Get());
                if (p && p->Getter)
                    self(self, p->Getter);
                if (p && p->Setter)
                    self(self, p->Setter);
            }
        };
        for (const auto& anchor : source.Anchors)
            resolve(resolve, anchor);
        return true;
    }
    const VE_Reflect::Function* NativeBindings::Resolve(const AssemblyProgram::Callee& callee,
                                                        NativeBindingDiagnostic& error) const
    {
        if (callee.Declaration && callee.Declaration->NativeCatalogue && callee.Declaration->NativeCatalogue != this)
            return static_cast<const NativeBindings*>(callee.Declaration->NativeCatalogue)->Resolve(callee, error);
        NativeBindingDiagnostic current;
        current.Callee = &callee;
        if (!callee.Declaration)
        {
            current.Error = NativeBindingError::MissingDeclaration;
            error = current;
            return nullptr;
        }
        Text lifecycle;
        bool copyConstructor = false;
        for (const auto& section : callee.Declaration->Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("NativeCppConstructor")) ||
                    attribute.Name.Equals(Text("NativeCppCopyConstructor")))
                {
                    copyConstructor = attribute.Name.Equals(Text("NativeCppCopyConstructor"));
                    for (const auto& token : attribute.Arguments)
                        if (token.text.Length() > 1 && token.text[0] == '"')
                            lifecycle = token.text.Substring(1, token.text.Length() - 2);
                }
        if (lifecycle.Length())
        {
            const VE_Reflect::Function* chosen = nullptr;
            for (const auto& module : _modules)
                for (const auto& function : module.Module->Functions)
                {
                    if (function.Kind != VE_Reflect::FunctionKind::Constructor || !Name(module, function).Length())
                        continue;
                    if (strchr(lifecycle.CStr(), '(') ? !SignatureMatches(lifecycle, function)
                                                      : !lifecycle.Equals(Text(function.Owner)))
                        continue;
                    if (copyConstructor && !(function.Flags & VE_Reflect::CopyConstructor))
                        continue;
                    ++current.Candidates;
                    current.Closest = &function;
                    bool match = function.Parameters.Count == callee.Declaration->InputPins.Count();
                    for (size_t n = 0; match && n < function.Parameters.Count; ++n)
                    {
                        const auto* pin = callee.Declaration->GetInputPin(n);
                        match = copyConstructor ? pin->DeclaredType.Type == TypeInfo::Kind::Graph && pin->IsReference
                                                : Parameter(*pin, function.Parameters[n].Type, false);
                    }
                    if (match && function.Construct && function.Accessibility == VE_Reflect::Access::Public &&
                        !(function.Flags & VE_Reflect::Deleted))
                    {
                        if (chosen == &function)
                            continue;
                        chosen = &function;
                        ++current.Matches;
                    }
                }
            if (current.Matches == 1)
            {
                error = current;
                return chosen;
            }
            current.Error = current.Matches   ? NativeBindingError::AmbiguousSignature
                            : current.Closest ? NativeBindingError::UnsupportedSignature
                                              : NativeBindingError::NoMatchingSignature;
            error = current;
            return nullptr;
        }
        Text contractError;
        if (!ExternalSignature::Validate(callee.TargetDeclaration ? *callee.TargetDeclaration : *callee.Declaration,
                                         contractError) ||
            !ExternalSignature::Validate(*callee.Declaration, contractError))
        {
            current.Error = NativeBindingError::InvalidExternalSignature;
            error = current;
            return nullptr;
        }
        const auto selector = Select(callee);
        size_t closest = SIZE_MAX;
        if (!selector.Valid)
        {
            current.Error = NativeBindingError::InvalidExternal;
            error = current;
            return nullptr;
        }
        const VE_Reflect::Function* chosen = nullptr;
        for (const auto& entry : _modules)
            for (const auto& function : entry.Module->Functions)
            {
                if (selector.Signature.Length()
                        ? !SignatureMatches(selector.Signature, function)
                        : !(selector.ExplicitName ? Dotted(function.QualifiedName) : Name(entry, function))
                               .Equals(selector.Name))
                    continue;
                // An owner-filtered module never exposes functions outside that owner,
                // even through an exact native-signature selector.
                if (!Name(entry, function).Length())
                    continue;
                ++current.Candidates;
                size_t distance = 0;
                const bool match = Match(*callee.Declaration, function, distance);
                if (distance < closest)
                {
                    closest = distance;
                    current.Closest = &function;
                }
                if (match && Callable(function))
                {
                    if (chosen == &function)
                        continue;
                    chosen = &function;
                    ++current.Matches;
                }
            }
        if (current.Matches != 1)
        {
            current.Error = current.Matches ? NativeBindingError::AmbiguousSignature
                                            : (current.Closest && !Callable(*current.Closest) && closest == 0
                                                   ? NativeBindingError::UnsupportedSignature
                                                   : NativeBindingError::NoMatchingSignature);
            error = current;
            return nullptr;
        }
        error = current;
        return chosen;
    }
    bool NativeBindings::Link(const AssemblyProgram& program,
                              CallBindings& bindings,
                              NativeBindingDiagnostic& error) const
    {
        error = {};
        struct Pending
        {
            const AssemblyProgram::Callee* Callee;
            const VE_Reflect::Function* Function;
        };
        VEUtils::Array<Pending> pending;
        // Resolve every signature before mutating the destination binding table.
        for (const auto& callee : program.Callees)
        {
            const auto* chosen = Resolve(callee, error);
            if (!chosen)
                return false;
            pending.Add({&callee, chosen});
        }
        for (const auto& item : pending)
        {
            const auto status =
                bindings.AddNative(item.Callee->Symbol.CStr(), *item.Function, item.Callee->Declaration);
            if (status != CallError::None)
            {
                error.Error = NativeBindingError::RegisterFailed;
                error.Registration = status;
                error.Callee = item.Callee;
                return false;
            }
        }
        return true;
    }
    AssemblyProgram::Text NativeBindings::Describe(const NativeBindingDiagnostic& error) const
    {
        if (error.Error == NativeBindingError::None)
            return {};
        if (error.Error == NativeBindingError::InvalidExternalSignature && error.Callee && error.Callee->Declaration)
        {
            Text detail;
            const auto& original =
                error.Callee->TargetDeclaration ? *error.Callee->TargetDeclaration : *error.Callee->Declaration;
            if (!ExternalSignature::Validate(original, detail) ||
                !ExternalSignature::Validate(*error.Callee->Declaration, detail))
            {
                Text message("error VSN1002: ");
                message.Append(detail.CStr());
                return message;
            }
        }
        Text message("error VSN1001: Cannot bind native callable ");
        if (error.Callee)
            message.Append(error.Callee->DisplayName.CStr());
        message.Append(error.Error == NativeBindingError::AmbiguousSignature
                           ? ": more than one exact C++ signature matches."
                       : error.Error == NativeBindingError::UnsupportedSignature
                           ? ": matching C++ signature has no supported invocation bridge."
                       : error.Error == NativeBindingError::RegisterFailed     ? ": native call registration failed."
                       : error.Error == NativeBindingError::MissingDeclaration ? ": VoidScript declaration is missing."
                       : error.Error == NativeBindingError::InvalidExternal
                           ? ": invalid or unsupported External backend; this catalogue binds C++ only."
                           : ": no exact C++ signature matches.");
        if (error.Callee && error.Callee->Declaration)
        {
            message.Append("\nVoidScript: ");
            message.Append(error.Callee->Declaration->Generate().CStr());
        }
        if (error.Closest)
        {
            message.Append("\nClosest: ");
            message.Append(error.Closest->Signature);
            if (error.Closest->UnavailableReason && *error.Closest->UnavailableReason)
            {
                message.Append("\nReason: ");
                message.Append(error.Closest->UnavailableReason);
            }
        }
        if (error.Callee)
        {
            const auto selector = Select(*error.Callee);
            for (const auto& entry : _modules)
                for (const auto& function : entry.Module->Functions)
                    if ((selector.ExplicitName ? Dotted(function.QualifiedName) : Name(entry, function))
                            .Equals(selector.Name) &&
                        &function != error.Closest)
                    {
                        message.Append("\nCandidate: ");
                        message.Append(function.Signature);
                    }
        }
        message.Append(
            "\nNo implicit native conversion is performed; use a VoidScript converter node or an exact External C++ signature.");
        return message;
    }
} // namespace VoidScriptRuntime

