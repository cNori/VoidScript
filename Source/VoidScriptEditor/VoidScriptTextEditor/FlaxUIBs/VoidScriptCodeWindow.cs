using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Threading;
using FlaxEditor;
using FlaxEditor.GUI.Docking;
using FlaxEditor.GUI;
using FlaxEditor.Windows;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    internal sealed class VoidScriptCodeWindow : EditorWindow
    {
        private static readonly Dictionary<string, VoidScriptCodeWindow> Windows = new Dictionary<string, VoidScriptCodeWindow>(StringComparer.OrdinalIgnoreCase);
        private readonly CodeTextBox _code;
        private readonly TextBox _pathBox;
        private readonly DiagnosticPanel _info;
        private int _diagnosticVersion = -1;
        private CodeAnalysis _diagnosticAnalysis;
        private CodeCompileResult _diagnosticCompile;
        internal DiagnosticPanel Errors => _info;
        internal bool CompletionVisible => _completion.Active && _completion.Visible;
        internal Rectangle CompletionBounds => _completion.Bounds;
        internal bool HasSuggestion(string text) => _completion.Items.Any(item => item.Text == text);
        internal int SuggestionCount(string text) => _completion.Items.Count(item => item.Text == text);
        internal string SuggestionDebug => string.Join(", ", _completion.Items.Select(item => item.Text));
        internal bool HasSuggestionSource(string text, string source) => _completion.Items.Any(item => item.Text == text && (item.Origin ?? "").Contains(source));
        private readonly Button _open, _save, _refresh, _zoomOut, _zoomReset, _zoomIn;
        private readonly CompletionView _completion;
        private string _path, _diskText = "", _baseline = "", _newline = "\n";
        private string _externalNotice = "", _observedDiskText;
        private DateTime _nextDiskCheck, _diskWriteTime;
        private long _diskLength = -1;
        private Encoding _encoding = Encoding.UTF8;
        private byte[] _preamble = new byte[0];
        private CodeAnalysis _analysis, _completionAnalysis;
        private readonly CancellationTokenSource _analysisLifetime = new CancellationTokenSource();
        private Task<CodeAnalysis> _pending;
        private CodeCompiler _compiler;
        private Task<CodeCompileResult> _compileJob;
        private CodeCompileResult _compileResult;
        private int _compileJobVersion, _compileResultVersion = -1, _compileAttemptedVersion = -1;
        private DateTime _compileAt;
        internal bool AutoCompileEnabled = true;
        internal CodeCompileResult Compilation => _compileResultVersion == _version ? _compileResult : null;
        internal bool IsCompiling => _compileJob != null;
        internal bool IsCompilePending => _compileJob != null || _compileAttemptedVersion != _version;
        private Task<CodeLanguage.Entry[]> _libraryTask;
        private bool _libraryReady;
        private int _version, _pendingVersion, _completionStart, _lastCaret = -1;
        private DateTime _analyzeAt;
        private bool _showCompletion, _destroyed, _discardChanges;
        internal CodeTextBox Code => _code;
        internal CodeAnalysis Analysis => _analysis;
        internal static VoidScriptCodeWindow Open(string path)
        {
            path = Path.GetFullPath(path);
            if (Windows.TryGetValue(path, out var existing)) { existing.FocusOrShow(); return existing; }
                        var window = new VoidScriptCodeWindow();
            try { window.Load(path); window.Show(DockState.DockFill, FlaxEditor.Editor.Instance.Windows.EditWin); window._code.Focus(); return window; }
            catch { window.Dispose(); throw; }
        }
        internal static void DisposeAll()
        { foreach (var window in Windows.Values.ToArray()) { try { window.Dispose(); } catch (Exception error) { Debug.LogException(error); } } Windows.Clear(); }
        private static string SessionPath => Path.Combine(Globals.ProjectFolder,"Cache/VoidScript/EditorRecovery/reload." + Environment.ProcessId + ".session");
        internal static VoidScriptCodeWindow FindOpen(string path) => Windows.TryGetValue(Path.GetFullPath(path),out var window)?window:null;
        internal static void CaptureReloadSession()
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(SessionPath));
                var temporary=SessionPath+".tmp";
                using(var writer=new BinaryWriter(File.Create(temporary)))
                {
                    writer.Write(1);writer.Write(Windows.Count);
                    foreach(var window in Windows.Values)
                    {
                        writer.Write(window._path);writer.Write(window.AutoCompileEnabled);
                        bool floating=window.ParentDockPanel?.IsFloating==true;writer.Write(floating);
                        var native=window.RootWindow?.Window;
                        var position=native?.Position ?? Float2.Zero;var size=native?.ClientSize ?? window.Size;
                        writer.Write(position.X);writer.Write(position.Y);writer.Write(size.X);writer.Write(size.Y);
                        window._code.WriteSession(writer);
                    }
                }
                File.Copy(temporary,SessionPath,true);File.Delete(temporary);
            }
            catch(Exception e){Debug.LogWarning("Cannot preserve VoidScript windows for reload: "+e.Message);}
        }
        internal static void RestoreReloadSession()
        {
            if(!File.Exists(SessionPath))return;
            try
            {
                using(var reader=new BinaryReader(File.OpenRead(SessionPath)))
                {
                    if(reader.ReadInt32()!=1)throw new InvalidDataException("Unknown editor session format.");
                    int count=reader.ReadInt32();if(count<0||count>1000)throw new InvalidDataException("Invalid editor window count.");
                    for(int n=0;n<count;n++)
                    {
                        string path=reader.ReadString();bool autoCompile=reader.ReadBoolean(),floating=reader.ReadBoolean();
                        var position=new Float2(reader.ReadSingle(),reader.ReadSingle());var size=new Float2(reader.ReadSingle(),reader.ReadSingle());
                        var window=Open(path);window.AutoCompileEnabled=autoCompile;
                        if(floating)window.ShowFloating(position,size,WindowStartPosition.Manual);
                        window.LayoutControls();window._code.ReadSession(reader);window.UpdateTitle();
                    }
                }
                File.Delete(SessionPath);
            }
            catch(Exception e){Debug.LogWarning("Cannot restore VoidScript windows after reload: "+e.Message);}
        }
        private string RecoveryPath
        {
            get
            {
                ulong hash = 14695981039346656037;
                foreach (char ch in _path.ToUpperInvariant()) hash = unchecked((hash ^ ch) * 1099511628211);
                return Path.Combine(Globals.ProjectFolder, "Cache/VoidScript/EditorRecovery", Path.GetFileName(_path) + "." + hash.ToString("x16") + ".recovery");
            }
        }
        private VoidScriptCodeWindow() : base(FlaxEditor.Editor.Instance, false, ScrollBars.None)
        {
            Title = "VoidScript";
            _pathBox = new TextBox(false, 8, 8) { Parent = this, MaxLength = -1 };
            _open = new Button(0, 8, 60) { Parent = this, Text = "Open" }; _open.Clicked += () => { try { Open(_pathBox.Text); } catch (Exception e) { _info.Text = e.Message; } };
            _save = new Button(0, 8, 60) { Parent = this, Text = "Save" }; _save.Clicked += () => SaveDocument();
            _refresh = new Button(0, 8, 110) { Parent = this, Text = "Refresh symbols" }; _refresh.Clicked += () => { CodeLanguage.RefreshLibraries(); QueueAnalysis(); };
            _code = new CodeTextBox { Parent = this };
            _completion = new CompletionView { Parent = this, Accept = () => AcceptCompletion() };
            _info = new DiagnosticPanel { Parent = this }; _info.Navigate = diagnostic => NavigateDiagnostic(diagnostic);
            _code.SaveRequested = () => SaveDocument(); _code.CompileRequested = () => { _compileAttemptedVersion = -1; _compileAt = DateTime.UtcNow; ShowInfo(); }; _code.CompletionRequested = RequestCompletion; _code.DefinitionRequested = GoToDefinition; _code.NavigateDeclaration = TryGoToDefinition; _code.Typed = OnTyped; _code.CharacterTyped = AutoCompleteDeclaration;
            _code.HideCompletion = () => { _showCompletion = _completion.Active = _completion.Visible = false; };
            _code.AcceptCompletion = AcceptCompletion; _code.CompleteDeclaration = TryCompleteDeclaration;
            _code.MoveCompletion = delta =>
            {
                if (!_completion.Active || _completion.Items.Count == 0) return false;
                _completion.Selected = Math.Max(0, Math.Min(_completion.Items.Count - 1, _completion.Selected + delta)); ShowInfo(); return true;
            };
            _code.TextChanged += () => { QueueAnalysis(); UpdateTitle(); };
            _zoomOut = new Button(0, 0, 24) { Parent = this, Text = "-" }; _zoomOut.Clicked += () => ChangeZoom(_code.Zoom / 1.1f);
            _zoomReset = new Button(0, 0, 48) { Parent = this, Text = "100%" }; _zoomReset.Clicked += () => ChangeZoom(1);
            _zoomIn = new Button(0, 0, 24) { Parent = this, Text = "+" }; _zoomIn.Clicked += () => ChangeZoom(_code.Zoom * 1.1f);
            _completion.IndexInParent = ChildrenCount - 1;
            var unused = CodeLanguage.Libraries;
        }
        public override Float2 DefaultSize => new Float2(1100, 760);
        public override string SerializationTypename => string.Empty;
        protected override bool CanUseNavigation => false;
        private void ChangeZoom(float zoom) { _code.SetZoom(zoom, new Float2(_code.Width * 0.5f, _code.Height * 0.5f)); _code.Focus(); }
        internal void LayoutControls(float availableWidth = -1, float availableHeight = -1)
        {
            if (ParentDockPanel != null && !Offsets.Equals(Margin.Zero)) Offsets = Margin.Zero;
            float w = Math.Max(0, availableWidth >= 0 ? availableWidth : Width), h = Math.Max(0, availableHeight >= 0 ? availableHeight : Height); bool wide = w >= 850;
            float tools = wide ? 40 : 72, bottom = h >= 320 ? 112 : 64;
            _pathBox.Bounds = new Rectangle(8, 8, Math.Max(0, w - (wide ? 380 : w >= 220 ? 84 : 16)), 24);
            _open.Visible = w >= 220; _refresh.Visible = w >= 340;
            if (wide)
            {
                _open.Bounds = new Rectangle(w - 364, 8, 54, 24); _save.Bounds = new Rectangle(w - 304, 8, 54, 24); _refresh.Bounds = new Rectangle(w - 244, 8, 110, 24);
            }
            else
            {
                _open.Bounds = new Rectangle(Math.Max(8, w - 68), 8, 60, 24); _save.Bounds = new Rectangle(8, 40, 54, 24); _refresh.Bounds = new Rectangle(68, 40, 110, 24);
            }
            float zy = wide ? 8 : 40;
            _zoomOut.Visible = _zoomReset.Visible = _zoomIn.Visible = w >= 180;
            _zoomOut.Bounds = new Rectangle(Math.Max(0, w - 118), zy, 24, 24); _zoomReset.Bounds = new Rectangle(Math.Max(0, w - 88), zy, 50, 24); _zoomIn.Bounds = new Rectangle(Math.Max(0, w - 32), zy, 24, 24);
            _zoomReset.Text = Math.Round(_code.Zoom * 100) + "%";
            float bodyHeight = Math.Max(0, h - tools - bottom - 8);
            _code.Bounds = new Rectangle(8, tools, Math.Max(0, w - 16), bodyHeight);
            LayoutCompletion();
            _info.Bounds = new Rectangle(8, Math.Max(tools, h - bottom + 8), Math.Max(0, w - 16), Math.Max(0, Math.Min(bottom - 16, h - tools)));
        }
        public override bool OnMouseWheel(Float2 location, float delta)
        {
            if (_completion.Visible && _completion.Bounds.Contains(ref location)) return _completion.OnMouseWheel(_completion.PointFromParent(location), delta);
            // Dispatch in window space before the host's scroll-panel fallback.
            if (_code != null && _code.Visible && _code.Bounds.Contains(ref location)) return _code.OnMouseWheel(_code.PointFromParent(location), delta);
            return base.OnMouseWheel(location, delta);
        }
        private void Load(string path)
        {
            using (var stream = new StreamReader(path, Encoding.UTF8, true)) { _diskText = stream.ReadToEnd(); _encoding = stream.CurrentEncoding; }
            var preamble = _encoding.GetPreamble();
            _preamble = File.ReadAllBytes(path).Take(preamble.Length).SequenceEqual(preamble) ? preamble : new byte[0];
            _newline = _diskText.Contains("\r\n") ? "\r\n" : _diskText.Contains('\r') ? "\r" : "\n";
            _path = path; _pathBox.Text = path; Windows[path] = this;
            bool generated = string.Equals(Path.GetFullPath(path), Path.GetFullPath(Path.Combine(Globals.ProjectFolder, "Cache/VE_Reflect/Editor/NativeBindings.VoidScript")), StringComparison.OrdinalIgnoreCase);
            _code.IsReadOnly = generated; _save.Enabled = !generated;
            if (generated) AutoCompileEnabled = false;
            _compiler = new CodeCompiler(path);
            _code.LoadText(_diskText.Replace("\r\n", "\n").Replace('\r', '\n')); _baseline = _code.Text;
            if (File.Exists(RecoveryPath))
            {
                string recovery = File.ReadAllText(RecoveryPath);
                if (recovery != _baseline) _code.SetText(recovery);
            }
            RememberDiskStamp();
            UpdateTitle(); QueueAnalysis();
        }
        // Called on the editor thread, never by the pipe worker.
        internal void ReceiveExternalSource(string source, string expectedSource, bool saved)
        {
            if (_destroyed) return;
            string normalized = LinkDocuments.Normalize(source);
            if (!LinkDocuments.CanApply(_code.Text, expectedSource, source))
            {
                _externalNotice = "Incoming changes conflict with this document. Your edits were preserved. Read the latest file before saving.";
                ShowInfo();
                return;
            }
            _externalNotice = "";
            _code.ApplyExternalText(normalized);
            if (saved)
            {
                _diskText = _observedDiskText = source;
                _baseline = normalized;
                _newline = source.Contains("\r\n") ? "\r\n" : source.Contains('\r') ? "\r" : "\n";
                try { if (File.Exists(RecoveryPath)) File.Delete(RecoveryPath); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
            UpdateTitle();
            ShowInfo();
        }
        internal static object[] DescribeDocuments() => Windows.Values.Select(window => (object)new
        {
            path = window._path, dirty = window.Dirty, version = window._version,
            externalConflict = window._externalNotice.Length > 0
        }).ToArray();
        private void RememberDiskStamp()
        {
            var info = new FileInfo(_path);
            _diskWriteTime = info.LastWriteTimeUtc;
            _diskLength = info.Length;
        }
        private void CheckExternalFile()
        {
            if (_path == null || DateTime.UtcNow < _nextDiskCheck) return;
            _nextDiskCheck = DateTime.UtcNow.AddSeconds(1);
            try
            {
                var info = new FileInfo(_path);
                if (!info.Exists || info.LastWriteTimeUtc == _diskWriteTime && info.Length == _diskLength) return;
                string source = File.ReadAllText(_path);
                _diskWriteTime = info.LastWriteTimeUtc;
                _diskLength = info.Length;
                if (source == (_observedDiskText ?? _diskText)) return;
                _observedDiskText = source;
                ReceiveExternalSource(source, _diskText, true);
            }
            catch (IOException) { } // An atomic replacement may briefly make the file unavailable.
            catch (UnauthorizedAccessException) { }
        }
        private string DiskVersion => _code.Text.Replace("\n", _newline);
        private bool Dirty => _path != null && _code.Text != _baseline;
        private void UpdateTitle() { Title = (_path == null ? "VoidScript" : Path.GetFileName(_path)) + (Dirty ? " *" : ""); }
        internal bool SaveDocument()
        {
            if (_path == null || _code.IsReadOnly) return false;
            string temporary = _path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                if (File.Exists(_path) && File.ReadAllText(_path) != _diskText && MessageBox.Show("The file changed on disk. Overwrite it with this document?", "VoidScript", MessageBoxButtons.YesNo) != DialogResult.Yes) return false;
                string text = DiskVersion; File.WriteAllBytes(temporary, _preamble.Concat(_encoding.GetBytes(text)).ToArray());
                if (File.Exists(_path)) File.Replace(temporary, _path, null); else File.Move(temporary, _path);
                _diskText = _observedDiskText = text; RememberDiskStamp(); _externalNotice = ""; _baseline = _code.Text; if (File.Exists(RecoveryPath)) File.Delete(RecoveryPath); CodeLanguage.RefreshLibraries(); UpdateTitle(); _info.Text = "Saved " + _path; return true;
            }
            catch (Exception e) { _info.Text = "Save failed: " + e.Message; return false; }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
        private void QueueAnalysis() { _version++; _analyzeAt = DateTime.UtcNow.AddMilliseconds(250); _compileAt = DateTime.UtcNow.AddMilliseconds(650); _diagnosticVersion = -1; _info.SetDiagnostics(new List<CodeDiagnostic>()); _code.SetDiagnostics(new CodeDiagnostic[0], _path); }
        private void OnTyped()
        {
            _lastCaret = _code.Caret;
            _showCompletion = _code.Caret > 0 && (CodeLanguage.IsIdentifier(_code.Text[_code.Caret - 1]) || _code.Text[_code.Caret - 1] == '.');
            UpdateCompletion();
        }
        private void AutoCompleteDeclaration(char typed)
        {
            if (_code.HasSelection || _code.ColumnEditingActive || (typed != ' ' && typed != '(' && typed != ')')) return;
            string source = _code.Text; int caret = _code.Caret;
            DeclarationEdit edit;
            if (typed == ' ')
            {
                var current = new CodeAnalysis { Source = source, Tokens = CodeLanguage.Tokenize(source), Symbols = _analysis?.Symbols ?? Array.Empty<VECodeSymbol>() };
                if (CodeLanguage.TryFinishArgument(current, _path, caret, out edit))
                {
                    _code.ApplyTypedCompletion(edit);
                    _showCompletion = _completion.Active = _completion.Visible = false; _lastCaret = _code.Caret;
                    return;
                }
            }
            if (typed == '(')
            {
                if (caret == 0 || caret < source.Length && source[caret] == ')') return;
                if (!DeclarationCompletion.TryBuild(source.Remove(caret - 1, 1), caret - 1, out edit) || !edit.Text.StartsWith("()", StringComparison.Ordinal)) return;
                edit.End = caret;
            }
            else if (!DeclarationCompletion.TryBuild(source, caret, out edit)) return;
            _code.ApplyTypedCompletion(edit);
            _showCompletion = _completion.Active = _completion.Visible = false; _lastCaret = _code.Caret;
        }
        private bool TryCompleteDeclaration()
        {
            if (_code.HasSelection || _code.ColumnEditingActive || !DeclarationCompletion.TryBuild(_code.Text, _code.Caret, out var edit)) return false;
            _code.Replace(edit.Start, edit.End, edit.Text); _code.GoTo(edit.Caret);
            _showCompletion = _completion.Active = _completion.Visible = false; _lastCaret = _code.Caret;
            return true;
        }
        internal void RequestCompletion() { if (TryCompleteDeclaration()) return; _showCompletion = true; _lastCaret = _code.Caret; UpdateCompletion(); }
        private void LayoutCompletion()
        {
            _completion.Visible = _completion.Active;
            if (!_completion.Visible) return;
            var point = _code.GetCharPosition(_code.Caret, out var lineHeight) - _code.ViewOffset + _code.Location;
            float width = Math.Min(520, Math.Max(0, _code.Width - 8));
            float height = Math.Min(10, _completion.Items.Count) * CompletionView.Row + CompletionView.Footer + 2;
            float below = _code.Bottom - point.Y - lineHeight, above = point.Y - _code.Top;
            bool upwards = below < Math.Min(height, 100) && above > below;
            height = Math.Min(height, Math.Max(0, upwards ? above : below));
            _completion.Bounds = new Rectangle(Math.Max(_code.Left, Math.Min(point.X, _code.Right - width)), upwards ? point.Y - height : point.Y + lineHeight, width, height);
            _completion.Visible = height >= CompletionView.Row + CompletionView.Footer;
        }
        private void UpdateCompletion()
        {
            if (_code.ColumnEditingActive) { _showCompletion = _completion.Active = _completion.Visible = false; return; }
            // Filter immediately using the current text and last resolved declarations.
            // Native parsing/lowering remains on the debounced analysis worker.
            _completionAnalysis = _analysis?.Source == _code.Text ? _analysis : new CodeAnalysis
            {
                Source = _code.Text, Symbols = _analysis?.Symbols ?? new VECodeSymbol[0],
                Diagnostics = new string[0], Tokens = CodeLanguage.Tokenize(_code.Text)
            };
            string selected = _completion.Items.Count > 0 ? _completion.Items[_completion.Selected].Text : null;
            _completion.Items = CodeLanguage.Complete(_completionAnalysis, _path, _code.Caret, out _completionStart, SymbolSnapshot());
            int index = _completion.Items.FindIndex(item => item.Text == selected);
            _completion.Selected = Math.Max(0, index);
            _completion.Active = _showCompletion && _completion.Items.Count > 0;
            LayoutCompletion(); ShowInfo();
        }
        internal bool AcceptCompletion()
        {
            if (!_completion.Active || _completionAnalysis?.Source != _code.Text || _completion.Items.Count == 0) return false;
            var item = _completion.Items[_completion.Selected];
            int end = _code.Caret; while (end < _code.TextLength && CodeLanguage.IsIdentifier(_code.Text[end])) end++;
            string insertion = item.Text;
            if (!item.IsCallable && end == _code.Caret &&
                CodeLanguage.ShouldAppendArgumentSeparator(_completionAnalysis, _path, end)) insertion += ", ";
            _code.Replace(_completionStart, end, insertion); _showCompletion = _completion.Active = _completion.Visible = false; _lastCaret = _code.Caret; _code.Focus(); return true;
        }
        private void RefreshDiagnosticUI()
        {
            if (_analysis == null || _analysis.Source != _code.Text) return;
            if (_diagnosticVersion == _version && ReferenceEquals(_diagnosticAnalysis, _analysis) && ReferenceEquals(_diagnosticCompile, Compilation)) return;
            var diagnostics = CodeDiagnostic.ParseAll(_analysis.Diagnostics, _path);
            if (Compilation != null && !Compilation.Success) diagnostics.AddRange(CodeDiagnostic.ParseAll(new[] {Compilation.Error}, _path));
            _info.SetDiagnostics(diagnostics); _code.SetDiagnostics(diagnostics, _path);
            _diagnosticVersion = _version; _diagnosticAnalysis = _analysis; _diagnosticCompile = Compilation;
        }
        internal VoidScriptCodeWindow NavigateDiagnostic(CodeDiagnostic diagnostic)
        {
            if (diagnostic == null) return null;
            try
            {
                var target = CodeDiagnostic.SameFile(diagnostic.File, _path) ? this : Open(diagnostic.File);
                target.FocusOrShow(); if (diagnostic.HasLocation) target._code.GoToLocation(diagnostic.Offset(target._code.Text)); else target._code.Focus();
                return target;
            }
            catch (Exception e) { _info.SetText("Cannot open diagnostic source: " + e.Message); return null; }
        }
        private void UpdateParameterHints()
        {
            if(_code.ColumnEditingActive||_code.HasSelection){_code.SetParameterHints(new List<CodeParameterHint>());return;}
            var current=_analysis?.Source==_code.Text?_analysis:new CodeAnalysis{Source=_code.Text,Symbols=_analysis?.Symbols??new VECodeSymbol[0],Tokens=CodeLanguage.Tokenize(_code.Text)};
            if(_code.SetParameterHints(CodeLanguage.ParameterHints(current,_path,_code.Caret))&&_completion.Active)LayoutCompletion();
        }
        private void ShowInfo()
        {
            UpdateParameterHints();
            if (_analysis == null) return;
            if (_analysis.Source != _code.Text) { _info.SetText("Analyzing edits..."); return; }
            RefreshDiagnosticUI();
            if (CodeLanguage.Libraries.IsFaulted) { _info.SetText("Symbol indexing failed: " + CodeLanguage.Libraries.Exception.GetBaseException().Message); return; }
            if (CodeLanguage.Libraries.Status == TaskStatus.RanToCompletion)
            {
                var failure = CodeLanguage.Libraries.Result.FirstOrDefault(e => e.Symbol.Kind == "diagnostic");
                if (failure != null) { _info.SetText("VE_Reflect: " + failure.Symbol.Signature); return; }
            }
            string detail = _completion.Active && _completion.Items.Count > 0 ? _completion.Items[_completion.Selected].Detail : CodeLanguage.Signature(_analysis, _path, _code.Caret);
            string compile = !AutoCompileEnabled ? "Auto compile: off" : _compileJob != null ? "Auto compile: compiling..." : Compilation != null ? Compilation.Success ? "Auto compile: OK (" + Math.Round(Compilation.Milliseconds) + " ms)" : "Auto compile: " + _info.Items.Count(d => d.Severity == "error") + " error(s)" : _analysis.Diagnostics.Length > 0 ? "Auto compile: waiting for valid syntax" : "Auto compile: waiting for edits...";
            _info.SetText((_externalNotice.Length > 0 ? _externalNotice + "\n" : "") + compile + "\n" + detail + (detail.Length > 0 ? "\n" : "") + (_analysis.Diagnostics.Length > 0 ? string.Join("\n", _analysis.Diagnostics.Take(5)) : "Parser: OK") + "\nCtrl+S save | Ctrl+Space complete | Tab accept | F12 declaration | Ctrl+Z undo | F5 compile" + (!CodeLanguage.Libraries.IsCompleted ? " | Indexing project..." : ""));
        }
        private CodeLanguage.Entry[] SymbolSnapshot()
        {
            var project = CodeLanguage.Libraries;
            var imports = Compilation?.NativeSymbols ?? Array.Empty<CodeLanguage.Entry>();
            if (project.Status == TaskStatus.RanToCompletion)
                return imports.Length == 0 ? project.Result : imports.Concat(project.Result).ToArray();
            return imports;
        }

        private void ApplyHighlightSymbols()
        {
            var own = _analysis?.Symbols ?? Array.Empty<VECodeSymbol>();
            var imported = Compilation?.NativeSymbols ?? Array.Empty<CodeLanguage.Entry>();
            _code.SetSymbols(own.Concat(imported.Select(e => e.Symbol)).ToArray());
        }

        private void GoToDefinition() { TryGoToDefinition(_code.Caret); }
        private bool TryGoToDefinition(int position)
        {
            var current = _analysis?.Source == _code.Text ? _analysis : new CodeAnalysis
            {Source = _code.Text, Tokens = CodeLanguage.Tokenize(_code.Text), Symbols = _analysis?.Symbols ?? Array.Empty<VECodeSymbol>()};
            var entry = CodeLanguage.FindDefinition(current, _path, position, SymbolSnapshot());
            if (entry == null) return false;
            string name = entry.Text;
            bool generated = string.IsNullOrEmpty(entry.Path);
            string path = entry.Path;
            if (generated)
            {
                // Native declarations have real source text even though they are
                // embedded in the host DLL. Keep a browsable, readonly snapshot.
                path = Path.Combine(Globals.ProjectFolder, "Cache/VE_Reflect/Editor/NativeBindings.VoidScript");
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                if (!File.Exists(path) || File.ReadAllText(path) != entry.Source) File.WriteAllText(path, entry.Source);
            }
            var target = Open(path); int offset = 0;
            if (generated || entry.ReadOnly)
            {
                target.AutoCompileEnabled = false;
                target._code.IsReadOnly = true;
                target._save.Enabled = false;
            }
            for (int n = 0; n < entry.Line && offset < target._code.TextLength; n++) { int next = target._code.Text.IndexOf('\n', offset); offset = next < 0 ? target._code.TextLength : next + 1; }
            var declaration = CodeLanguage.Tokenize(target._code.Text).FirstOrDefault(t => !t.Trivia && t.Start >= offset && t.Text == name);
            target._code.GoToLocation(declaration?.Start ?? offset);
            _showCompletion = _completion.Active = _completion.Visible = false;
            return true;
        }
        public override void OnUpdate()
        {
            base.OnUpdate(); if (_destroyed || EditorBackgroundWork.IsStopping) return; CheckExternalFile(); LayoutControls();
            // Dismiss navigation changes before applying fresh analysis: typing moves the caret too.
            if (_lastCaret != _code.Caret) { _lastCaret = _code.Caret; _showCompletion = _completion.Active = _completion.Visible = false; ShowInfo(); }
            if (_libraryTask != CodeLanguage.Libraries) { _libraryTask = CodeLanguage.Libraries; _libraryReady = false; _version++; _compileAttemptedVersion = -1; _compileAt = DateTime.UtcNow.AddMilliseconds(650); }
            if (!_libraryReady && _libraryTask.IsCompleted) { _libraryReady = true; UpdateCompletion(); ShowInfo(); }
            if (_pending != null && _pending.IsCompleted)
            {
                if (_pending.Status == TaskStatus.RanToCompletion && _pendingVersion == _version)
                {
                    _analysis = _pending.Result; ApplyHighlightSymbols();

                    UpdateCompletion(); ShowInfo();
                }
                else if (_pending.IsFaulted) _info.Text = "Analysis failed: " + _pending.Exception.GetBaseException().Message;
                _pending = null;
            }
            if (_pending == null && DateTime.UtcNow >= _analyzeAt && (_analysis == null || _analysis.Source != _code.Text))
            { string source = _code.Text; _pendingVersion = _version; _pending = EditorBackgroundWork.Run(() => CodeLanguage.Analyze(source), _analysisLifetime.Token, "analyze " + _path); }
            if (_compileJob != null && _compileJob.IsCompleted)
            {
                if (_compileJobVersion == _version)
                {
                    _compileResult = _compileJob.Status == TaskStatus.RanToCompletion ? _compileJob.Result : new CodeCompileResult { Success = false, Error = _compileJob.Exception?.GetBaseException().Message ?? "Compilation failed." };
                    _compileResultVersion = _compileJobVersion;
                    ApplyHighlightSymbols();
                    UpdateCompletion();
                }
                _compileJob = null; ShowInfo();
            }
            if (AutoCompileEnabled && _compiler != null && _compileJob == null && _compileAttemptedVersion != _version && DateTime.UtcNow >= _compileAt && _analysis != null && _analysis.Source == _code.Text && !CodeDiagnostic.ParseAll(_analysis.Diagnostics, _path).Any(d => d.Severity == "error"))
            {
                _compileAttemptedVersion = _compileJobVersion = _version;
                _compileJob = _compiler.Start(_code.Text); ShowInfo();
            }

        }
        protected override bool OnClosing(ClosingReason reason)
        {
            if (Dirty)
            {
                var answer = MessageBox.Show("Save changes to " + Path.GetFileName(_path) + "?", "VoidScript", MessageBoxButtons.YesNoCancel);
                if (answer == DialogResult.Cancel || (answer == DialogResult.Yes && !SaveDocument())) return true;
                _discardChanges = answer == DialogResult.No;
            }
            return base.OnClosing(reason);
        }
        public override void OnDestroy()
        {
            if (_destroyed) return;
            _destroyed = true;
            try
            {
            _analysisLifetime.Cancel();
            _analysisLifetime.Dispose();
            _pending = null;
            _compiler?.Dispose(); _compiler = null;
            if (_path != null)
            {
                Windows.Remove(_path);
                try
                {
                    if (Dirty && !_discardChanges) { Directory.CreateDirectory(Path.GetDirectoryName(RecoveryPath)); File.WriteAllText(RecoveryPath, _code.Text); }
                    else if (File.Exists(RecoveryPath)) File.Delete(RecoveryPath);
                }
                catch (Exception e) { Debug.LogWarning("Could not preserve editor recovery: " + e.Message); }
            }
            }
            finally { base.OnDestroy(); }
        }
    }
}





