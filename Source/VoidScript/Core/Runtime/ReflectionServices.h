#pragma once
#include "../Export.h"
#include <stdint.h>
namespace VoidScriptRuntime
{
    // Generic reflection, source-record and text/file primitives. No Asset/Savable
    // names or filtering policies belong here; those are ordinary VoidScript code.
    class VOID_SCRIPT_CORE_API ReflectionServices
    {
    public:
        static uint64_t FieldCount(void* type);
        static void* FieldAt(void* type, uint64_t index);
        static void* FindField(void* type, void* name);
        static bool FieldWritable(void* field);
        static uint64_t CStringLength(void* text);
        static void* FieldType(void* field);
        static void* FieldName(void* field);
        static void* FieldAddress(void* field, void* data);
        static bool HasTypeAttribute(void* type, void* name);
        static bool HasFieldAttribute(void* field, void* name);
        static void* AttributeArgument(void* type, void* name, uint64_t index);
        static bool AttributeBoolean(void* type, void* name, uint64_t index, bool& value);
        static void* TypeName(void* type);
        static void* ReadValue(void* type, void* data);
        static bool ValidateValue(void* type, void* source);
        static bool WriteValue(void* type, void* data, void* source);
        static void* PrepareValue(void* type, void* data, void* source);
        static void CommitValue(void* prepared);
        static void ReleasePrepared(void* prepared);
        static void* CreateRecord();
        static void DestroyRecord(void* record);
        static bool SetTextField(void* record, void* name, void* bytes, uint64_t count);
        static bool AddGroupMember(void* record, void* group, void* type, void* name, void* value);
        static void* BuildRecord(void* record, bool binary);
        static void* ParseRecord(void* bytes, uint64_t count);
        static void* ReadTextField(void* record, void* name);
        static bool TextFieldEquals(void* record, void* name, void* bytes, uint64_t count);
        static uint64_t GroupMemberCount(void* record, void* group);
        static void* GroupMemberName(void* record, void* group, uint64_t index);
        static bool GroupMemberTypeEquals(void* record, void* group, uint64_t index, void* type);
        static void* GroupMemberValue(void* record, void* group, uint64_t index);
        // Copy fields absent from an updated source-record snapshot from its previous version.
        static void* PreserveRecordFields(void* updated, void* previous);
        static void* TextFromBytes(void* bytes, uint64_t count);
        static void* TextData(void* text);
        static uint64_t TextLength(void* text);
        static void ReleaseText(void* text);
        static void* ReadFile(void* path, uint64_t count);
        static bool WriteFile(void* path, uint64_t count, void* text);
        static void* LastError();
    };
} // namespace VoidScriptRuntime
