#pragma once
#include "SourceReader.h"

// Canonical construction of new declarations; parsed source retains its layout.
// Raw source entry points remain available for every valid language construct.
struct SourceBuilder
{
    using Text=SourceModel::Text;
    template<class T> using Array=SourceModel::Array<T>;
    struct Field
    {
        Text Name,Type,Initializer,Attributes;
        VariableDeclaration::Direction Flow=VariableDeclaration::Direction::None;
        VariableDeclaration::Access Access=VariableDeclaration::Access::Default;
        bool IsConst=false,IsReference=false,HasInitializer=false;
        Text Generate(bool parameter=false) const
        {
            Text text=Attributes;if(!text.IsEmpty())text.Append(" ");
            if(!parameter)switch(Access){case VariableDeclaration::Access::Public:text.Append("public: ");break;case VariableDeclaration::Access::Private:text.Append("private: ");break;case VariableDeclaration::Access::Protected:text.Append("protected: ");break;case VariableDeclaration::Access::Internal:text.Append("internal: ");break;default:break;}
            if(parameter)text.Append(Flow==VariableDeclaration::Direction::Out?"out ":"in ");
            if(IsConst)text.Append("const ");text.Append(Type);if(IsReference)text.Append("&");if(!Type.IsEmpty())text.Append(" ");text.Append(Name);
            if(HasInitializer){text.Append(" = ");text.Append(Initializer);}if(!parameter)text.Append(";");return text;
        }
        bool Build(Source::Anchor& out,Text& error) const {return SourceModel::CreateMember(Generate(),out,error);}
    };
    struct Declaration
    {
        IContainer::ContainerKind Kind=IContainer::ContainerKind::Graph;
        Text Name,Templates,Extensions,Attributes,Body;
        Array<Field> Fields,Parameters;
        Array<Source::Anchor> Members;
        bool IsGlobal=false,IsPure=false,IsAsync=false;
        Text Generate() const
        {
            Text text=Attributes;if(!text.IsEmpty())text.Append("\n");
            const char* keyword="graph";
            switch(Kind){case IContainer::ContainerKind::Node:keyword="node";break;case IContainer::ContainerKind::Assembly:keyword="asm";break;case IContainer::ContainerKind::Macro:keyword="macro";break;case IContainer::ContainerKind::Event:keyword="event";break;case IContainer::ContainerKind::Interface:keyword="interface";break;case IContainer::ContainerKind::Struct:keyword="struct";break;case IContainer::ContainerKind::Enum:keyword="enum";break;case IContainer::ContainerKind::Library:keyword="library";break;case IContainer::ContainerKind::Blueprint:keyword="blueprint";break;default:break;}
            text.Append(keyword);text.Append(" ");text.Append(Name);if(!Templates.IsEmpty()){text.Append("<");text.Append(Templates);text.Append(">");}
            bool callable=Kind==IContainer::ContainerKind::Node||Kind==IContainer::ContainerKind::Assembly||Kind==IContainer::ContainerKind::Macro||Kind==IContainer::ContainerKind::Event;
            if(callable){text.Append("(");for(size_t n=0;n<Parameters.Count();++n){if(n)text.Append(", ");text.Append(Parameters[n].Generate(true));}text.Append(")");if(IsPure)text.Append(" pure");if(IsAsync)text.Append(" async");}
            if(IsGlobal){text.Append(" : global");}else if(!Extensions.IsEmpty()){text.Append(" : ");text.Append(Extensions);}
            if(Kind==IContainer::ContainerKind::Event){text.Append(";\n");return text;}
            text.Append("\n{\n");for(const auto& field:Fields){text.Append("    ");if(Kind==IContainer::ContainerKind::Enum){text.Append(field.Name);if(field.HasInitializer){text.Append(" = ");text.Append(field.Initializer);}text.Append(",");}else text.Append(field.Generate());text.Append("\n");}
            for(const auto& member:Members)if(member){text.Append(member->Generate());text.Append("\n");}
            text.Append(Body);if(!Body.IsEmpty())text.Append("\n");text.Append("}\n");return text;
        }
        bool Build(Source::Anchor& out,Text& error) const {return SourceModel::Create(Generate(),out,error);}
        bool AddTo(Source& source,Text& error) const {return SourceModel::AddRoot(source,Generate(),error);}
    };
};