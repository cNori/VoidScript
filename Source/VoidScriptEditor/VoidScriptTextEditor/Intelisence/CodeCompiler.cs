using System;
using System.Threading.Tasks;

namespace VoidScript.Editor
{
    internal sealed class CodeCompileResult
    {
        internal bool Success;
        internal string Error, Assembly;
        internal double Milliseconds;
    }
    // Compiler snapshots use the real project/type/lowering pipeline. No runtime
    // is created, lifecycle node invoked, native module loaded or file written.
    internal sealed class CodeCompiler : IDisposable
    {
        private readonly string _path;
        internal Task<CodeCompileResult> Pending { get; private set; }
        internal CodeCompiler(string path) { _path = path; }
        internal Task<CodeCompileResult> Start(string source)
        {
            if (Pending != null && !Pending.IsCompleted) throw new InvalidOperationException("Compiler is already working.");
            Pending = Task.Run(() =>
            {
                var result = VECodeTools.CompileBuffer(source, _path);
                return new CodeCompileResult { Success = result.Success, Error = result.Error ?? "", Assembly = result.Assembly ?? "", Milliseconds = result.Milliseconds };
            });
            return Pending;
        }
        public void Dispose() { try { Pending?.Wait(); } catch (AggregateException) { } }
    }
}
