#include "../../Source/VoidScript/Host/CompilationScheduler.h"
#include <assert.h>
#include <chrono>
#include <stdio.h>
struct Batch
{
    std::atomic<int> Seen[64]{};
    std::atomic<int> Active{0};
};
static void Work(void* context, size_t index)
{
    auto& batch = *static_cast<Batch*>(context);
    batch.Active.fetch_add(1);
    if (index % 5 == 0)
        std::this_thread::sleep_for(std::chrono::microseconds(80));
    assert(batch.Seen[index].fetch_add(1) == 0);
    batch.Active.fetch_sub(1);
}
int main()
{
    std::thread callers[4];
    for (auto& caller : callers)
        caller = std::thread(
            []()
            {
                for (int pass = 0; pass < 25; pass++)
                {
                    Batch batch;
                    VoidScriptHost::CompilationWorkers::Run(nullptr, 64, Work, &batch);
                    assert(batch.Active.load() == 0);
                    for (auto& seen : batch.Seen)
                        assert(seen.load() == 1);
                }
            });
    for (auto& caller : callers)
        caller.join();
    VoidScriptHost::CompilationWorkers::Run(nullptr, 0, nullptr, nullptr);
    puts(
        "COMPILER_WORKERS_PASS concurrent batches, delayed/out-of-order callbacks, each function once and all workers joined before batch release");
}