#pragma once
#include "../Text/Source.h"
#include "Variable.h"
#include "../Wildcard.h"

class NodeDeclaration;

// Metadata on this occurrence of a pin, separate from the parameter declaration.
struct PinInstance
{
    Source::Anchor Declaration;
    VEUtils::Array<Source::AttributeSection> Attributes;
    VEUtils::String Expression;
    // Supplied by the typed graph/callback binder, not a runtime argument.
    WildcardBinding Wildcard;
    bool BindType(const TypeInfo& actual)
    {
        const auto* pin = GetDeclaration();
        Wildcard.Pin = pin ? pin->Name : decltype(Wildcard.Pin)();
        return pin && WildcardBinding::Resolve(pin->DeclaredType, actual, Wildcard);
    }
    bool HasArrayCount = false;
    size_t ArrayCount = 0;

    VariableDeclaration* GetDeclaration() noexcept
    {
        return static_cast<VariableDeclaration*>(Declaration.Get());
    }
    const VariableDeclaration* GetDeclaration() const noexcept
    {
        return static_cast<const VariableDeclaration*>(Declaration.Get());
    }
};

// A call/placement of a node, not a second node definition.
struct NodeInstance : Source::IAnchor
{
    // Non-owning: the symbol/declaration owner must outlive its instances.
    // Keeping this non-owning also allows recursive calls without ownership cycles.
    NodeDeclaration* Node = nullptr;
    bool ErasedWildcardCall = false;                      // Readonly type-independent query; no payload specialization.
    const NodeDeclaration* OriginalDeclaration = nullptr; // Compilation specialization origin; borrowed.
    VEUtils::String Name;
    // Optional qualified spelling, e.g. Math.Add. Empty uses the declaration name.
    VEUtils::String CallName;
    VEUtils::String Receiver; // Explicit graph instance storage for a member call.
    VEUtils::Array<Source::AttributeSection> Attributes;
    VEUtils::Array<PinInstance> Pins;

    VOID_SCRIPT_CORE_API void Bind(NodeDeclaration* declaration);
    // Reconcile by parameter anchor identity, preserving instance attributes for
    // parameters that still exist. Does not guess identity after source reparsing.
    VOID_SCRIPT_CORE_API void RefreshPins();
    // Emits a call statement. Inputs currently hold source expressions; graph links
    // will provide those expressions once binding/lowering is implemented.
    VOID_SCRIPT_CORE_API bool TryGenerate(VEUtils::String& output, VEUtils::String& error) const;
    VOID_SCRIPT_CORE_API void AppendTo(VEUtils::String& output) const override;
    PinInstance* GetPin(size_t index) noexcept
    {
        return index < Pins.Count() ? &Pins[index] : nullptr;
    }
    const PinInstance* GetPin(size_t index) const noexcept
    {
        return index < Pins.Count() ? &Pins[index] : nullptr;
    }
};
