#pragma once
#include "../Core/Graph/Lowering.h"
#include <atomic>
#include <thread>
#include <algorithm>
namespace VoidScriptHost
{
    // Compiler work must finish before LowerModule's stack-owned source/work/result
    // arrays are released. Do not rely on the host's shared job-context ring for
    // these long-running batches; rendering and other compiles also dispatch there.
    struct CompilationWorkers
    {
        static void Run(void*, size_t count, NodeLowerer::CompilationScheduler::Job job, void* context)
        {
            if (!count)
                return;
            const size_t concurrency = std::min<size_t>(16, std::max<unsigned>(1, std::thread::hardware_concurrency()));
            const size_t workers = std::min(count, concurrency) - 1;
            std::atomic<size_t> next{0};
            const auto consume = [&]()
            {
                for (;;)
                {
                    const size_t index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= count)
                        return;
                    job(context, index);
                }
            };
            std::thread threads[15];
            size_t started = 0;
            try
            {
                for (; started < workers; ++started)
                    threads[started] = std::thread(consume);
            }
            catch (...)
            { /* Thread creation failure: the caller consumes remaining work. */
            }
            // Always join, including when a callback unexpectedly throws on the caller.
            try
            {
                consume();
            }
            catch (...)
            {
                for (size_t n = 0; n < started; ++n)
                    threads[n].join();
                throw;
            }
            for (size_t n = 0; n < started; ++n)
                threads[n].join();
        }
        static NodeLowerer::CompilationScheduler Scheduler()
        {
            NodeLowerer::CompilationScheduler scheduler;
            scheduler.Run = Run;
            return scheduler;
        }
    };
} // namespace VoidScriptHost