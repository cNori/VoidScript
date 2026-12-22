// Immutable function compilation units shared by JIT and ahead-of-time backends.
#include "Internal/LoweringBuilder.h"
#include "ExternalSignature.h"

NodeLowerer::Result NodeLowerer::PrepareFunction(const Source& source,
                                                 const NodeDeclaration& node,
                                                 const NodeDeclaration* original)
{
    FunctionLookup::CompilationScope lookup(source);
    Builder::CacheScope cache(source);
    original = original ? original : &node;
    Result result;
    Builder builder(node, FindOwner(source, *original), nullptr, nullptr, &source, original);
    if (!builder.SetupSlots())
    {
        result.Error = builder._error;
        result.Position = builder._failurePosition;
        return result;
    }
    result.Optimized = static_cast<AssemblyProgram&&>(builder._program);
    result.Optimized.VersionKey = FunctionVersion::CallableKey(result.Optimized);
    result.Optimized.SourceDeclaration = original;
    result.Optimized.IsDeferred = true;
    result.Success = true;
    return result;
}

NodeLowerer::Result NodeLowerer::CompileFunction(const Source& source, const AssemblyProgram& signature, bool optimize)
{
    Result result;
    if (!signature.Declaration)
    {
        result.Error = Text("Function has no source declaration.");
        return result;
    }
    FunctionLookup::CompilationScope lookup(source);
    Builder::CacheScope cache(source);
    const auto* original = signature.SourceDeclaration ? signature.SourceDeclaration : signature.Declaration;
    result = LowerOwned(
        *signature.Declaration, FindOwner(source, *original), optimize, nullptr, &source, false, false, original,
        source.GeneratedContext ? AssemblyValidator::Storage::NativeCpp : AssemblyValidator::Storage::Vasm);
    if (result.Success)
    {
        auto& body = result.Optimized;
        body.Name = signature.Name;
        body.Owner = signature.Owner;
        body.ReceiverType = signature.ReceiverType;
        body.IsExported = signature.IsExported;
        body.SpecializationKey = signature.SpecializationKey;
        for (const auto& owner : signature.DeclarationOwners)
            body.DeclarationOwners.Add(owner);
        body.VersionKey = FunctionVersion::CallableKey(signature);
        body.SourceDeclaration = original;
        body.IsDeferred = false;
        body.IsOptimized = optimize;
    }
    return result;
}

NodeLowerer::Module NodeLowerer::CompileReachable(const Module& prepared,
                                                  const Source& source,
                                                  const AssemblyProgram& root)
{
    const Source& symbols = prepared.Symbols(source);
    Module result = prepared;
    result.Success = false;
    VEUtils::Array<size_t> pending;
    const auto require = [&](const AssemblyProgram& signature) -> size_t
    {
        for (size_t i = 0; i < result.Functions.Count(); ++i)
            if (result.Functions[i].Declaration == signature.Declaration)
                return i;
        result.Functions.Add(signature);
        return result.Functions.Count() - 1;
    };
    const size_t rootIndex = require(root);
    result.Functions[rootIndex] = root;
    pending.Add(rootIndex);
    for (size_t n = 0; n < pending.Count(); ++n)
    {
        const size_t index = pending[n];
        if (result.Functions[index].IsDeferred || !result.Functions[index].IsOptimized)
        {
            auto body = CompileFunction(symbols, result.Functions[index], true);
            if (!body.Success)
            {
                result.Error = body.Error;
                result.Position = body.Position;
                return result;
            }
            result.Functions[index] = static_cast<AssemblyProgram&&>(body.Optimized);
        }
        // Copy metadata before growing Functions: its backing array may move.
        const auto callees = result.Functions[index].Callees;
        const auto code = result.Functions[index].Code;
        const auto callbacks = result.Functions[index].Callbacks;
        const auto enqueue = [&](const NodeDeclaration* declaration, const NodeDeclaration* original) -> bool
        {
            if (!declaration || declaration->Type == NodeDeclaration::Event || ExternalSignature::IsCpp(*declaration))
                return true;
            size_t target = SIZE_MAX;
            for (size_t i = 0; i < result.Functions.Count(); ++i)
                if (result.Functions[i].Declaration == declaration)
                    target = i;
            if (target == SIZE_MAX)
            {
                auto signature = PrepareFunction(symbols, *declaration, original);
                if (!signature.Success)
                {
                    result.Error = signature.Error;
                    result.Position = signature.Position;
                    return false;
                }
                signature.Optimized.SpecializationKey = TypeFormat::SyntheticName(declaration->Generate());
                target = require(signature.Optimized);
            }
            for (const auto old : pending)
                if (old == target)
                    return true;
            pending.Add(target);
            return true;
        };
        for (const auto& callee : callees)
            if (!enqueue(callee.Declaration, callee.TargetDeclaration))
                return result;
        for (const auto& instruction : code)
            if (instruction.Kind == AssemblyInstruction::Call && instruction.Paramiters.Count())
                if (!enqueue(instruction.Paramiters[0].CallableDeclaration, nullptr))
                    return result;
        for (const auto& callback : callbacks)
            if (!enqueue(callback.Declaration, nullptr))
                return result;
    }
    // Drop unused signatures, so every exported body in this unit is complete.
    VEUtils::Array<AssemblyProgram> functions;
    for (const auto index : pending)
        functions.Add(result.Functions[index]);
    result.Functions = static_cast<decltype(functions)&&>(functions);
    result.HasDeferredBodies = false;
    result.IsOptimized = true;
    result.Success = true;
    return result;
}

namespace
{
    using VersionText = AssemblyProgram::Text;
    VersionText Semantic(const VersionText& text, bool header = false)
    {
        VersionText result;
        int round = 0, square = 0;
        for (const auto& token : Tokenizer::Tokenize(text))
        {
            if (token.IsTrivia() || token.kind == Tokenizer::Token::EndOfFile)
                continue;
            if (header && !round && !square && token.text.Equals(VersionText("{")))
                break;
            if (token.text.Equals(VersionText("(")))
                ++round;
            if (token.text.Equals(VersionText(")")))
                --round;
            if (token.text.Equals(VersionText("[")))
                ++square;
            if (token.text.Equals(VersionText("]")))
                --square;
            result.Append(token.text);
            result.Append("\x1f");
        }
        return result;
    }
    template <class Visitor> void WalkVersion(const Source& source, Visitor visit)
    {
        const auto walk = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return;
            visit(*container);
            for (const auto& property : container->Properties)
                self(self, property);
            for (const auto& child : container->Declarations)
                self(self, child);
        };
        for (const auto& anchor : source.Anchors)
            walk(walk, anchor);
    }
    VersionText VersionSchema(const Source& source)
    {
        VersionText result;
        WalkVersion(source,
                    [&](const IContainer& container)
                    {
                        result.Append(DeclarationNames::Qualified(&source, container));
                        result.Append(Semantic(container.Generate(), true));
                        result.Append(container.LexicalNamespace);
                        for (const auto& use : container.LexicalUsings)
                            result.Append(use);
                        if (!dynamic_cast<const NodeDeclaration*>(&container))
                            for (const auto& field : container.Fields)
                                result.Append(Semantic(field->Generate()));
                        result.Append("\x1e");
                    });
        return result;
    }
} // namespace
AssemblyProgram::Text NodeLowerer::FunctionVersion::CallableKey(const AssemblyProgram& function)
{
    if (!function.VersionKey.IsEmpty())
        return function.VersionKey;
    VersionText key = function.Owner;
    key.Append(".");
    key.Append(function.Name);
    if (function.Declaration)
        key.Append(Semantic(function.Declaration->Generate(), true));
    key.Append(function.SpecializationKey);
    return key;
}
NodeLowerer::FunctionVersion NodeLowerer::FunctionVersion::Capture(const Module& module, const Source& source)
{
    FunctionVersion result;
    const Source& symbols = module.Symbols(source);
    result.Schema = VersionSchema(symbols);
    const auto add = [&](const NodeDeclaration* declaration)
    {
        if (!declaration)
            return;
        Dependency dependency;
        dependency.Name = DeclarationNames::Qualified(&symbols, *declaration);
        dependency.Name.Append(Semantic(declaration->Generate(), true));
        dependency.Tokens = Semantic(declaration->Generate());
        for (const auto& old : result.Dependencies)
            if (old.Name.Equals(dependency.Name) && old.Tokens.Equals(dependency.Tokens))
                return;
        result.Dependencies.Add(dependency);
    };
    for (const auto& function : module.Functions)
        if (!function.IsDeferred)
        {
            add(function.SourceDeclaration ? function.SourceDeclaration : function.Declaration);
            for (const auto* dependency : function.SourceDependencies)
                add(dependency);
        }
    return result;
}
NodeLowerer::FunctionVersion NodeLowerer::FunctionVersion::Describe(const Module& module, const Source& original)
{
    const Source& source = module.Symbols(original);
    FunctionVersion result;
    result.Schema = VersionSchema(source);
    WalkVersion(source,
                [&](const IContainer& container)
                {
                    const auto* node = dynamic_cast<const NodeDeclaration*>(&container);
                    if (!node)
                        return;
                    Dependency dependency;
                    dependency.Name = DeclarationNames::Qualified(&source, *node);
                    dependency.Name.Append(Semantic(node->Generate(), true));
                    dependency.Tokens = Semantic(node->Generate());
                    result.Dependencies.Add(static_cast<Dependency&&>(dependency));
                });
    return result;
}
bool NodeLowerer::FunctionVersion::Matches(const FunctionVersion& source) const
{
    if (!Schema.Equals(source.Schema))
        return false;
    for (const auto& dependency : Dependencies)
    {
        bool found = false;
        for (const auto& candidate : source.Dependencies)
            if (candidate.Name.Equals(dependency.Name) && candidate.Tokens.Equals(dependency.Tokens))
            {
                found = true;
                break;
            }
        if (!found)
            return false;
    }
    return true;
}
bool NodeLowerer::FunctionVersion::Matches(const Module& module, const Source& source) const
{
    return Matches(Describe(module, source));
}
