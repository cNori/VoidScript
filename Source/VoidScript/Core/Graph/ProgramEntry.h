#pragma once
#include "Names.h"
#include "../ASM/Program.h"

struct ProgramEntry
{
    using Text=AssemblyProgram::Text;
    static bool IsStatusMain(const AssemblyProgram& function)
    {
        if (!function.Name.Equals(Text("main")) || function.Parameters.Count()!=1) return false;
        const auto& p=function.Parameters[0];
        return p.IsOutput && !p.IsReference && !p.IsReadOnly && !p.Type.IsArray() && p.Type.Type==TypeInfo::Kind::SignedInt;
    }
    // Attribute spelling is part of the source contract. Discover one program
    // entry without rewriting source or making every library main an entry.
    static bool Find(const Source& source,Text& owner,Text& error)
    {
        owner.Clear();
        const auto visit=[&](auto&& self,const Source::Anchor& anchor,const Text& prefix)->bool
        {
            const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if (!container) return true;
            const Text qualified=DeclarationNames::Qualify(*container,prefix);
            bool marked=false;
            for(const auto& section:container->Attributes) for(const auto& attribute:section.Attributes)
                if(attribute.Name.Equals(Text("ProgramEnttry"))) marked=true;
            if(marked)
            {
                const auto* library=dynamic_cast<const LibraryDeclaration*>(container);
                if(!library || !library->IsGlobal)
                { error=Text("[ProgramEnttry] requires a library declared ': global'."); return false; }
                if(owner.Length()) { error=Text("Only one [ProgramEnttry] library is allowed per program."); return false; }
                const NodeDeclaration* main=nullptr;
                for(const auto& declaration:library->Declarations)
                    if(const auto* node=dynamic_cast<const NodeDeclaration*>(declaration.Get()))
                        if(node->Name.Equals(Text("main")))
                        {
                            if(main) { error=Text("[ProgramEnttry] requires exactly one main; entry overloads are not allowed."); return false; }
                            main=node;
                        }
                if(!main || (main->Type!=NodeDeclaration::Node && main->Type!=NodeDeclaration::Assembly) || main->Pins.Count()!=1)
                { error=Text("[ProgramEnttry] requires node or asm main(out int errorcode)."); return false; }
                const auto* pin=main->GetPin(0);
                if(!pin || pin->Flow!=VariableDeclaration::Direction::Out || pin->IsConst || pin->IsReference || pin->DeclaredType.IsArray() || pin->DeclaredType.Type!=TypeInfo::Kind::SignedInt)
                { error=Text("Program main must have exactly one writable output int: main(out int errorcode)."); return false; }
                if(main->IsPure) { error=Text("Program main cannot be pure."); return false; }
                bool keyword=false,parameters=false; size_t depth=0;
                for(const auto& token:Tokenizer::Tokenize(main->Generate()))
                {
                    if(token.IsTrivia() || token.kind==Tokenizer::Token::EndOfFile) continue;
                    if(!keyword) { if(token.text.Equals(Text("node")) || token.text.Equals(Text("asm")))keyword=true; continue; }
                    if(!parameters) { if(token.text.Equals(Text("("))) { parameters=true; depth=1; } continue; }
                    if(depth) { if(token.text.Equals(Text("(")))++depth; else if(token.text.Equals(Text(")")))--depth; continue; }
                    if(token.text.Equals(Text("{")))break;
                    error=Text("Program main cannot have modifiers (including async, const or pure); use node or asm main(out int errorcode) {}."); return false;
                }
                owner=qualified;
            }
            for(const auto& declaration:container->Declarations) if(!self(self,declaration,qualified))return false;
            return true;
        };
        for(const auto& anchor:source.Anchors) if(!visit(visit,anchor,Text()))return false;
        return true;
    }
};
