#pragma once
#include "Engine/Scripting/ScriptingObject.h"
#include "Engine/Core/Collections/Array.h"

/// Shared VoidScript source tree used by C++ and C# source tools.
API_CLASS(Namespace = "VoidScript")
class VOIDSCRIPT_API VESourceDocument : public ScriptingObject
{
    DECLARE_SCRIPTING_TYPE(VESourceDocument);
    struct State;
    State* _state = nullptr;
    String _lastError;

public:
    ~VESourceDocument() override;
    /// Parses source atomically, retaining the current tree on failure.
    API_FUNCTION() bool Parse(const String& source);
    /// Builds default VoidProjectInfo using the shared source reflection and builder API.
    API_FUNCTION() bool CreateDefaultProjectSettings();
    /// Validates const project fields without executing source.
    API_FUNCTION() bool ValidateProjectSettings();
    /// Publishes an immutable settings snapshot for native compilation.
    API_FUNCTION() bool ActivateProjectSettings(const String& path);
    /// Releases the active project configuration at this path.
    API_FUNCTION() static void DeactivateProjectSettings(const String& path);
    /// Returns source with preserved declaration layout.
    API_FUNCTION() String Generate() const;
    /// Returns the last source-tool error.
    API_FUNCTION() String GetLastError() const;
    /// Lists root declarations.
    API_FUNCTION() Array<String> GetContainerNames() const;
    /// Gets the declaration kind at a dotted source path.
    API_FUNCTION() String GetContainerKind(const String& container) const;
    /// Gets the target spellings allowed by a #tag declaration.
    API_FUNCTION() Array<String> GetTagTargets(const String& declaration) const;
    /// Lists fields or node parameters.
    API_FUNCTION() Array<String> GetFieldNames(const String& container) const;
    /// Lists child declarations.
    API_FUNCTION() Array<String> GetDeclarationNames(const String& container) const;
    /// Gets a field type and array shape.
    API_FUNCTION() String GetFieldType(const String& container, const String& field) const;
    /// Gets the exact initializer source.
    API_FUNCTION() String GetFieldInitializer(const String& container, const String& field) const;
    /// Checks whether the field is const.
    API_FUNCTION() bool IsFieldConst(const String& container, const String& field) const;
    /// Gets the complete source-backed field declaration.
    API_FUNCTION() String GetFieldSource(const String& container, const String& field) const;
    /// Checks reference passing on a field or parameter.
    API_FUNCTION() bool IsFieldReference(const String& container, const String& field) const;
    /// Gets input/output flow for a node parameter.
    API_FUNCTION() String GetFieldDirection(const String& container, const String& field) const;
    /// Decodes a constant string initializer.
    API_FUNCTION() String ReadStringField(const String& container, const String& field);
    /// Reads a boolean literal initializer.
    API_FUNCTION() bool ReadBooleanField(const String& container, const String& field);
    /// Reads an unsigned integer literal initializer.
    API_FUNCTION() uint64 ReadUnsignedField(const String& container, const String& field);
    /// Builds and inserts a field through the shared source builder.
    API_FUNCTION()
    bool AddField(const String& container,
                  const String& type,
                  const String& name,
                  const String& initializer,
                  bool isConst = false,
                  bool isReference = false);
    /// Parses and adds a root declaration.
    API_FUNCTION() bool AddDeclaration(const String& declaration);
    /// Parses and adds a field, node, event or property.
    API_FUNCTION() bool AddMember(const String& container, const String& declaration);
    /// Formats an array field: 0 preserves layout, 1 selects by element count, 2 forces one element per line.
    API_FUNCTION()
    bool FormatFieldArray(const String& container, const String& field, int32 layout = 1, int32 elementsPerLine = 4);
    /// Replaces only a field initializer after parsing it.
    API_FUNCTION() bool SetFieldInitializer(const String& container, const String& field, const String& initializer);
};