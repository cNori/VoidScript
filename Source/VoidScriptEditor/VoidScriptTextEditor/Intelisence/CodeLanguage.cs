using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Threading;

namespace VoidScript.Editor
{
    // Immutable parser snapshots are shared with the UI; no worker touches controls.
    internal sealed class CodeAnalysis
    {
        internal string Source;
        internal VECodeSymbol[] Symbols;
        internal string[] Diagnostics;
        internal List<CodeToken> Tokens;
    }
    internal sealed class CodeToken
    {
        internal string Text;
        internal int Start, End, Line, ScopeEnd;
        internal bool Trivia;
    }
    internal sealed class CodeSuggestion
    {
        internal string Text, Detail, Path, Origin, Source;
        internal int Line;
        internal bool IsCallable, ReadOnly;
    }
    internal sealed class DeclarationEdit
    {
        internal int Start, End, Caret;
        internal string Text;
    }
    internal static class DeclarationCompletion
    {
        internal static bool TryBuild(string source, int caret, out DeclarationEdit edit)
        {
            edit = null;
            if (caret < 0 || caret > source.Length) return false;
            var tokens = CodeLanguage.Tokenize(source);
            if (tokens.Any(t => caret > t.Start && caret < t.End)) return false;
            var header = tokens.Where(t => !t.Trivia && t.End <= caret).ToList();
            int declaration = header.FindLastIndex(t => IsContainer(t.Text) || IsFunction(t.Text));
            if (declaration < 0 || declaration + 1 >= header.Count) return false;
            // `node name = Call(...)` is an instance placement inside executable
            // code, not a declaration needing a signature and body.
            var context = new CodeAnalysis { Source = source, Tokens = tokens, Symbols = Array.Empty<VECodeSymbol>() };
            int declarationStart = header[declaration].Start;
            if (!CodeLanguage.IsFileDeclarationPosition(context, declarationStart) &&
                CodeLanguage.MemberDeclarationContainer(context, declarationStart) == null) return false;
            var kind = header[declaration].Text;
            var name = header[declaration + 1];
            if (name.Text.Length == 0 || !(char.IsLetter(name.Text[0]) || name.Text[0] == '_') || !name.Text.All(CodeLanguage.IsIdentifier)) return false;
            var brackets = new Stack<string>();
            bool signature = false;
            for (int n = declaration + 2; n < header.Count; n++)
            {
                string token = header[n].Text;
                if (brackets.Count == 0 && (token == "{" || token == ";" || token == "=" || token == "}")) return false;
                if (token == "(") { if (brackets.Count == 0) signature = true; brackets.Push(")"); }
                else if (token == "[") brackets.Push("]");
                else if (token == "<") brackets.Push(">");
                else if (token == "{") brackets.Push("}");
                else if (token == ")" || token == "]" || token == ">" || token == "}")
                { if (brackets.Count == 0 || brackets.Pop() != token) return false; }
            }
            if (brackets.Count != 0 || header[header.Count-1].Text == ":" || header[header.Count-1].Text == ",") return false;
            bool function = IsFunction(kind), missingSignature = function && !signature;
            if (missingSignature && header.Count != declaration + 2) return false;
            var next = tokens.FirstOrDefault(t => !t.Trivia && t.Start >= caret);
            if (next != null && (next.Text == "{" || next.Text == ";" || next.Text == "=" || missingSignature && next.Text == "(")) return false;
            int start = header[header.Count - 1].End;
            // Do not move comments or consume line breaks belonging to another declaration.
            if (source.Substring(start, caret - start).Any(c => c != ' ' && c != '\t')) return false;
            int line = source.LastIndexOf('\n', Math.Max(0, header[declaration].Start - 1));
            line = line < 0 ? 0 : line + 1;
            int indentEnd = line; while (indentEnd < source.Length && (source[indentEnd] == ' ' || source[indentEnd] == '\t')) indentEnd++;
            string indent = source.Substring(line, indentEnd - line);
            string prefix = missingSignature ? "()" : "";
            string text = kind == "event" ? prefix + ";" : prefix + "\n" + indent + "{\n" + indent + "\t\n" + indent + "}";
            int position = missingSignature ? start + 1 : kind == "event" ? start + text.Length : start + prefix.Length + 4 + indent.Length * 2;
            edit = new DeclarationEdit {Start=start, End=caret, Text=text, Caret=position};
            return true;
        }
        private static bool IsContainer(string kind) => kind == "graph" || kind == "struct" || kind == "enum" || kind == "interface" || kind == "library" || kind == "blueprint";
        private static bool IsFunction(string kind) => kind == "node" || kind == "asm" || kind == "macro" || kind == "event";
    }
    internal static partial class CodeLanguage
    {
        internal static readonly HashSet<string> Keywords = new HashSet<string>((
            "tag namespace using graph struct union enum interface library blueprint node asm macro event global base this in out const pure async local softref public private protected internal goto return get set typeof true false null").Split(' '));
        internal static readonly HashSet<string> LiteralTypes = new HashSet<string>(("bit bool byte ubyte short ushort int uint long ulong half float double char char16").Split(' '));
        internal sealed class Entry
        {
            internal VECodeSymbol Symbol;
            internal string Path, Source;
            internal bool ReadOnly;
        }
        private static Task<Entry[]> _libraries;
        private sealed class CachedFile { internal long Stamp, Length; internal Entry[] Entries; }
        private static readonly Dictionary<string, CachedFile> Files = new Dictionary<string, CachedFile>(StringComparer.OrdinalIgnoreCase);
        private static Entry[] _nativeEntries;
        private static volatile HashSet<string> _instructions = new HashSet<string>(StringComparer.Ordinal);
        private static int _syntaxRevision;
        internal static int SyntaxRevision => Volatile.Read(ref _syntaxRevision);
        private static readonly object IndexGate = new object();
        private static CancellationTokenSource _indexLifetime;
        private static Task<bool> _syntaxTask;
        private static volatile HashSet<string> _types = new HashSet<string>(new[] { "Wildcard", "pointer" }, StringComparer.Ordinal);
        internal static bool IsTypeName(string word) => _types.Contains(word);
        internal static bool IsInstruction(string word) => _instructions.Contains(word);
        internal static void EnsureSyntax()
        {
            if (_instructions.Count != 0 || _syntaxTask != null) return;
            _syntaxTask = EditorBackgroundWork.Run(() =>
            {
                _instructions = new HashSet<string>(CodeSymbolTransport.Instructions().Select(s => s.Name), StringComparer.Ordinal);
                Interlocked.Increment(ref _syntaxRevision);
                return true;
            });
        }
        internal static Task<Entry[]> Libraries
        {
            get
            {
                if (_libraries == null) RefreshLibraries();
                return _libraries;
            }
        }
        internal static void RefreshLibraries()
        {
            _indexLifetime?.Cancel();
            var lifetime = new CancellationTokenSource();
            _indexLifetime = lifetime;
            var cancellation = lifetime.Token;
            _libraries = EditorBackgroundWork.Run(() =>
            {
                // Serialize cache access on workers; the window thread never
                // scans project folders or waits for an older refresh.
                lock (IndexGate)
                {
                    cancellation.ThrowIfCancellationRequested();
                    if (_nativeEntries == null)
                    {
                        string source = CodeEditorTransport.NativeSource();
                        _nativeEntries = CodeSymbolTransport.Native().Select(symbol => new Entry { Symbol = symbol, Source = source })
                            .Concat(CodeSymbolTransport.Instructions().Select(symbol => new Entry { Symbol = symbol })).ToArray();
                    }
                    cancellation.ThrowIfCancellationRequested();
                    if (_instructions.Count == 0)
                    {
                        _instructions = new HashSet<string>(_nativeEntries.Where(e => e.Symbol.Kind == "instruction").Select(e => e.Symbol.Name), StringComparer.Ordinal);
                        Interlocked.Increment(ref _syntaxRevision);
                    }
                    var files = CodeEditorTransport.ProjectFiles();
                    cancellation.ThrowIfCancellationRequested();
                    var result = new List<Entry>(_nativeEntries);
                    foreach (var path in files)
                    {
                        cancellation.ThrowIfCancellationRequested();
                        try
                        {
                            var info = new FileInfo(path);
                            if (!Files.TryGetValue(path, out var cached) || cached.Stamp != info.LastWriteTimeUtc.Ticks || cached.Length != info.Length)
                            {
                                cached = new CachedFile { Stamp = info.LastWriteTimeUtc.Ticks, Length = info.Length, Entries = CodeSymbolTransport.Source(File.ReadAllText(path)).Select(symbol => new Entry { Symbol = symbol, Path = path }).ToArray() };
                                Files[path] = cached;
                            }
                            result.AddRange(cached.Entries);
                        }
                        catch (IOException) { }
                        catch (UnauthorizedAccessException) { }
                    }
                    cancellation.ThrowIfCancellationRequested();
                    var types = new HashSet<string>(result.Where(e => Container(e.Symbol.Kind)).Select(e => e.Symbol.Name).Concat(new[] {"Wildcard", "pointer"}), StringComparer.Ordinal);
                    if (!_types.SetEquals(types)) { _types = types; Interlocked.Increment(ref _syntaxRevision); }
                    return result.ToArray();
                }
            }, cancellation, "project symbol index");
        }
        internal static void BeginShutdown()
        { _indexLifetime?.Cancel(); EditorBackgroundWork.BeginShutdown(); }
        internal static void Shutdown(Action<string> report = null)
        {
            _indexLifetime?.Cancel();
            EditorBackgroundWork.Shutdown(report);
            lock (IndexGate)
            {
                _indexLifetime?.Dispose(); _indexLifetime = null;
                _libraries = null; _nativeEntries = null; _syntaxTask = null; Files.Clear();
            }
        }
        internal static CodeAnalysis Analyze(string source)
        {
            return new CodeAnalysis { Source = source, Symbols = CodeSymbolTransport.Source(source), Diagnostics = CodeEditorTransport.Diagnostics(source), Tokens = Tokenize(source) };
        }
        internal static List<CodeToken> Tokenize(string source)
        {
            var result = new List<CodeToken>();
            var scopes = new Stack<CodeToken>();
            int line = 0;
            for (int i = 0; i < source.Length;)
            {
                int start = i, startLine = line;
                char c = source[i++]; bool trivia = false;
                if (char.IsWhiteSpace(c)) { if (c == '\n') line++; continue; }
                if (c == '/' && i < source.Length && source[i] == '/')
                { trivia = true; while (i < source.Length && source[i] != '\n') i++; }
                else if (c == '/' && i < source.Length && source[i] == '*')
                {
                    trivia = true; i++;
                    while (i < source.Length) { if (source[i] == '\n') line++; if (source[i++] == '*' && i < source.Length && source[i] == '/') { i++; break; } }
                }
                else if (c == '"' || c == '\'')
                {
                    trivia = true;
                    while (i < source.Length) { char next = source[i++]; if (next == '\n') line++; if (next == '\\' && i < source.Length) { i++; continue; } if (next == c) break; }
                }
                else if (char.IsLetterOrDigit(c) || c == '_')
                    while (i < source.Length && (char.IsLetterOrDigit(source[i]) || source[i] == '_')) i++;
                var token = new CodeToken { Text = source.Substring(start, i - start), Start = start, End = i, Line = startLine, Trivia = trivia, ScopeEnd = source.Length };
                result.Add(token);
                if (!trivia && c == '{') scopes.Push(token);
                else if (!trivia && c == '}' && scopes.Count > 0) scopes.Pop().ScopeEnd = i;
            }
            return result;
        }
        internal static bool IsIdentifier(char c) => char.IsLetterOrDigit(c) || c == '_';
        internal static string CleanType(string type)
        {
            type = (type ?? "").Replace("const ", "").Replace("&", "").Trim();
            int shape = type.IndexOfAny(new[] { '<', '[', '{' });
            return shape < 0 ? type : type.Substring(0, shape).Trim();
        }
        private static string Context(CodeAnalysis doc, int line, bool function)
        {
            return doc.Symbols.Where(s => s.StartLine <= line && s.EndLine >= line && (function ? Callable(s.Kind) : Container(s.Kind)))
                .OrderBy(s => s.EndLine - s.StartLine).Select(s => s.QualifiedName).FirstOrDefault() ?? "";
        }
        private static bool Container(string kind) => kind == "graph" || kind == "struct" || kind == "enum" || kind == "interface" || kind == "blueprint" || kind == "library";
        internal static bool Callable(string kind) => kind == "node" || kind == "asm" || kind == "macro" || kind == "event";
        private static IEnumerable<Entry> Entries(CodeAnalysis doc, string path, Entry[] librarySnapshot = null)
        {
            var result = doc.Symbols.Select(s => new Entry { Symbol = s, Path = path });
            if (librarySnapshot == null && Libraries.Status == TaskStatus.RanToCompletion) librarySnapshot = Libraries.Result;
            if (librarySnapshot != null)
                result = result.Concat(librarySnapshot.Where(e => !string.Equals(e.Path, path, StringComparison.OrdinalIgnoreCase)));
            return result.Where(e => e.Symbol.Kind != "diagnostic");
        }
        private static string ResolveType(string type, IEnumerable<Entry> all, string context = null)
        {
            type = CleanType(type);
            if (type.Contains('.') && all.Any(e => e.Symbol.QualifiedName == type && TypeSymbol(e.Symbol))) return type;
            for (string scope = context; !string.IsNullOrEmpty(scope); scope = scope.Contains('.') ? scope.Substring(0, scope.LastIndexOf('.')) : null)
                if (all.Any(e => e.Symbol.QualifiedName == scope + "." + type && TypeSymbol(e.Symbol))) return scope + "." + type;
            if (all.Any(e => e.Symbol.QualifiedName == type && TypeSymbol(e.Symbol))) return type;
            var importedTypes = new HashSet<string>(StringComparer.Ordinal);
            for (string scope = context; !string.IsNullOrEmpty(scope); scope = scope.Contains('.') ? scope.Substring(0, scope.LastIndexOf('.')) : null)
                foreach (var owner in all.Where(e => e.Symbol.QualifiedName == scope))
                    foreach (var imported in (owner.Symbol.Imports ?? "").Split(new[] {'\n'}, StringSplitOptions.RemoveEmptyEntries))
                        if (all.Any(e => e.Symbol.QualifiedName == imported + "." + type && TypeSymbol(e.Symbol))) importedTypes.Add(imported + "." + type);
            if (importedTypes.Count == 1) return importedTypes.First();
            if (importedTypes.Count > 1) return type;
            var matches = all.Where(e => e.Symbol.QualifiedName == type || e.Symbol.Name == type).Where(e => !Callable(e.Symbol.Kind) && e.Symbol.Kind != "field" && e.Symbol.Kind != "parameter" && e.Symbol.Kind != "property").Select(e => e.Symbol.QualifiedName).Distinct().ToArray();
            return matches.Length == 1 ? matches[0] : type;
        }
        private static string ResolveRestriction(string type, Entry[] all, string context)
        {
            // A per-file parser cannot know whether an unqualified restriction is
            // a real imported type or a synthetic capture. Search actual type
            // declarations first so a provisional capture cannot hide UI.ISlot.
            var declared = all.Where(e => Container(e.Symbol.Kind) || e.Symbol.Kind == "format").ToArray();
            string resolved = ResolveType(type, declared, context);
            return declared.Any(e => e.Symbol.QualifiedName == resolved) ? resolved : "";
        }
        private static HashSet<string> Owners(string owner, Entry[] all)
        {
            var owners = new HashSet<string>(StringComparer.Ordinal); var pending = new Queue<string>(); pending.Enqueue(owner);
            while (pending.Count > 0 && owners.Count < 64)
            {
                string current = pending.Dequeue(); if (!owners.Add(current)) continue;
                foreach (var e in all.Where(e => e.Symbol.QualifiedName == current))
                {
                    if (e.Symbol.Kind == "template")
                    {
                        string restriction = ResolveRestriction(e.Symbol.Type, all, e.Symbol.Owner);
                        if (restriction.Length > 0) pending.Enqueue(restriction);
                    }
                    else foreach (var parent in (e.Symbol.Bases ?? "").Split(new[] {'\n'}, StringSplitOptions.RemoveEmptyEntries))
                        pending.Enqueue(ResolveType(parent, all, e.Symbol.Owner));
                }
            }
            return owners;
        }
        // Instance aliases are lexical: an alias inside a closed callback block never leaks out.
        private static Dictionary<string, string> Aliases(CodeAnalysis doc, int caret, IEnumerable<Entry> all, string context)
        {
            var aliases = new Dictionary<string, string>();
            var tokens = doc.Tokens.Where(t => !t.Trivia).ToList();
            var scopes = new Stack<CodeToken>();
            for (int i = 0; i + 3 < tokens.Count && tokens[i].Start < caret; i++)
            {
                var t = tokens[i];
                if (t.Text == "{") scopes.Push(t);
                if (t.Text == "}" && scopes.Count > 0) scopes.Pop();
                if (t.Text != "node" || tokens[i + 2].Text != "=") continue;
                if (scopes.Count > 0 && scopes.Peek().ScopeEnd < caret) continue;
                string target = tokens[i + 3].Text; int j = i + 4;
                while (j + 1 < tokens.Count && tokens[j].Text == ".") { target += "." + tokens[j + 1].Text; j += 2; }
                if (j >= tokens.Count || tokens[j].Text != "(") continue;
                var owners = all.Where(e => Callable(e.Symbol.Kind) && (e.Symbol.QualifiedName == target || (e.Symbol.Name == target && (e.Symbol.Global || e.Symbol.Owner == context))))
                    .Select(e => e.Symbol.QualifiedName).Distinct().ToArray();
                if (owners.Length == 1) aliases[tokens[i + 1].Text] = owners[0];
            }
            return aliases;
        }
        internal static bool IsDeclarationName(CodeAnalysis doc, int nameStart)
        {
            var before = doc.Tokens.Where(t => !t.Trivia && t.End <= nameStart).ToList();
            int index = before.Count - 1;
            if (index < 0) return false;
            string previous = before[index].Text;
            if (previous == "graph" || previous == "struct" || previous == "enum" || previous == "interface" || previous == "library" || previous == "blueprint" || previous == "node" || previous == "asm" || previous == "macro" || previous == "event") return true;
            // Walk backwards over ref qualifiers, template arguments and array/group shapes.
            while (index >= 0)
            {
                string end = before[index].Text;
                if (end == "&") { index--; continue; }
                string open = end == "]" ? "[" : end == ">" ? "<" : end == "}" ? "{" : null;
                if (open == null) break;
                int depth = 1; index--;
                while (index >= 0 && depth > 0)
                {
                    if (before[index].Text == end) depth++;
                    else if (before[index].Text == open) depth--;
                    index--;
                }
                if (depth != 0) return false;
            }
            if (index < 0) return false;
            string type = before[index].Text;
            int prefix = index - 1;
            while (prefix >= 1 && before[prefix].Text == ".") prefix -= 2;
            while (prefix >= 0 && (before[prefix].Text == "const" || before[prefix].Text == "in" || before[prefix].Text == "out" || before[prefix].Text == "softref")) prefix--;
            // A closed container body is not a synthetic type group followed by a new name.
            if (prefix >= 0 && (Container(before[prefix].Text) || before[prefix].Text == ":" && (prefix == 0 || !new[] {"public", "private", "protected", "internal"}.Contains(before[prefix-1].Text)))) return false;
            return LiteralTypes.Contains(type) || type == "exec" || IsTypeName(type) ||
                doc.Symbols.Any(symbol => symbol.Name == type && (Container(symbol.Kind) || symbol.Kind == "template"));
        }
        internal static bool IsAssemblyContext(CodeAnalysis doc, int caret)
        {
            var scopes = new Stack<bool>(); bool pending = false;
            foreach (var token in doc.Tokens)
            {
                if (token.Start >= caret) break;
                if (token.Trivia) continue;
                if (token.Text == "asm") pending = true;
                else if (token.Text == "node" || token.Text == "macro" || token.Text == "event" || Container(token.Text)) pending = false;
                else if (token.Text == "{") { scopes.Push(pending || scopes.Count > 0 && scopes.Peek()); pending = false; }
                else if (token.Text == "}") { if (scopes.Count > 0) scopes.Pop(); pending = false; }
                else if (token.Text == ";") pending = false;
            }
            return scopes.Count > 0 && scopes.Peek();
        }
        internal static bool IsFileDeclarationPosition(CodeAnalysis doc, int start)
        {
            int braces = 0, brackets = 0, parentheses = 0;
            bool header = false, namespaceHeader = false;
            var scopes = new Stack<bool>();
            foreach (var token in doc.Tokens)
            {
                if (token.Start >= start) break;
                if (token.Trivia) continue;
                string text = token.Text;
                if (text == "{") { bool ns = namespaceHeader && braces == 0; scopes.Push(ns); if (!ns) braces++; else header = false; namespaceHeader = false; continue; }
                if (text == "}") { if (scopes.Count > 0 && !scopes.Pop()) braces = Math.Max(0, braces - 1); if (braces == 0) { header = false; brackets = parentheses = 0; } continue; }
                if (braces > 0) continue;
                if (text == "namespace") { namespaceHeader = true; header = true; }
                else if (text == "using") header = true;
                else if (text == "[") brackets++;
                else if (text == "]") brackets = Math.Max(0, brackets - 1);
                else if (text == "(") parentheses++;
                else if (text == ")") parentheses = Math.Max(0, parentheses - 1);
                else if (text == ";") { header = false; namespaceHeader = false; }
                else if (brackets == 0 && parentheses == 0 && Container(text)) header = true;
            }
            return braces == 0 && brackets == 0 && parentheses == 0 && !header;
        }
        internal static string MemberDeclarationContainer(CodeAnalysis doc, int start)
        {
            var tokens = doc.Tokens.Where(t => !t.Trivia && t.Start < start).ToList();
            int open = tokens.FindLastIndex(t => t.Text == "{" && t.ScopeEnd >= start);
            if (open < 0) return null;
            string kind = null; int declaration = -1;
            for (int n = open - 1; n >= 0; n--)
            {
                string text = tokens[n].Text;
                if (text == "{" || text == "}" || text == ";") break;
                if (Callable(text)) return null;
                if (Container(text)) { kind = text; declaration = n; break; }
            }
            if (kind == null) return null;
            int braces = 0, square = 0, round = 0; bool initializer = false;
            for (int n = open + 1; n < tokens.Count; n++)
            {
                string text = tokens[n].Text;
                if (text == "{") braces++;
                else if (text == "}") { braces--; if (braces == 0) initializer = false; }
                else if (braces == 0)
                {
                    if (text == "[") square++;
                    else if (text == "]") square--;
                    else if (text == "(") round++;
                    else if (text == ")") round--;
                    else if (square == 0 && round == 0 && text == "=") initializer = true;
                    else if (square == 0 && round == 0 && text == ";") initializer = false;
                }
            }
            if (initializer || braces > 0 || square > 0 || round > 0) return null;
            if (kind == "struct" && tokens.Skip(declaration + 2).Take(open - declaration - 2).Any(t => t.Text == "const")) return "literal struct";
            return kind;
        }
        private static string ReceiverType(string receiver,string owner,string function,Entry[] all,Dictionary<string,string> aliases)
        {
            var parts=receiver.Split('.');string root=parts[0].Split('[')[0],target=receiver;
            bool valueRoot=aliases.ContainsKey(root)||all.Any(e=>e.Symbol.Name==root&&(e.Symbol.Kind=="field"||e.Symbol.Kind=="parameter"||e.Symbol.Kind=="property")&&(e.Symbol.Owner==function||e.Symbol.Owner==owner));
            if(!valueRoot&&all.Any(e=>TypeSymbol(e.Symbol)&&e.Symbol.QualifiedName==receiver))return receiver;
            string Indexed(string resolved,string part)
            {
                for(int at=0;at<part.Length;at++)if(part[at]=='[')
                {
                    var element=all.FirstOrDefault(e=>e.Symbol.Owner==resolved&&e.Symbol.Kind=="arrayelement");
                    if(element==null)return "";
                    resolved=ResolveType(element.Symbol.Type,all,element.Symbol.Owner);
                }
                return resolved;
            }
            if(root=="this")target=owner;
            else if(root=="base")
            {
                var literal=all.FirstOrDefault(e=>e.Symbol.Owner==owner&&e.Symbol.Name=="base");
                target=literal!=null?ResolveType(literal.Symbol.Type,all,owner):all.Where(e=>e.Symbol.QualifiedName==owner).SelectMany(e=>(e.Symbol.Bases??"").Split(new[]{'\n'},StringSplitOptions.RemoveEmptyEntries)).Select(t=>ResolveType(t,all,owner)).FirstOrDefault()??"";
            }
            else if(aliases.TryGetValue(root,out var alias))target=alias;
            else
            {
                var field=all.Where(e=>e.Symbol.Name==root&&(e.Symbol.Kind=="field"||e.Symbol.Kind=="parameter"||e.Symbol.Kind=="property")&&(e.Symbol.Owner==function||e.Symbol.Owner==owner)).OrderBy(e=>e.Symbol.Owner==function?0:1).FirstOrDefault();
                target=field!=null?ResolveType(field.Symbol.Type,all,field.Symbol.Owner):ResolveType(root,all,owner);
            }
            target=Indexed(target,parts[0]);
            for(int i=1;i<parts.Length&&target!=receiver;i++)
            {
                string memberName=parts[i].Split('[')[0];var scopes=Owners(target,all);
                var field=all.Where(e=>scopes.Contains(e.Symbol.Owner)&&e.Symbol.Name==memberName).OrderBy(e=>e.Symbol.Owner==target?0:1).FirstOrDefault();
                if(field==null)return "";
                target=field.Symbol.Kind=="property"&&i==parts.Length-1&&all.Any(e=>e.Symbol.Owner==field.Symbol.QualifiedName&&Callable(e.Symbol.Kind))?field.Symbol.QualifiedName:Indexed(ResolveType(field.Symbol.Type,all,field.Symbol.Owner),parts[i]);
            }
            return target;
        }
        private static bool TypeSymbol(VECodeSymbol symbol) => Container(symbol.Kind) || symbol.Kind == "template" || symbol.Kind == "format";
        private static IEnumerable<string> MemberKeywords(string kind)
        {
            if (kind == "enum" || kind == "union fields") return Array.Empty<string>();
            var words = new List<string> {"public", "private", "protected", "internal", "const"};
            if (kind != "interface") words.Add("softref");

            if (kind == "struct") words.Add("union");
            if (kind == "interface") words.Add("event");
            else if (kind == "graph" || kind == "library" || kind == "blueprint" || kind == "struct") words.AddRange(new[] {"node", "asm", "macro", "event"});
            else if (kind == "literal struct") words.AddRange(new[] {"node", "asm", "event"});
            if (kind == "graph" || kind == "blueprint") words.AddRange(Keywords.Where(Container));
            return words;
        }
        internal static List<CodeSuggestion> Complete(CodeAnalysis doc, string path, int caret, out int replaceStart, Entry[] librarySnapshot = null)
        {
            caret = Math.Max(0, Math.Min(caret, doc.Source.Length)); replaceStart = caret;
            if (doc.Tokens.Any(t => t.Trivia && caret > t.Start && caret <= t.End)) return new List<CodeSuggestion>();
            while (replaceStart > 0 && IsIdentifier(doc.Source[replaceStart - 1])) replaceStart--;
            if (IsDeclarationName(doc, replaceStart)) return new List<CodeSuggestion>();
            int completionStart = replaceStart;
            string prefix = doc.Source.Substring(replaceStart, caret - replaceStart);
            var directiveTokens = doc.Tokens.Where(t => !t.Trivia && t.Start < caret).ToList();
            int directiveStart = directiveTokens.FindLastIndex(t => t.Text == ";" || t.Text == "{" || t.Text == "}") + 1;
            if (directiveStart < directiveTokens.Count && (directiveTokens[directiveStart].Text == "using" || directiveTokens[directiveStart].Text == "namespace"))
            {
                string typed = doc.Source.Substring(directiveTokens[directiveStart].End, caret - directiveTokens[directiveStart].End).Trim();
                int dot = typed.LastIndexOf('.'); string qualifier = dot >= 0 ? typed.Substring(0, dot + 1) : "";
                var namespaces = new HashSet<string>(StringComparer.Ordinal);
                foreach (var entry in Entries(doc, path, librarySnapshot).Where(e => Container(e.Symbol.Kind)))
                {
                    string qualified = entry.Symbol.QualifiedName ?? entry.Symbol.Name;
                    for (int end = qualified.IndexOf('.'); end >= 0; end = qualified.IndexOf('.', end + 1)) namespaces.Add(qualified.Substring(0, end));
                }
                return namespaces.Where(n => n.StartsWith(qualifier, StringComparison.Ordinal) && n.Length > qualifier.Length)
                    .Select(n => n.Substring(qualifier.Length).Split('.')[0]).Distinct().Where(n => n.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    .OrderBy(n => n, StringComparer.OrdinalIgnoreCase).Select(n => new CodeSuggestion {Text=n, Detail="namespace", Origin="namespace"}).ToList();
            }
            if (IsFileDeclarationPosition(doc, replaceStart))
                return Keywords.Where(word => (Container(word) || word == "namespace" || word == "using") && word.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    .OrderBy(word => word, StringComparer.OrdinalIgnoreCase)
                    .Select(word => new CodeSuggestion {Text=word, Detail="keyword", Origin="keyword"}).ToList();
            int receiverStart = replaceStart;
            while (receiverStart > 0 && (IsIdentifier(doc.Source[receiverStart - 1]) || ".[],".IndexOf(doc.Source[receiverStart - 1])>=0)) receiverStart--;
            string receiver = doc.Source.Substring(receiverStart, replaceStart - receiverStart).TrimEnd('.');
            bool member = replaceStart > 0 && doc.Source[replaceStart - 1] == '.';
            int line = doc.Source.Take(caret).Count(c => c == '\n');
            string owner = Context(doc, line, false), function = Context(doc, line, true);
            var all = Entries(doc, path, librarySnapshot).ToArray();
            var typeOwners = new HashSet<string>(all.Where(e => Container(e.Symbol.Kind)).Select(e => e.Symbol.QualifiedName), StringComparer.Ordinal);
            string declarationKind = MemberDeclarationContainer(doc, replaceStart);
            var aliases = Aliases(doc, caret, all, owner);
            var ownScopes = Owners(owner, all);
            var imports = new HashSet<string>(doc.Symbols.Where(s => s.QualifiedName == owner || s.QualifiedName == function).SelectMany(s => (s.Imports ?? "").Split(new[] {'\n'}, StringSplitOptions.RemoveEmptyEntries)));
            bool assembly = IsAssemblyContext(doc, caret);
            var results = new List<CodeSuggestion>();
            Action<string, string, Entry> add = (text, detail, e) =>
            {
                if (text.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    results.Add(new CodeSuggestion { Text = text, IsCallable = e != null && Callable(e.Symbol.Kind), Detail = detail + (string.IsNullOrEmpty(e?.Symbol.NativeInfo) ? "" : "\n" + e.Symbol.NativeInfo), Path = e?.Path, Source = e?.Source, ReadOnly = e?.ReadOnly ?? false, Line = e?.Symbol.StartLine ?? 0, Origin = !string.IsNullOrEmpty(e?.Path) ? System.IO.Path.GetFileName(e.Path) + ":" + (e.Symbol.StartLine + 1) : e != null ? e.Symbol.Kind == "instruction" ? "VASM" : "native" : detail == "keyword" ? "keyword" : detail.StartsWith("compiler", StringComparison.Ordinal) ? "compiler" : "local" });
            };
            if (member)
            {
                var parts = receiver.Split('.');
                string target = ReceiverType(receiver, owner, function, all, aliases);
                var targetScopes = Owners(target, all);
                bool nodeOutput = aliases.ContainsKey(parts[0]) && parts.Length == 1;
                foreach (var e in all)
                {
                    var s = e.Symbol;
                    if (s.Kind=="format"||s.Kind=="arrayelement")continue;
                    if (declarationKind != null && !TypeSymbol(s)) continue;
                    if (targetScopes.Contains(s.Owner) && (!nodeOutput || s.Direction == "out")) add(s.Name, s.Signature, e);
                    else if (s.QualifiedName.StartsWith(receiver + ".", StringComparison.Ordinal))
                    { string rest = s.QualifiedName.Substring(receiver.Length + 1); if (!rest.Contains('.')) add(rest, s.Signature, e); else add(rest.Split('.')[0], "namespace", e); }
                }
            }
            else if (declarationKind != null)
            {
                foreach (var word in MemberKeywords(declarationKind)) add(word == "public" || word == "private" || word == "protected" || word == "internal" ? word + ":" : word, "keyword", null);
                if (declarationKind != "enum")
                {
                    add("Wildcard", "compiler runtime type", null); add("pointer", "compiler pointer type", null);
                    bool literal = doc.Tokens.LastOrDefault(t => !t.Trivia && t.End <= completionStart)?.Text == "const";
                    if (literal) foreach (var type in LiteralTypes) add(type, "compiler literal type: const " + type, null);
                    foreach (var e in all.Where(e => TypeSymbol(e.Symbol)))
                    {
                        var s = e.Symbol;
                        if (literal && LiteralTypes.Contains(s.Name) && string.IsNullOrEmpty(s.Owner)) continue;
                        if (ownScopes.Contains(s.Owner) || s.Owner == function || imports.Contains(s.Owner) || string.IsNullOrEmpty(s.Owner)) add(s.Name, s.Signature, e);
                        else if (s.QualifiedName.Contains('.') && !typeOwners.Contains(s.QualifiedName.Split('.')[0])) add(s.QualifiedName.Split('.')[0], "namespace", e);
                    }
                }
            }
            else
            {
                if (assembly)
                {
                    foreach (var e in all.Where(e => e.Symbol.Kind == "instruction")) add(e.Symbol.Name, e.Symbol.Signature, e);
                    for (int n = 0; n < 100; n++) add("r" + n, "assembly register", null);
                }
                else foreach (var word in Keywords) add(word, "keyword", null);
                add("Wildcard", "compiler runtime type", null); add("pointer", "compiler pointer type", null);
                if (doc.Source.Substring(0, replaceStart).TrimEnd().EndsWith("const", StringComparison.Ordinal)) foreach (var type in LiteralTypes) add(type, "compiler literal type: const " + type, null);
                foreach (var alias in aliases) add(alias.Key, alias.Value, null);
                foreach (var e in all)
                {
                    var s = e.Symbol;
                    if (s.Kind == "instruction") continue;
                    if (ownScopes.Contains(s.Owner) || s.Owner == function || imports.Contains(s.Owner) || s.Global || string.IsNullOrEmpty(s.Owner)) add(s.Name, s.Signature, e);
                    else if (s.QualifiedName.Contains('.') && !typeOwners.Contains(s.QualifiedName.Split('.')[0])) add(s.QualifiedName.Split('.')[0], "namespace", e);
                }
            }
            return results.GroupBy(s => s.Text + "\n" + s.Detail).Select(g => g.First()).OrderBy(s => s.Text, StringComparer.OrdinalIgnoreCase).ThenBy(s => s.Detail).Take(100).ToList();
        }
        internal static CodeSuggestion FindDefinition(CodeAnalysis doc, string path, int position, Entry[] librarySnapshot = null)
        {
            int end = Math.Max(0, Math.Min(position, doc.Source.Length));
            if (end == doc.Source.Length || !IsIdentifier(doc.Source[end]))
            { if (end == 0 || !IsIdentifier(doc.Source[end - 1])) return null; end--; }
            while (end < doc.Source.Length && IsIdentifier(doc.Source[end])) end++;
            if (doc.Tokens.Any(t => t.Trivia && position >= t.Start && position < t.End))
                return null;
            var tokens = doc.Tokens.Where(t => !t.Trivia && t.End <= end).ToList();
            int last = tokens.Count - 1;
            int first = last;
            while (first >= 2 && tokens[first - 1].Text == "." && tokens[first - 2].Text.All(IsIdentifier))
                first -= 2;
            if (first >= 0 && first < last)
            {
                string qualified = string.Concat(tokens.Skip(first).Select(t => t.Text));
                var definition = Entries(doc, path, librarySnapshot).Where(e =>
                    Container(e.Symbol.Kind) && e.Symbol.QualifiedName == qualified &&
                    (!string.IsNullOrEmpty(e.Path) || !string.IsNullOrEmpty(e.Source)))
                    .OrderBy(e => e.Symbol.Kind == "library").FirstOrDefault();
                if (definition != null)
                    return new CodeSuggestion
                    {
                        Text = definition.Symbol.Name, Path = definition.Path, Source = definition.Source,
                        Line = definition.Symbol.StartLine, ReadOnly = definition.ReadOnly
                    };
            }
            var entries = Complete(doc, path, end, out int start, librarySnapshot);
            string name = doc.Source.Substring(start, end - start);
            return entries.FirstOrDefault(e => e.Text == name && (!string.IsNullOrEmpty(e.Path) || !string.IsNullOrEmpty(e.Source)));
        }
        internal static string Signature(CodeAnalysis doc, string path, int caret)
        {
            var tokens = doc.Tokens.Where(t => !t.Trivia && t.Start < caret).ToList(); int depth = 0;
            for (int i = tokens.Count - 1; i >= 0; i--)
            {
                if (tokens[i].Text == ")") depth++;
                if (tokens[i].Text != "(") continue;
                if (depth-- > 0) continue;
                int j = i - 1; if (j < 0) break; string name = tokens[j--].Text;
                while (j >= 1 && tokens[j].Text == ".") { name = tokens[j - 1].Text + "." + name; j -= 2; }
                return string.Join("\n", Entries(doc, path).Where(e => Callable(e.Symbol.Kind) && (e.Symbol.QualifiedName == name || e.Symbol.Name == name)).Select(e => e.Symbol.Signature).Distinct().Take(8));
            }
            return "";
        }
    }
}

