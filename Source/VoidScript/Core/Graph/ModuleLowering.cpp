#include "Internal/LoweringBuilder.h"
#include "TemplateExpander.h"
#include "ExternalSignature.h"
#include "ProgramEntry.h"
#include "DeclarationValidation.h"
#include "AttributeValidation.h"

const IContainer* NodeLowerer::FindOwner(const Source& source, const NodeDeclaration& target)
{
    const IContainer* found = nullptr;
    if (FunctionLookup::CachedOwner(source, target, found))
        return found;
    const auto visit = [&](auto&& self, const Source::Anchor& anchor, const IContainer* parent) -> void
    {
        const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
        if (!container)
            return;
        if (container == &target)
        {
            found = parent;
            return;
        }
        for (const auto& property : container->Properties)
        {
            const auto* prop = static_cast<const PropertyDeclaration*>(property.Get());
            if (prop->GetGetter() == &target || prop->GetSetter() == &target)
            {
                found = container;
                return;
            }
        }
        for (const auto& child : container->Declarations)
            self(self, child, container);
    };
    for (const auto& anchor : source.Anchors)
        visit(visit, anchor, nullptr);
    return found;
}
NodeLowerer::Module NodeLowerer::LowerModule(
    const Source& source, bool optimize, const CompilationScheduler* scheduler, bool executable, bool deferBodies)
{
    return LowerModule(source, optimize, scheduler, executable, deferBodies, source.GeneratedContext ? AssemblyValidator::Storage::NativeCpp : AssemblyValidator::Storage::Vasm);
}

NodeLowerer::Module NodeLowerer::LowerModule(
    const Source& source, bool optimize, const CompilationScheduler* scheduler, bool executable, bool deferBodies,
    AssemblyValidator::Storage storage)
{
    if (!source.HasErrors())
    {
        AttributeValidation::Issue attributeIssue;
        VEUtils::Array<AttributeValidation::Issue> attributeIssues;
        if (!AttributeValidation::Validate(source, attributeIssue, &attributeIssues))
        {
            Module result;
            result.SourceOwners = source.Anchors;
            for (const auto& issue : attributeIssues)
            {
                ErrorPosition position;
                position.Declaration = issue.Declaration;
                position.Line = issue.Line;
                position.Column = issue.Column;
                result.Issues.Add({issue.Message, position});
            }
            result.Error = attributeIssue.Message;
            result.Position.Declaration = attributeIssue.Declaration;
            result.Position.Line = attributeIssue.Line;
            result.Position.Column = attributeIssue.Column;
            if (result.Issues.Count())
            {
                result.Error = result.Issues[0].Message;
                result.Position = result.Issues[0].Position;
            }
            return result;
        }
        DeclarationValidation::Issue issue;
        VEUtils::Array<DeclarationValidation::Issue> declarationIssues;
        if (!DeclarationValidation::Validate(source, issue, &declarationIssues))
        {
            Module result;
            result.SourceOwners = source.Anchors;
            const auto typeNamePosition = [](const IContainer& declaration, size_t& line, size_t& column)
            {
                bool afterKind = false;
                for (const auto& token : Tokenizer::Tokenize(declaration.Generate()))
                {
                    if (token.IsTrivia())
                        continue;
                    if (afterKind && token.text.Equals(declaration.Name))
                    {
                        line = size_t(token.line) + 1;
                        column = size_t(token.col) + 1;
                        return;
                    }
                    const auto& word = token.text;
                    afterKind = word.Equals(Text("graph")) || word.Equals(Text("struct")) ||
                                word.Equals(Text("interface")) || word.Equals(Text("blueprint")) ||
                                word.Equals(Text("library")) || word.Equals(Text("liblary")) ||
                                word.Equals(Text("enum"));
                }
            };
            for (const auto& issue : declarationIssues)
            {
                result.Error = issue.Message;
                result.Position.Declaration = issue.Declaration;
                if (issue.PreviousDeclaration)
                {
                    typeNamePosition(*issue.Declaration, result.Position.Line, result.Position.Column);
                    RelatedPosition previous;
                    previous.Declaration = issue.PreviousDeclaration;
                    previous.Message = Text("Previous declaration is here.");
                    typeNamePosition(*previous.Declaration, previous.Line, previous.Column);
                    result.Position.Related.Add(previous);
                }
                else if (issue.Declaration)
                {
                    // A qualified name spans several tokens (UI, '.', Component).
                    // Match that sequence so a dependency error keeps its real file.
                    decltype(Tokenizer::Tokenize(issue.Token)) wanted, actual;
                    for (const auto& token : Tokenizer::Tokenize(issue.Token))
                        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                            wanted.Add(token);
                    for (const auto& token : Tokenizer::Tokenize(issue.Declaration->Generate()))
                        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                            actual.Add(token);
                    for (size_t n = 0; wanted.Count() && n + wanted.Count() <= actual.Count(); ++n)
                    {
                        bool matches = true;
                        for (size_t k = 0; k < wanted.Count(); ++k)
                            if (!actual[n + k].text.Equals(wanted[k].text))
                            {
                                matches = false;
                                break;
                            }
                        if (matches)
                        {
                            result.Position.Line = actual[n].line + 1;
                            result.Position.Column = actual[n].col + 1;
                            break;
                        }
                    }
                }
                result.Issues.Add({result.Error, result.Position});
                result.Position = ErrorPosition();
            }
            result.Error = result.Issues[0].Message;
            result.Position = result.Issues[0].Position;
            return result;
        }
    }
    if (!source.TemplatesExpanded && TemplateExpander::Needed(source))
    {
        auto expanded = TemplateExpander::Expand(source);
        if (!expanded.Success)
        {
            Module result;
            result.Error = expanded.Error;
            return result;
        }
        auto result = LowerModule(*expanded.SourceFile, optimize, scheduler, executable, deferBodies, storage);
        result.ExpandedSource = expanded.SourceFile;
        return result;
    }
    FunctionLookup::CompilationScope lookupScope(source);
    Builder::CacheScope bodyScope(source);
    Module result;
    result.SourceOwners = source.Anchors;
    result.HasDeferredBodies = deferBodies;
    result.IsOptimized = optimize && !deferBodies;
    struct PendingFunction
    {
        const NodeDeclaration* Node;
        const IContainer* Owner;
        Text Prefix, CallableOwner;
        bool Exported;
    };
    VEUtils::Array<PendingFunction> pending;
    if (source.HasErrors())
    {
        result.Error = Text("Cannot lower a module with parse errors.");
        return result;
    }
    if (!executable)
    {
        const auto entries = ProgramEntry::Collect(source);
        if (entries.Count())
        {
            result.Error = Text(
                "[ProgramEnttry] is not allowed in library builds. Remove the attribute and call the library node explicitly from the host.");
            result.Position.Declaration = entries[0].Declaration;
            for (const auto& token : Tokenizer::Tokenize(entries[0].Declaration->Generate()))
                if (token.kind == Tokenizer::Token::Identifier && token.text.Equals(Text("ProgramEnttry")))
                {
                    result.Position.Line = token.line + 1;
                    result.Position.Column = token.col + 1;
                    break;
                }
            return result;
        }
    }
    const IContainer* invalidEntry = nullptr;
    if (executable && !ProgramEntry::Find(source, result.ProgramEntryOwner, result.Error, &invalidEntry))
    {
        result.Position.Declaration = invalidEntry;
        if (invalidEntry)
            for (const auto& token : Tokenizer::Tokenize(invalidEntry->Generate()))
                if (token.kind == Tokenizer::Token::Identifier && token.text.Equals(Text("ProgramEnttry")))
                {
                    result.Position.Line = token.line + 1;
                    result.Position.Column = token.col + 1;
                    break;
                }
        return result;
    }
    const auto visit = [&](auto&& self,
                           const Source::Anchor& anchor,
                           const IContainer* parent,
                           const Text& prefix,
                           bool inheritedExport) -> bool
    {
        const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
        if (!container)
            return true;
        if (container->GetKind() == IContainer::ContainerKind::Tag)
            return true; // Metadata has no executable body or runtime storage.
        if (container->TemplateParameters.Count() || container->GetKind() == IContainer::ContainerKind::Blueprint)
        {
            result.Templates.Add(anchor);
            return true;
        }
        bool exported = inheritedExport;
        for (const auto& section : container->Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("Export")))
                    exported = true;
        if (container->IsCompilerDefault && !container->NativeLayout.NativeSymbol &&
            container->GetKind() != IContainer::ContainerKind::Struct &&
            container->GetKind() != IContainer::ContainerKind::Library)
            return true; // Keep value layouts and imported library storage; callable bodies remain demand-driven.
        if (const auto* node = dynamic_cast<const NodeDeclaration*>(container))
        {
            // Macros have no independently callable runtime body. Retain the
            // declaration for call-site expansion, just like dependent array and
            // Wildcard templates; an unused macro must not fail the whole file.
            if (node->Type == NodeDeclaration::Macro)
            {
                result.Templates.Add(anchor);
                return true;
            }
            Text callable = DeclarationNames::Qualify(*node, prefix);
            size_t dot = callable.Length();
            while (dot && callable[dot - 1] != '.')
                --dot;
            const Text callableOwner = dot ? callable.Substring(0, dot - 1) : Text();
            if (node->Type == NodeDeclaration::Event || ExternalSignature::IsCpp(*node))
            {
                if (!ExternalSignature::Validate(*node, result.Error))
                    return false;
                Module::Event event;
                event.Declaration = anchor;
                event.Owner = callableOwner;
                event.Name = node->Name;
                result.Events.Add(event);
                return true;
            }
            for (size_t p = 0; p < node->Pins.Count(); ++p)
                if (node->GetPin(p)->DeclaredType.IsWildcard() && !node->IsClosedTemplateInstance)
                {
                    result.Templates.Add(anchor);
                    return true;
                }
            for (size_t p = 0; p < node->Pins.Count(); ++p)
                for (const auto& token : Tokenizer::Tokenize(node->GetPin(p)->DeclaredType.ArrayShape))
                    if (token.kind == Tokenizer::Token::Identifier)
                    {
                        result.Templates.Add(anchor);
                        return true;
                    }
            pending.Add(PendingFunction{node, parent, prefix, callableOwner, exported});
            // Reserve stable output order before any worker starts. Accessors
            // can rename these placeholders without depending on completion order.
            result.Functions.Add(AssemblyProgram());
            return true;
        }
        Text qualified = DeclarationNames::Qualify(*container, prefix);
        Data data;
        data.Declaration = container;
        data.Name = qualified;
        data.Kind = container->GetKind();
        data.IsExported = exported;
        const auto text = container->Generate();
        const auto tokens = Tokenizer::Tokenize(text);
        int round = 0, square = 0;
        for (const auto& token : tokens)
        {
            if (token.text.Equals(Text("{")) && !round && !square)
                break;
            data.Header.Append(token.text.CStr());
            if (token.text.Equals(Text("(")))
                ++round;
            else if (token.text.Equals(Text(")")))
                --round;
            if (token.text.Equals(Text("[")))
                ++square;
            else if (token.text.Equals(Text("]")))
                --square;
        }
        if (container->GetKind() != IContainer::ContainerKind::Library)
        {
            Text base;
            bool bases = false;
            int bracket = 0;
            const auto headerTokens = Tokenizer::Tokenize(data.Header);
            for (const auto& token : headerTokens)
            {
                if (token.text.Equals(Text("[")))
                    ++bracket;
                if (!bracket && token.text.Equals(Text(":")))
                {
                    bases = true;
                    continue;
                }
                if (bases && !bracket && token.text.Equals(Text(",")))
                {
                    if (base.Length())
                        data.Bases.Add(TypeInfo::FromName(base.CStr()));
                    base.Clear();
                    continue;
                }
                if (bases && !token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                    base.Append(token.text.CStr());
                if (token.text.Equals(Text("]")))
                    --bracket;
            }
            if (base.Length())
                data.Bases.Add(TypeInfo::FromName(base.CStr()));
        }
        if (const auto* structure = dynamic_cast<const StructDeclaration*>(container))
        {
            if (structure->IsUnion)
            {
                TypeInfo type;
                structure->TryGetTypeInfo(type);
                type.Name = qualified;
                MemoryLayout::Info layout;
                if (!MemoryLayout::Get(type, &source, structure, layout))
                {
                    result.Error = Text("Union members require fixed, non-owning value storage: ");
                    result.Error.Append(qualified);
                    return false;
                }
            }
            data.Bases = structure->BaseTypes;
            for (auto& base : data.Bases)
                base = FunctionLookup(source, structure).ResolveType(base);
            TypeInfo builtinStorage;
            if (structure->HasLiteralBase && !TypeInfo::TryBuiltin(qualified.CStr(), builtinStorage))
            {
                AssemblyProgram::Field storage;
                storage.Name = Text("self");
                storage.Owner = qualified;
                storage.Type = structure->LiteralBase;
                storage.Type.IsLiteralType = true;
                storage.IsImplicitLiteral = true;
                data.Fields.Add(storage);
            }
        }
        for (size_t i = 0; i < container->Fields.Count(); ++i)
        {
            const auto* field = container->GetField(i);
            AssemblyProgram::Field copy;
            copy.IsGlobal = data.Kind == IContainer::ContainerKind::Library;
            copy.Name = copy.IsGlobal ? AssemblyProgram::GlobalName(qualified, field->Name) : field->Name;
            copy.Owner = qualified;
            copy.Type = FunctionLookup(source, container).ResolveType(field->DeclaredType);
            copy.IsReadOnly = field->IsConst;
            copy.Declaration = field;
            data.Fields.Add(copy);
        }
        result.Containers.Add(static_cast<Data&&>(data));
        if (container->IsCompilerDefault)
        {
            for (const auto& child : container->Declarations)
                if (static_cast<IContainer*>(child.Get())->CompilerValueOperation != IContainer::ValueOperation::None)
                    if (!self(self, child, container, qualified, exported))
                        return false;
            return true;
        }
        for (const auto& child : container->Declarations)
            if (!self(self, child, container, qualified, exported))
                return false;
        for (const auto& property : container->Properties)
        {
            const auto* prop = static_cast<const PropertyDeclaration*>(property.Get());
            for (int a = 0; a < 2; ++a)
            {
                const auto& accessor = a ? prop->Setter : prop->Getter;
                if (!accessor)
                    continue;
                const size_t index = result.Functions.Count(), external = result.Events.Count();
                if (!self(self, accessor, container, qualified, exported))
                    return false;
                if (result.Functions.Count() > index)
                {
                    result.Functions[index].Name = prop->Name;
                    result.Functions[index].Name.Append(accessor.Get() == prop->Getter.Get() ? "_get" : "_set");
                }
                if (result.Events.Count() > external)
                    result.Events[external].Owner = DeclarationNames::Join(qualified, prop->Name);
            }
        }
        return true;
    };
    for (const auto& anchor : source.Anchors)
        if (!visit(visit, anchor, nullptr, Text(), false))
            return result;
    // Discover the immutable work list before dispatching. Workers never resize
    // shared arrays and publish only to their own result slot.
    VEUtils::Array<Result> compiled;
    compiled.Resize(pending.Count());
    struct Batch
    {
        const Source* Symbols;
        const VEUtils::Array<PendingFunction>* Pending;
        VEUtils::Array<Result>* Results;
        bool Optimize, Isolated, Deferred;
        AssemblyValidator::Storage Storage;
    } batch{&source, &pending, &compiled, optimize, scheduler && scheduler->Run, deferBodies, storage};
    const auto compile = [](void* data, size_t n)
    {
        auto& b = *static_cast<Batch*>(data);
        const auto& task = (*b.Pending)[n];
        const auto run = [&]()
        {
            auto lowered = b.Deferred ? PrepareFunction(*b.Symbols, *task.Node)
                                      : LowerOwned(*task.Node, task.Owner, b.Optimize, nullptr, b.Symbols, false, true,
                                                   nullptr, b.Storage);
            if (lowered.Success)
            {
                auto& function = lowered.Optimized;
                function.IsExported = task.Exported;
                function.Owner = task.CallableOwner;
                if (function.ReceiverType.Length())
                {
                    function.ReceiverType = CName(task.Prefix);
                    function.ReceiverType.Append("Data");
                }
                // No validation job may see unresolved operand/type metadata.
                AssemblyValidator::Context context;
                context.Symbols = b.Symbols;
                context.Owner = task.Owner;
                context.Scope = task.Node;
                auto valid = AssemblyValidator::Validate(function, context);
                if (!valid.Success)
                {
                    lowered.Success = false;
                    lowered.Error = valid.Failure.Message;
                    lowered.Position = ValidationPosition(*task.Node, function, valid.Failure);
                }
            }
            (*b.Results)[n] = static_cast<Result&&>(lowered);
        };
        try
        {
            if (b.Isolated)
            {
                FunctionLookup::CompilationScope lookup(*b.Symbols);
                Builder::CacheScope bodies(*b.Symbols);
                run();
            }
            else
                run();
        }
        catch (...)
        {
            (*b.Results)[n].Success = false;
            (*b.Results)[n].Error = Text("Function compilation failed with an exception.");
        }
    };
    if (batch.Isolated && pending.Count())
        scheduler->Run(scheduler->Context, pending.Count(), compile, &batch);
    else
        for (size_t n = 0; n < pending.Count(); ++n)
            compile(&batch, n);
    // Merge in source order, preserving accessor names and deterministic errors.
    for (size_t n = 0; n < compiled.Count(); ++n)
    {
        auto& output = compiled[n];
        const auto& task = pending[n];
        if (!output.Success)
        {
            result.Position = output.Position;
            const auto* failed =
                result.Position.SourceDeclaration ? result.Position.SourceDeclaration : result.Position.Declaration;
            if (failed)
                result.Error = QualifiedContainer(&source, *failed);
            else
            {
                result.Error = task.Prefix;
                result.Error.Append(".");
                result.Error.Append(task.Node->Name);
            }
            result.Error.Append(": ");
            result.Error.Append(output.Error);
            bool duplicate = false;
            const auto* declaration = result.Position.SourceDeclaration ? result.Position.SourceDeclaration
                                                                        : result.Position.Declaration;
            for (const auto& issue : result.Issues)
            {
                const auto* previous = issue.Position.SourceDeclaration ? issue.Position.SourceDeclaration
                                                                       : issue.Position.Declaration;
                if (previous == declaration && issue.Message.Equals(result.Error) &&
                    issue.Position.Line == result.Position.Line && issue.Position.Column == result.Position.Column)
                    duplicate = true;
            }
            if (!duplicate)
                result.Issues.Add({result.Error, result.Position});
            continue;
        }
        if (result.Functions[n].Name.Length())
            output.Optimized.Name = result.Functions[n].Name;
        output.Optimized.VersionKey.Clear();
        output.Optimized.VersionKey = FunctionVersion::CallableKey(output.Optimized);
        result.Functions[n] = static_cast<AssemblyProgram&&>(output.Optimized);
    }
    if (result.Issues.Count())
    {
        result.Error = result.Issues[0].Message;
        result.Position = result.Issues[0].Position;
        return result;
    }
    // Retained calls need real function bodies, including standard ASM with addressable
    // parameters and captured-array specializations. Never reinterpret them as host events.
    struct CapturedBody
    {
        const NodeDeclaration* Target = nullptr;
        const NodeDeclaration* Concrete = nullptr;
        Text Spelling;
        Text LiteralBase;
    };
    VEUtils::Array<CapturedBody> capturedBodies;
    for (size_t index = 0; index < result.Functions.Count(); ++index)
    {
        const auto callees = result.Functions[index].Callees;
        for (const auto& callee : callees)
        {
            if (!callee.Declaration ||
                callee.Declaration->Type == NodeDeclaration::Event || ExternalSignature::IsCpp(*callee.Declaration))
                continue;
            bool known = false;
            for (const auto& function : result.Functions)
                if (function.Declaration == callee.Declaration)
                    known = true;
            if (known)
                continue;
            // Repeated count-specialized calls with the same lexical target and
            // concrete source share one body. Otherwise C++ emits duplicate
            // overloads and the VM needlessly compiles identical signatures.
            const Text spelling = callee.Declaration->Generate();
            const NodeDeclaration* canonical = nullptr;
            for (const auto& body : capturedBodies)
                if (body.Target == callee.TargetDeclaration && body.Spelling.Equals(spelling) &&
                    body.LiteralBase.Equals(callee.Declaration->LiteralBaseField))
                {
                    canonical = body.Concrete;
                    break;
                }
            if (canonical)
            {
                for (auto& linked : result.Functions[index].Callees)
                    if (linked.Declaration == callee.Declaration)
                        linked.Declaration = canonical;
                for (auto& instruction : result.Functions[index].Code)
                    for (auto& operand : instruction.Paramiters)
                        if (operand.CallableDeclaration == callee.Declaration)
                            operand.CallableDeclaration = canonical;
                continue;
            }
            const auto* owner = FindOwner(source, callee.TargetDeclaration ? *callee.TargetDeclaration : *callee.Declaration);
            auto lowered = LowerOwned(
                *callee.Declaration, owner, optimize, nullptr, &source, false, false, callee.TargetDeclaration, storage);
            if (!lowered.Success)
            {
                result.Error = lowered.Error;
                result.Position = lowered.Position;
                return result;
            }
            if (callee.Declaration != callee.TargetDeclaration)
                lowered.Optimized.SpecializationKey = TypeFormat::SyntheticName(callee.Declaration->Generate());
            if (owner)
                lowered.Optimized.Owner = DeclarationNames::Qualified(&source, *owner);
            CapturedBody body;
            body.Target = callee.TargetDeclaration;
            body.Concrete = callee.Declaration;
            body.Spelling = spelling;
            body.LiteralBase = callee.Declaration->LiteralBaseField;
            capturedBodies.Add(body);
            result.Functions.Add(static_cast<AssemblyProgram&&>(lowered.Optimized));
        }
    }
    // Flatten storage by declaration, retaining each field's original owner.
    VEUtils::Array<unsigned char> states;
    for (size_t i = 0; i < result.Containers.Count(); ++i)
        states.Add(0);
    const auto flatten = [&](auto&& self, size_t index) -> bool
    {
        auto& data = result.Containers[index];
        if (data.Kind != IContainer::ContainerKind::Struct || states[index] == 2)
            return true;
        if (states[index] == 1)
        {
            result.Error = Text("Cyclic struct extension: ");
            result.Error.Append(data.Name.CStr());
            return false;
        }
        states[index] = 1;
        for (const auto& base : data.Bases)
        {
            size_t found = static_cast<size_t>(-1), matches = 0;
            Text sibling;
            size_t dot = data.Name.Length();
            while (dot && data.Name[dot - 1] != '.')
                --dot;
            if (dot)
            {
                sibling = data.Name.Substring(0, dot);
                sibling.Append(base.Name.CStr());
            }
            // Prefer a sibling in the declaring scope, then an exact qualified/root name.
            for (size_t pass = 0; pass < 2 && !matches; ++pass)
                for (size_t i = 0; i < result.Containers.Count(); ++i)
                    if ((pass == 0 && sibling.Length() && result.Containers[i].Name.Equals(sibling)) ||
                        (pass == 1 && result.Containers[i].Name.Equals(base.Name)))
                    {
                        found = i;
                        ++matches;
                    }
            if (matches != 1 || result.Containers[found].Kind != IContainer::ContainerKind::Struct)
            {
                result.Error = Text("Unknown, ambiguous or non-struct extension base: ");
                result.Error.Append(base.Name.CStr());
                return false;
            }
            if (!self(self, found))
                return false;
            for (const auto& inherited : result.Containers[found].Fields)
            {
                auto field = inherited;
                field.IsInherited = true;
                data.Fields.Add(field);
            }
        }
        for (size_t i = 0; i < data.Fields.Count(); ++i)
            for (size_t j = 0; j < i; ++j)
                if (data.Fields[i].Name.Equals(data.Fields[j].Name))
                {
                    result.Error = Text("Duplicate field in flattened struct ");
                    result.Error.Append(data.Name.CStr());
                    result.Error.Append(": ");
                    result.Error.Append(data.Fields[i].Name.CStr());
                    return false;
                }
        states[index] = 2;
        return true;
    };
    for (size_t i = 0; i < result.Containers.Count(); ++i)
        if (!flatten(flatten, i))
            return result;
    for (size_t i = 0; i < result.Containers.Count(); ++i)
        if (result.Containers[i].Kind == IContainer::ContainerKind::Library)
            for (const auto& field : result.Containers[i].Fields)
                for (size_t j = 0; j < i; ++j)
                    if (result.Containers[j].Kind == IContainer::ContainerKind::Library)
                        for (const auto& other : result.Containers[j].Fields)
                            if (field.Name.Equals(other.Name))
                            {
                                result.Error = Text("Library global symbol collision: ");
                                result.Error.Append(field.Name.CStr());
                                return result;
                            }
    result.Success = true;
    return result;
}
