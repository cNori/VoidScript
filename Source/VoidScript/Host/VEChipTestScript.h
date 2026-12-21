#pragma once
#include "Engine/Scripting/Script.h"
#include "Engine/Platform/CriticalSection.h"
#include "Engine/Core/Collections/Array.h"
namespace VoidScriptRuntime
{
    class AutomationProgram;
}

/// Fixed three-pin harness for testing restricted chip programs, independent of VEInterpreter.
API_CLASS(Namespace = "VoidScript", Attributes = "FlaxEngine.Category(\"VoidScript\")")
class VOIDSCRIPT_API VEChipTestScript : public Script
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE(VEChipTestScript);
    CriticalSection _mutex;
    VoidScriptRuntime::AutomationProgram* _program = nullptr;
    float _output = 0.0f;
    String _lastError;
    int32 _bytecodeBytes = 0;
    bool Install(VoidScriptRuntime::AutomationProgram* candidate);

public:
    ~VEChipTestScript() override;
    /// VASM text file relative to the project folder. Reload reads it explicitly.
    API_FIELD() String SourcePath = TEXT("Content/Examples/Chips/SensorRelay.VoidAssembly");
    /// IO0: live enable-button signal.
    API_FIELD() bool ButtonInput = false;
    /// IO1: live sensor signal. The example clamps it to 0..1 when enabled.
    API_FIELD() float SensorInput = 0.0f;
    /// Run one bounded slice on each update. Disable for manual TickOnce calls.
    API_FIELD() bool RunOnUpdate = true;
    /// Instruction allowance per slice; the test host clamps it to 1..65536.
    API_FIELD() uint32 InstructionsPerUpdate = 64;
    /// Maximum encoded program size; independent of source comments and layout.
    API_FIELD() uint32 MaxProgramBytes = 8192;
    /// IO2: last value actually published by the chip.
    API_PROPERTY() float GetOutput() const;
    /// Current interpreter state, including Yielded or BudgetExhausted.
    API_PROPERTY() String GetExecutionState() const;
    /// Next instruction index, retained across yields and exhausted budgets.
    API_PROPERTY() uint32 GetProgramCounter() const;
    /// Size of the installed portable bytecode, including its header and IO names.
    API_PROPERTY() int32 GetBytecodeBytes() const;
    /// Last loading or execution error; a rejected replacement leaves the old program running.
    API_PROPERTY() String GetLastError() const;
    /// Assemble only the restricted single-ASM format, bind the three declared IO parameters and install atomically.
    API_FUNCTION() bool LoadProgram(const String& source);
    /// Decode and validate a received/stored program using the same fixed IO contract.
    API_FUNCTION() bool LoadBytecode(const Array<byte>& bytes);
    /// Read and assemble SourcePath. No source watcher, high-level compiler or native compilation is used.
    API_FUNCTION() bool Reload();
    /// Export the installed program for storage or transport.
    API_FUNCTION() Array<byte> GetBytecode() const;
    /// Canonical assembly for inspection or editing.
    API_FUNCTION() String GetDisassembly() const;
    /// Resume one bounded slice. Yields and budget exhaustion are successful suspension states.
    API_FUNCTION() bool TickOnce();
    void OnEnable() override;
    void OnDisable() override;
    void OnUpdate() override;
};
