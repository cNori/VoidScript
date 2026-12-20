#pragma once
#include "Containers.h"
#include "../Wildcard.h"
#include "../ASM/Program.h"
#include <stdio.h>

// Generates a separate declaration. The editable source and shared pin
// declarations are never mutated by specialization.
class WildcardSpecializer
{
public:
    using Text = AssemblyProgram::Text;
    using Bindings = VEUtils::Array<WildcardBinding>;
    struct Result
    {
        bool Success = false;
        bool NeedsRuntimeDispatch = false;
        Text SourceText, Error, Key;
        Source::Anchor Declaration;
        Bindings Types;
    };
    static bool CanRunErased(const NodeDeclaration& node)
    {
        if (node.Type != NodeDeclaration::Assembly || !node.IsPure)
            return false;
        bool wildcard = false;
        for (size_t i = 0; i < node.Pins.Count(); ++i)
        {
            const auto* pin = node.GetPin(i);
            if (!pin->DeclaredType.IsWildcard())
                continue;
            wildcard = true;
            if (pin->Flow != VariableDeclaration::Direction::In || !pin->IsConst || !pin->IsReference ||
                pin->DeclaredType.IsArray())
                return false;
        }
        if (!wildcard)
            return false;
        const auto tokens = Tokenizer::Tokenize(node.Generate());
        VEUtils::Array<Text> meaningful;
        for (const auto& token : tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                meaningful.Add(token.text);
        for (size_t i = 0; i + 2 < meaningful.Count(); ++i)
            if (meaningful[i + 1].Equals(Text(".")) && meaningful[i + 2].Equals(Text("Type")))
                for (size_t p = 0; p < node.Pins.Count(); ++p)
                    if (node.GetPin(p)->DeclaredType.IsWildcard() && meaningful[i].Equals(node.GetPin(p)->Name))
                        return false;
        return true;
    }
    static Result Generate(const NodeDeclaration& node, const Bindings& supplied)
    {
        Result result;
        for (const auto& value : supplied)
        {
            const VariableDeclaration* parameter = nullptr;
            for (size_t i = 0; i < node.Pins.Count(); ++i)
                if (node.GetPin(i)->Name.Equals(value.Pin))
                    parameter = node.GetPin(i);
            if (!parameter || !parameter->DeclaredType.IsWildcard())
            {
                result.Error = Text("Wildcard binding names a non-Wildcard parameter: ");
                result.Error.Append(value.Pin.CStr());
                return result;
            }
            for (const auto& previous : result.Types)
                if (previous.Pin.Equals(value.Pin))
                {
                    result.Error = Text("Duplicate Wildcard type binding: ");
                    result.Error.Append(value.Pin.CStr());
                    return result;
                }
            auto resolved = value;
            if (!WildcardBinding::Resolve(parameter->DeclaredType, value.ValueType, resolved) ||
                resolved.Resolution == WildcardBinding::Mode::Unbound)
            {
                result.Error = Text("Wildcard argument type is unresolved or has an incompatible shape: ");
                result.Error.Append(value.Pin.CStr());
                return result;
            }
            if (resolved.Resolution == WildcardBinding::Mode::Runtime)
                result.NeedsRuntimeDispatch = true;
            result.Types.Add(resolved);
        }
        // Every erased formal must be accounted for. Output Wildcards need
        // their own connection type; dependent any.Type outputs need only any.
        for (size_t i = 0; i < node.Pins.Count(); ++i)
        {
            const auto* pin = node.GetPin(i);
            if (!pin->DeclaredType.IsWildcard())
                continue;
            bool found = false;
            for (const auto& value : result.Types)
                if (value.Pin.Equals(pin->Name))
                    found = true;
            if (!found)
            {
                result.Error = Text("Missing Wildcard type binding: ");
                result.Error.Append(pin->Name.CStr());
                return result;
            }
        }
        const auto tokens = Tokenizer::Tokenize(node.Generate());
        VEUtils::Array<size_t> meaningful;
        for (size_t i = 0; i < tokens.Count(); ++i)
            if (!tokens[i].IsTrivia() && tokens[i].kind != Tokenizer::Token::EndOfFile)
                meaningful.Add(i);
        VEUtils::Array<Text> replacements;
        VEUtils::Array<bool> skip;
        for (size_t i = 0; i < tokens.Count(); ++i)
        {
            replacements.Add(Text());
            skip.Add(false);
        }
        const auto spelling = [](const TypeInfo& type)
        {
            Text text = type.Name;
            text.Append(type.ArrayShape.CStr());
            return text;
        };
        for (size_t i = 0; i + 2 < meaningful.Count(); ++i)
        {
            const auto a = meaningful[i], dot = meaningful[i + 1], type = meaningful[i + 2];
            if (tokens[dot].text.Equals(Text(".")) && tokens[type].text.Equals(Text("IsValid")))
                for (const auto& binding : result.Types)
                    if (tokens[a].text.Equals(binding.Pin) &&
                        binding.Resolution == WildcardBinding::Mode::Specialized &&
                        (binding.ValueType.IsArray() || binding.ValueType.Type != TypeInfo::Kind::Graph) &&
                        binding.ValueType.Type != TypeInfo::Kind::Interface)
                    {
                        replacements[a] = Text("true");
                        skip[dot] = skip[type] = true;
                        if (i >= 3 && tokens[meaningful[i - 3]].text.Equals(Text("load")))
                            replacements[meaningful[i - 3]] = Text("move");
                    }
            if (!tokens[dot].text.Equals(Text(".")) || !tokens[type].text.Equals(Text("Type")))
                continue;
            if (i && tokens[meaningful[i - 1]].text.Equals(Text(".")))
                continue;
            for (const auto& binding : result.Types)
                if (tokens[a].text.Equals(binding.Pin) && binding.Resolution == WildcardBinding::Mode::Specialized)
                {
                    replacements[a] = spelling(binding.ValueType);
                    skip[dot] = skip[type] = true;
                }
        }
        // Identify the signature, skipping attributes and their parentheses.
        size_t open = meaningful.Count();
        int square = 0;
        for (size_t i = 0; i < meaningful.Count(); ++i)
        {
            const auto& text = tokens[meaningful[i]].text;
            if (text.Equals(Text("[")))
                ++square;
            else if (text.Equals(Text("]")))
                --square;
            else if (!square && text.Equals(Text("(")))
            {
                open = i;
                break;
            }
        }
        size_t begin = open + 1;
        int round = 1;
        square = 0;
        for (size_t i = begin; i < meaningful.Count(); ++i)
        {
            const auto& text = tokens[meaningful[i]].text;
            if (text.Equals(Text("[")))
                ++square;
            else if (text.Equals(Text("]")))
                --square;
            if (text.Equals(Text("(")))
                ++round;
            const bool close = text.Equals(Text(")"));
            if (close)
                --round;
            if (square || (round != 1 && !(!round && close)) || (!close && !text.Equals(Text(","))))
                continue;
            size_t end = i;
            for (size_t j = begin; j < i; ++j)
                if (tokens[meaningful[j]].text.Equals(Text("=")))
                {
                    end = j;
                    break;
                }
            if (end > begin)
                for (const auto& binding : result.Types)
                    if (tokens[meaningful[end - 1]].text.Equals(binding.Pin) &&
                        binding.Resolution == WildcardBinding::Mode::Specialized)
                        for (size_t j = begin; j + 1 < end; ++j)
                            if (tokens[meaningful[j]].text.Equals(Text("Wildcard")) ||
                                tokens[meaningful[j]].text.Equals(Text("wildcard")))
                            {
                                // An explicitly shaped Wildcard already has its
                                // extent tokens in the signature; replace its base.
                                replacements[meaningful[j]] = binding.ValueType.Name;
                                const auto* parameter = FindPin(node, binding.Pin);
                                if (parameter && parameter->DeclaredType.ArrayShape.IsEmpty())
                                    replacements[meaningful[j]] = spelling(binding.ValueType);
                            }
            begin = i + 1;
            if (!round)
                break;
        }
        for (size_t i = 0; i < tokens.Count(); ++i)
            if (tokens[i].kind != Tokenizer::Token::EndOfFile && !skip[i])
                result.SourceText.Append((replacements[i].Length() ? replacements[i] : tokens[i].text).CStr());
        // Runtime any.Type stays a dependent reference. It is not replaced by
        // the descriptor's storage type or a guessed scalar width.
        if (result.NeedsRuntimeDispatch && !CanRunErased(node))
        {
            result.Success = true;
            return result;
        }
        result.NeedsRuntimeDispatch = false;
        uint64_t hash = UINT64_C(14695981039346656037);
        const auto append = [&](const Text& text)
        {
            for (size_t i = 0; i < text.Length(); ++i)
            {
                hash ^= static_cast<unsigned char>(text[i]);
                hash *= UINT64_C(1099511628211);
            }
            hash ^= 255;
            hash *= UINT64_C(1099511628211);
        };
        append(node.Name);
        for (size_t i = 0; i < node.Pins.Count(); ++i)
            for (const auto& binding : result.Types)
                if (node.GetPin(i)->Name.Equals(binding.Pin))
                {
                    append(binding.Pin);
                    append(binding.ValueType.Name);
                    append(binding.ValueType.ArrayShape);
                    char metadata[128];
                    snprintf(metadata,
                             sizeof(metadata),
                             "%u:%llu:%llu:%llu",
                             static_cast<unsigned>(binding.ValueType.Type),
                             static_cast<unsigned long long>(binding.ValueType.NativeSymbol),
                             static_cast<unsigned long long>(binding.ValueType.NativeSize),
                             static_cast<unsigned long long>(binding.ValueType.NativeAlignment));
                    append(Text(metadata));
                }
        char key[24];
        snprintf(key, sizeof(key), "W_%016llx", static_cast<unsigned long long>(hash));
        result.Key = Text(key);
        Source generated;
        generated.Parshe(result.SourceText);
        if (generated.HasErrors() || generated.Anchors.Count() != 1 ||
            !dynamic_cast<NodeDeclaration*>(generated.Anchors[0].Get()))
        {
            result.Error = Text("Specialized node source could not be parsed.");
            return result;
        }
        result.Declaration = generated.Anchors[0];
        auto* specialized = static_cast<NodeDeclaration*>(result.Declaration.Get());
        // Reattach compiler-native identity/layout, which is not source syntax.
        for (size_t i = 0; i < specialized->Pins.Count(); ++i)
        {
            auto* pin = specialized->GetPin(i);
            const auto* original = node.GetPin(i);
            for (const auto& binding : result.Types)
            {
                Text dependent = binding.Pin;
                dependent.Append(".Type");
                if ((original->DeclaredType.IsWildcard() && original->Name.Equals(binding.Pin)) ||
                    original->DeclaredType.Name.Equals(dependent))
                {
                    auto concrete = binding.ValueType;
                    if (original->DeclaredType.IsArray())
                        concrete.ArrayShape = pin->DeclaredType.ArrayShape;
                    pin->DeclaredType = concrete;
                    pin->Binding = binding.Resolution == WildcardBinding::Mode::Runtime
                                       ? VariableDeclaration::TypeBinding::RuntimeWildcard
                                       : VariableDeclaration::TypeBinding::CompileTimeWildcard;
                }
            }
        }
        result.Success = true;
        return result;
    }

private:
    static const VariableDeclaration* FindPin(const NodeDeclaration& node, const Text& name)
    {
        for (size_t i = 0; i < node.Pins.Count(); ++i)
            if (node.GetPin(i)->Name.Equals(name))
                return node.GetPin(i);
        return nullptr;
    }
};
