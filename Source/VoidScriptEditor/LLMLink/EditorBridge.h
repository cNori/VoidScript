#pragma once
#include "Engine/Scripting/ScriptingType.h"
#include "Engine/Core/Types/String.h"
/// <summary>Serialized worker access to the editor-hosted LLMLink document and compiler.</summary>
API_CLASS(Static, Namespace = "VoidScript.Editor") class VOIDSCRIPTEDITOR_API VELLMLinkBridge
{
    DECLARE_SCRIPTING_TYPE_NO_SPAWN(VELLMLinkBridge);

public:
    /// <summary>Processes one JSON-RPC request using the persistent document host.</summary>
    API_FUNCTION() static String Process(const String& request);
    /// <summary>Releases the document host after its worker requests finish.</summary>
    API_FUNCTION() static void Reset();
};
