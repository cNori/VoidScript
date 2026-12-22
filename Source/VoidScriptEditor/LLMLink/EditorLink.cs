using System;
using System.IO;
using System.Collections.Generic;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using FlaxEditor;
using FlaxEditor.GUI.ContextMenu;
using FlaxEngine;
namespace VoidScript.Editor
{
    internal static class LLMLinkEditor
    {
        private static LLMLinkPipeServer _server;
        private static ContextMenuButton _button;
        private static FlaxEditor.Editor _editor;
        private static string _root,_marker,_pipe,_endpoint,_status="{}",_runtimeStatus="{}";
        private static long _nextRuntimeSample;
        private static bool _reloading;
        private static volatile bool _closing;
        private static int _rpcCompiles;
        private static readonly LinkDocuments Documents = new LinkDocuments();
        private static readonly string[] Methods={"project.info","editor.status","runtime.status","compiler.compile","file.read","file.write","server.methods","standard.source","source.open","source.inspect","source.addDeclaration","source.addMember","source.setField","source.readField","source.generate","source.lower","node.generate","node.build","node.resolve","node.specialize","node.assembly","graph.open","graph.declare","graph.addNode","graph.inspect","graph.generate","graph.setInput","graph.setAttributes","graph.removeNode","graph.members","graph.assembly","assembly.validate","assembly.preprocess","assembly.inlineAccessors","assembly.registers","assembly.execute","assembly.resume"};
        internal static void Initialize(FlaxEditor.Editor editor, string endpointFile = null)
        {
            _editor=editor;_root=Path.GetFullPath(Globals.ProjectFolder);_reloading=false;_closing=false;
            string hash=Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(_root.ToUpperInvariant()))).Substring(0,16).ToLowerInvariant();
            _pipe="VoidScript.LLMLink."+hash;
            _endpoint=endpointFile??Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"VoidScript","LLMLink","active.json");
            _marker=Path.Combine(_root,"Cache","LLMLink","requested-"+Environment.ProcessId+".txt");
            _button=editor.UI.MenuTools.ContextMenu.AddButton("VoidScript: Start MCP Link",Toggle);
            editor.EditorUpdate+=Update;ScriptsBuilder.ScriptsReloadBegin+=Reloading;
            if(File.Exists(_marker))Start();Update();
        }
        private static void Reloading(){_reloading=true;BeginShutdown();}
        internal static void BeginShutdown(){_closing=true;try{ClearEndpoint();}finally{_server?.Cancel();}}
        private static void Toggle()
        {
            if(_server==null)Start();
            else {File.Delete(_marker);ClearEndpoint();_server.Cancel();_button.Text="VoidScript: Stopping MCP Link";}
        }
        private static void Start()
        {
            if(_server!=null||_closing)return;
            Directory.CreateDirectory(Path.GetDirectoryName(_marker));File.WriteAllText(_marker,_pipe);
            Directory.CreateDirectory(Path.GetDirectoryName(_endpoint));File.WriteAllText(_endpoint,JsonSerializer.Serialize(new{pipe=_pipe,projectRoot=_root,processId=Environment.ProcessId}));
            _server=new LLMLinkPipeServer(_pipe,Dispatch);_button.Text="VoidScript: Stop MCP Link";
            FlaxEngine.Debug.Write(LogType.Info, "VoidScript MCP link started: "+_pipe+". Codex launches LLMLink.exe --mcp --pipe "+_pipe);
        }
        private static void Update()
        {
            if(_closing)return;
            while (Documents.TryRead(out var update))
                VoidScriptCodeWindow.FindOpen(update.Path)?.ReceiveExternalSource(update.Source, update.ExpectedSource, update.Saved);
            if(_server!=null&&_server.Completion.IsCompleted&&!_reloading)
            {
                string error=_server.LastError;_server.Dispose();_server=null;_button.Text="VoidScript: Start MCP Link";
                if(!string.IsNullOrEmpty(error))FlaxEngine.Debug.LogWarning("VoidScript MCP link: "+error);
            }
            if(_server!=null&&Environment.TickCount64>=_nextRuntimeSample)
            {
                _nextRuntimeSample=Environment.TickCount64+100;
                var runtimes=new List<object>();
                void Visit(Actor actor)
                {
                    foreach(var script in actor.Scripts)
                        if(script is VEInterpreter runtime)
                        {
                            var functions=new List<object>();
                            foreach(var entry in runtime.GetFunctionExecution())
                                functions.Add(new{owner=entry.Owner,name=entry.Name,nativeCalls=entry.NativeCalls,
                                    interpreterEntries=entry.InterpreterEntries,failedNativeCalls=entry.FailedNativeCalls,
                                    nativeReady=entry.NativeReady,preservedNative=entry.PreservedNative,diagnostic=entry.Diagnostic});
                            runtimes.Add(new{actor=actor.Name,id=runtime.ID.ToString(),revision=runtime.Revision,running=runtime.Running,
                                usingNative=runtime.UsingNative,isCompiling=runtime.IsCompiling,
                                compilingFunction=runtime.CompilingFunction,error=runtime.LastError,functions});
                        }
                    foreach(var child in actor.Children)Visit(child);
                }
                foreach(var scene in Level.Scenes)Visit(scene);
                Volatile.Write(ref _runtimeStatus,JsonSerializer.Serialize(new{ok=true,isPlayMode=FlaxEditor.Editor.IsPlayMode,runtimes}));
            }
            Volatile.Write(ref _status,JsonSerializer.Serialize(new{ok=true,editorConnected=true,linkRunning=_server!=null,projectRoot=_root,projectFile=VoidScriptProject.FilePath,pipe=_pipe,processId=Environment.ProcessId,isPlayMode=FlaxEditor.Editor.IsPlayMode,isCompilingScripts=ScriptsBuilder.IsCompiling,sourceCompileJobs=CodeCompiler.ActiveCount,documents=VoidScriptCodeWindow.DescribeDocuments(),rpcCompileJobs=Volatile.Read(ref _rpcCompiles),backgroundJobs=EditorBackgroundWork.Describe(),isReloading=_reloading}));
        }
        private static string Field(JsonElement parameters,string name,bool required=false)
        {
            if(parameters.TryGetProperty(name,out var value)&&value.ValueKind==JsonValueKind.String)return value.GetString();
            if(required)throw new InvalidDataException("Missing string parameter: "+name);return null;
        }
        private static string ProjectPath(string path)
        {
            string full=Path.GetFullPath(Path.IsPathRooted(path)?path:Path.Combine(_root,path));
            if(!full.StartsWith(_root.TrimEnd(Path.DirectorySeparatorChar)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("File must be within the active project.");
            for(string part=full;part!=null&&part.Length>_root.Length;part=Path.GetDirectoryName(part))
                if((File.Exists(part)||Directory.Exists(part))&&(File.GetAttributes(part)&FileAttributes.ReparsePoint)!=0)throw new InvalidDataException("Project file access does not follow junctions or symbolic links.");
            return full;
        }
        private static string Dispatch(string request)
        {
            JsonElement id=default;
            try
            {
                using var document=JsonDocument.Parse(request);var root=document.RootElement;
                if(!root.TryGetProperty("id",out var requestId))return "{}";id=requestId.Clone();
                string method=root.GetProperty("method").GetString();var args=root.GetProperty("params");
                object result;
                if(method=="runtime.status")
                {
                    using var status=JsonDocument.Parse(Volatile.Read(ref _runtimeStatus));result=status.RootElement.Clone();
                }
                else if(method=="editor.status"||method=="project.info")
                {
                    using var status=JsonDocument.Parse(Volatile.Read(ref _status));result=status.RootElement.Clone();
                }
                else if(method=="server.methods")result=new{ok=true,protocol="LLMLink",version=2,methods=Methods,usage=new{document="source.open or graph.open -> inspect/edit -> graph.generate -> file.write; source.generate is a stateless source roundtrip",compiler="compiler.compile {source?,path?}; source.lower {source,optimize} for a supplied module",lifetime="Link remains active until stopped or Flax exits; resumes after script reload. Reopen unsaved documents if native modules were replaced."}};
                else if(_reloading||_closing)result=new{ok=false,error="Editor is closing or reloading scripts. Wait for a new connection."};
                else if(method=="file.read")
                {
                    string path=ProjectPath(Field(args,"path",true));result=new{ok=true,path,source=File.ReadAllText(path,Encoding.UTF8)};
                }
                else if(method=="file.write")
                {
                    string path=ProjectPath(Field(args,"path",true)),source=Field(args,"source",true),expected=Field(args,"expectedSource");
                    if(File.Exists(path)&&(expected==null||File.ReadAllText(path,Encoding.UTF8)!=expected))throw new InvalidDataException("File changed or expectedSource is missing. Read the file again before saving.");
                    Directory.CreateDirectory(Path.GetDirectoryName(path));string temporary=path+"."+Guid.NewGuid().ToString("N")+".tmp";
                    try{File.WriteAllText(temporary,source,new UTF8Encoding(false));File.Move(temporary,path,true);}finally{if(File.Exists(temporary))File.Delete(temporary);}Documents.Saved(path,source,expected);result=new{ok=true,path};
                }
                else if(method=="compiler.compile")
                {
                    string path=Field(args,"path"),source=Field(args,"source");if(path!=null)path=ProjectPath(path);
                    if(source==null){if(path==null)throw new InvalidDataException("Supply source or path.");source=File.ReadAllText(path,Encoding.UTF8);}
                    Interlocked.Increment(ref _rpcCompiles);
                    try{return VELLMLinkBridge.Process(JsonSerializer.Serialize(new{jsonrpc="2.0",id,method,@params=new{source,path=path??""}}));}
                    finally{Interlocked.Decrement(ref _rpcCompiles);}
                }
                else
                {
                    if(Array.IndexOf(Methods,method)<0)throw new InvalidDataException("Unknown LLMLink method: "+method);
                    string path = method == "source.open" || method == "graph.open" ? Field(args,"path") : null;
                    if (path != null) path = ProjectPath(path);
                    string response = VELLMLinkBridge.Process(request);
                    using var reply = JsonDocument.Parse(response);
                    if (reply.RootElement.TryGetProperty("result",out var native) &&
                        native.TryGetProperty("ok",out var success) && success.ValueKind == JsonValueKind.True)
                    {
                        if (method == "source.open" || method == "graph.open")
                            Documents.Open(path,Field(args,"source"));
                        else if (method == "source.addDeclaration" || method == "source.addMember" || method == "source.setField" || method == "graph.generate")
                        {
                            if (native.TryGetProperty("source",out var source) && source.ValueKind == JsonValueKind.String)
                                Documents.Changed(source.GetString());
                        }
                        else if (method == "graph.declare" || method == "graph.addNode" || method == "graph.setInput" || method == "graph.setAttributes" || method == "graph.removeNode")
                        {
                            // Mutation replies can contain fragments. Publish the complete document only.
                            string generated = VELLMLinkBridge.Process(JsonSerializer.Serialize(new{jsonrpc="2.0",id,method="graph.generate",@params=new{}}));
                            using var full = JsonDocument.Parse(generated);
                            if (full.RootElement.TryGetProperty("result",out var resultSource) &&
                                resultSource.TryGetProperty("ok",out var generatedOk) && generatedOk.ValueKind == JsonValueKind.True &&
                                resultSource.TryGetProperty("source",out var source) && source.ValueKind == JsonValueKind.String)
                                Documents.Changed(source.GetString());
                        }
                    }
                    return response;
                }
                return JsonSerializer.Serialize(new{jsonrpc="2.0",id,result});
            }
            catch(Exception error){return JsonSerializer.Serialize(new{jsonrpc="2.0",id=id.ValueKind==JsonValueKind.Undefined?(object)null:id,result=new{ok=false,error=error.Message}});}
        }
        private static void ClearEndpoint()
        {
            if(_endpoint==null||!File.Exists(_endpoint))return;
            try{using var endpoint=JsonDocument.Parse(File.ReadAllText(_endpoint));if(endpoint.RootElement.TryGetProperty("pipe",out var pipe)&&pipe.ValueKind==JsonValueKind.String&&pipe.GetString()==_pipe)File.Delete(_endpoint);}catch(IOException){}catch(JsonException){}catch(UnauthorizedAccessException){}
        }
        internal static void Dispose()
        {
            ScriptsBuilder.ScriptsReloadBegin-=Reloading;
            if(_editor!=null)_editor.EditorUpdate-=Update;
            try { BeginShutdown(); }
            finally { _server?.Dispose(message=>FlaxEngine.Debug.LogWarning(message)); _server=null; }
            if(!_reloading){if(_marker!=null)File.Delete(_marker);ClearEndpoint();VELLMLinkBridge.Reset();}
            _button?.Dispose();_button=null;_editor=null;
        }
    }
}
