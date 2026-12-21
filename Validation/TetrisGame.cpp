#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/StandardLibrary.h"
#include <fstream>
#include <string>
#include <assert.h>
#include <stdio.h>
using namespace VoidScriptRuntime;
using Text = AssemblyProgram::Text;
Text Read(const char* path)
{
    std::ifstream f(path);
    std::string s((std::istreambuf_iterator<char>(f)), {});
    return Text(s.c_str());
}
void Check(bool valid, const char* text)
{
    if (!valid)
    {
        puts(text);
        exit(1);
    }
}
int main()
{
    Source input;
    input.Parshe(Read("Content/Examples/HL-Tetris.VoidScript"));
    Check(!input.HasErrors(), "parse");
    auto source = StandardLibrary::Compose(input, Read("Content/Standard/Standard.VoidScript"));
    for (int optimized = 0; optimized < 2; ++optimized)
    {
        auto module = NodeLowerer::LowerModule(source, optimized != 0, nullptr, false);
        if (!module.Success)
        {
            for (const auto& i : module.Issues)
                puts(i.Message.CStr());
            puts(module.Error.CStr());
            return 2;
        }
        ModuleInstance vm;
        Check(vm.Bind(module, source) && vm.CreateRoot("HLTetrisGame"), vm.Error().CStr());
        auto invoke = [&](const char* name, void* const* args = nullptr, size_t count = 0)
        {
            if (vm.InvokeObject(*vm.Root(), name, args, count) != ExecutionState::Completed)
            {
                printf("%s: %s\n", name, vm.Error().CStr());
                exit(1);
            }
        };
        invoke("Make");
        auto identity = vm.Root()->Identity();
        auto member = [&](const char* name) -> int&
        {
            auto field = vm.Member(identity, name);
            Check(field.Address && field.Size == sizeof(int), name);
            return *static_cast<int*>(field.Address);
        };
        auto boardField = vm.Member(identity, "board");
        Check(boardField.Address, "board pointer");
        auto board = reinterpret_cast<int*>(*static_cast<uintptr_t*>(boardField.Address));
        Check(board != nullptr, "board allocation");
        Check(vm.Memory().Count() == 2, "board and bag allocations");
        float dt = .1f;
        void* tick[] = {&dt};
        auto buttons = [&](int mask)
        {
            void* args[] = {&mask};
            Check(vm.Invoke("TetrisHost", "SetButtons", args, 1) == ExecutionState::Completed, vm.Error().CStr());
        };
        int initialX = member("x");
        buttons(2);
        invoke("Tick", tick, 1);
        Check(member("x") == initialX + 1, "right movement");
        buttons(32);
        invoke("Tick", tick, 1);
        Check(member("paused") == 1, "pause");
        int pausedY = member("y");
        buttons(16);
        invoke("Tick", tick, 1);
        Check(member("y") == pausedY && member("score") == 0, "paused hard drop ignored");
        buttons(32);
        invoke("Tick", tick, 1);
        Check(member("paused") == 0, "resume");
        buttons(16);
        invoke("Tick", tick, 1);
        Check(member("score") > 0, "hard drop score");
        int occupied = 0;
        for (int n = 0; n < 200; ++n)
            occupied += board[n] != 0;
        Check(occupied == 4, "exactly four stamped cells");
        buttons(64);
        invoke("Tick", tick, 1);
        Check(member("score") == 0 && member("gameOver") == 0, "restart");
        for (int n = 0; n < 200; ++n)
            Check(board[n] == 0, "restart clears board");
        // One missing cell completes a row with an O piece. The other O row falls down.
        for (int n = 190; n < 200; ++n)
            board[n] = 1;
        board[194] = 0;
        board[195] = 0;
        member("piece") = 1;
        member("rotation") = 0;
        member("x") = 3;
        member("y") = 17;
        buttons(16);
        invoke("Tick", tick, 1);
        Check(member("lines") == 1, "line clear");
        Check(member("score") >= 100, "line clear score");
        occupied = 0;
        for (int n = 0; n < 200; ++n)
            occupied += board[n] != 0;
        Check(occupied == 2, "row compaction");
        invoke("Draw");
        Check(vm.Storage("TetrisHost_frameLines").Address, "frame snapshot");
        int oldScore = member("score");
        auto oldBoard = board;
        auto nextModule = NodeLowerer::LowerModule(source, false, nullptr, false, true);
        ModuleInstance next;
        Check(next.Bind(nextModule, source) && next.CreateRoot("HLTetrisGame") &&
                  next.PrepareReplacement(vm.CompiledSnapshot()) && next.MoveStateFrom(vm),
              next.Error().CStr());
        Check(next.Root() && next.Root()->IsValid(), "graph after replacement");
        identity = next.Root()->Identity();
        auto nextScore = next.Member(identity, "score");
        auto nextBoard = next.Member(identity, "board");
        Check(*static_cast<int*>(nextScore.Address) == oldScore &&
                  reinterpret_cast<int*>(*static_cast<uintptr_t*>(nextBoard.Address)) == oldBoard,
              "score and heap preserved");
        CppGenerator::Options options;
        options.EmitProgramMain = false;
        auto cpp = CppGenerator::Generate(module, source, options);
        Check(cpp.Success, cpp.Error.CStr());
        std::ofstream out(optimized ? "Cache/LiveTetris/Game.Optimized.cpp" : "Cache/LiveTetris/Game.Debug.cpp");
        out << cpp.Source.CStr() << R"CPP(
int main(){using namespace VoidScriptGenerated;HLTetrisGame game;game.Make();float dt=.1f;int value=0;
TetrisHost_2ESetButtons(2);game.Tick(dt);TetrisHost_2ESetButtons(16);game.Tick(dt);game.GetScore(value);if(value<=0)return 1;
TetrisHost_2ESetButtons(32);game.Tick(dt);game.GetIsPaused(value);if(value!=1)return 2;
TetrisHost_2ESetButtons(64);game.Tick(dt);game.GetScore(value);if(value!=0)return 3;game.Draw();game.Destroy();return 0;}
)CPP";
        printf("Tetris %s: movement, pause, hard drop, restart, row clear, draw and state migration passed.\n",
               optimized ? "optimized" : "debug");
    }
}
