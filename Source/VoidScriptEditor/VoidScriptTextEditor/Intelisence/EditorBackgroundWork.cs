using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;

namespace VoidScript.Editor
{
    // Native calls must finish before their plugin DLL can be unloaded.
    internal static class EditorBackgroundWork
    {
        private sealed class Job
        {
            internal string Name;
            internal long Started = Stopwatch.GetTimestamp();
            internal int Thread;
        }
        private static readonly object Gate = new object();
        private static readonly Dictionary<Task, Job> Jobs = new Dictionary<Task, Job>();
        private static CancellationTokenSource _shutdown = new CancellationTokenSource();
        private static bool _stopping;
        internal static bool IsStopping { get { lock (Gate) return _stopping; } }
        internal static string[] Describe()
        {
            lock (Gate)
                return Jobs.Where(pair => !pair.Key.IsCompleted).Select(pair =>
                    pair.Value.Name + " (task " + pair.Key.Id + ", " + pair.Key.Status + ", thread " +
                    Volatile.Read(ref pair.Value.Thread) + ", " +
                    Stopwatch.GetElapsedTime(pair.Value.Started).TotalSeconds.ToString("F1", System.Globalization.CultureInfo.InvariantCulture) + "s)").ToArray();
        }
        internal static void Initialize()
        {
            lock (Gate)
            {
                if (!_stopping) return;
                foreach (var task in Jobs.Keys.Where(task => task.IsCompleted).ToArray()) Jobs.Remove(task);
                if (Jobs.Count != 0) throw new InvalidOperationException("Editor jobs are still shutting down.");
                _shutdown.Dispose(); _shutdown = new CancellationTokenSource(); _stopping = false;
            }
        }
        internal static Task<T> Run<T>(Func<T> work, CancellationToken cancellation = default, string operation = "background work")
        {
            lock (Gate)
            {
                if (_stopping) return Task.FromCanceled<T>(new CancellationToken(true));
                var lifetime = CancellationTokenSource.CreateLinkedTokenSource(_shutdown.Token, cancellation);
                var job = new Job { Name = operation };
                var task = Task.Run(() =>
                {
                    lifetime.Token.ThrowIfCancellationRequested();
                    Volatile.Write(ref job.Thread, Environment.CurrentManagedThreadId);
                    return work();
                }, lifetime.Token);
                Jobs.Add(task, job);
                task.ContinueWith(done =>
                {
                    if (done.IsFaulted) _ = done.Exception;
                    lock (Gate) Jobs.Remove(done);
                    lifetime.Dispose();
                }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
                return task;
            }
        }
        internal static void BeginShutdown()
        {
            lock (Gate)
            {
                if (_stopping) return;
                _stopping = true; _shutdown.Cancel();
            }
        }
        internal static void Shutdown(Action<string> report = null, TimeSpan? reportInterval = null)
        {
            BeginShutdown();
            Task[] pending; lock (Gate) pending = Jobs.Keys.ToArray();
            var interval = reportInterval ?? TimeSpan.FromSeconds(5);
            while (true)
            {
                try { if (Task.WaitAll(pending, interval)) break; }
                catch (AggregateException) { break; }
                // Logging failure must never abandon a still-running native call.
                try { report?.Invoke("VoidScript shutdown is waiting for: " + string.Join("; ", Describe())); } catch { }
            }
        }
    }
}