#include "Core/Runtime/AutomationProgram.h"
#include <assert.h>
#include <stdio.h>
#include <initializer_list>
#include <fstream>
#include <string>
using namespace VoidScriptRuntime;
using Text = AutomationProgram::Text;
// Exercise the actual editable chip fixture; no graph parser, standard library,
// engine bindings, reflection catalogue or C++ backend is linked by this runner.
void SensorRelayFixture()
{
    std::ifstream input("Content/Examples/Chips/SensorRelay.VoidAssembly");
    assert(input.is_open());
    const std::string text((std::istreambuf_iterator<char>(input)), {});
    AutomationProgram source, decoded, canonical;
    Text error;
    if (!source.Assemble(Text(text.c_str()), error))
    {
        fprintf(stderr, "Chip fixture: %s\n", error.CStr());
        abort();
    }
    AutomationProgram::Bytes bytes;
    assert(source.Encode(bytes, error) && bytes.Count() <= 8192);
    {
        std::ofstream binary("Cache/Automation/SensorRelay.vab", std::ios::binary);
        binary.write(reinterpret_cast<const char*>(bytes.Data()), bytes.Count());
        assert(binary.good());
        std::ofstream assembly("Cache/Automation/SensorRelay.Disassembled.VoidAssembly");
        assembly << source.Disassemble().CStr();
        assert(assembly.good());
    }
    std::ifstream binary("Cache/Automation/SensorRelay.vab", std::ios::binary);
    const std::string stored((std::istreambuf_iterator<char>(binary)), {});
    assert(decoded.Decode(stored.data(), stored.size(), error));
    assert(canonical.Assemble(decoded.Disassemble(), error));
    struct Sample
    {
        bool Button;
        float Sensor, Expected;
    };
    const Sample samples[] = {{false, .75f, 0.0f},
                              {true, .25f, .25f},
                              {true, 2.0f, 1.0f},
                              {true, -.5f, 0.0f},
                              {true, .875f, .875f},
                              {false, .875f, 0.0f}};
    for (auto* program : {&source, &decoded, &canonical})
    {
        bool button = false;
        float sensor = 0.0f, output = -1.0f;
        const AutomationProgram::Argument pins[] = {{&button, sizeof(button), Scalar::Boolean, false},
                                                    {&sensor, sizeof(sensor), Scalar::F32, false},
                                                    {&output, sizeof(output), Scalar::F32, true}};
        assert(program->Begin(pins, 3, error));
        // Begin only once. The live cells change between slices without reset.
        for (const auto& sample : samples)
        {
            button = sample.Button;
            sensor = sample.Sensor;
            const float previous = output;
            assert(program->Step(0, error) == AutomationProgram::State::BudgetExhausted && output == previous);
            size_t slices = 0;
            while (program->Step(1, error) == AutomationProgram::State::BudgetExhausted)
                assert(++slices < 64);
            assert(program->GetState() == AutomationProgram::State::Yielded && output == sample.Expected);
        }
        // A rejected replacement cannot discard the suspended program.
        assert(!program->Assemble(Text("asm x(){call Engine.Tick;ret;}"), error));
        button = true;
        sensor = .5f;
        assert(program->Step(64, error) == AutomationProgram::State::Yielded && output == .5f);
    }
    printf(
        "CHIP_RELAY_PASS live IO, clamp, per-instruction suspension, continued execution, disk bytecode roundtrip (%zu bytes)\n",
        bytes.Count());
}
int main()
{
    SensorRelayFixture();
    AutomationProgram source, decoded, roundtrip;
    Text error;
    const Text code(R"VASM(asm program(in bool IO0, in float IO1, out float IO2)
 {
 // Button and IR sensor signals, supplied by the host rather than device objects.
 load r0, IO0;
 jump r0, active;
 move r1, 0.0f;
 jump done;
 active:
 load r1, IO1;
 mul r1, r1, 2.0f;
 done:
 store r1, IO2;
 ret;
 })VASM");
    assert(source.Assemble(code, error));
    AutomationProgram::Bytes bytes, again;
    assert(source.Encode(bytes, error) && bytes.Count() < code.Length());
    assert(decoded.Decode(bytes.Data(), bytes.Count(), error));
    assert(decoded.Encode(again, error) && again.Count() == bytes.Count() &&
           !memcmp(again.Data(), bytes.Data(), bytes.Count()));
    assert(roundtrip.Assemble(decoded.Disassemble(), error));
    bool button = true;
    float sensor = 6.0f, out = -1;
    AutomationProgram::Argument args[] = {{&button, sizeof(button), Scalar::Boolean, false},
                                          {&sensor, sizeof(sensor), Scalar::F32, false},
                                          {&out, sizeof(out), Scalar::F32, true}};
    for (auto* program : {&source, &decoded, &roundtrip})
    {
        assert(program->Begin(args, 3, error));
        while (program->Step(2, error) == AutomationProgram::State::BudgetExhausted)
        {
        }
        if (program->GetState() != AutomationProgram::State::Completed)
            puts(error.CStr());
        assert(program->GetState() == AutomationProgram::State::Completed && out == 12.0f);
    }
    button = false;
    assert(decoded.Begin(args, 3, error) && decoded.Step(100, error) == AutomationProgram::State::Completed &&
           out == 0);
    args[2].Writable = false;
    assert(!decoded.Begin(args, 3, error));
    args[2].Writable = true;
    for (size_t n = 0; n < bytes.Count(); ++n)
        assert(!decoded.Decode(bytes.Data(), n, error));
    auto corrupt = bytes;
    corrupt[0] = 'X';
    assert(!decoded.Decode(corrupt.Data(), corrupt.Count(), error));
    corrupt = bytes;
    corrupt.Add(0);
    assert(!decoded.Decode(corrupt.Data(), corrupt.Count(), error));
    AutomationProgram::Limits limit;
    limit.Instructions = 1;
    assert(!decoded.Decode(bytes.Data(), bytes.Count(), limit, error));
    assert(decoded.Begin(args, 3, error) && decoded.Step(100, error) == AutomationProgram::State::Completed);
    for (const char* bad : {"asm x(in pointer p){ret;}",
                            "asm x(){trap;}",
                            "asm x(){debugbreak;}",
                            "asm x(){new r0,int[4];ret;}",
                            "asm x(){call Reflection.GetType;ret;}",
                            "asm x(){load r0,Engine.X;ret;}",
                            "asm x(in const int IO0){move r0,1;store r0,IO0;ret;}",
                            "asm x(){move r100,1;ret;}",
                            "asm x(){jump missing;}",
                            "#include \"engine\"\nasm x(){ret;}",
                            "asm x(){ret;}graph Evil{}"})
        assert(!roundtrip.Assemble(Text(bad), error));
    assert(roundtrip.Assemble(Text("asm spin(){loop:jump loop;}"), error) && roundtrip.Begin(nullptr, 0, error));
    assert(roundtrip.Step(100, error) == AutomationProgram::State::BudgetExhausted);
    assert(roundtrip.Assemble(Text("asm yield_once(){yield;ret;}"), error) && roundtrip.Begin(nullptr, 0, error));
    assert(roundtrip.Step(10, error) == AutomationProgram::State::Yielded &&
           roundtrip.Step(10, error) == AutomationProgram::State::Completed);
    printf(
        "AUTOMATION_PASS text=%zu bytes, bytecode=%zu bytes; IO, roundtrip, malformed input, forbidden access and budgets\n",
        code.Length(),
        bytes.Count());
}
