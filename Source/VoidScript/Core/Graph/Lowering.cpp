// Public function-lowering entry points and validation/optimization pipeline.
#include "Internal/LoweringBuilder.h"
#include "WildcardSpecializer.h"
#ifdef VOIDSCRIPT_COMPILE_PROFILE
#include <time.h>
#define VS_PHASE(name)                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        clock_t now = clock();                                                                                         \
        fprintf(stderr,                                                                                                \
                "PROFILE %s %s %.3f\n",                                                                                \
                declaration.Name.CStr(),                                                                               \
                name,                                                                                                  \
                double(now - profileLast) / CLOCKS_PER_SEC);                                                           \
        profileLast = now;                                                                                             \
    } while (0)
#else
#define VS_PHASE(name) ((void)0)
#endif

thread_local NodeLowerer::Builder::BodyCache* NodeLowerer::Builder::ActiveCache = nullptr;

NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration, bool optimize)
{
    return LowerOwned(declaration, nullptr, optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration, const IContainer& owner, bool optimize)
{
    return LowerOwned(declaration, &owner, optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration,
                                       const Specialization& specialization,
                                       bool optimize)
{
    return LowerOwned(declaration, nullptr, optimize, &specialization);
}
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration,
                                       const IContainer& owner,
                                       const Specialization& specialization,
                                       bool optimize)
{
    return LowerOwned(declaration, &owner, optimize, &specialization);
}
NodeLowerer::Result NodeLowerer::LowerInstance(const NodeInstance& instance, bool optimize)
{
    if (!instance.Node)
    {
        Result result;
        result.Error = Text("Cannot specialize an unbound node instance.");
        return result;
    }
    Specialization specialization;
    for (const auto& pin : instance.Pins)
        if (pin.HasArrayCount)
        {
            const auto* declaration = pin.GetDeclaration();
            if (!declaration)
            {
                Result result;
                result.Error = Text("Array instance pin has no declaration.");
                return result;
            }
            ArrayCount count;
            count.Pin = declaration->Name;
            count.Count = pin.ArrayCount;
            specialization.ArrayCounts.Add(count);
        }
    bool generic = false;
    for (size_t p = 0; p < instance.Node->Pins.Count(); ++p)
        if (instance.Node->GetPin(p)->DeclaredType.IsWildcard())
            generic = true;
    if (generic)
    {
        WildcardSpecializer::Bindings types;
        for (const auto& pin : instance.Pins)
            if (pin.GetDeclaration() && pin.GetDeclaration()->DeclaredType.IsWildcard())
                types.Add(pin.Wildcard);
        const auto specialized = WildcardSpecializer::Generate(*instance.Node, types);
        if (!specialized.Success || specialized.NeedsRuntimeDispatch)
        {
            Result result;
            result.Error = specialized.NeedsRuntimeDispatch
                               ? Text("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules.")
                               : specialized.Error;
            return result;
        }
        auto result = Lower(*static_cast<NodeDeclaration*>(specialized.Declaration.Get()), specialization, optimize);
        if (!result.Success)
            result.Position.GeneratedOwners.Add(specialized.Declaration);
        if (result.Success)
        {
            result.Raw.DeclarationOwners.Add(specialized.Declaration);
            result.Optimized.DeclarationOwners.Add(specialized.Declaration);
            result.Raw.SpecializationKey = result.Optimized.SpecializationKey = specialized.Key;
        }
        return result;
    }
    return Lower(*instance.Node, specialization, optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const Source& source, const NodeDeclaration& declaration, bool optimize)
{
    return LowerOwned(declaration, FindOwner(source, declaration), optimize, nullptr, &source);
}
NodeLowerer::Result NodeLowerer::Lower(const Source& source,
                                       const NodeDeclaration& declaration,
                                       const Specialization& specialization,
                                       bool optimize)
{
    return LowerOwned(declaration, FindOwner(source, declaration), optimize, &specialization, &source);
}
NodeLowerer::Result NodeLowerer::LowerOwned(const NodeDeclaration& declaration,
                                            const IContainer* owner,
                                            bool optimize,
                                            const Specialization* specialization,
                                            const Source* source,
                                            bool retainRaw,
                                            bool deferValidation,
                                            const NodeDeclaration* sourceRoot)
{
#ifdef VOIDSCRIPT_COMPILE_PROFILE
    clock_t profileLast = clock();
#endif
    Result result;
    Builder builder(declaration, owner, specialization, nullptr, source, sourceRoot);
    result.Position = {&declaration, 1, 1};
    if (!builder.Build(result.Raw, result.Error))
    {
        result.Position = builder._failurePosition.Declaration ? builder._failurePosition : builder._cursorPosition;
        return result;
    }
    for (const auto& field : result.Raw.Fields)
        if (field.IsGlobal && field.Declaration && field.Owner.Equals(result.Raw.Owner))
        {
            const auto& root = field.Declaration->Name;
            bool shadowed = false;
            for (const auto& parameter : result.Raw.Parameters)
                if (parameter.Name.Equals(root))
                    shadowed = true;
            for (const auto& local : result.Raw.Slots)
                if (local.Name.Equals(root) || local.SourceName.Equals(root))
                    shadowed = true;
            if (shadowed)
                continue;
            for (auto& instruction : result.Raw.Code)
                if (instruction.Kind != I::Label && instruction.Kind != I::Link)
                    for (size_t n = 0; n < instruction.Paramiters.Count(); ++n)
                    {
                        if ((instruction.Kind == I::Call && n == 0) ||
                            (instruction.Kind == I::Jump && n + 1 == instruction.Paramiters.Count()))
                            continue;
                        auto& text = instruction.Paramiters[n].ParamiterText;
                        if (text.Length() > root.Length() &&
                            (text[root.Length()] == '.' || text[root.Length()] == '[') &&
                            text.Substring(0, root.Length()).Equals(root))
                        {
                            Text mapped = field.Name;
                            mapped.Append(text.Substring(root.Length()));
                            text = static_cast<Text&&>(mapped);
                        }
                    }
        }
    VS_PHASE("build");
    AssemblyValidator::Context context;
    context.Symbols = source;
    context.Owner = owner;
    context.Scope = sourceRoot ? sourceRoot : &declaration;
    const auto resolved = AssemblyValidator::ResolveAndValidate(result.Raw, context);
    if (!resolved.Success)
    {
        result.Error = resolved.Failure.Message;
        result.Position = ValidationPosition(declaration, result.Raw, resolved.Failure);
        return result;
    }
    VS_PHASE("resolve");
    // Qualified references from another container bind to the same global
    // declaration and symbol as accesses inside the declaring library.
    if (source)
    {
        VEUtils::Array<AssemblyProgram::Field> globals;
        const auto collect = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return;
            Text ownerName = DeclarationNames::Qualify(*container, prefix);
            if (container->GetKind() == IContainer::ContainerKind::Library)
                for (size_t f = 0; f < container->Fields.Count(); ++f)
                {
                    const auto* field = container->GetField(f);
                    AssemblyProgram::Field global;
                    global.Name = AssemblyProgram::GlobalName(ownerName, field->Name);
                    global.Owner = ownerName;
                    global.IsGlobal = true;
                    global.Type = FunctionLookup(*source, container).ResolveType(field->DeclaredType);
                    global.IsReadOnly = field->IsConst;
                    global.Declaration = field;
                    globals.Add(global);
                }
            for (const auto& child : container->Declarations)
                self(self, child, ownerName);
        };
        for (const auto& anchor : source->Anchors)
            collect(collect, anchor, Text());
        for (size_t i = 0; i < globals.Count(); ++i)
            for (size_t j = 0; j < i; ++j)
                if (globals[i].Name.Equals(globals[j].Name) && globals[i].Declaration != globals[j].Declaration)
                {
                    result.Error = Text("Library global symbol collision: ");
                    result.Error.Append(globals[i].Name.CStr());
                    return result;
                }
        for (auto& op : result.Raw.Code)
            for (auto& parameter : op.Paramiters)
                if (parameter.Operand == I::OperandKind::Variable && parameter.StorageDeclaration)
                    for (const auto& global : globals)
                        if (global.Declaration == parameter.StorageDeclaration)
                        {
                            for (const auto& local : result.Raw.Slots)
                                if (local.Name.Equals(global.Name) || local.SourceName.Equals(global.Name))
                                {
                                    result.Error = Text("Library global symbol collides with local/parameter: ");
                                    result.Error.Append(global.Name.CStr());
                                    return result;
                                }
                            for (const auto& local : result.Raw.Parameters)
                                if (local.Name.Equals(global.Name))
                                {
                                    result.Error = Text("Library global symbol collides with parameter: ");
                                    result.Error.Append(global.Name.CStr());
                                    return result;
                                }
                            parameter.ParamiterText = global.Name;
                            bool found = false;
                            for (const auto& existing : result.Raw.Fields)
                                if (existing.Declaration == global.Declaration)
                                    found = true;
                            if (!found)
                            {
                                auto typed = global;
                                typed.Type = parameter.DefincionType;
                                result.Raw.Fields.Add(typed);
                            }
                            break;
                        }
    }
    VS_PHASE("globals");
    if (!AssemblyOptimizer::ExpandLinks(result.Raw, result.Error))
        return result;
    VS_PHASE("links");

    result.Optimized = result.Raw;
    if (optimize)
    {
        if (!AssemblyOptimizer::Optimize(result.Optimized, result.Optimization, result.Error, &context))
            return result;
    }
    else
    {
        result.Optimization = AssemblyOptimizer::Stats();
        result.Optimization.Before = result.Optimization.After = result.Raw.Code.Count();
    }
    VS_PHASE("optimize");
    if (retainRaw && optimize && !AssignRegisters(result.Raw, result.Error))
        return result;
    if (!AssignRegisters(result.Optimized, result.Error, optimize))
        return result;
    VS_PHASE("registers");
    if (optimize)
    {
        size_t removed = 0, propagated = 0;
        if (!AssemblyOptimizer::OptimizeMoves(result.Optimized, removed, propagated, result.Error, &context))
            return result;
        result.Optimization.MovesRemoved += removed;
        result.Optimization.ConstantsPropagated += propagated;
        result.Optimization.After = result.Optimized.Code.Count();
    }
    VS_PHASE("moves");
    if (retainRaw && optimize)
    {
        const auto rawValid = AssemblyValidator::ResolveAndValidate(result.Raw, context);
        if (!rawValid.Success)
        {
            result.Error = rawValid.Failure.Message;
            result.Position = ValidationPosition(declaration, result.Raw, rawValid.Failure);
            return result;
        }
        BindOperands(result.Raw);
    }
    const auto finalValid = deferValidation ? AssemblyValidator::Resolve(result.Optimized, context)
                                            : AssemblyValidator::ResolveAndValidate(result.Optimized, context);
    if (!finalValid.Success)
    {
        result.Error = finalValid.Failure.Message;
        result.Position = ValidationPosition(declaration, result.Optimized, finalValid.Failure);
        return result;
    }
    VS_PHASE("validate");
    BindOperands(result.Optimized);
    if (retainRaw && !optimize)
        result.Raw = result.Optimized;
    if (!retainRaw)
        result.Raw = AssemblyProgram();
    VS_PHASE("bind");
    result.Success = true;
    return result;
}
