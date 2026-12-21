#include "VEChipTestScript.h"
#include "../Core/Runtime/AutomationProgram.h"
#include "Engine/Engine/Globals.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Threading/Threading.h"
#include "Engine/Core/Log.h"
#include "Engine/Utilities/StringConverter.h"
#include <limits.h>
using Program = VoidScriptRuntime::AutomationProgram;
using Scalar = VoidScriptRuntime::Scalar;
namespace
{
    String Host(const Program::Text& value)
    {
        return String(StringAnsi(value.CStr(), int32(value.Length())));
    }
} // namespace
VEChipTestScript::VEChipTestScript(const SpawnParams& params) : Script(params) {}
VEChipTestScript::~VEChipTestScript()
{
    OnDisable();
}
bool VEChipTestScript::Install(Program* candidate)
{
    const auto& pins = candidate->Parameters();
    const bool valid = pins.Count() == 3 && pins[0].Name.Equals(Program::Text("IO0")) &&
                       pins[0].Type == Scalar::Boolean && !pins[0].Output && pins[0].Reference && pins[0].ReadOnly &&
                       pins[1].Name.Equals(Program::Text("IO1")) && pins[1].Type == Scalar::F32 && !pins[1].Output &&
                       pins[1].Reference && pins[1].ReadOnly && pins[2].Name.Equals(Program::Text("IO2")) &&
                       pins[2].Type == Scalar::F32 && pins[2].Output && pins[2].Reference;
    if (!valid)
    {
        _lastError = TEXT(
            "Expected (in const bool& IO0, in const float& IO1, out float& IO2). This is the test host's fixed pin contract.");
        return false;
    }
    Program::Text error;
    Program::Bytes bytes;
    if (!candidate->Encode(bytes, error))
    {
        _lastError = Host(error);
        return false;
    }
    if (!MaxProgramBytes || bytes.Count() > MaxProgramBytes || bytes.Count() > INT_MAX)
    {
        _lastError = TEXT("Encoded chip program exceeds MaxProgramBytes.");
        return false;
    }
    const Program::Argument args[] = {{&ButtonInput, sizeof(ButtonInput), Scalar::Boolean, false},
                                      {&SensorInput, sizeof(SensorInput), Scalar::F32, false},
                                      {&_output, sizeof(_output), Scalar::F32, true}};
    if (!candidate->Begin(args, 3, error))
    {
        _lastError = Host(error);
        return false;
    }
    delete _program;
    _program = candidate;
    _output = 0.0f;
    _bytecodeBytes = int32(bytes.Count());
    _lastError = String::Empty;
    return true;
}
bool VEChipTestScript::LoadProgram(const String& source)
{
    ScopeLock lock(_mutex);
    auto* candidate = new Program;
    Program::Text error;
    StringAsUTF8<> utf8(source.Get(), source.Length());
    if (!candidate->Assemble(Program::Text(utf8.Get()), error))
    {
        _lastError = Host(error);
        delete candidate;
        return false;
    }
    if (!Install(candidate))
    {
        delete candidate;
        return false;
    }
    return true;
}
bool VEChipTestScript::LoadBytecode(const Array<byte>& bytes)
{
    ScopeLock lock(_mutex);
    auto* candidate = new Program;
    Program::Text error;
    Program::Limits limits;
    limits.Bytes = MaxProgramBytes;
    if (!candidate->Decode(bytes.Get(), size_t(bytes.Count()), limits, error))
    {
        _lastError = Host(error);
        delete candidate;
        return false;
    }
    if (!Install(candidate))
    {
        delete candidate;
        return false;
    }
    return true;
}
bool VEChipTestScript::Reload()
{
    String path = SourcePath;
    if (FileSystem::IsRelative(path))
        path = Globals::ProjectFolder / path;
    String source;
    if (File::ReadAllText(path, source))
    {
        ScopeLock lock(_mutex);
        _lastError = TEXT("Cannot read chip source: ") + path;
        return false;
    }
    return LoadProgram(source);
}
bool VEChipTestScript::TickOnce()
{
    ScopeLock lock(_mutex);
    if (!_program)
    {
        _lastError = TEXT("No chip program is loaded.");
        return false;
    }
    uint32 budget = InstructionsPerUpdate;
    if (budget < 1)
        budget = 1;
    if (budget > 65536)
        budget = 65536;
    Program::Text error;
    const auto state = _program->Step(budget, error);
    if (state == Program::State::Failed)
    {
        if (!error.IsEmpty())
            _lastError = Host(error);
        return false;
    }
    return true;
}
float VEChipTestScript::GetOutput() const
{
    ScopeLock lock(_mutex);
    return _output;
}
String VEChipTestScript::GetExecutionState() const
{
    ScopeLock lock(_mutex);
    if (!_program)
        return TEXT("Empty");
    switch (_program->GetState())
    {
    case Program::State::Ready:
        return TEXT("Ready");
    case Program::State::Yielded:
        return TEXT("Yielded");
    case Program::State::BudgetExhausted:
        return TEXT("BudgetExhausted");
    case Program::State::Completed:
        return TEXT("Completed");
    case Program::State::Failed:
        return TEXT("Failed");
    default:
        return TEXT("Empty");
    }
}
uint32 VEChipTestScript::GetProgramCounter() const
{
    ScopeLock lock(_mutex);
    return _program ? uint32(_program->ProgramCounter()) : 0;
}
int32 VEChipTestScript::GetBytecodeBytes() const
{
    ScopeLock lock(_mutex);
    return _bytecodeBytes;
}
String VEChipTestScript::GetLastError() const
{
    ScopeLock lock(_mutex);
    return _lastError;
}
Array<byte> VEChipTestScript::GetBytecode() const
{
    ScopeLock lock(_mutex);
    Array<byte> result;
    if (!_program)
        return result;
    Program::Bytes bytes;
    Program::Text error;
    if (_program->Encode(bytes, error))
        result.Add(bytes.Data(), int32(bytes.Count()));
    return result;
}
String VEChipTestScript::GetDisassembly() const
{
    ScopeLock lock(_mutex);
    return _program ? Host(_program->Disassemble()) : String::Empty;
}
void VEChipTestScript::OnEnable()
{
    bool loaded;
    {
        ScopeLock lock(_mutex);
        loaded = _program != nullptr;
    }
    if (!loaded && !Reload())
        LOG(Error, "Chip test: {0}", GetLastError());
}
void VEChipTestScript::OnDisable()
{
    ScopeLock lock(_mutex);
    delete _program;
    _program = nullptr;
    _bytecodeBytes = 0;
}
void VEChipTestScript::OnUpdate()
{
    bool loaded;
    {
        ScopeLock lock(_mutex);
        loaded = _program != nullptr;
    }
    if (RunOnUpdate && loaded)
        TickOnce();
}
