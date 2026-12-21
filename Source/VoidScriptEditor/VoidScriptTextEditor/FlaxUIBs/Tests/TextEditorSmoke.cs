using System;
using System.IO;
using System.Linq;
using System.Text;
using FlaxEngine.GUI;
using FlaxEngine;

namespace VoidScript.Editor
{
    // Opt-in integration check against real generated C++/C# bindings and editor controls.
    internal static class TextEditorSmoke
    {
        private static string _folder, _path;
        private static VoidScriptCodeWindow _window;
        private static DateTime _deadline, _viewAt;
        private static int _viewStage, _compileStage;
        private static VESourceDocument _settings;
        private static string _validCompileSource, _invalidCompileSource;
        private static string StandardFolder
        {
            get { var plugin = Path.Combine(Globals.ProjectFolder, "Plugins/VoidScript/Content/Standard"); return (Directory.Exists(plugin) ? plugin : Path.Combine(Globals.ProjectFolder, "Content/Standard")).Replace((char)92, '/'); }
        }
        internal static void RunIfRequested()
        {
            _folder = Environment.GetEnvironmentVariable("VOID_SCRIPT_TEXT_TEST"); if (string.IsNullOrEmpty(_folder)) return;
            try
            {
                Directory.CreateDirectory(_folder);
                _settings = new VESourceDocument(); Need(_settings.CreateDefaultProjectSettings(), _settings.GetLastError());
                var settings = new VE_SourceReflect(_settings).GetLibrary("VoidProjectInfo");
                var standard = StandardFolder;
                Need(settings.GetField("SourceFolders").SetInitializer("[u\"" + standard + "\"]"), _settings.GetLastError());
                foreach (var name in new[] {"CppOutputFolder", "VASMOutputFolder", "OutputCasheFolder"}) Need(settings.GetField(name).SetInitializer("u\"" + Path.Combine(_folder, name).Replace('\\', '/') + "\""), _settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder, "CompileTest.VoidProject")), _settings.GetLastError());
                var beforeMissingFolder = VECodeTools.GetProjectSourceFiles();
                Need(settings.GetField("SourceFolders").SetInitializer("[u\"" + standard + "\",u\"" + Path.Combine(_folder, "DoesNotExist").Replace((char)92, '/') + "\"]"), _settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder, "CompileTest.VoidProject")), _settings.GetLastError());
                Need(beforeMissingFolder.SequenceEqual(VECodeTools.GetProjectSourceFiles()), "An absent optional source folder changed source discovery.");
                const string assignOutBool="library BoolAssignRegression { node Repeat(out bool fired) { bool.Assign(fired, false); } }";
                var assignOutBoolResult=VECodeTools.CompileBuffer(assignOutBool,Path.Combine(_folder,"BoolAssign.VoidScript"));
                Need(assignOutBoolResult.Success,"bool.Assign rejected a writable output parameter: "+assignOutBoolResult.Error);
                string examples=Path.Combine(Globals.ProjectFolder,"Content/Examples");
                string screen=Path.Combine(examples,"HL-Tetris-Screen.VoidScript");
                Need(settings.GetField("SourceFolders").SetInitializer("[u\""+standard+"\",u\""+examples.Replace((char)92,'/')+"\"]"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
                var screenResult=VECodeTools.CompileBuffer(File.ReadAllText(screen),screen);
                Need(screenResult.Success,"Tetris screen reference binding failed: "+screenResult.Error);
                Need(settings.GetField("SourceFolders").SetInitializer("[u\""+standard+"\"]"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
                const string directives="namespace Services { struct Data { int Value; } library Ops { asm Read(out int value) { move r0,3;store r0,value;ret; } } } namespace UI { using Services; graph Widget { Data Value; node Read(out int value) { node result=Ops.Read(); int.Assign(value,result.value); } } namespace Layout { struct Cell { int X; } } }";
                var directiveCompile=VECodeTools.CompileBuffer(directives,Path.Combine(_folder,"Namespaces.VoidScript"));Need(directiveCompile.Success,"Namespace/using compilation failed: "+directiveCompile.Error);
                const string usingCompletion="namespace Services { struct Data { int Value; } }\nusing Ser";
                var usingDoc=CodeLanguage.Analyze(usingCompletion);var usingItems=CodeLanguage.Complete(usingDoc,"namespaces",usingCompletion.Length,out var usingStart);
                Need(usingItems.Any(item=>item.Text=="Services"),"Using namespace completion missing. Symbols="+string.Join(";",usingDoc.Symbols.Select(s=>s.Kind+":"+s.QualifiedName+":"+s.NativeInfo))+" Items="+string.Join(";",usingItems.Select(s=>s.Text))+" Suppressed="+CodeLanguage.IsDeclarationName(usingDoc,usingCompletion.Length-3)+" Diagnostics="+string.Join(";",usingDoc.Diagnostics));
                const string directiveMember="namespace Services { struct Data { int Value; } }\nnamespace UI\n{\nusing Services;\ngraph Widget\n{\n Data item;\n node Read()\n {\n item.Va\n }\n}\n}";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(directiveMember),"namespaces",directiveMember.IndexOf("item.Va",StringComparison.Ordinal)+"item.Va".Length,out var nsMemberStart).Any(item=>item.Text=="Value"),"Imported member completion missing in namespace block.");
                const string literalSource="graph LiteralBag<T type> : const {type Value}[count]\n{\n asm Make(in const {type Value}[count]& values){ret;}\n node Copy(in const LiteralBag<type>& source){}\n node Destroy(){}\n}\nlibrary Literals { LiteralBag<int> bag={1,2,3}; const const_int[x,y] table=[[1,2],[3,4]]; }";
                var literalCompile=VECodeTools.CompileBuffer(literalSource,Path.Combine(_folder,"LiteralShapes.VoidScript"));Need(literalCompile.Success,"Literal/template shapes failed: "+literalCompile.Error);
                var literalSymbols=VECodeTools.ParseSymbols(literalSource);Need(literalSymbols.Any(item=>item.Name=="T"&&item.Kind=="template")&&literalSymbols.Any(item=>item.Name=="base"),"Synthetic parameter or literal-base metadata missing.");
                const string baseCompletion="graph Bag<T type> : const {type Value}[count]\n{\n node Read()\n {\n base[0].Va\n }\n}";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(baseCompletion),"literal",baseCompletion.IndexOf("base[0].Va",StringComparison.Ordinal)+"base[0].Va".Length,out var baseStart).Any(item=>item.Text=="Value"),"Literal base record-member completion missing.");
                const string literalCompletion="graph G\n{\n const_i\n}";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(literalCompletion),"literal",literalCompletion.IndexOf("const_i",StringComparison.Ordinal)+"const_i".Length,out var literalStart).Any(item=>item.Text=="const_int"),"Literal primitive completion missing.");
                const string restrictedTemplate = "interface ISlot { event SetBounds(in float x,in float y,in float width,in float height); } graph TestSlot : ISlot { float X; node Make() {} node Copy(in const TestSlot& source) {} node Destroy() {} node SetBounds(in float x,in float y,in float width,in float height) { float.Assign(X,x); } } namespace UI { graph Component<ISlot T> { T Slot; node Make() {} node Copy(in const Component<T>& source) {} node Destroy() {} node Set(in float x) { Slot.SetBounds(x,0.0f,10.0f,20.0f); } } } namespace UI { blueprint PanelComponent<ISlot T> { Array<Component<T>> Components; } } struct RestrictedBox<ISlot T> { T Stored; } graph TemplateUse { UI.Component<TestSlot> Child; UI.PanelComponent<TestSlot> Panel; RestrictedBox<TestSlot> Box; }";
                var templateCompile=VECodeTools.CompileBuffer(restrictedTemplate,Path.Combine(_folder,"TemplateRestrictions.VoidScript"));
                Need(templateCompile.Success,"Restricted template lowering failed: "+templateCompile.Error);
                var rejectedTemplate=VECodeTools.CompileBuffer(restrictedTemplate.Replace("UI.Component<TestSlot> Child", "UI.Component<int> Child"),Path.Combine(_folder,"TemplateRestrictions.VoidScript"));
                Need(!rejectedTemplate.Success&&rejectedTemplate.Error.Contains("restriction"),"Unrelated type passed the ISlot restriction: "+rejectedTemplate.Error);
                const string interfaceTemplate="interface IValue<Wildcard V> { event Read(out V value); } graph IntValue : IValue<int> { asm Read(out int value) { move r0,1; store r0,value; ret; } } graph Owner<IValue<int> T> { T Field; node Read(out int value) { node result=Field.Read(); int.Assign(value,result.value); } } graph InterfaceTemplateUse { Owner<IntValue> Value; }";
                var interfaceCompile=VECodeTools.CompileBuffer(interfaceTemplate,Path.Combine(_folder,"InterfaceTemplate.VoidScript"));
                Need(interfaceCompile.Success,"Template interface/base lowering failed: "+interfaceCompile.Error);
                const string capturedBlueprint="blueprint BufferMeta<const T[count] Buffer> { ulong Count=count; T item; } graph BlueprintArrayUse { BufferMeta<int[5]> Metadata; }";
                var blueprintCompile=VECodeTools.CompileBuffer(capturedBlueprint,Path.Combine(_folder,"BlueprintArray.VoidScript"));
                Need(blueprintCompile.Success,"Blueprint array captures failed: "+blueprintCompile.Error);
                const string qualifiedBlueprint="namespace UI { interface ISlot { event SetBounds(in float x); } } graph Slot : UI.ISlot { node SetBounds(in float x) {} } blueprint Component<UI.ISlot T> { T Slot; node Set(in float x) { Slot.SetBounds(x); } } graph QualifiedUse { Component<Slot> Item; }";
                var qualifiedCompile=VECodeTools.CompileBuffer(qualifiedBlueprint,Path.Combine(_folder,"QualifiedBlueprint.VoidScript"));
                Need(qualifiedCompile.Success,"Qualified blueprint restriction failed: "+qualifiedCompile.Error);
                const string memberCompletion="namespace UI { interface ISlot { event SetBounds(in float x); } }\ngraph Component<UI.ISlot T>\n{\n T Slot;\n node Make()\n {\n Slot.SetB\n }\n}";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(memberCompletion),"restricted",memberCompletion.IndexOf("Slot.SetB",StringComparison.Ordinal)+"Slot.SetB".Length,out var templateStart).Any(item=>item.Text=="SetBounds"),"Restricted parameter member completion missing.");
                string diagnosticFolder=Path.Combine(_folder,"DiagnosticProject");Directory.CreateDirectory(diagnosticFolder);
                // Separate-file metadata: the interface is a dependency, not text
                // pasted into the component. Suggestions must retain that path.
                const string dependencyContract="namespace UI;\ninterface ISlot\n{\n event SetBounds(in float x,in float y,in float width,in float height);\n event GetBounds(out float x,out float y,out float width,out float height);\n event Layout();\n}\n";
                string dependencyPath=Path.Combine(_folder,"Constraint.ISlot.VoidScript");
                var dependencySymbols=VECodeTools.ParseSymbols(dependencyContract).Select(symbol=>new CodeLanguage.Entry{Symbol=symbol,Path=dependencyPath}).ToArray();
                foreach(string kind in new[]{"graph","blueprint"})
                    foreach(string restriction in new[]{"UI.ISlot","ISlot"})
                    {
                        string component="namespace UI;\n"+kind+" Component<"+restriction+" T>\n{\n T Slot;\n node Make(in float x)\n {\n Slot.\n }\n}\n";
                        var componentAnalysis=CodeLanguage.Analyze(component);
                        var dependencySuggestions=CodeLanguage.Complete(componentAnalysis,Path.Combine(_folder,"Constraint.Component.VoidScript"),component.IndexOf("Slot.",StringComparison.Ordinal)+5,out var constraintStart,dependencySymbols);
                        Need(dependencySuggestions.Any(item=>item.Text=="SetBounds"&&CodeDiagnostic.SameFile(item.Path,dependencyPath))&&dependencySuggestions.Any(item=>item.Text=="GetBounds"&&CodeDiagnostic.SameFile(item.Path,dependencyPath))&&dependencySuggestions.Any(item=>item.Text=="Layout"),"Separate-file interface restriction completion failed for "+kind+"<"+restriction+" T>.");
                    }
                string slotFile=Path.Combine(diagnosticFolder,"ISlot.VoidScript"),componentFile=Path.Combine(diagnosticFolder,"Component.VoidScript"),panelFile=Path.Combine(diagnosticFolder,"PanelComponent.VoidScript");
                const string slotSource="namespace UI {\ninterface ISlot {} }\n";
                const string componentSource="namespace Wrong {\nblueprint Component<UI.ISlot T> { T Slot; } }\n";
                const string panelSource="namespace UI {\nblueprint PanelComponent<UI.ISlot T>\n{\n Array<UI.Component<T>[]> Components;\n} }\n";
                File.WriteAllText(slotFile,slotSource);File.WriteAllText(componentFile,componentSource);File.WriteAllText(panelFile,panelSource);
                Need(settings.GetField("SourceFolders").SetInitializer("[u\""+standard+"\",u\""+diagnosticFolder.Replace('\\','/')+"\"]"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
                var namespaceFailure=VECodeTools.CompileBuffer(slotSource,slotFile);
                Need(!namespaceFailure.Success&&namespaceFailure.Error.Contains("PanelComponent.VoidScript(4,")&&namespaceFailure.Error.Contains("Wrong.Component"),"Namespace error lost dependency location or correction hint: "+namespaceFailure.Error);
                Need(!namespaceFailure.Error.Contains(slotFile+": error"),"A dependent type error was blamed on ISlot: "+namespaceFailure.Error);
                File.WriteAllText(componentFile,componentSource.Replace("namespace Wrong","namespace UI"));
                var blueprintValueFailure=VECodeTools.CompileBuffer(slotSource,slotFile);
                Need(!blueprintValueFailure.Success&&blueprintValueFailure.Error.Contains("PanelComponent.VoidScript(4,")&&blueprintValueFailure.Error.Contains("cannot be stored as array elements"),"Blueprint array error was unclear/unlocated: "+blueprintValueFailure.Error);
                File.WriteAllText(componentFile,componentSource.Replace("namespace Wrong","namespace UI").Replace("blueprint Component","graph Component"));
                var fixedTypes=VECodeTools.CompileBuffer(slotSource,slotFile);Need(fixedTypes.Success,"Corrected component type failed: "+fixedTypes.Error);
                File.WriteAllText(panelFile,panelSource.Replace("Component<T>[]","Component<T>"));
                var implicitArray=VECodeTools.CompileBuffer(slotSource,slotFile);Need(implicitArray.Success,"Graph element Array<Component<T>> failed: "+implicitArray.Error);
                Need(settings.GetField("SourceFolders").SetInitializer("[u\""+standard+"\"]"),_settings.GetLastError());
                Need(_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
                const string source = "library Calc : global\n{\n asm Add(in int a, in int b, out int value) pure\n { load r0, a; load r1, b; add r2, r0, r1; store r2, value; ret; }\n}\ngraph Test\n{\n int counter;\n node Tick(in int amount)\n {\n node sum = Calc.Add(counter, amount);\n sum.va;\n }\n}\n";
                var analysis = CodeLanguage.Analyze(source);
                Need(analysis.Symbols.Any(s => s.QualifiedName == "Test.counter" && s.Type == "int"), "Field metadata missing.");
                Need(analysis.Symbols.Any(s => s.QualifiedName == "Calc.Add" && s.Signature.Contains("out int value")), "Signature metadata missing.");
                int caret = source.IndexOf("sum.va", StringComparison.Ordinal) + "sum.va".Length;
                var suggestions = CodeLanguage.Complete(analysis, "test", caret, out var start);
                Need(suggestions.Any(s => s.Text == "value"), "Instance output completion missing.");
                Need(source.Substring(start, caret-start) == "va", "Completion replacement range wrong.");
                string commented = "// Calc.Ad";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(commented), "test", commented.Length, out start).Count == 0, "Completion leaked into a comment.");
                string scoped = source.Replace("sum.va;", "{ node hidden = Calc.Add(counter, amount); }\n hid");
                int hiddenCaret = scoped.IndexOf("\n hid", StringComparison.Ordinal)+5;
                Need(!CodeLanguage.Complete(CodeLanguage.Analyze(scoped), "test", hiddenCaret, out start).Any(s => s.Text == "hidden"), "Block alias leaked outside scope.");
                _path = Path.Combine(_folder, "EditorTest.VoidScript");
                File.WriteAllBytes(_path, new byte[] {239,187,191}.Concat(Encoding.UTF8.GetBytes(source.Replace("\n", "\r\n"))).ToArray());
                _window = VoidScriptCodeWindow.Open(_path);
                Need(ReferenceEquals(_window, VoidScriptCodeWindow.Open(_path)), "Opening the file created a duplicate window.");
                _window.Code.GoTo(caret); _window.RequestCompletion();
                _deadline = DateTime.UtcNow.AddSeconds(60);
                FlaxEditor.Editor.Instance.EditorUpdate += Update;
            }
            catch (Exception e) { Finish(e.ToString()); }
        }
        private static void Update()
        {
            try
            {
                Need(DateTime.UtcNow < _deadline, "Editor analysis timed out.");
                if (_viewStage != 0) { CheckView(); return; }
                if (_compileStage != 0) { CheckCompile(); return; }
                if (_window.Analysis?.Source != _window.Code.Text || !CodeLanguage.Libraries.IsCompleted) return;
                Need(CodeLanguage.Libraries.Status == System.Threading.Tasks.TaskStatus.RanToCompletion, "Library indexing failed.");
                var native = CodeLanguage.Libraries.Result;
                Need(!native.Any(e => e.Symbol.Kind == "diagnostic"), "Native reflection projection failed.");
                Need(native.Any(e => e.Symbol.QualifiedName == "FlaxEngine.Rectangle" && (e.Symbol.NativeInfo ?? "").Contains("size 16 bytes")), "VE_Reflect native size metadata missing.");
                                                string imported = "using FlaxEngine; graph Imported { node Test() { Rect; } }";
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(imported), "imported", imported.IndexOf("Rect;", StringComparison.Ordinal) + 4, out var importStart).Any(e => e.Text == "Rectangle"), "Using import completion missing.");
                Need(CodeLanguage.Analyze("blueprint Widget<Wildcard T> { T data; }").Symbols.Any(s => s.Name == "T" && s.Kind == "template"), "Template parameter completion metadata missing.");
                string assembly = "library A { asm Test() { move r0, 0; ret; } }";
                int assemblyCaret = assembly.IndexOf("move", StringComparison.Ordinal) + 2;
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(assembly), "asm", assemblyCaret, out var assemblyStart).Any(e => e.Text == "move"), "VASM mnemonic completion missing.");
                string high = "library A { node Test() { re; } }";
                var highItems = CodeLanguage.Complete(CodeLanguage.Analyze(high), "high", high.IndexOf("re;", StringComparison.Ordinal) + 2, out var highStart);
                Need(highItems.Any(e => e.Text == "return") && !highItems.Any(e => e.Text == "ret"), "VASM mnemonic leaked into high-level completion.");
                string inherited = "graph MyPanel : FlaxEngine.EditorWindow\n{\n node Test()\n {\n this.BindD\n }\n}\n";
                int memberCaret = inherited.IndexOf("this.BindD", StringComparison.Ordinal) + "this.BindD".Length;
                Need(CodeLanguage.Complete(CodeLanguage.Analyze(inherited), "inherited", memberCaret, out var memberStart).Any(e => e.Text == "BindDraw"), "Inherited native blueprint member missing.");
                int caret = _window.Code.Text.IndexOf("sum.va", StringComparison.Ordinal)+"sum.va".Length;
                _window.Code.GoTo(caret); _window.RequestCompletion();
                Need(_window.AcceptCompletion(), "Completion did not insert: " + _window.SuggestionDebug);
                Need(_window.Code.Text.Contains("sum.value"), "Completion insertion damaged unrelated text.");
                _window.Code.UndoEdit(); Need(_window.Code.Text.Contains("sum.va;"), "Undo failed.");
                _window.Code.UndoEdit(true); Need(_window.Code.Text.Contains("sum.value"), "Redo failed.");
                _window.Code.UndoEdit();
                string beforeIndent = _window.Code.Text;
                int blockStart = beforeIndent.IndexOf("node sum", StringComparison.Ordinal), blockEnd = beforeIndent.IndexOf("sum.va;", StringComparison.Ordinal) + "sum.va;".Length;
                _window.Code.SelectionRange = new TextRange(blockStart, blockEnd); _window.Code.IndentSelection(false);
                Need(_window.Code.Text.Contains("\t node sum") && _window.Code.Text.Contains("\t sum.va;"), "Multiline indent changed selected content.");
                string indented = _window.Code.Text; _window.Code.IndentSelection(true); Need(_window.Code.Text == beforeIndent, "Unindent failed.");
                _window.Code.UndoEdit(); Need(_window.Code.Text == indented, "Unindent undo failed.");
                _window.Code.UndoEdit(); Need(_window.Code.Text == beforeIndent, "Indent undo failed.");
                _window.Code.GoTo(_window.Code.TextLength); _window.Code.OnKeyDown(KeyboardKeys.Return);
                Need(_window.Code.Text == beforeIndent + "\n", "Enter failed.");
                _window.Code.OnKeyDown(KeyboardKeys.Backspace); Need(_window.Code.Text == beforeIndent, "Backspace failed.");
                _window.Code.GoTo(_window.Code.TextLength); _window.Code.Insert("// saved from the C# editor\n");
                Need(_window.SaveDocument(), "Save failed.");
                var bytes=File.ReadAllBytes(_path); Need(bytes[0]==239&&bytes[1]==187&&bytes[2]==191, "UTF-8 BOM changed.");
                var saved=File.ReadAllText(_path);Need(saved.Contains("\r\n")&&!saved.Replace("\r\n", "").Contains('\n'), "Line endings changed.");
                string recoveryFile = Path.Combine(_folder, "RecoveryCheck.VoidScript");
                const string recoveryOriginal = "library RecoveryCheck {}";
                const string recoveryUnsaved = "library RecoveryCheck { int unsaved = 42; }";
                File.WriteAllText(recoveryFile, recoveryOriginal);
                var recoveryWindow = VoidScriptCodeWindow.Open(recoveryFile);
                recoveryWindow.Code.SetText(recoveryUnsaved); recoveryWindow.Dispose();
                // Recovery is the preferred buffer even when an external write is newer.
                File.SetLastWriteTimeUtc(recoveryFile, DateTime.UtcNow.AddMinutes(1));
                recoveryWindow = VoidScriptCodeWindow.Open(recoveryFile);
                Need(recoveryWindow.Code.Text == recoveryUnsaved && File.ReadAllText(recoveryFile) == recoveryOriginal, "Unsaved source did not automatically restore without saving over the file.");
                recoveryWindow.Code.LoadText(recoveryOriginal); recoveryWindow.Dispose();
                _window.Code.Focus();
                _window.Code.LoadText(""); _window.Code.GoTo(0);
                foreach (char typed in "blue") _window.Code.OnCharInput(typed);
                Need(_window.CompletionVisible && _window.HasSuggestion("blueprint"), "Typing blue did not immediately show blueprint before analysis.");
                var popup = _window.CompletionBounds;
                var caretPoint = _window.Code.GetCharPosition(_window.Code.Caret, out var popupLineHeight) - _window.Code.ViewOffset + _window.Code.Location;
                Need(Math.Abs(popup.X-caretPoint.X) < 2 && Math.Abs(popup.Y-caretPoint.Y-popupLineHeight) < 2, "Completion popup was not anchored below the caret.");
                _window.Code.OnKeyDown(KeyboardKeys.Tab);
                Need(_window.Code.Text == "blueprint" && !_window.CompletionVisible, "Tab did not accept the immediate suggestion.");
                _window.Code.UndoEdit(); Need(_window.Code.Text == "blue", "Completion did not undo as one edit.");
                _window.RequestCompletion();
                _window.Code.OnKeyDown(KeyboardKeys.Return);
                Need(_window.Code.Text == "blueprint" && !_window.CompletionVisible, "Enter did not accept the selected suggestion without a newline.");
                _window.Code.UndoEdit(); Need(_window.Code.Text == "blue", "Enter completion did not undo as one edit.");
                _window.Code.OnKeyDown(KeyboardKeys.Return);
                Need(_window.Code.Text == "blue\n", "Enter without completion did not insert a newline.");
                _window.Code.LoadText("graph "); _window.Code.GoTo(_window.Code.TextLength);
                _window.Code.OnCharInput('b');
                Need(!_window.CompletionVisible, "Completion opened while typing a graph name.");
                _window.Code.OnKeyDown(KeyboardKeys.Return);
                Need(_window.Code.Text == "graph b\n{\n\t\n}", "Enter did not complete the graph body.");
                _window.Code.UndoEdit(); Need(_window.Code.Text == "graph b", "Body completion did not undo as one edit.");
                _window.Code.LoadText("node Run"); _window.Code.GoTo(_window.Code.TextLength); _window.Code.OnKeyDown(KeyboardKeys.Tab);
                Need(_window.Code.Text == "node Run()\n{\n\t\n}" && _window.Code.Caret == "node Run(".Length, "Node scaffolding or parameter caret is wrong.");
                _window.Code.LoadText("event Draw"); _window.Code.GoTo(_window.Code.TextLength); _window.Code.OnKeyDown(KeyboardKeys.Tab);
                Need(_window.Code.Text == "event Draw();" && _window.Code.Caret == "event Draw(".Length, "Event completion generated a body or misplaced its caret.");
                foreach (string kind in new[] {"graph", "struct", "enum", "interface", "library", "blueprint"})
                {
                    _window.Code.LoadText(kind + " Fresh"); _window.Code.GoTo(_window.Code.TextLength);
                    _window.Code.OnCharInput(' ');
                    Need(_window.Code.Text == kind + " Fresh\n{\n\t\n}", "Typing a space did not auto-fill the container: " + kind);
                    _window.Code.UndoEdit(); Need(_window.Code.Text == kind + " Fresh", "Automatic body insertion did not undo with its triggering character.");
                }
                foreach (string kind in new[] {"node", "asm", "macro", "event"})
                {
                    _window.Code.LoadText(kind + " Run"); _window.Code.GoTo(_window.Code.TextLength);
                    _window.Code.OnCharInput('(');
                    Need(_window.Code.Text == kind + (kind == "event" ? " Run();" : " Run()\n{\n\t\n}") && _window.Code.Caret == (kind + " Run(").Length, "Typing ( did not auto-fill the signature/body: " + kind);
                    _window.Code.UndoEdit(); Need(_window.Code.Text == kind + " Run", "Automatic signature completion did not undo with its triggering character.");
                    _window.Code.OnCharInput(' ');
                    Need(_window.Code.Caret == (kind + " Run(").Length, "Automatic space completion did not move into parameters: " + kind);
                }
                foreach (string declaration in new[] {"interface ", "node ", "int ", "const int[10]& "})
                {
                    _window.Code.LoadText(declaration); _window.Code.GoTo(_window.Code.TextLength);
                    _window.Code.OnCharInput('b');
                    Need(!_window.CompletionVisible, "Completion opened on declaration name: " + declaration);
                }
                _window.Code.LoadText("graph Fresh : "); _window.Code.GoTo(_window.Code.TextLength);
                foreach (char typed in "Wild") _window.Code.OnCharInput(typed);
                Need(_window.CompletionVisible && _window.HasSuggestion("Wildcard"), "Type suggestions after the base separator were suppressed.");
                foreach (string container in new[] {"interface Known {}", "enum Known : int {}", "graph Known {}"})
                {
                    _window.Code.LoadText(container + "\n"); _window.Code.GoTo(_window.Code.TextLength);
                    _window.Code.OnCharInput('i'); _window.Code.OnCharInput('n');
                    Need(_window.CompletionVisible && _window.HasSuggestion("interface"), "Typing in did not suggest interface after " + container + "; text=" + _window.Code.Text + "; items=" + _window.SuggestionDebug);
                }
                _window.Code.LoadText("graph Previous {}\n"); _window.Code.GoTo(_window.Code.TextLength);
                _window.Code.OnCharInput('b');
                Need(_window.CompletionVisible && _window.SuggestionDebug == "blueprint", "File scope offered types/members: " + _window.SuggestionDebug);
                _window.Code.LoadText("graph UIPanel\n{\n \n}");
                _window.Code.GoTo(_window.Code.Text.IndexOf(" \n",StringComparison.Ordinal)+1); _window.Code.OnCharInput('b');
                Need(_window.SuggestionCount("bool")==1 && _window.SuggestionCount("byte")==1, "Primitive types duplicated in member completion: "+_window.SuggestionDebug);
                Need(!_window.HasSuggestion("base")&&!_window.HasSuggestion("Branch"), "Executable expressions/functions leaked into member declarations: "+_window.SuggestionDebug);
                _window.Code.LoadText("graph AccessTest {  }"); _window.Code.GoTo(_window.Code.Text.IndexOf("  }",StringComparison.Ordinal)+1);
                foreach(char typed in "pub")_window.Code.OnCharInput(typed);
                Need(_window.HasSuggestion("public:")&&!_window.HasSuggestion("public"),"Completion offered an inline public modifier instead of a section.");
                _window.Code.OnKeyDown(KeyboardKeys.Tab);
                Need(_window.Code.Text.Contains("public:")&&CodeLanguage.Analyze(_window.Code.Text).Diagnostics.Length==0,"Completing an access section generated invalid syntax.");
                var inlinePublic=CodeLanguage.Analyze("public enum Visibility : byte { Visible=0 }");
                Need(inlinePublic.Diagnostics.Any(message=>message.Contains("sections, not declaration prefixes")),"Inline public enum was accepted.");
                Need(CodeLanguage.Analyze("enum Visibility : byte { Visible=0 }").Diagnostics.Length==0,"Removing public did not leave a valid enum declaration.");
                var csharpBody=CodeLanguage.Analyze("blueprint Component<T> { node Make(in float x) { m_rect.X = x; m_LastRect = m_rect; } }");
                Need(csharpBody.Diagnostics.Any(message=>message.Contains("Assignment statements are not supported")),"C# assignments in an unused blueprint were silently accepted.");
                var incomplete = CodeLanguage.Analyze("graph UIPanel\n{\n bo\n}");
                Need(incomplete.Diagnostics.Length>0, "Unfinished graph member bo was silently accepted.");
                var incompletePoint=CodeDiagnostic.Parse(incomplete.Diagnostics[0],_path);
                Need(incompletePoint.HasLocation&&incompletePoint.Line==3,"Incomplete graph member diagnostic has the wrong location: "+incomplete.Diagnostics[0]);
                _window.Code.LoadText("library Typing { node Test() {  } }");
                _window.Code.GoTo(_window.Code.Text.IndexOf("  }", StringComparison.Ordinal) + 1);
                _window.Code.OnCharInput('i'); _compileStage = 30;
            }
            catch(Exception e) { Finish(e.ToString()); }
        }
        private static void BeginCompile()
        {
            _validCompileSource = "library AutoCompileTest : global\n{\n asm main(out int errorcode) { trap; }\n asm Value(out int value) pure { move r0, 7; store r0, value; ret; }\n}\n";
            _invalidCompileSource = _validCompileSource + "library Broken { node Fail() { Missing.Node(); } }\n";
            _window.Code.LoadText(_validCompileSource); _compileStage = 1;
        }
        private static void CheckCompile()
        {
            if (_compileStage == 30)
            {
                if (_window.Analysis?.Source != _window.Code.Text) return;
                Need(_window.CompletionVisible && _window.HasSuggestion("int"), "Typing i did not automatically show int completion.");
                Need(_window.HasSuggestionSource("int", "Standard.VoidScript:"), "Completion source filename and line were missing.");
                _window.Code.LoadText("graph Navigation\n{\n int count;\n node Tick() { int.Assign(count, 1); }\n}"); _compileStage = 31; return;
            }
            if (_compileStage == 31)
            {
                if (_window.Analysis?.Source != _window.Code.Text) return;
                int reference = _window.Code.Text.LastIndexOf("count", StringComparison.Ordinal);
                var point = _window.Code.GetCharPosition(reference+2, out var lineHeight) - _window.Code.ViewOffset + new Float2(0,lineHeight*0.5f);
                Need(_window.Code.TryNavigateDeclaration(point,true), "Ctrl+click did not resolve a field reference.");
                Need(_window.Code.Caret==_window.Code.Text.IndexOf("count",StringComparison.Ordinal), "Ctrl+click did not position the caret on its declaration.");
                BeginCompile(); return;
            }
            if (_compileStage == 20)
            {
                if (DateTime.UtcNow < _viewAt) return;
                Need(_window.Code.LastUnderlinedRanges > 0, "Compiler error was not underlined in the visible source.");
                _window.Code.LoadText(_validCompileSource.Replace(", 7;", ", 9;"));
                Need(_window.Errors.Items.Count == 0 && string.IsNullOrEmpty(_window.Code.TooltipText), "Stale diagnostics survived an edit.");
                _compileStage = 3; return;
            }
            if (_compileStage == 4)
            {
                if (!_window.IsCompiling) return;
                _window.Code.LoadText(_validCompileSource); Need(_window.Compilation == null, "A previous compile result remained current after an edit."); _compileStage = 5; return;
            }
            var result = _window.Compilation; if (result == null) return;
            if (_compileStage == 1)
            {
                Need(result.Success, "Valid unsaved buffer did not auto compile: " + result.Error);
                Need(result.Assembly.Contains("trap;") && result.Assembly.Contains("AutoCompileTest"), "Compiler output was not generated from the unsaved buffer.");
                Need(!File.ReadAllText(_path).Contains("AutoCompileTest"), "Auto compile changed the source file on disk.");
                _window.Code.LoadText(_invalidCompileSource); _compileStage = 2; return;
            }
            if (_compileStage == 2)
            {
                Need(!result.Success && result.Error.Contains("Missing"), "Semantic compiler diagnostics were not reported: " + result.Error);
                var diagnostic = CodeDiagnostic.Parse(result.Error, _path); int badOffset = _invalidCompileSource.IndexOf("Missing.Node", StringComparison.Ordinal);
                Need(diagnostic.HasLocation && CodeDiagnostic.SameFile(diagnostic.File, _path) && diagnostic.Offset(_invalidCompileSource) == badOffset, "Compiler source location is wrong: " + result.Error + "; expected offset " + badOffset);
                Need(_window.Errors.Items.Any(d => d.HasLocation && d.Message.Contains("Missing")), "Located compiler error missing from bottom panel.");
                _window.Code.GoTo(0); var panelPoint = _window.Errors.PointToWindow(new Float2(10, 25));
                Need(_window.RootWindow.OnMouseDown(panelPoint, MouseButton.Left), "Error row did not consume the click."); _window.RootWindow.OnMouseUp(panelPoint, MouseButton.Left);
                Need(_window.Code.Caret == badOffset, "Clicking the error did not move the caret to the compiler location.");
                var hover = _window.Code.GetCharPosition(badOffset, out var lineHeight) - _window.Code.ViewOffset + new Float2(_window.Code.CellWidth * 0.4f, lineHeight * 0.5f);
                _window.Code.OnMouseMove(hover); Need((_window.Code.TooltipText ?? "").Contains("Missing"), "Error hover did not show its diagnostic.");
                _compileStage = 20; _viewAt = DateTime.UtcNow.AddMilliseconds(150); return;
            }
            if (_compileStage == 3)
            {
                Need(result.Success && result.Assembly.Contains(", 9;"), "Auto compilation did not recover after the error: " + result.Error);
                _window.Code.LoadText(_invalidCompileSource); _compileStage = 4; return;
            }
            Need(result.Success && result.Assembly.Contains(", 7;"), "An obsolete compile result replaced the newest source: " + result.Error);
            foreach (var name in new[] {"CppOutputFolder", "VASMOutputFolder", "OutputCasheFolder"}) Need(!Directory.Exists(Path.Combine(_folder, name)), "Editor validation wrote compiler output files.");
            _window.AutoCompileEnabled = false;
            const string invalidAsm = "library BadAsm\n{\n asm Test()\n {\n  load r1, 0;\n  ret;\n }\n}\n";
            var asmResult = VECodeTools.CompileBuffer(invalidAsm, _path);
            var asmDiagnostic = CodeDiagnostic.Parse(asmResult.Error, _path);
            Need(!asmResult.Success && asmDiagnostic.HasLocation && asmDiagnostic.Offset(invalidAsm) == invalidAsm.IndexOf("0;", StringComparison.Ordinal), "ASM operand location is wrong: " + asmResult.Error);
            const string unicode = "library Unicode { node Test() { /*🚀*/ MissingUnicode.Node(); } }";
            var unicodeResult = VECodeTools.CompileBuffer(unicode, _path);
            var unicodeDiagnostic = CodeDiagnostic.Parse(unicodeResult.Error, _path);
            Need(!unicodeResult.Success && unicodeDiagnostic.HasLocation && unicodeDiagnostic.Offset(unicode) == unicode.IndexOf("MissingUnicode", StringComparison.Ordinal), "UTF-16 diagnostic column is wrong: " + unicodeResult.Error);

            const string unknownVector="blueprint Component<T>\n{\n node Make(in Vector2 size) {}\n}";
            var unknownVectorResult=VECodeTools.CompileBuffer(unknownVector,_path);
            var unknownVectorPoint=CodeDiagnostic.Parse(unknownVectorResult.Error,_path);
            Need(!unknownVectorResult.Success&&unknownVectorPoint.HasLocation&&unknownVectorPoint.Offset(unknownVector)==unknownVector.IndexOf("Vector2",StringComparison.Ordinal),"Unknown type in unused blueprint lacked its source position: "+unknownVectorResult.Error);
            const string unknownRect="blueprint Component<T>\n{\n node Make(in float x) { float.Assign(m_rect.X,x); }\n}";
            var unknownRectResult=VECodeTools.CompileBuffer(unknownRect,_path);
            var unknownRectPoint=CodeDiagnostic.Parse(unknownRectResult.Error,_path);
            Need(!unknownRectResult.Success&&unknownRectPoint.HasLocation&&unknownRectPoint.Offset(unknownRect)==unknownRect.IndexOf("m_rect",StringComparison.Ordinal),"Undefined field in unused blueprint lacked its source position: "+unknownRectResult.Error);
            string dependency = Path.Combine(_folder, "Dependency.VoidScript");
            const string dependencyText = "library Dependency\n{\n node Broken()\n {\n  MissingDependency.Node();\n }\n}\n";
            File.WriteAllText(dependency, dependencyText);
            var info = new VE_SourceReflect(_settings).GetLibrary("VoidProjectInfo");
            string standard = StandardFolder;
            Need(info.GetField("SourceFolders").SetInitializer("[u\"" + standard + "\",u\"" + _folder.Replace((char)92, '/') + "\"]"), _settings.GetLastError());
            Need(_settings.ActivateProjectSettings(Path.Combine(_folder, "CompileTest.VoidProject")), _settings.GetLastError());
            var dependencyResult = VECodeTools.CompileBuffer(_validCompileSource, _path);
            var dependencyDiagnostic = CodeDiagnostic.Parse(dependencyResult.Error, _path);
            Need(!dependencyResult.Success && CodeDiagnostic.SameFile(dependencyDiagnostic.File, dependency) && dependencyDiagnostic.Offset(dependencyText) == dependencyText.IndexOf("MissingDependency", StringComparison.Ordinal), "Dependency file location is wrong: " + dependencyResult.Error);
            var opened = _window.NavigateDiagnostic(dependencyDiagnostic);
            Need(opened != null && opened != _window && opened.Code.Caret == dependencyDiagnostic.Offset(dependencyText), "Dependency navigation did not open its source at the diagnostic.");
            opened.Dispose();File.Delete(dependency);
            const string syntaxDependencyText="graph UIPanel\n{\n byte\n}\n";
            File.WriteAllText(dependency,syntaxDependencyText);
            string selectedStandard=Path.Combine(standard,"Standard.VoidScript");
            var standardResult=VECodeTools.CompileBuffer(File.ReadAllText(selectedStandard),selectedStandard);
            var syntaxDiagnostic=CodeDiagnostic.Parse(standardResult.Error,selectedStandard);
            Need(!standardResult.Success&&CodeDiagnostic.SameFile(syntaxDiagnostic.File,dependency)&&syntaxDiagnostic.Line==3&&syntaxDiagnostic.Column==2,"Dependency parse error pointed into Standard: "+standardResult.Error);
            Need(syntaxDiagnostic.Message=="Expected a field declaration ending in ';'.","Parser error was wrapped twice: "+syntaxDiagnostic.Display);
            opened=_window.NavigateDiagnostic(syntaxDiagnostic);
            Need(opened!=null&&opened.Code.Caret==syntaxDependencyText.IndexOf("byte",StringComparison.Ordinal),"Dependency syntax error navigation used the wrong file/position.");
            opened.Dispose();
            var importedSyntax=VECodeTools.CompileBuffer("#include \"Dependency.VoidScript\"\nlibrary ImportedSyntax {}",_path);
            var importedSyntaxDiagnostic=CodeDiagnostic.Parse(importedSyntax.Error,_path);
            Need(!importedSyntax.Success&&CodeDiagnostic.SameFile(importedSyntaxDiagnostic.File,dependency)&&importedSyntaxDiagnostic.Line==3&&importedSyntaxDiagnostic.Column==2,"Included parse error lost its source file: "+importedSyntax.Error);
            File.Delete(dependency);
            File.WriteAllText(dependency, "");
            var emptyDependency = VECodeTools.CompileBuffer(_validCompileSource, _path);
            Need(emptyDependency.Success, "Empty project source crashed or failed compilation: " + emptyDependency.Error);
            File.Delete(dependency);
            string firstEntry = Path.Combine(_folder, "EntryOne.VoidScript"), secondEntry = Path.Combine(_folder, "EntryTwo.VoidScript");
            const string firstEntryText = "// entry one\n[ProgramEnttry]\nlibrary FirstProgram : global { node main(out int errorcode) {} }";
            const string secondEntryText = "// entry two\n[ProgramEnttry]\nlibrary SecondProgram : global { node main(out int errorcode) {} }";
            File.WriteAllText(firstEntry, firstEntryText); File.WriteAllText(secondEntry, secondEntryText);
            var entryResult=VECodeTools.CompileBuffer("library UnrelatedEditor { node Test() {} }",_path);
            var entryDiagnostic=CodeDiagnostic.Parse(entryResult.Error,_path);
            Need(!entryResult.Success&&CodeDiagnostic.SameFile(entryDiagnostic.File,firstEntry)&&entryDiagnostic.Offset(firstEntryText)==firstEntryText.IndexOf("ProgramEnttry",StringComparison.Ordinal),"Forbidden library entry has the wrong location: "+entryResult.Error);
            Need(entryResult.Error.Contains("Flax library")&&entryResult.Error.Contains("FirstProgram.main"),"Host entry diagnostic did not explain how to invoke the library: "+entryResult.Error);
            Need(info.GetField("Info").SetInitializer("1"),_settings.GetLastError());
            Need(!_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),"Flax accepted an executable project: "+_settings.Generate());
            Need(info.GetField("Info").SetInitializer("0")&&_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
            string includedFile=Path.Combine(_folder,"Included.VoidScript");
            File.WriteAllText(includedFile,"library Included { asm Value(out int value) pure { move r0, 3; store r0, value; ret; } }");
            var imported=VECodeTools.CompileBuffer("#include \"Included.VoidScript\"\nlibrary Imports { node Test() { node value = Included.Value(); } }",_path);
            Need(imported.Success,"Explicit file import failed or pulled unrelated entry programs: "+imported.Error);
            var missingImport=VECodeTools.CompileBuffer("#include \"Missing.VoidScript\"\nlibrary Imports {}",_path);
            var missingDiagnostic=CodeDiagnostic.Parse(missingImport.Error,_path);
            Need(!missingImport.Success&&missingDiagnostic.HasLocation&&missingDiagnostic.Line==1&&missingDiagnostic.Message.Contains("Missing.VoidScript"),"Missing include has no actionable location: "+missingImport.Error);
            File.Delete(includedFile);
            File.Delete(firstEntry); File.Delete(secondEntry);
            Need(info.GetField("SourceFolders").SetInitializer("[u\"" + standard + "\"]"), _settings.GetLastError());
            Need(_settings.ActivateProjectSettings(Path.Combine(_folder, "CompileTest.VoidProject")), _settings.GetLastError());
            string manualPath=Path.Combine(_folder,"Manual.VoidScript"),helperPath=Path.Combine(_folder,"ManualHelpers.VoidScript");
            File.WriteAllText(helperPath,"library ManualHelpers {}");
            File.WriteAllText(manualPath,"#include \"ManualHelpers.VoidScript\"\nlibrary Manual { int count=1; asm Foo(){load r0,count;add r1,r0,1;store r1,count;ret;} asm main(out int errorcode){load r0,count;store r0,errorcode;ret;} asm WithArgument(in int value){ret;} }");
            Need(info.GetField("PreferedCppCompile").SetInitializer("false")&&_settings.ActivateProjectSettings(Path.Combine(_folder,"CompileTest.VoidProject")),_settings.GetLastError());
            var libraryScript=new VEInterpreter {SourcePath=manualPath};
            try
            {
                Need(libraryScript.Reload()&&!libraryScript.HasExitCode,"Library load executed an entry: "+libraryScript.LastError);
                var functions=libraryScript.GetExecutableFunctions();
                Need(functions.Contains("Manual.Foo")&&!functions.Contains("Manual.WithArgument"),"Library function picker lists the wrong signatures.");
                Need(libraryScript.Execute("Manual.Foo")&&libraryScript.Execute("Manual.main")&&libraryScript.ExitCode==2,"Explicit library node/asm invocation failed: "+libraryScript.LastError);
            }
            finally {libraryScript.OnDisable();FlaxEngine.Object.Destroy(libraryScript);}
            File.Delete(manualPath);File.Delete(helperPath);
            _window.Show(); _window.Focus(); _compileStage = 0; BeginView();
        }
        private static void BeginView()
        {
            var compilerInfo = CompilerTargetInfo.Query();
            Need(compilerInfo.Platform == "Windows" && compilerInfo.Architecture == "x64" && compilerInfo.Target.Length > 0 && File.Exists(compilerInfo.BuildToolPath), "Flax build target information is incomplete.");
            Need(compilerInfo.EngineFramework == "net10.0" && compilerInfo.ScriptFramework.Contains("v10.0") && compilerInfo.Runtime.Contains("10.0") && compilerInfo.SdkPolicy.StartsWith("10"), "Compiler/runtime targets disagree: " + compilerInfo.Display);
            string dropPath=Path.Combine(Globals.ProjectFolder,"Content/Standard/Standard.VoidScript");
            var dropItem=FlaxEditor.Editor.Instance.ContentDatabase.Find(dropPath);
            Need(dropItem is VoidScriptItem,"VoidScript Content Browser item was not registered.");
            var picker=new VoidScriptSourcePicker();string dropped=null;picker.Selected=path=>dropped=path;
            var drag=FlaxEditor.GUI.Drag.DragItems.GetDragData(dropItem);var dragPoint=Float2.Zero;
            Need(picker.OnDragEnter(ref dragPoint,drag)==DragDropEffect.Copy&&picker.OnDragDrop(ref dragPoint,drag)==DragDropEffect.Copy&&CodeDiagnostic.SameFile(dropped,dropPath),"Interpreter source picker did not accept a dropped VoidScript file.");
            picker.Dispose();
            var parsedDiagnostic = CodeDiagnostic.Parse("C:\\folder (test)\\File.VoidScript(4,9): error VSA1001: invalid operand", "fallback");
            Need(parsedDiagnostic.File == "C:\\folder (test)\\File.VoidScript" && parsedDiagnostic.Line == 4 && parsedDiagnostic.Column == 9 && parsedDiagnostic.Code == "VSA1001", "Visual Studio diagnostic format was not parsed.");
            const string parserSource = "/*🚀*/ graph ParseError { node Broken( }";
            var parserErrors = VECodeTools.ParseDiagnostics(parserSource);
            Need(parserErrors.Length > 0 && CodeDiagnostic.Parse(parserErrors[0], _path).HasLocation && parserErrors[0].Contains(": error VS0301:"), "Parser did not return a Visual Studio-format location.");
            var model = new CodeDocument(); model.SetText("/* open\ninside */\nevent Changed();");
            Need(model.Lines[1].Runs.Any(r => r.Ink == CodeInk.Comment) && model.Lines[2].Runs.Any(r => r.Ink == CodeInk.Event), "Comment/event highlighting failed.");
            var duplicateLocals = "node Test() { local { int a = 0; } local { int b = 0; } }";
            var localErrors = VECodeTools.ParseDiagnostics(duplicateLocals);
            Need(localErrors.Any(e => e.Contains("Local field scope is already defined")), "Duplicate local field scopes were accepted.");
            var localError = CodeDiagnostic.Parse(localErrors.First(e => e.Contains("Local field scope")), _path);
            Need(localError.Offset(duplicateLocals) == duplicateLocals.LastIndexOf("local", StringComparison.Ordinal), "Duplicate local scope error did not point at the second local.");
            model.SetText("true:\nfalse:\nthen 0:\nthen[1]:\npublic:\nnode Value(in bool a = true);");
            Need(model.Lines.Take(4).All(l => l.Runs.Any(r => r.Ink == CodeInk.Label)), "Callback labels were highlighted as literals/text.");
            Need(model.Lines[4].Runs.Any(r => r.Ink == CodeInk.Keyword) && !model.Lines[4].Runs.Any(r => r.Ink == CodeInk.Label), "Access modifier was colored as a label.");
            Need(model.Lines[5].Runs.Any(r => r.Ink == CodeInk.Number), "Boolean value lost its literal highlighting.");
            model.SetText("enum Tetromino : int { I=0, O=1, T=2 }\nenum TetrisKey : int\n{\n Left=0,\n Right=1\n}\nint plain;");
            Need(model.Lines[0].Runs.Count(r => r.Ink == CodeInk.EnumMember) == 3 && model.Lines[3].Runs.Any(r => r.Ink == CodeInk.EnumMember) && model.Lines[4].Runs.Any(r => r.Ink == CodeInk.EnumMember), "Enum member declarations lost their constant color.");
            Need(!model.Lines[6].Runs.Any(r => r.Ink == CodeInk.EnumMember), "Enum highlighting leaked after its closing brace.");
            model.SetText("global base this"); Need(model.Lines[0].Runs.Count(r => r.Ink == CodeInk.Keyword) == 3, "global/base/this were not highlighted as keywords.");
            model.SetText("const byte compilerLiteral; byte runtimeValue;");
            var bytes = model.Lines[0].Runs.Where(r => model.Lines[0].Text.Substring(r.Start, r.End - r.Start) == "byte").ToArray();
            Need(bytes.Length == 2 && bytes[0].Ink == CodeInk.Keyword && bytes[1].Ink == CodeInk.Type, "const byte and declared byte were highlighted as the same keyword.");
            model.SetText("[attrib]\n[[attrib()]]\n[Namespace.Editor(\"text\", true, 12)]\ngraph Attr {}\nint[Count] array = [1,2]; array[index];");
            Need(model.Lines[0].Runs.Any(r => r.Ink == CodeInk.Attribute) && model.Lines[1].Runs.Any(r => r.Ink == CodeInk.Attribute) && !model.Lines[1].Runs.Any(r => r.Ink == CodeInk.Function), "Attribute names used missing/function colors.");
            Need(model.Lines[2].Runs.Count(r => r.Ink == CodeInk.Attribute) == 2 && model.Lines[2].Runs.Any(r => r.Ink == CodeInk.String) && model.Lines[2].Runs.Any(r => r.Ink == CodeInk.Number), "Attribute arguments lost their own syntax colors.");
            Need(!model.Lines[3].Runs.Any(r => r.Ink == CodeInk.Attribute) && !model.Lines[4].Runs.Any(r => r.Ink == CodeInk.Attribute), "Attribute color leaked into declarations or array indexing.");
            model.SetText("[\n attrib(\n  typeof(Widget), \"x\"\n ),\n second\n]\ngraph Attr {}");
            Need(model.Lines[1].Runs.Any(r => r.Ink == CodeInk.Attribute) && model.Lines[4].Runs.Any(r => r.Ink == CodeInk.Attribute) && !model.Lines[2].Runs.Any(r => r.Ink == CodeInk.Attribute), "Multiline attribute state is incorrect.");
            model.SetText("plain\n attrib(\n  typeof(Widget), \"x\"\n ),\n second\n]\ngraph Attr {}");
            Need(!model.Lines[1].Runs.Any(r => r.Ink == CodeInk.Attribute) && !model.Lines[4].Runs.Any(r => r.Ink == CodeInk.Attribute), "Editing an attribute opener left stale colors.");
            model.SetTypes(new[] {"Widget"}); model.SetText("Widget value; double A;");
            Need(model.Lines[0].Runs.Any(r => model.Lines[0].Text.Substring(r.Start, r.End - r.Start) == "Widget" && r.Ink == CodeInk.Type), "Declared type was not highlighted from metadata.");
            Need(model.Lines[0].Runs.Any(r => model.Lines[0].Text.Substring(r.Start, r.End - r.Start) == "A" && r.Ink == CodeInk.Field), "Uppercase field name was incorrectly highlighted as a type.");
            model.SetText("namespace UI;\ngraph Component<UI.ISlot T>\n{\n T Slot;\n node Make(in float x, out float value)\n {\n  local { float temporary=0.0f; }\n  float.Assign(temporary,x);\n  float.Assign(value,temporary);\n }\n}");
            Need(model.Lines[1].Runs.Any(r=>model.Lines[1].Text.Substring(r.Start,r.End-r.Start)=="T"&&r.Ink==CodeInk.Local),"Container template parameter was not local-colored.");
            Need(model.Lines[3].Runs.Any(r=>model.Lines[3].Text.Substring(r.Start,r.End-r.Start)=="T"&&r.Ink==CodeInk.Local)&&model.Lines[3].Runs.Any(r=>r.Ink==CodeInk.Field),"Field type alias/field colors were not distinct.");
            Need(model.Lines[4].Runs.Any(r=>r.Ink==CodeInk.Input)&&model.Lines[4].Runs.Any(r=>r.Ink==CodeInk.Output),"Input/output declaration colors were missing.");
            Need(model.Lines[7].Runs.Any(r=>r.Ink==CodeInk.Local)&&model.Lines[7].Runs.Any(r=>r.Ink==CodeInk.Input)&&model.Lines[8].Runs.Any(r=>r.Ink==CodeInk.Output),"Scoped local/input/output reference colors were missing.");
            model.SetText("open\ninside */\nevent Changed();"); Need((model.Lines[1].StateIn & 1) == 0, "Multiline comment state stayed stale.");
            model.SetText("first\nsecond\nthird"); model.SetText("first\nchanged\nthird"); Need(model.LexedLines == 1, "Unchanged lines were re-tokenized.");
            model.SetText("\tX"); Need(model.Lines[0].Columns[1] == 4 && model.OffsetAt(0, 4) == 1, "Tab layout/hit mapping failed.");
            var hintCode=_window.Code;
            const string hintProgram="library HintHost { int Target; node Run() { int.Assign(Target,10); } }";
            hintCode.LoadText(hintProgram);int hintValue=hintProgram.IndexOf("10",StringComparison.Ordinal);hintCode.GoTo(hintValue);
            var plainPoint=hintCode.GetCharPosition(hintValue,out var hintHeight);
            _window.RequestCompletion();
            Need(hintCode.ParameterHintCount==2,"Typing inside a call did not show parameter-name hints from the standard source.");
            var hintPoint=hintCode.GetCharPosition(hintValue,out hintHeight);
            Need(hintPoint.X>plainPoint.X&&hintCode.HitTestText(hintPoint)==hintValue,"Inlay labels broke caret/hit-test mapping.");
            Need(hintCode.Text==hintProgram,"Parameter hints were inserted into source text.");
            hintCode.UndoEdit();Need(hintCode.Text==hintProgram,"Showing hints added an undo edit.");
            hintCode.Insert("2");hintCode.UndoEdit();Need(hintCode.Text==hintProgram,"Typing/undo with active hints did not preserve source.");
            hintCode.SetParameterHints(new System.Collections.Generic.List<CodeParameterHint>());
            var code = _window.Code;
            code.LoadText(string.Join("\n", Enumerable.Range(0, 200).Select(n => "line " + n)));
            code.SetScroll(Float2.Zero);
            int location = code.Text.IndexOf("line 100", StringComparison.Ordinal);
            code.GoToLocation(location);
            Need(Math.Abs(code.ViewOffset.Y - 97 * code.LineHeight) < 1, "Offscreen diagnostic target did not land three lines below the top.");
            float previousScroll = code.ViewOffset.Y;
            code.GoToLocation(code.Text.IndexOf("line 101", StringComparison.Ordinal));
            Need(Math.Abs(code.ViewOffset.Y - previousScroll) < 1, "Already visible diagnostic target changed the scroll position.");
            code.GoToLocation(code.Text.IndexOf("line 20", StringComparison.Ordinal));
            Need(Math.Abs(code.ViewOffset.Y - 17 * code.LineHeight) < 1, "Upward diagnostic navigation lost its context.");
            code.IsReadOnly = true; string generatedSource = code.Text;
            code.Insert("changed"); code.OnCharInput('x'); code.OnKeyDown(KeyboardKeys.Return); code.OnKeyDown(KeyboardKeys.Tab);
            Need(code.Text == generatedSource, "Readonly generated source accepted a typing helper edit.");
            code.IsReadOnly = false;
            code.LoadText("ab\ncd\nef"); code.GoTo(1); code.ExtendBox(1, 0); code.ExtendBox(1, 0);
            Need(code.CaretCount == 3, "Box keyboard selection did not create three carets.");
            code.Insert("X"); Need(code.Text == "aXb\ncXd\neXf", "Multicaret typing failed.");
            code.UndoEdit(); Need(code.Text == "ab\ncd\nef" && code.CaretCount == 3, "Multicaret undo did not restore selections.");
            code.UndoEdit(true); Need(code.Text == "aXb\ncXd\neXf", "Multicaret redo failed.");
            code.DeleteMany(true); Need(code.Text == "ab\ncd\nef", "Multicaret Backspace failed.");
            code.SelectBox(0, 0, 2, 1); code.Insert("_"); Need(code.Text == "_b\n_d\n_f", "Box replacement failed.");
            code.LoadText("a\n\nxyz"); code.SelectBox(0, 4, 2, 4); code.Insert("Q"); Need(code.Text == "a   Q\n    Q\nxyz Q", "Virtual-column padding failed.");
            code.LoadText("\tA\n\tB"); code.SelectBox(0, 1, 1, 3); code.Insert("X"); Need(code.Text == " X A\n X B", "Box editing inside tabs did not preserve surrounding columns.");
            code.LoadText("a\nb"); code.SelectBox(0, 4, 1, 6); code.DeleteMany(true); Need(code.Text == "a\nb", "Deleting a virtual selection inserted spaces.");
            code.LoadText("one\ntwo\nthree"); code.GoTo(5); code.MoveSelectedLines(-1); Need(code.Text == "two\none\nthree", "Move line up failed.");
            code.UndoEdit(); Need(code.Text == "one\ntwo\nthree", "Move line undo failed."); code.MoveSelectedLines(1); Need(code.Text == "one\nthree\ntwo", "Move line down failed.");
            model.Syntax = CodeSyntax.Cpp; model.SetText("class X { event x; }; "); Need(model.Lines[0].Runs.Any(r => r.Ink == CodeInk.Keyword) && !model.Lines[0].Runs.Any(r => r.Ink == CodeInk.Event), "C++ highlighting used VoidScript event rules.");
            model.Syntax = CodeSyntax.Assembly; model.SetText("move r0, 0;"); Need(model.Lines[0].Runs[0].Ink == CodeInk.Keyword, "VASM instruction highlighting missing.");
            code.LoadText("\talpha\n    beta\ngamma"); code.SelectBox(0, 5, 2, 5); code.UnindentMany(); Need(code.Text == "alpha\nbeta\ngamma", "Multicaret Shift+Tab removed content instead of indentation.");
            code.UndoEdit(); Need(code.Text == "\talpha\n    beta\ngamma" && code.CaretCount == 3, "Multicaret unindent undo failed.");
            string previousClipboard = Clipboard.Text;
            try
            {
                code.LoadText("ab\ncd\nef"); code.SelectBox(0, 0, 2, 1); Clipboard.Text = "1\n2\n3"; code.Paste(); Need(code.Text == "1b\n2d\n3f", "Per-caret paste failed.");
            }
            finally { Clipboard.Text = previousClipboard; }
            var large = new StringBuilder(); large.Append("event ").Append('x', 200000).Append(";\n");
            for (int n = 0; n < 20000; n++) large.Append("// visible row ").Append(n).Append('\n');
            code.LoadText(large.ToString()); code.SetScroll(new Float2(0, code.LineHeight * 10000));
            _viewStage = 1; _viewAt = DateTime.UtcNow.AddMilliseconds(200);
        }
        private static void CheckView()
        {
            if (DateTime.UtcNow < _viewAt) return;
            var code = _window.Code;
            Need(code.LineCount > 20000, "Large document did not load.");
            Need(code.LastDrawnLines > 0 && code.LastDrawnLines < 150 && code.LastDrawnCharacters < 10000, "Text was not culled to the viewport: " + code.LastDrawnLines + "/" + code.LastDrawnCharacters);
            if (_viewStage == 1)
            {
                Need(code.VerticalBar.DrawCount > 0 && code.HorizontalBar.DrawCount > 0, "Scrollbar children were not drawn: children="+code.ChildrenCount+", visible="+code.VerticalBar.VisibleInHierarchy+", bounds="+code.VerticalBar.Bounds+", code="+code.Size+", clip="+code.ClipChildren+", cull="+code.CullChildren+", Draw owner="+typeof(CodeTextBox).GetMethod("Draw").DeclaringType.FullName);
                float wheelBefore = code.ViewOffset.Y; int wheelEvents = code.WheelEvents;
                var localPoint = new Float2(code.Width * 0.5f, code.Height * 0.5f);
                var windowPoint = code.PointToWindow(localPoint);
                var ray = windowPoint; _window.RootWindow.RayCast(ref ray, out var wheelHit);
                Need(_window.RootWindow.OnMouseWheel(windowPoint, -1), "Root window did not consume wheel input.");
                Need(code.WheelEvents > wheelEvents && code.ViewOffset.Y > wheelBefore, "Wheel input did not route: events="+code.WheelEvents+"/"+wheelEvents+", y="+code.ViewOffset.Y+"/"+wheelBefore+", zoom="+code.Zoom+", hit="+wheelHit?.GetType().FullName+", point="+windowPoint+", roundtrip="+code.PointFromWindow(windowPoint)+", root="+_window.RootWindow.Size);
                float horizontalBefore = code.ViewOffset.X; code.HandleWheel(localPoint, -1, false, true);
                Need(code.ViewOffset.X > horizontalBefore, "Shift+wheel did not scroll horizontally.");
                string sourceBeforeZoom = code.Text; int caretBeforeZoom = code.Caret;
                code.HandleWheel(localPoint, 1, true, false); Need(code.Zoom > 1, "Ctrl+wheel zoom-in failed.");
                code.HandleWheel(localPoint, -1, true, false); Need(Math.Abs(code.Zoom - 1) < 0.001f, "Ctrl+wheel zoom-out failed.");
                float oldHeight = code.LineHeight, rowAtPointer = (localPoint.Y - 4 + code.ViewOffset.Y) / code.LineHeight;
                code.SetZoom(1.5f, localPoint);
                Need(code.LineHeight > oldHeight && Math.Abs((localPoint.Y - 4 + code.ViewOffset.Y) / code.LineHeight - rowAtPointer) < 0.1f, "Zoom did not preserve the position under the pointer.");
                Need(code.Text == sourceBeforeZoom && code.Caret == caretBeforeZoom, "Zoom changed source or selection.");
                code.SetZoom(1, localPoint);
                _window.LayoutControls(260, 240); code.Update(0);
                Need(code.Right <= 260 && code.Bottom <= 240, "Narrow docking placed the editor outside its window.");
                Need(code.VerticalBar.Right <= code.Width && code.HorizontalBar.Bottom <= code.Height && code.VerticalBar.Visible && code.HorizontalBar.Visible, "Narrow layout hid a scrollbar outside the viewport.");
                _window.LayoutControls(); code.Update(0);
                var bar = code.VerticalBar; float thumb = Math.Min(bar.Height, Math.Max(24, bar.Height * bar.ViewSize / bar.ContentSize));
                float top = (bar.Height - thumb) * bar.Value / (bar.ContentSize - bar.ViewSize); var point = new Float2(7, top + thumb * 0.5f);
                float before = code.ViewOffset.Y; bar.OnMouseDown(point, MouseButton.Left); bar.OnMouseMove(point);
                Need(Math.Abs(code.ViewOffset.Y - before) < 2, "Scrollbar jumped when grabbed.");
                point.Y += 12; bar.OnMouseMove(point); bar.OnMouseUp(point, MouseButton.Left); Need(code.ViewOffset.Y > before, "Scrollbar drag did not update immediately.");
                code.SetScroll(new Float2(code.CellWidth * 100000, 0));
                Need(code.HorizontalBar.Value > 0, "Horizontal scrollbar did not track the viewport.");
                _viewStage = 2; _viewAt = DateTime.UtcNow.AddMilliseconds(200); return;
            }
            int lines = code.LastDrawnLines, characters = code.LastDrawnCharacters;
            code.LoadText(File.ReadAllText(_path).Replace("\r\n", "\n"));
            Finish("TEXT_EDITOR_PASS located VS-format compiler errors, red underlines, hover messages, root-routed error clicks/caret navigation, stale diagnostic clearing, unsaved auto compilation, semantic diagnostics/error recovery, stale result rejection, no execution or generated-file writes, global/base/this keywords, root-routed wheel, Shift+wheel, anchored Ctrl+wheel zoom, visible narrow-layout scrollbars, box editing and viewport culling (20000 lines + 200000-column line: drew " + lines + " lines / " + characters + " characters); completion/reflection/save regressions pass");
        }
        internal static void Shutdown() { FlaxEditor.Editor.Instance.EditorUpdate -= Update; }
        private static void Need(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
        private static void Finish(string message)
        {
            FlaxEditor.Editor.Instance.EditorUpdate -= Update;
            if (_window != null) { _window.Dispose(); _window=null; }
            if (_settings != null) { FlaxEngine.Object.Destroy(_settings); _settings = null; } VoidScriptProject.Apply();
            Directory.CreateDirectory(_folder);File.WriteAllText(Path.Combine(_folder,"result.txt"),message);
            Debug.Log(message);Engine.RequestExit(message.StartsWith("TEXT_EDITOR_PASS") ? 0 : 1);
        }
    }
}




