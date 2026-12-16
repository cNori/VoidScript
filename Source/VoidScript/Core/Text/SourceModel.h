#pragma once
#include "../Graph/Containers.h"

// Common source-tree operations for project files, UI generators and editors.
// Changes replace only the affected declaration's source, never the whole file.
struct SourceModel
{
    using Text=decltype(TypeInfo().Name);
    template<class T> using Array=VEUtils::Array<T>;
    using Value=VariableDeclaration::Value;
    static VOID_SCRIPT_CORE_API IContainer* FindContainer(Source& source,const Text& name);
    static VOID_SCRIPT_CORE_API VariableDeclaration* FindField(IContainer& container,const Text& name);
    static VOID_SCRIPT_CORE_API bool Create(const Text& declaration,Source::Anchor& result,Text& error);
    static VOID_SCRIPT_CORE_API bool CreateMember(const Text& declaration,Source::Anchor& result,Text& error);
    static VOID_SCRIPT_CORE_API bool AddRoot(Source& source,const Text& declaration,Text& error);
    static VOID_SCRIPT_CORE_API bool AddMember(IContainer& container,const Text& declaration,Text& error);
    static VOID_SCRIPT_CORE_API bool SetInitializer(VariableDeclaration& field,const Text& initializer,Text& error);
    static VOID_SCRIPT_CORE_API bool ReadString(const Value& value,Text& result,Text& error);
    static VOID_SCRIPT_CORE_API bool ReadBoolean(const Value& value,bool& result,Text& error);
    static VOID_SCRIPT_CORE_API bool ReadUnsigned(const Value& value,uint64_t& result,Text& error);
};