using System;
using System.Buffers.Binary;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
namespace VoidScript.Editor
{
    // Transport owns no editor controls. Cancellation breaks accept/read; Drain
    // waits for an already running native request before plugin DLL unload.
    internal sealed class LLMLinkPipeServer : IDisposable
    {
        private readonly string _name;
        private readonly Func<string,string> _dispatch;
        private readonly CancellationTokenSource _stop = new CancellationTokenSource();
        private readonly object _gate = new object();
        private NamedPipeServerStream _pipe;
        private int _cancelled, _disposed;
        internal Task Completion { get; }
        internal string LastError { get; private set; }
        internal LLMLinkPipeServer(string name, Func<string,string> dispatch)
        {
            _name=name;_dispatch=dispatch;Completion=Task.Run(Serve);
        }
        private async Task Serve()
        {
            while(!_stop.IsCancellationRequested)
            {
                try
                {
                    using(var pipe=new NamedPipeServerStream(_name,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly))
                    {
                        lock(_gate){if(_stop.IsCancellationRequested)return;_pipe=pipe;}
                        await pipe.WaitForConnectionAsync(_stop.Token).ConfigureAwait(false);
                        while(pipe.IsConnected&&!_stop.IsCancellationRequested)
                        {
                            byte[] size=new byte[4];await pipe.ReadExactlyAsync(size,_stop.Token).ConfigureAwait(false);
                            int count=BinaryPrimitives.ReadInt32LittleEndian(size);
                            if(count<0||count>4*1024*1024)throw new IOException("LLMLink request exceeds 4 MiB.");
                            byte[] request=new byte[count];await pipe.ReadExactlyAsync(request,_stop.Token).ConfigureAwait(false);
                            string reply=_dispatch(new UTF8Encoding(false,true).GetString(request));
                            byte[] response=Encoding.UTF8.GetBytes(reply);
                            if(response.Length>32*1024*1024)throw new IOException("LLMLink response exceeds 32 MiB.");
                            BinaryPrimitives.WriteInt32LittleEndian(size,response.Length);
                            await pipe.WriteAsync(size,_stop.Token).ConfigureAwait(false);
                            await pipe.WriteAsync(response,_stop.Token).ConfigureAwait(false);
                            await pipe.FlushAsync(_stop.Token).ConfigureAwait(false);
                        }
                    }
                }
                catch(OperationCanceledException) when(_stop.IsCancellationRequested) { }
                catch(ObjectDisposedException) when(_stop.IsCancellationRequested) { }
                catch(EndOfStreamException) { }
                catch(IOException error) { LastError=error.Message; }
                catch(Exception error) { LastError=error.ToString(); break; }
                finally { lock(_gate)_pipe=null; }
            }
        }
        internal void Cancel(){if(Interlocked.Exchange(ref _cancelled,1)!=0)return;_stop.Cancel();lock(_gate)_pipe?.Dispose();}
        public void Dispose(){Dispose(null);}
        internal void Dispose(Action<string> report)
        {
            if(Interlocked.Exchange(ref _disposed,1)!=0)return;
            Cancel();
            try
            {
                while(!Completion.Wait(TimeSpan.FromSeconds(5)))
                {
                    // A logging failure must not allow the native module to unload early.
                    try{report?.Invoke("VoidScript shutdown is waiting for an active LLMLink request to finish.");}catch{}
                }
                Completion.GetAwaiter().GetResult();
            }
            catch(OperationCanceledException){}
            finally{_stop.Dispose();}
        }
    }
}
