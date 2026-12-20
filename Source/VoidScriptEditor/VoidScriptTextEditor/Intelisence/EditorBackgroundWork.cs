using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;

namespace VoidScript.Editor
{
    // Native jobs own snapshots, never controls. Closing a tab only cancels its
    // queued work. Plugin teardown drains running native calls before DLL unload.
    internal static class EditorBackgroundWork
    {
        private static readonly object Gate = new object();
        private static readonly HashSet<Task> Jobs = new HashSet<Task>();
        private static CancellationTokenSource _shutdown = new CancellationTokenSource();
        private static bool _stopping;

        internal static void Initialize()
        {
            lock (Gate)
            {
                if (!_stopping) return;
                Jobs.RemoveWhere(job => job.IsCompleted);
                if (Jobs.Count != 0) throw new InvalidOperationException("Editor jobs are still shutting down.");
                _shutdown.Dispose();
                _shutdown = new CancellationTokenSource();
                _stopping = false;
            }
        }

        internal static Task<T> Run<T>(Func<T> work, CancellationToken cancellation = default)
        {
            lock (Gate)
            {
                if (_stopping) return Task.FromCanceled<T>(new CancellationToken(true));
                var lifetime = CancellationTokenSource.CreateLinkedTokenSource(_shutdown.Token, cancellation);
                var task = Task.Run(() => { lifetime.Token.ThrowIfCancellationRequested(); return work(); }, lifetime.Token);
                Jobs.Add(task);
                task.ContinueWith(done =>
                {
                    if (done.IsFaulted) _ = done.Exception; // Observe abandoned-window faults.
                    lock (Gate) Jobs.Remove(done);
                    lifetime.Dispose();
                }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
                return task;
            }
        }

        internal static void Shutdown()
        {
            Task[] pending;
            lock (Gate) { _stopping = true; _shutdown.Cancel(); pending = Jobs.ToArray(); }
            // Called by plugin unload, never by a window close.
            try { Task.WaitAll(pending); } catch (AggregateException) { }
        }
    }
}
