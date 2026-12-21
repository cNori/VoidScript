using System;
using System.Threading.Tasks;
using System.Threading;

namespace VoidScript.Editor
{
    internal sealed class CodeCompileResult
    {
        internal bool Success;
        internal string Error, Assembly;
        internal double Milliseconds;
    }
    // Compiler snapshots use the real project/type/lowering pipeline. No runtime
    // is created or lifecycle node invoked. Native includes build/load cached reflection bridges.
    internal sealed class CodeCompiler : IDisposable
    {
        private static int _activeCount;
        internal static int ActiveCount => Volatile.Read(ref _activeCount);
        private readonly string _path;
        private readonly CancellationTokenSource _lifetime = new CancellationTokenSource();
        private bool _disposed;
        internal Task<CodeCompileResult> Pending { get; private set; }
        internal CodeCompiler(string path) { _path = path; }
        internal Task<CodeCompileResult> Start(string source)
        {
            if (_disposed) throw new ObjectDisposedException(nameof(CodeCompiler));
            if (Pending != null && !Pending.IsCompleted) throw new InvalidOperationException("Compiler is already working.");
            Pending = EditorBackgroundWork.Run(() =>
            {
                Interlocked.Increment(ref _activeCount);
                try
                {
                    var result = VECodeTools.CompileBuffer(source, _path);
                    return new CodeCompileResult { Success = result.Success, Error = result.Error ?? "", Assembly = result.Assembly ?? "", Milliseconds = result.Milliseconds };
                }
                finally { Interlocked.Decrement(ref _activeCount); }
            }, _lifetime.Token, "compile " + _path);
            return Pending;
        }
        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            _lifetime.Cancel();
            _lifetime.Dispose();
        }
    }
}
