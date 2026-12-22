#pragma once
#include "Engine/Scripting/ScriptingObject.h"
#include "Engine/Core/Collections/Array.h"
// Editor-only final compilation. Flax's cooker calls this before building scripts.
API_CLASS(Static, Namespace = "VoidScript.Editor") class VOIDSCRIPTEDITOR_API FinalCompiler
{
    DECLARE_SCRIPTING_TYPE_NO_SPAWN(FinalCompiler);

public:
    /// Set the synchronous preparation callback used before Flax compiles game scripts.
    API_FUNCTION()
    static void SetCookPreparation(void* callback);
    /// Generate final, linked C++ using the active project settings; returns all source dependencies.
    API_FUNCTION()
    static bool Prepare(const String& outputFolder,
                        API_PARAM(Out) String& cppPath,
                        API_PARAM(Out) Array<String>& dependencies,
                        API_PARAM(Out) String& error);
};
