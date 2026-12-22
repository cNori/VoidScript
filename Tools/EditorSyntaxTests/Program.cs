using VoidScript.Editor;
static void Need(bool condition,string message){if(!condition)throw new Exception(message);}
var linked = new LinkDocuments();
linked.Open("a.VoidScript", "graph A {}\r\n");
linked.Changed("graph A { int X; }\n");
Need(linked.TryRead(out var received) && received.Path == "a.VoidScript" && !received.Saved,
    "link changes were not delivered to the matching document");
Need(LinkDocuments.CanApply("graph A {}\n", received.ExpectedSource, received.Source), "link newline normalization");
Need(!LinkDocuments.CanApply("graph A { int Unsaved; }", received.ExpectedSource, received.Source),
    "link update would overwrite an unsaved user edit");
linked.Changed("graph A { int X; int Y; }\n");
Need(linked.TryRead(out var next) && next.ExpectedSource == received.Source, "successive link edits lost their baseline");
linked.Saved(next.Path, next.Source, "old disk contents");
Need(linked.TryRead(out var saved) && saved.Saved && LinkDocuments.CanApply(next.Source, saved.ExpectedSource, saved.Source),
    "saving linked edits failed to recognize the current buffer");
linked.Open(next.Path, "graph A {}\n");
Need(linked.TryRead(out var reopened) && reopened.ExpectedSource == next.Source && !reopened.Saved,
    "reopened linked source did not refresh its prior snapshot");
linked.Open(null, "graph Detached {}");
linked.Changed("graph Detached { int X; }");
Need(!linked.TryRead(out _), "pathless link document changed an unrelated editor");
Console.WriteLine("LINK_DOCUMENTS_PASS ordered updates, saved state and unsaved-edit conflicts");
var transported = CodeSymbolTransport.Decode("[{\"Name\":\"V�ctor\",\"Signature\":\"get(\\\"quoted\\\")\\nline\",\"StartLine\":12,\"EndLine\":15,\"Global\":true}]");
Need(transported.Length==1 && transported[0].Name=="V�ctor" && transported[0].Signature=="get(\"quoted\")\nline" && transported[0].StartLine==12 && transported[0].EndLine==15 && transported[0].Global,"symbol transport lost names, quotes, lines or flags");
Need(CodeSymbolTransport.Decode("[]").Length==0,"empty symbol payload");
Console.WriteLine("SYMBOL_TRANSPORT_PASS native symbol payload decoding without custom-struct array marshalling");
var doc=new CodeDocument();
doc.SetText("[attrib]\n[[attrib()]]\n[Namespace.Editor(\"text\", true, 12)]\ngraph Attr {}\nint[Count] array = [1,2]; array[index];");
Need(doc.Lines[0].Runs.Any(r=>r.Ink==CodeInk.Attribute),"bare attribute");
Need(doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&!doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Function),"nested/callable attribute");
Need(doc.Lines[2].Runs.Count(r=>r.Ink==CodeInk.Attribute)==2&&doc.Lines[2].Runs.Any(r=>r.Ink==CodeInk.String)&&doc.Lines[2].Runs.Any(r=>r.Ink==CodeInk.Number),"attribute arguments");
Need(!doc.Lines[3].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&!doc.Lines[4].Runs.Any(r=>r.Ink==CodeInk.Attribute),"array/declaration leakage");
doc.SetText("[\n attrib(\n typeof(Widget), \"x\"\n ),\n second\n]\ngraph Attr {}");
Need(doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&doc.Lines[4].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&!doc.Lines[2].Runs.Any(r=>r.Ink==CodeInk.Attribute),"multiline attributes");
doc.SetText("plain\n attrib(\n typeof(Widget), \"x\"\n ),\n second\n]\ngraph Attr {}");
Need(!doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&!doc.Lines[4].Runs.Any(r=>r.Ink==CodeInk.Attribute),"incremental opener removal");
doc.SetText("// [Fake()]\nconst char[] text = \"[NotAnAttribute]\";\n[Real]\nnode Foo() {}");
Need(!doc.Lines[0].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&!doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Attribute)&&doc.Lines[2].Runs.Any(r=>r.Ink==CodeInk.Attribute),"comment/string handling");
var errors=CodeDiagnostic.ParseAll(new[]{"a(2,3): error VS0401: failure\nb(4,5): info VS0401: related"},"default");
Need(errors.Count==2&&errors[1].Severity=="info"&&errors[1].Line==4,"related diagnostic navigation");
Console.WriteLine("EDITOR_SYNTAX_PASS attribute names, arguments, multiline/incremental state, arrays/comments/strings and related diagnostics");
foreach (string declaration in new[] {"graph", "struct", "enum", "interface", "library", "blueprint", "node", "asm", "macro", "event"})
{
    foreach (string name in new[] {"", "b", "Fresh"})
    {
        string source = "[Custom] " + declaration + " /* name */ " + name;
        var snapshot = new CodeAnalysis { Source = source, Symbols = Array.Empty<VECodeSymbol>(), Diagnostics = Array.Empty<string>(), Tokens = CodeLanguage.Tokenize(source) };
        Need(CodeLanguage.Complete(snapshot, "test", source.Length, out _).Count == 0, "completion on declaration name: " + source);
    }
}
Console.WriteLine("DECLARATION_COMPLETION_PASS no suggestions while introducing container/function names");
foreach (string type in new[] {"int", "const int", "in float", "out exec", "pointer", "const int[10]&", "Wildcard[{int X, float Y}]", "Array<int>", "UI.Widget&", "T"})
{
    string source = type + " Fresh";
    var snapshot = new CodeAnalysis { Source = source, Symbols = new[] {new VECodeSymbol {Name="Array",Kind="graph"}, new VECodeSymbol {Name="Widget",Kind="interface"}, new VECodeSymbol {Name="T",Kind="template"}}, Tokens = CodeLanguage.Tokenize(source) };
    Need(CodeLanguage.Complete(snapshot,"test",source.Length,out _).Count==0,"completion on typed declaration: "+source);
}
foreach (string source in new[] {"graph Name : Wi", "int.Assign(v, va", "int value = va", "in flo", "const by", "node n = bo", "value.fi"})
{
    int start = source.Length; while(start>0&&CodeLanguage.IsIdentifier(source[start-1]))start--;
    var snapshot = new CodeAnalysis {Source=source,Symbols=Array.Empty<VECodeSymbol>(),Tokens=CodeLanguage.Tokenize(source)};
    Need(!CodeLanguage.IsDeclarationName(snapshot,start),"suppressed reference/type position: "+source);
}
Console.WriteLine("TYPED_DECLARATION_COMPLETION_PASS field/local/parameter/array/template/ref names; references and type positions unaffected");
foreach (string kind in new[] {"graph", "struct", "enum", "interface", "library", "blueprint"})
{
    string source = "\t" + kind + " Fresh";
    Need(DeclarationCompletion.TryBuild(source,source.Length,out var edit),"missing container completion: "+kind);
    string result=source.Substring(0,edit.Start)+edit.Text;
    Need(result==source+"\n\t{\n\t\t\n\t}"&&result[edit.Caret-1]=='\t'&&result[edit.Caret]=='\n',"container body/caret: "+kind);
}
foreach(string kind in new[]{"node","asm","macro","event"})
{
    string source="\t"+kind+" Run";
    Need(DeclarationCompletion.TryBuild(source,source.Length,out var edit),"function completion: "+kind);
    string result=source.Substring(0,edit.Start)+edit.Text;
    Need(result[edit.Caret-1]=='('&&result[edit.Caret]==')',"signature caret: "+kind);
    Need(kind=="event"?result.EndsWith("();")&&!result.Contains('{'):result.Contains("()\n\t{\n\t\t\n\t}"),"function/event body: "+kind);
}
foreach(string source in new[]{"graph ","node N = SomeCall()","graph G {}","node F() {}","event E();","node F(in int a","graph G :"})
    Need(!DeclarationCompletion.TryBuild(source,source.Length,out _),"scaffolded incomplete/existing declaration: "+source);
Need(!DeclarationCompletion.TryBuild("graph G\n{}",7,out _),"duplicated existing body");
Need(DeclarationCompletion.TryBuild("node F(in int a) pure","node F(in int a) pure".Length,out _),"existing signature body");
Console.WriteLine("DECLARATION_BODY_PASS containers, functions, events, signature carets, existing-body protection");
foreach(string source in new[]{
    "library L {node Run(){node instance ",
    "library L {node Run(){Branch(execute,true){true:{node instance ",
    "library L {macro Run(in exec execute,out exec then){execute:{node instance ",
    "library L {asm Run(){node instance "})
    Need(!DeclarationCompletion.TryBuild(source,source.Length,out _),"instance placement received a function body: "+source);
foreach(string source in new[]{"node instance=Call();","graph G {node instance=Call();}","library L {node Run(){node instance=Call();}}"})
{
    int caret=source.IndexOf('=');
    Need(!DeclarationCompletion.TryBuild(source,caret,out _),"completion replaced an initializer at the caret: "+source);
}
foreach(string source in new[]{"graph G {node Run ","library L {node Run ","namespace UI {graph G {node Run ","graph G {node First(){} node Second "})
    Need(DeclarationCompletion.TryBuild(source,source.Length,out _),"real member declaration lost body completion: "+source);
Console.WriteLine("DECLARATION_SCOPE_PASS executable placements untouched; member declarations still scaffold");
foreach (string source in new[] {"interface Known {}\nin", "graph Known {}\nin", "enum Known : int {}\nin", "struct Known : const int {}\nin"})
{
    var snapshot=new CodeAnalysis {Source=source,Symbols=new[]{new VECodeSymbol{Name="Known",Kind="interface"}},Tokens=CodeLanguage.Tokenize(source)};
    Need(!CodeLanguage.IsDeclarationName(snapshot,source.LastIndexOf("in",StringComparison.Ordinal)),"suppressed interface keyword after closed declaration: "+source);
}
Console.WriteLine("FOLLOWING_DECLARATION_PASS interface prefix remains eligible after container bodies");
foreach(var test in new[]{("interface Known {}\nin",false),("library L { asm A(){ mo",true),("library L { asm A(){} node B(){ in",false),("graph G { node B(){ in",false)})
{
    var snapshot=new CodeAnalysis{Source=test.Item1,Symbols=new[]{new VECodeSymbol{QualifiedName="OldAsm",Kind="asm",StartLine=0,EndLine=100}},Tokens=CodeLanguage.Tokenize(test.Item1)};
    Need(CodeLanguage.IsAssemblyContext(snapshot,test.Item1.Length)==test.Item2,"stale assembly completion context: "+test.Item1);
}
Console.WriteLine("COMPLETION_SCOPE_PASS live text decides ASM/high-level context, independent of stale symbols");
foreach(string source in new[]{"b","graph Previous {}\nb","namespace UI; b","// comment\nb"})
{
    var snapshot=new CodeAnalysis{Source=source,Symbols=Array.Empty<VECodeSymbol>(),Tokens=CodeLanguage.Tokenize(source)};
    var items=CodeLanguage.Complete(snapshot,"root",source.Length,out _);
    Need(items.Count==1&&items[0].Text=="blueprint","file scope suggested non-container symbols: "+source);
}
foreach(string source in new[]{"graph Fresh : Wi","graph G { b","graph G { node F(){ b","[Custom(b"})
{
    int start=source.Length;while(start>0&&CodeLanguage.IsIdentifier(source[start-1]))start--;
    var snapshot=new CodeAnalysis{Source=source,Symbols=Array.Empty<VECodeSymbol>(),Tokens=CodeLanguage.Tokenize(source)};
    Need(!CodeLanguage.IsFileDeclarationPosition(snapshot,start),"restricted non-file-declaration context: "+source);
}
Console.WriteLine("FILE_SCOPE_COMPLETION_PASS only container declarations at file level; body/base/attribute scopes unaffected");
foreach(var test in new[]{("graph G { b","graph"),("graph G<Wildcard T> { b","graph"),("interface I { ev","interface"),("struct S { b","struct"),("library L { b","library"),("graph G { node F() {} b","graph"),("graph G { int field = bo",(string)null),("graph G { node F(){ b",(string)null)})
{
    int start=test.Item1.Length;while(start>0&&CodeLanguage.IsIdentifier(test.Item1[start-1]))start--;
    var snapshot=new CodeAnalysis{Source=test.Item1,Symbols=Array.Empty<VECodeSymbol>(),Tokens=CodeLanguage.Tokenize(test.Item1)};
    Need(CodeLanguage.MemberDeclarationContainer(snapshot,start)==test.Item2,"member declaration context: "+test.Item1);
}
Console.WriteLine("MEMBER_SCOPE_PASS field/property declaration scopes separated from initializers and function bodies");
var legacy=CodeDiagnostic.Parse("error VS0301: line 3, column 2: Expected a field declaration ending in ';'.","UIComponent.voidscript");
Need(legacy.File=="UIComponent.voidscript"&&legacy.Line==3&&legacy.Column==2&&legacy.Message=="Expected a field declaration ending in ';'."&&!legacy.Display.Contains("error VS0301: error"),"legacy error was double-wrapped");
var importedLegacy=CodeDiagnostic.Parse("Dependency.VoidScript: error VS0301: line 3, column 2: Invalid field declaration.","Standard.VoidScript");
Need(importedLegacy.File=="Dependency.VoidScript"&&importedLegacy.Line==3&&importedLegacy.Message=="Invalid field declaration.","imported legacy diagnostic used the selected file");
Console.WriteLine("DIAGNOSTIC_FORMAT_PASS one error header; file identity preserved; legacy location text normalized");
var relatedDiagnostics=CodeDiagnostic.ParseAll(new[]{"C:/Project/Game.VoidScript(12,9): error VS0400: Exec output has more than one destination\n 12 | Branch(execute,true)\n    | ^\nC:/Project/Flow.VoidScript(7,5): note VS0400: First connection is here.\n 7 | Branch(execute,false)\n   | ^"},"fallback");
Need(relatedDiagnostics.Count==2&&relatedDiagnostics[0].Line==12&&relatedDiagnostics[0].Column==9&&relatedDiagnostics[1].Severity=="note"&&relatedDiagnostics[1].Line==7&&relatedDiagnostics[1].Column==5&&relatedDiagnostics[1].File=="C:/Project/Flow.VoidScript","related diagnostics retain independent file/line/column and note severity");
Need(relatedDiagnostics.All(d=>d.Message.Contains("^")&&d.HasLocation),"source snippets stay attached to their located diagnostic");
Console.WriteLine("RELATED_DIAGNOSTIC_PASS clickable primary/first-connection notes and source snippets");
foreach(string source in new[]{"namespace UI;\nb","namespace UI {\n b","namespace UI { namespace Layout { b","using UI;\n b"})
{
 var snapshot=new CodeAnalysis {Source=source,Symbols=Array.Empty<VECodeSymbol>(),Tokens=CodeLanguage.Tokenize(source)};
 Need(CodeLanguage.IsFileDeclarationPosition(snapshot,source.Length-1),"namespace brace treated as a graph body: "+source);
 Need(CodeLanguage.Complete(snapshot,"root",source.Length,out _).Any(s=>s.Text=="blueprint"),"container completion missing inside namespace: "+source);
}
doc.SetText("using UI.Layout;\nnamespace UI.Components;\ngraph G {}");
Need(doc.Lines[0].Runs.Any(r=>r.Ink==CodeInk.Keyword)&&doc.Lines[1].Runs.Any(r=>r.Ink==CodeInk.Keyword),"namespace/using highlighting missing");
Console.WriteLine("NAMESPACE_EDITOR_PASS namespace/using highlighting and declaration completion in file/block/nested scopes");
doc.SetText("graph G { const int[n] values=[1,2]; const bool flag=true; }");
Need(doc.Lines[0].Runs.Count(r=>r.Ink==CodeInk.Keyword)>=3,"const qualifier highlighting missing");
Need(CodeLanguage.Keywords.Contains("const") && !CodeLanguage.Keywords.Contains("const_int"),"obsolete literal keyword remains");
Console.WriteLine("LITERAL_TYPE_EDITOR_PASS distinct const int/const bool syntax and type completion");
static CodeInk InkAt(CodeDocument model, string marker, int inside = 0)
{
    int offset=model.Source.IndexOf(marker,StringComparison.Ordinal)+inside;
    Need(offset>=inside,"missing highlight marker: "+marker);
    var line=model.Lines[model.LineAt(offset)];int column=offset-line.Start;
    return line.Runs.First(r=>r.Start<=column&&r.End>column).Ink;
}
var scoped=new CodeDocument();scoped.SetTypes(new[]{"ISlot"});
const string scopedSource="namespace UI;\ninterface ISlot { event Set(in int x, out int result); }\ngraph Component<UI.ISlot T>\n{\n T Slot;\n int value;\n node Make(in float x, out float result)\n {\n  local { float temporary = 0.0f; float value = 1.0f; }\n  float.Assign(temporary, x);\n  float.Assign(result, temporary);\n  float.Assign(value, x);\n  int.Assign(this.value, 1);\n  node sum = int.Add(1,2);\n  int.Assign(this.value, sum.value);\n }\n node Other(in int result, out int x) { int.Assign(x, result); }\n}\ngraph Separate { int T; node Read(in int value) { int.Assign(T,value); } }\n// result temporary T\nconst char[] text = \"result temporary T\";";
scoped.SetText(scopedSource);
Need(InkAt(scoped,"ISlot T>",6)==CodeInk.Local&&InkAt(scoped,"T Slot")==CodeInk.Local,"template alias is container-local at declaration and uses");
Need(InkAt(scoped,"UI.ISlot",3)==CodeInk.Type&&InkAt(scoped,"Slot;")==CodeInk.Field,"qualified restriction remains a type; Slot is a field");
Need(InkAt(scoped,"float x",6)==CodeInk.Input&&InkAt(scoped,"temporary, x",11)==CodeInk.Input,"input declaration/reference gray role");
Need(InkAt(scoped,"float result",6)==CodeInk.Output&&InkAt(scoped,"Assign(result",7)==CodeInk.Output,"output declaration/reference red role");
Need(InkAt(scoped,"temporary =")==CodeInk.Local&&InkAt(scoped,"temporary, x")==CodeInk.Local,"local variable survives its local field block");
Need(InkAt(scoped,"Assign(value",7)==CodeInk.Local&&InkAt(scoped,"this.value",5)==CodeInk.Field,"local shadows field; this bypasses shadowing");
Need(InkAt(scoped,"sum =")==CodeInk.Local&&InkAt(scoped,"sum.value",4)==CodeInk.Output,"named placement and its output distinguish local and return");
Need(InkAt(scoped,"Other(in int result",13)==CodeInk.Input&&InkAt(scoped,"out int x",8)==CodeInk.Output,"same names have independent parameter directions in another function");
Need(InkAt(scoped,"int T",4)==CodeInk.Field&&InkAt(scoped,"Assign(T,value)",7)==CodeInk.Field,"template color does not leak to sibling container");
Need(InkAt(scoped,"// result",3)==CodeInk.Comment&&InkAt(scoped,"\"result temporary T\"",1)==CodeInk.String,"semantic colors do not override strings/comments");
var referenceLine=scoped.Lines[9];var beforePaint=referenceLine.Slice(0,referenceLine.Text.Length);
scoped.SetText(scopedSource.Replace("in float x","out float x"));
Need(ReferenceEquals(referenceLine,scoped.Lines[9])&&scoped.LexedLines==1,"parameter role edit retains unchanged lexical lines");
Need(InkAt(scoped,"temporary, x",11)==CodeInk.Output,"parameter role edit updates unchanged references");
Need(!ReferenceEquals(beforePaint,referenceLine.Slice(0,referenceLine.Text.Length)),"scope recolor invalidates cached paint slices");
scoped.SetText("graph A<T Element> { T X; Element Y; } graph B { int T; }");
Need(InkAt(scoped,"T Element")==CodeInk.Local&&InkAt(scoped,"Element>")==CodeInk.Local&&InkAt(scoped,"Element Y")==CodeInk.Local,"synthetic restriction and alias are local type names");
scoped.SetText("node N(in int x) { Branch(execute,true) { true: { local { int x=1; } int.Assign(x,2); } false: { int.Assign(x,3); } } }");
Need(InkAt(scoped,"Assign(x,2)",7)==CodeInk.Local&&InkAt(scoped,"Assign(x,3)",7)==CodeInk.Input,"callback-local shadowing does not leak into siblings");
scoped.SetText("graph A<UI.ISlot T> { node Make(in float x, out float result");
Need(InkAt(scoped,"float x",6)==CodeInk.Input&&InkAt(scoped,"float result",6)==CodeInk.Output,"incomplete signatures keep directional colors");
scoped.Syntax=CodeSyntax.Cpp;scoped.SetText(scopedSource);
Need(!scoped.Lines.Any(l=>l.Runs.Any(r=>r.Ink==CodeInk.Local||r.Ink==CodeInk.Input||r.Ink==CodeInk.Output||r.Ink==CodeInk.Field)),"VoidScript semantic colors do not affect C++ previews");
Console.WriteLine("SCOPED_HIGHLIGHT_PASS template/local/field distinctions, input/output roles, shadowing, partial signatures and incremental paint cache invalidation");
scoped.Syntax=CodeSyntax.VoidScript;
scoped.SetText("node N(in int index) { local { {int X,int Y} point={1,2}; int[4] values=[0,1,2,3]; } int.Assign(point.X,values[index]); }");
Need(InkAt(scoped,"point={")==CodeInk.Local&&InkAt(scoped,"point.X")==CodeInk.Local&&InkAt(scoped,"point.X",6)==CodeInk.Field&&InkAt(scoped,"values[index]")==CodeInk.Local&&InkAt(scoped,"values[index]",7)==CodeInk.Input,"synthetic record and array locals preserve field/input distinctions");

var restrictionSource="namespace UI;\ngraph Component<ISlot T>\n{\n T Slot;\n node Make()\n {\n Slot.\n }\n}";
var restrictionSymbols=new[]{
 new VECodeSymbol{Name="Component",QualifiedName="UI.Component",Owner="UI",Kind="graph",StartLine=1,EndLine=8},
 new VECodeSymbol{Name="T",QualifiedName="UI.Component.T",Owner="UI.Component",Kind="template",Type="ISlot",Bases="ISlot",StartLine=1,EndLine=8},
 // This is the provisional capture emitted by the isolated parser before dependencies resolve.
 new VECodeSymbol{Name="ISlot",QualifiedName="UI.Component.ISlot",Owner="UI.Component",Kind="template",Type="Wildcard",StartLine=1,EndLine=8},
 new VECodeSymbol{Name="Slot",QualifiedName="UI.Component.Slot",Owner="UI.Component",Kind="field",Type="T",StartLine=1,EndLine=8},
 new VECodeSymbol{Name="Make",QualifiedName="UI.Component.Make",Owner="UI.Component",Kind="node",StartLine=4,EndLine=7},
 new VECodeSymbol{Name="ISlot",QualifiedName="UI.ISlot",Owner="UI",Kind="interface",StartLine=100,EndLine=110},
 new VECodeSymbol{Name="SetBounds",QualifiedName="UI.ISlot.SetBounds",Owner="UI.ISlot",Kind="event",Signature="event SetBounds(in float x)",StartLine=101,EndLine=101},
 new VECodeSymbol{Name="GetBounds",QualifiedName="UI.ISlot.GetBounds",Owner="UI.ISlot",Kind="event",Signature="event GetBounds(out float x)",StartLine=102,EndLine=102},
 new VECodeSymbol{Name="Bounds",QualifiedName="UI.ISlot.Bounds",Owner="UI.ISlot",Kind="property",Type="UI.Rectangle",StartLine=103,EndLine=103},
 new VECodeSymbol{Name="Rectangle",QualifiedName="UI.Rectangle",Owner="UI",Kind="struct",StartLine=120,EndLine=124},
 new VECodeSymbol{Name="Width",QualifiedName="UI.Rectangle.Width",Owner="UI.Rectangle",Kind="field",Type="float",StartLine=121,EndLine=121},
 new VECodeSymbol{Name="T",QualifiedName="UI.Other.T",Owner="UI.Other",Kind="template",Type="UI.Unrelated",StartLine=130,EndLine=140},
 new VECodeSymbol{Name="Unrelated",QualifiedName="UI.Unrelated",Owner="UI",Kind="interface",StartLine=150,EndLine=155},
 new VECodeSymbol{Name="WrongMember",QualifiedName="UI.Unrelated.WrongMember",Owner="UI.Unrelated",Kind="event",StartLine=151,EndLine=151}
};
static List<CodeSuggestion> RestrictedComplete(string text,VECodeSymbol[] symbols,string marker)
{
 var analysis=new CodeAnalysis{Source=text,Symbols=symbols,Tokens=CodeLanguage.Tokenize(text)};
 return CodeLanguage.Complete(analysis,"component",text.IndexOf(marker,StringComparison.Ordinal)+marker.Length,out _,Array.Empty<CodeLanguage.Entry>());
}
var restrictionItems=RestrictedComplete(restrictionSource,restrictionSymbols,"Slot.");
Need(restrictionItems.Any(i=>i.Text=="SetBounds")&&restrictionItems.Any(i=>i.Text=="GetBounds")&&!restrictionItems.Any(i=>i.Text=="WrongMember"),"unqualified template restriction resolves real namespace interface rather than provisional capture or other T");
var chainedItems=RestrictedComplete(restrictionSource.Replace("Slot.","Slot.Bounds."),restrictionSymbols,"Slot.Bounds.");
Need(chainedItems.Any(i=>i.Text=="Width")&&!chainedItems.Any(i=>i.Text=="SetBounds"),"chained member completion follows a restricted property type");
restrictionSymbols[1].Type="UI.ISlot";restrictionSymbols[1].Bases="UI.ISlot";
restrictionItems=RestrictedComplete(restrictionSource.Replace("ISlot T","UI.ISlot T"),restrictionSymbols,"Slot.");
Need(restrictionItems.Any(i=>i.Text=="SetBounds")&&restrictionItems.Any(i=>i.Text=="GetBounds"),"qualified interface restriction completion");
restrictionSymbols[1].Type="Wildcard";restrictionSymbols[1].Bases="";
restrictionItems=RestrictedComplete(restrictionSource.Replace("ISlot T","Wildcard T"),restrictionSymbols,"Slot.");
Need(!restrictionItems.Any(i=>i.Text=="SetBounds"||i.Text=="GetBounds"),"unrestricted Wildcard must not invent ISlot members");
Console.WriteLine("RESTRICTION_COMPLETION_PASS qualified/unqualified interfaces, provisional captures, chained properties and template-scope isolation");
restrictionSymbols[1].Type="UI.ISlot";restrictionSymbols[1].Bases="UI.ISlot";
var shadowSymbols=restrictionSymbols.Concat(new[]{new VECodeSymbol{Name="Slot",QualifiedName="UI.Component.Make.Slot",Owner="UI.Component.Make",Kind="parameter",Direction="in",Type="UI.Unrelated",StartLine=4,EndLine=7}}).ToArray();
restrictionItems=RestrictedComplete(restrictionSource.Replace("Make()","Make(in UI.Unrelated Slot)"),shadowSymbols,"Slot.");
Need(restrictionItems.Any(i=>i.Text=="WrongMember")&&!restrictionItems.Any(i=>i.Text=="SetBounds"),"function parameter shadowing wins over an outer restricted field");

static List<CodeParameterHint> CallHints(string source,int caret,VECodeSymbol[] symbols)
{
 var analysis=new CodeAnalysis{Source=source,Symbols=symbols,Tokens=CodeLanguage.Tokenize(source)};
 return CodeLanguage.ParameterHints(analysis,"component",caret,Array.Empty<CodeLanguage.Entry>());
}
restrictionSymbols[Array.FindIndex(restrictionSymbols,s=>s.QualifiedName=="UI.ISlot.SetBounds")].Signature="event UI.ISlot.SetBounds(in float x, in float y, in float width, in float height)";
string hintSource=restrictionSource.Replace("Slot.","Slot.SetBounds(1.0f, 2.0f, 3.0f, 4.0f);");
var hints=CallHints(hintSource,hintSource.IndexOf("2.0f",StringComparison.Ordinal)+2,restrictionSymbols);
Need(hints.Select(h=>h.Text).SequenceEqual(new[]{"x: ","y: ","width: ","height: "})&&hints.Single(h=>h.Active).Text=="y: ","restriction-aware call parameter names and active argument");
Need(hints[1].Offset==hintSource.IndexOf("2.0f",StringComparison.Ordinal)&&!hintSource.Contains("y: "),"hint labels have source offsets but are not inserted source");
string incompleteHint=restrictionSource.Substring(0,restrictionSource.IndexOf("Slot.",StringComparison.Ordinal))+"Slot.SetBounds(1.0f, ";
hints=CallHints(incompleteHint,incompleteHint.Length,restrictionSymbols);
Need(hints.Count==2&&hints[1].Active&&hints[1].Text=="y: "&&hints[1].Offset==incompleteHint.Length,"trailing comma starts the next parameter hint immediately");
var hintSymbols=restrictionSymbols.Concat(new[]{
 new VECodeSymbol{Name="Add",QualifiedName="Math.Add",Owner="Math",Kind="asm",Signature="asm Math.Add(in int left, in int right, out int result) pure"},
 new VECodeSymbol{Name="Send",QualifiedName="Format.Send",Owner="Format",Kind="event",Signature="event Format.Send(in const char[] text, in int[Count]& values, out bool accepted)"},
 new VECodeSymbol{Name="Choose",QualifiedName="Pick.Choose",Owner="Pick",Kind="node",Signature="node Pick.Choose(in int first)"},
 new VECodeSymbol{Name="Choose",QualifiedName="Pick.Choose",Owner="Pick",Kind="node",Signature="node Pick.Choose(in float value)"}
}).ToArray();
string nestedHint=restrictionSource.Replace("Slot.","Slot.SetBounds(Math.Add(1, 2), 3.0f, 4.0f, 5.0f);");
hints=CallHints(nestedHint,nestedHint.IndexOf("1, 2",StringComparison.Ordinal)+4,hintSymbols);
Need(hints.Count==2&&hints[0].Text=="left: "&&hints[1].Text=="right: "&&hints[1].Active,"innermost call owns the active hints");
string literalHint="Format.Send(\"a,b\", [1,2])";
hints=CallHints(literalHint,literalHint.IndexOf("b\"",StringComparison.Ordinal),hintSymbols);
Need(hints.Count==2&&hints[0].Active&&hints[0].Text=="text: "&&hints[1].Text=="values: ","string/array commas do not change argument index and output pins are not call arguments");
Need(CallHints("Pick.Choose(1)",13,hintSymbols).Count==0,"ambiguous overload names must not be guessed");
Need(CallHints("node Declare(in int value",25,hintSymbols).Count==0,"declarations do not display call hints");
Need(CallHints("Math.Add(1,2)",13,hintSymbols).Count==0,"hints close when leaving the call");
static bool Separator(string marked,VECodeSymbol[] symbols)
{
 int caret=marked.IndexOf('|');string source=marked.Remove(caret,1);
 var snapshot=new CodeAnalysis{Source=source,Symbols=symbols,Tokens=CodeLanguage.Tokenize(source)};
 return CodeLanguage.ShouldAppendArgumentSeparator(snapshot,"component",caret,Array.Empty<CodeLanguage.Entry>());
}
foreach(string source in new[]{"Math.Add(first|)","Math.Add(some.thing|)","Math.Add(first|   )","Math.Add(Math.Add(value|),other)"})
 Need(Separator(source,hintSymbols),"missing separator after completed argument: "+source);
foreach(string source in new[]{"Math.Add(some|.thing)","Math.Add(som|ething)","Math.Add(first|,second)","Math.Add(first,second|)","Math.Add(first|","Format.Send(\"some.thing|\")","Pick.Choose(value|)","node Declare(in int value|)"})
 Need(!Separator(source,hintSymbols),"separator split an unfinished/final argument: "+source);
var oneArgumentOverload=hintSymbols.Concat(new[]{new VECodeSymbol{Name="Add",QualifiedName="Math.Add",Owner="Math",Kind="asm",Signature="asm Math.Add(in int value) pure"}}).ToArray();
Need(!Separator("Math.Add(value|)",oneArgumentOverload),"ambiguous overload accepted a final argument but added a comma");
var optionalArgument=hintSymbols.Concat(new[]{new VECodeSymbol{Name="Optional",QualifiedName="Math.Optional",Owner="Math",Kind="asm",Signature="asm Math.Optional(in int value,in int extra=0) pure"}}).ToArray();
Need(!Separator("Math.Optional(value|)",optionalArgument),"optional trailing parameter forced a comma");
string callableSource="library Host {node Run(){Math.Ad";var callableSnapshot=new CodeAnalysis{Source=callableSource,Symbols=hintSymbols,Tokens=CodeLanguage.Tokenize(callableSource)};
Need(CodeLanguage.Complete(callableSnapshot,"component",callableSource.Length,out _,Array.Empty<CodeLanguage.Entry>()).Any(item=>item.Text=="Add"&&item.IsCallable),"callable completion lost its identity for separator suppression");
Console.WriteLine("ARGUMENT_SEPARATOR_PASS completed words, member access, closing parentheses, required parameters, overloads and callable completions");
var argumentSymbols=hintSymbols.Concat(new[]{new VECodeSymbol{Name="Bounds",QualifiedName="Math.Bounds",Owner="Math",Kind="node",Signature="node Math.Bounds(in int first,in int second,in int third,in int fourth)"}}).ToArray();
string typedArguments="Math.Bounds(first )";int argumentCaret=typedArguments.IndexOf(')');
foreach(string argument in new[]{"second","third"})
{
 var snapshot=new CodeAnalysis{Source=typedArguments,Symbols=argumentSymbols,Tokens=CodeLanguage.Tokenize(typedArguments)};
 Need(CodeLanguage.TryFinishArgument(snapshot,"component",argumentCaret,out var separatorEdit,Array.Empty<CodeLanguage.Entry>()),"next required parameter was not opened");
 typedArguments=typedArguments.Substring(0,separatorEdit.Start)+separatorEdit.Text+typedArguments.Substring(separatorEdit.End);
 argumentCaret=separatorEdit.Caret;typedArguments=typedArguments.Insert(argumentCaret,argument+" ");argumentCaret+=argument.Length+1;
}
var fourthSnapshot=new CodeAnalysis{Source=typedArguments,Symbols=argumentSymbols,Tokens=CodeLanguage.Tokenize(typedArguments)};
Need(CodeLanguage.TryFinishArgument(fourthSnapshot,"component",argumentCaret,out var fourthEdit,Array.Empty<CodeLanguage.Entry>()),"fourth required parameter was not opened");
typedArguments=typedArguments.Substring(0,fourthEdit.Start)+fourthEdit.Text+"fourth "+typedArguments.Substring(fourthEdit.End);argumentCaret=fourthEdit.Caret+"fourth ".Length;
var finishedSnapshot=new CodeAnalysis{Source=typedArguments,Symbols=argumentSymbols,Tokens=CodeLanguage.Tokenize(typedArguments)};
Need(!CodeLanguage.TryFinishArgument(finishedSnapshot,"component",argumentCaret,out _,Array.Empty<CodeLanguage.Entry>()),"last parameter incorrectly added a separator");
Need(typedArguments=="Math.Bounds(first, second, third, fourth )","argument separators split source text: "+typedArguments);
Console.WriteLine("TYPING_ARGUMENT_PASS advances one parameter per completed word and stops at the last");
var hintDoc=new CodeDocument();const string rawCall="Fn(a,\tb)";hintDoc.SetText(rawCall);int plainWidth=hintDoc.MaxColumns;
var layoutHints=new[]{new CodeParameterHint{Offset=3,Text="value: ",Active=true},new CodeParameterHint{Offset=6,Text="count: "}};
Need(hintDoc.SetParameterHints(layoutHints)&&hintDoc.Source==rawCall&&hintDoc.Lines[0].Columns.Length==rawCall.Length+1,"inlay layout preserves exact source and index count");
var hintLine=hintDoc.Lines[0];Need(hintLine.Columns[3]==10&&hintLine.Width>plainWidth,"inlay width participates in caret/scroll layout");
foreach(var label in hintLine.Hints)Need(hintLine.CharacterAt(label.Column+2)==label.Offset&&hintLine.FloorAt(label.Column+2)==label.Offset&&hintLine.CeilAt(label.Column+2)==label.Offset,"clicking a noneditable label maps to its argument");
var painted=hintLine.Slice(0,rawCall.Length);Need(painted.Count(p=>p.Hint)==2&&painted.Any(p=>p.Text=="b"&&p.Column==hintLine.Columns[6]),"paint runs split at inlays and tabs preserve argument positions");
Need(!hintDoc.SetParameterHints(layoutHints)&&ReferenceEquals(painted,hintLine.Slice(0,rawCall.Length)),"unchanged hints retain cached paint slices");
hintDoc.SetParameterHints(Array.Empty<CodeParameterHint>());Need(hintDoc.MaxColumns==plainWidth&&hintDoc.Source==rawCall&&hintLine.Hints.Count==0,"clearing hints restores plain layout");
hintDoc.SetParameterHints(layoutHints);hintDoc.SetTypes(new[]{"Fn"});Need(hintDoc.Source==rawCall,"type metadata refresh with active hints is safe");
hintDoc.SetParameterHints(layoutHints);hintDoc.SetText("Fn(newValue)");Need(hintDoc.Lines[0].Hints.Count==0&&hintDoc.Source=="Fn(newValue)","source edits discard stale inlay offsets");
Console.WriteLine("PARAMETER_HINT_PASS scoped call names, active/nested arguments, strings/arrays, overload ambiguity, virtual layout/hit testing and unchanged source");
var typeShadowSymbols=hintSymbols.Concat(new[]{new VECodeSymbol{Name="Slot",QualifiedName="Slot",Kind="graph",StartLine=100,EndLine=101},new VECodeSymbol{Name="SetBounds",QualifiedName="Slot.SetBounds",Owner="Slot",Kind="node",Signature="node Slot.SetBounds(in int wrong)"}}).ToArray();
hints=CallHints(hintSource,hintSource.IndexOf("2.0f",StringComparison.Ordinal)+2,typeShadowSymbols);
Need(hints.Count==4&&hints[1].Text=="y: ","value receiver wins over a same-named global type for parameter hints");
Need(RestrictedComplete(restrictionSource,typeShadowSymbols,"Slot.").Any(s=>s.Text=="GetBounds"),"value receiver wins over a same-named global type for member completion");
var unionDoc=new CodeDocument();unionDoc.SetText("struct Word\n{\n union\n {\n uint Bits;\n float Number;\n }\n}");
Need(InkAt(unionDoc,"union")==CodeInk.Keyword,"anonymous union keyword");
Need(InkAt(unionDoc,"Bits;")==CodeInk.Field&&InkAt(unionDoc,"Number;")==CodeInk.Field,"anonymous union fields belong to containing struct scope");
Console.WriteLine("ANONYMOUS_UNION_EDITOR_PASS keyword and promoted field colors");
var propertyDoc=new CodeDocument();propertyDoc.SetText("graph V\n{\n float X;\n float XX\n {\n get { float.Assign(value,X); }\n set { float.Assign(X,value); }\n }\n}");
Need(InkAt(propertyDoc,"get")==CodeInk.Keyword&&InkAt(propertyDoc,"Assign(value",7)==CodeInk.Output,"getter value is an output");
Need(InkAt(propertyDoc,"set")==CodeInk.Keyword&&InkAt(propertyDoc,"Assign(X,value",9)==CodeInk.Input,"setter value is an input");
Console.WriteLine("PROPERTY_EDITOR_PASS accessor keywords and value pin colors");

var tagDoc=new CodeDocument();tagDoc.SetText("#tag [struct,graph] Asset(const bool IsBinary,const wildcard metadata_header)\n#tag [field] Savable()\n");
Need(InkAt(tagDoc,"tag")==CodeInk.Preprocessor,"tag declaration keyword");
Need(InkAt(tagDoc,"const")==CodeInk.Keyword,"tag shares parameter qualifier highlighting");
Console.WriteLine("TAG_EDITOR_PASS metadata declaration keyword and parameter qualifiers");

// Host bindings must be navigable even though their declarations are embedded,
// rather than listed among project source files.
{
    const string source = "using VoidScript;\nlibrary Example\n{\n node Draw() { Screen.Width(); }\n}";
    var snapshot = new CodeAnalysis { Source=source, Tokens=CodeLanguage.Tokenize(source), Symbols=new[] {
        new VECodeSymbol {Name="Example",QualifiedName="Example",Kind="library",StartLine=1,EndLine=4,Imports="VoidScript"},
        new VECodeSymbol {Name="Draw",QualifiedName="Example.Draw",Owner="Example",Kind="node",StartLine=3,EndLine=3}
    }};
    const string native = "namespace VoidScript;\nlibrary Screen\n{\n event Width(out float value);\n}";
    var bindings = new[] {
        new CodeLanguage.Entry {Source=native,Symbol=new VECodeSymbol {Name="Screen",QualifiedName="VoidScript.Screen",Owner="VoidScript",Kind="library",StartLine=1,EndLine=4}},
        new CodeLanguage.Entry {Source=native,Symbol=new VECodeSymbol {Name="Width",QualifiedName="VoidScript.Screen.Width",Owner="VoidScript.Screen",Kind="event",StartLine=3,EndLine=3}}
    };
    foreach (int click in new[] {source.IndexOf("Width",StringComparison.Ordinal),source.IndexOf("Width",StringComparison.Ordinal)+3})
    {
        var definition=CodeLanguage.FindDefinition(snapshot,"example.VoidScript",click,bindings);
        Need(definition?.Text=="Width" && definition.Source==native && definition.Line==3,"native Screen.Width declaration navigation");
    }
    Need(CodeLanguage.FindDefinition(snapshot,"example.VoidScript",source.IndexOf("Screen",StringComparison.Ordinal)+2,bindings)?.Text=="Screen","native receiver navigation");
    var fileBindings=bindings.Select(e=>new CodeLanguage.Entry {Symbol=e.Symbol,Path="bindings.VoidScript"}).ToArray();
    Need(CodeLanguage.FindDefinition(snapshot,"example.VoidScript",source.IndexOf("Width",StringComparison.Ordinal)+1,fileBindings)?.Path=="bindings.VoidScript","file-backed definition navigation");
    Need(CodeLanguage.FindDefinition(snapshot,"example.VoidScript",source.IndexOf("{",StringComparison.Ordinal),bindings)==null,"navigation on punctuation");
}
Console.WriteLine("NATIVE_DEFINITION_PASS imported Screen.Width and receiver, generated/file source, punctuation");
{
    const string source = "namespace FDOS;\ngraph Breadboard : FlaxEngine.Script {}";
    var snapshot = new CodeAnalysis { Source = source, Tokens = CodeLanguage.Tokenize(source),
        Symbols = new[] { new VECodeSymbol { Name = "Breadboard", QualifiedName = "FDOS.Breadboard", Kind = "graph", StartLine = 1, EndLine = 1 } } };
    var binding = new CodeLanguage.Entry { Path = "VE_Include_script.VoidScript", ReadOnly = true,
        Symbol = new VECodeSymbol { Name = "Script", QualifiedName = "FlaxEngine.Script", Kind = "struct", StartLine = 13 } };
    var declaration = CodeLanguage.FindDefinition(snapshot, "Breadboard.VoidScript",
        source.LastIndexOf("Script", StringComparison.Ordinal), new[] { binding });
    Need(declaration?.Path == binding.Path && declaration.Line == 13 && declaration.ReadOnly,
        "qualified imported base navigates to its read-only declaration");
    var highlighted = new CodeDocument();
    highlighted.SetTypes(new[] { binding.Symbol.Name });
    highlighted.SetText(source);
    Need(InkAt(highlighted, "FlaxEngine.Script", "FlaxEngine.".Length) == CodeInk.Type, "imported base type highlighting");
}
Console.WriteLine("NATIVE_BASE_PASS qualified import highlighting and read-only definition");

// A deliberately stalled native operation must never become a tab-close wait.
EditorBackgroundWork.Initialize();
using (var entered = new ManualResetEventSlim())
using (var release = new ManualResetEventSlim())
{
    VECodeTools.Compile = (source,path) => { entered.Set(); release.Wait(); return new VECodeCompileResult {Success=true}; };
    var compiler = new CodeCompiler("test.VoidScript");
    var pending = compiler.Start("graph Test {}");
    Need(entered.Wait(TimeSpan.FromSeconds(5)), "native compile did not start");
    var timer = System.Diagnostics.Stopwatch.StartNew();
    compiler.Dispose();
    Need(timer.ElapsedMilliseconds < 200 && !pending.IsCompleted, "tab close waited for native compile");
    release.Set();
    await pending.WaitAsync(TimeSpan.FromSeconds(5));
}
using (var entered = new ManualResetEventSlim())
using (var release = new ManualResetEventSlim())
{
    int caller = Environment.CurrentManagedThreadId;
    VECodeTools.Native = () => Array.Empty<VECodeSymbol>();
    VECodeTools.Instructions = () => new[] {new VECodeSymbol {Name="move",Kind="instruction"}};
    VECodeTools.Project = () => { Need(Environment.CurrentManagedThreadId != caller,"project scan ran on UI caller"); entered.Set();release.Wait();return Array.Empty<string>(); };
    var timer=System.Diagnostics.Stopwatch.StartNew();
    CodeLanguage.RefreshLibraries();
    Need(timer.ElapsedMilliseconds < 200,"opening editor waited for project scan");
    Need(entered.Wait(TimeSpan.FromSeconds(5)),"background project scan did not start");
    Need(!CodeLanguage.Libraries.IsCompleted,"project scan gate was not tested");
    release.Set();
    await CodeLanguage.Libraries.WaitAsync(TimeSpan.FromSeconds(5));
}
using (var entered = new ManualResetEventSlim())
using (var release = new ManualResetEventSlim())
using (var shuttingDown = new ManualResetEventSlim())
{
    var running = EditorBackgroundWork.Run(() => { entered.Set(); release.Wait(); return true; });
    Need(entered.Wait(TimeSpan.FromSeconds(5)), "tracked native job did not start");
    var shutdown = Task.Run(() => { shuttingDown.Set(); CodeLanguage.Shutdown(); });
    Need(shuttingDown.Wait(TimeSpan.FromSeconds(5)), "plugin shutdown did not start");
    Need(!shutdown.Wait(100), "plugin unload did not wait for a running native call");
    release.Set();
    await shutdown.WaitAsync(TimeSpan.FromSeconds(5));
    await running;
}
EditorBackgroundWork.Initialize();
using(var entered=new ManualResetEventSlim())
using(var release=new ManualResetEventSlim())
{
 var messages=new System.Collections.Concurrent.ConcurrentQueue<string>();
 var running=EditorBackgroundWork.Run(()=>{entered.Set();release.Wait();return true;},operation:"blocked compile example.VoidScript");
 Need(entered.Wait(TimeSpan.FromSeconds(5)),"shutdown diagnostics job did not start");
 EditorBackgroundWork.BeginShutdown();EditorBackgroundWork.BeginShutdown();
 var rejected=EditorBackgroundWork.Run<bool>(()=>throw new Exception("new job ran during shutdown"));
 Need(rejected.IsCanceled,"shutdown accepted a new compiler job");
 var shutdown=Task.Run(()=>EditorBackgroundWork.Shutdown(message=>messages.Enqueue(message),TimeSpan.FromMilliseconds(30)));
 try
 {
  Need(SpinWait.SpinUntil(()=>messages.Count>0,TimeSpan.FromSeconds(5)),"slow drain did not identify its job");
  Need(messages.Any(message=>message.Contains("blocked compile example.VoidScript")&&message.Contains("thread ")),"shutdown report omitted job/thread identity");
  Need(!shutdown.IsCompleted,"shutdown unloaded an active native job");
 }
 finally {release.Set();}
 await shutdown.WaitAsync(TimeSpan.FromSeconds(5));await running;
 EditorBackgroundWork.Shutdown();
}
EditorBackgroundWork.Initialize();
Need(await EditorBackgroundWork.Run(() => true), "jobs did not restart after plugin reload");
Console.WriteLine("SHUTDOWN_PASS early rejection, idempotent stop/drain, named slow-job reporting and safe native-call drain");
CodeLanguage.Shutdown();
Console.WriteLine("EDITOR_RESPONSIVENESS_PASS close detaches native compile, project scan stays off UI caller, unload drains work");
foreach(string path in new[]{"Content/Standard/Standard.VoidScript","Source/VoidScript/Host/Generated/FlaxRender2D.VoidScript"})
{
    if(!File.Exists(path))continue;
    var timer=System.Diagnostics.Stopwatch.StartNew();var large=new CodeDocument();large.SetText(File.ReadAllText(path));
    Console.WriteLine($"EDITOR_DOCUMENT_TIME {path}: {timer.Elapsed.TotalMilliseconds:F1} ms, {large.Lines.Count} lines");
}