using System;
using System.Collections.Generic;

namespace VoidScript.Editor
{
    internal enum CodeSyntax { VoidScript, Assembly, Cpp }
    internal enum CodeInk { Text, Keyword, Type, Function, Number, String, Comment, Preprocessor, Event, Label, EnumMember, Attribute, Field, Local, Input, Output }
    internal sealed class CodeRun
    {
        internal int Start, End;
        internal CodeInk Ink, BaseInk;
    }
    internal sealed class CodePaintRun
    { internal string Text; internal int Column; internal CodeInk Ink; internal bool Hint, Active; }
    internal sealed class CodeLineHint
    { internal int Offset, Column; internal string Text; internal bool Active; }
    internal sealed class CodeLine
    {
        internal string Text;
        internal int Start, StateIn, StateOut;
        internal int[] Columns, PlainColumns;
        internal List<CodeLineHint> Hints = new List<CodeLineHint>();
        internal List<CodeRun> Runs;
        internal int Width => Columns[Columns.Length - 1];
        private int _paintStart = -1, _paintEnd = -1;
        private List<CodePaintRun> _paint;
        internal void InvalidatePaint() { _paint = null; }
        internal List<CodePaintRun> Slice(int a, int b)
        {
            if (_paint != null && a == _paintStart && b == _paintEnd) return _paint;
            _paintStart = a; _paintEnd = b; _paint = new List<CodePaintRun>();
            int lo = 0, hi = Runs.Count;
            while (lo < hi) { int m = (lo + hi) / 2; if (Runs[m].End <= a) lo = m + 1; else hi = m; }
            for (int n = lo; n < Runs.Count && Runs[n].Start < b; n++)
            {
                var run = Runs[n]; int start = Math.Max(a, run.Start), end = Math.Min(b, run.End);
                while(start<end)
                {
                    int stop=end;
                    foreach(var hint in Hints)if(hint.Offset>start&&hint.Offset<stop)stop=hint.Offset;
                    var text=new System.Text.StringBuilder(stop-start);
                    for(int c=start;c<stop;c++)
                    {
                        if(Text[c]=='\t')text.Append(' ',CodeDocument.TabSize-Columns[c]%CodeDocument.TabSize);
                        else text.Append(Text[c]);
                    }
                    string slice=text.ToString();
                    if(!string.IsNullOrWhiteSpace(slice))_paint.Add(new CodePaintRun{Text=slice,Column=Columns[start],Ink=run.Ink});
                    start=stop;
                }
            }
            foreach(var hint in Hints)if(hint.Offset>=a&&hint.Offset<=b)
                _paint.Add(new CodePaintRun{Text=hint.Text,Column=hint.Column,Hint=true,Active=hint.Active});
            _paint.Sort((left,right)=>left.Column.CompareTo(right.Column));
            return _paint;
        }
        internal void SetHints(List<CodeLineHint> hints)
        {
            Hints=hints;Columns=PlainColumns;InvalidatePaint();if(hints.Count==0)return;
            Columns=new int[Text.Length+1];int column=0,at=0;
            for(int n=0;n<=Text.Length;n++)
            {
                while(at<hints.Count&&hints[at].Offset==n){hints[at].Column=column;column+=hints[at].Text.Length;at++;}
                Columns[n]=column;
                if(n<Text.Length)column+=Text[n]=='\t'?CodeDocument.TabSize-column%CodeDocument.TabSize:1;
            }
        }
        private int HintAt(int column)
        {foreach(var hint in Hints)if(column>=hint.Column&&column< hint.Column+hint.Text.Length)return hint.Offset;return -1;}
        internal int FloorAt(int column)
        {
            int hint=HintAt(column);if(hint>=0)return hint;
            int a = 0, b = Columns.Length - 1;
            while (a < b) { int m = (a + b + 1) / 2; if (Columns[m] <= column) a = m; else b = m - 1; }
            return a;
        }
        internal int CeilAt(int column)
        { int a = FloorAt(column); return Columns[a] < column && a + 1 < Columns.Length ? a + 1 : a; }
        internal int CharacterAt(int column)
        {
            int hint=HintAt(column);if(hint>=0)return hint;
            int a = 0, b = Columns.Length - 1;
            while (a < b) { int m = (a + b) / 2; if (Columns[m] < column) a = m + 1; else b = m; }
            if (a > 0 && column - Columns[a - 1] < Columns[a] - column) a--;
            return a;
        }
    }
    // Rendering data is independent of the Flax controls. Unchanged lines retain
    // their token runs and tab maps; multiline lexical state propagates as needed.
    internal sealed class CodeDocument
    {
        internal const int TabSize = 4;
        internal string Source;
        internal List<CodeLine> Lines = new List<CodeLine>();
        internal int MaxColumns, LexedLines;
        internal CodeSyntax Syntax;
        private List<CodeParameterHint> _parameterHints = new List<CodeParameterHint>();
        private HashSet<string> _localTypes = new HashSet<string>(StringComparer.Ordinal);
        internal void SetTypes(IEnumerable<string> names)
        {
            var types = new HashSet<string>(names, StringComparer.Ordinal); if (_localTypes.SetEquals(types)) return; _localTypes = types;
            foreach (var line in Lines) line.Runs = null; _inkRevision = -1; if (Source != null) SetText(Source);
        }
        internal bool SetParameterHints(IEnumerable<CodeParameterHint> values)
        {
            var next=new List<CodeParameterHint>();
            foreach(var value in values)if(value.Offset>=0&&value.Offset<=(Source?.Length??0))next.Add(value);
            next.Sort((a,b)=>a.Offset.CompareTo(b.Offset));
            bool same=next.Count==_parameterHints.Count;
            for(int n=0;same&&n<next.Count;n++)same=next[n].Offset==_parameterHints[n].Offset&&next[n].Text==_parameterHints[n].Text&&next[n].Active==_parameterHints[n].Active;
            if(same)return false;
            var affected=new Dictionary<int,List<CodeLineHint>>();
            foreach(var old in _parameterHints)affected[LineAt(old.Offset)]=new List<CodeLineHint>();
            foreach(var hint in next)
            {
                int row=LineAt(hint.Offset);
                if(!affected.TryGetValue(row,out var list))affected[row]=list=new List<CodeLineHint>();
                list.Add(new CodeLineHint{Offset=hint.Offset-Lines[row].Start,Text=hint.Text,Active=hint.Active});
            }
            foreach(var entry in affected)Lines[entry.Key].SetHints(entry.Value);
            _parameterHints=next;MaxColumns=0;foreach(var line in Lines)MaxColumns=Math.Max(MaxColumns,line.Width);
            return true;
        }
        private CodeSyntax _indexedSyntax;
        private int _inkRevision;
        private static readonly HashSet<string> CppKeywords = new HashSet<string>(("alignas alignof auto bool break case catch char char16_t char32_t class const constexpr consteval constinit const_cast continue decltype default delete do double dynamic_cast else enum explicit export extern false float for friend if inline int long mutable namespace new noexcept nullptr operator override private protected public register reinterpret_cast return short signed sizeof static static_assert static_cast struct switch template this thread_local throw true try typedef typeid typename union unsigned using virtual void volatile wchar_t while" ).Split(' '));
        private static bool Identifier(char c) => char.IsLetterOrDigit(c) || c == '_';
        internal void SetText(string source)
        {
            source = source ?? ""; bool inkChanged = Syntax != _indexedSyntax || _inkRevision != CodeLanguage.SyntaxRevision;
            if (source == Source && !inkChanged) return;
            if (_parameterHints.Count > 0) SetParameterHints(new CodeParameterHint[0]);
            if (inkChanged) foreach (var line in Lines) line.Runs = null;
            _indexedSyntax = Syntax; _inkRevision = CodeLanguage.SyntaxRevision;
            string[] values = source.Split('\n');
            int prefix = 0, suffix = 0;
            while (prefix < values.Length && prefix < Lines.Count && values[prefix] == Lines[prefix].Text) prefix++;
            while (suffix < values.Length - prefix && suffix < Lines.Count - prefix && values[values.Length - 1 - suffix] == Lines[Lines.Count - 1 - suffix].Text) suffix++;
            var next = new List<CodeLine>(values.Length); int offset = 0, state = 0; MaxColumns = LexedLines = 0;
            for (int n = 0; n < values.Length; n++)
            {
                CodeLine line = n < prefix ? Lines[n] : n >= values.Length - suffix ? Lines[Lines.Count - (values.Length - n)] : new CodeLine { Text = values[n] };
                line.Start = offset; offset += line.Text.Length + 1;
                if (line.Columns == null)
                {
                    line.Columns = line.PlainColumns = new int[line.Text.Length + 1];
                    for (int c = 0; c < line.Text.Length; c++) line.Columns[c + 1] = line.Text[c] == '\t' ? (line.Columns[c] / TabSize + 1) * TabSize : line.Columns[c] + 1;
                }
                if (line.Runs == null || line.StateIn != state) { Lex(line, state); LexedLines++; }
                state = line.StateOut; MaxColumns = Math.Max(MaxColumns, line.Width); next.Add(line);
            }
            Source = source; Lines = next;
            if (Syntax == CodeSyntax.VoidScript) new CodeScopeHighlight(source, _localTypes).Apply(Lines);
        }
        internal int LineAt(int offset)
        {
            if (Lines.Count == 0) return 0;
            offset = Math.Max(0, Math.Min(offset, Source.Length)); int a = 0, b = Lines.Count - 1;
            while (a < b) { int m = (a + b + 1) / 2; if (Lines[m].Start <= offset) a = m; else b = m - 1; }
            return a;
        }
        internal int OffsetAt(int row, int column)
        {
            row = Math.Max(0, Math.Min(row, Lines.Count - 1)); var line = Lines[row];
            return line.Start + line.CharacterAt(Math.Max(0, column));
        }
        private void Lex(CodeLine line, int state)
        {
            line.StateIn = state; bool afterConst = (state & 2) != 0, enumHeader = (state & 4) != 0, enumBody = (state & 8) != 0, enumName = (state & 16) != 0; bool afterValue = (state & 32) != 0; int attributeDepth = (state >> 16) & 1023, attributeArguments = (state >> 6) & 1023; state &= 1; line.InvalidatePaint(); line.Runs = new List<CodeRun>(); string text = line.Text; int labelStart = 0; while (labelStart < text.Length && char.IsWhiteSpace(text[labelStart])) labelStart++;
            for (int i = 0; i < text.Length;)
            {
                int start = i; CodeInk ink = CodeInk.Text;
                if (state == 1)
                {
                    ink = CodeInk.Comment; int close = text.IndexOf("*/", i, StringComparison.Ordinal);
                    if (close < 0) i = text.Length; else { i = close + 2; state = 0; }
                }
                else if (text[i] == '/' && i + 1 < text.Length && text[i + 1] == '/') { ink = CodeInk.Comment; i = text.Length; }
                else if (text[i] == '/' && i + 1 < text.Length && text[i + 1] == '*')
                {
                    ink = CodeInk.Comment; int close = text.IndexOf("*/", i + 2, StringComparison.Ordinal);
                    if (close < 0) { i = text.Length; state = 1; } else i = close + 2;
                }
                else if (text[i] == '#' && text.Substring(0, i).Trim().Length == 0) { ink = CodeInk.Preprocessor; bool tag = Syntax != CodeSyntax.Cpp && text.Substring(i).StartsWith("#tag", StringComparison.Ordinal) && (i + 4 == text.Length || char.IsWhiteSpace(text[i + 4]) || text[i + 4] == '['); i = tag ? i + 4 : text.Length; afterConst = false; }
                else if (text[i] == '"' || text[i] == '\'')
                {
                    ink = CodeInk.String; afterConst = false; afterValue = true; char quote = text[i++];
                    while (i < text.Length) { char ch = text[i++]; if (ch == '\\' && i < text.Length) i++; else if (ch == quote) break; }
                }
                else if (char.IsDigit(text[i]))
                {
                    ink = CodeInk.Number; afterConst = false; afterValue = true; i++; while (i < text.Length && (Identifier(text[i]) || text[i] == '.')) i++;
                }
                else if (char.IsLetter(text[i]) || text[i] == '_')
                {
                    i++; while (i < text.Length && Identifier(text[i])) i++;
                    string word = text.Substring(start, i - start);
                    int following = i; while (following < text.Length && char.IsWhiteSpace(text[following])) following++;
                    int labelColon = following;
                    if (labelColon < text.Length && text[labelColon] == '[') { while (labelColon < text.Length && text[labelColon] != ']') labelColon++; if (labelColon < text.Length) labelColon++; }
                    else while (labelColon < text.Length && char.IsDigit(text[labelColon])) labelColon++;
                    while (labelColon < text.Length && char.IsWhiteSpace(text[labelColon])) labelColon++;
                    bool label = Syntax != CodeSyntax.Cpp && start == labelStart && labelColon < text.Length && text[labelColon] == ':' && (labelColon + 1 == text.Length || text[labelColon + 1] != ':') && word != "public" && word != "private" && word != "protected" && word != "internal";
                    if (Syntax == CodeSyntax.VoidScript && attributeDepth > 0 && attributeArguments == 0) ink = CodeInk.Attribute;
                    else if (label) ink = CodeInk.Label;
                    else if (enumBody && enumName) { ink = CodeInk.EnumMember; enumName = false; }
                    else if (word == "event" && Syntax == CodeSyntax.VoidScript) ink = CodeInk.Event;
                    else if (word == "true" || word == "false" || word == "null") ink = CodeInk.Number;
                    else if ((Syntax == CodeSyntax.Cpp ? CppKeywords.Contains(word) : CodeLanguage.Keywords.Contains(word)) || (Syntax != CodeSyntax.Cpp && CodeLanguage.IsInstruction(word))) ink = CodeInk.Keyword;
                    else if (CodeLanguage.LiteralTypes.Contains(word)) ink = afterConst ? CodeInk.Keyword : CodeInk.Type;
                    else { int next = i; while (next < text.Length && char.IsWhiteSpace(text[next])) next++; if (next < text.Length && text[next] == '(') ink = CodeInk.Function; else if (_localTypes.Contains(word) || CodeLanguage.IsTypeName(word) || Syntax == CodeSyntax.Cpp && char.IsUpper(word[0])) ink = CodeInk.Type; }
                    if (word == "enum" && Syntax != CodeSyntax.Cpp && attributeDepth == 0) enumHeader = true;
                    afterConst = word == "const"; afterValue = word != "return" && word != "goto";
                }
                else
                {
                    if (Syntax == CodeSyntax.VoidScript && !char.IsWhiteSpace(text[i]))
                    {
                        char punctuation = text[i];
                        if (punctuation == '[')
                        {
                            int next = i + 1; while (next < text.Length && char.IsWhiteSpace(text[next])) next++;
                            bool nameFollows = next == text.Length || char.IsLetter(text[next]) || text[next] == '_' || text[next] == '[';
                            if (attributeDepth > 0) attributeDepth = Math.Min(1023, attributeDepth + 1);
                            else if (!afterValue && nameFollows) attributeDepth = 1;
                            afterValue = attributeDepth == 0;
                        }
                        else if (punctuation == ']')
                        {
                            if (attributeDepth > 0) { attributeDepth--; if (attributeDepth == 0) attributeArguments = 0; afterValue = false; }
                            else afterValue = true;
                        }
                        else if (punctuation == '(') { if (attributeDepth > 0) attributeArguments = Math.Min(1023, attributeArguments + 1); afterValue = false; }
                        else if (punctuation == ')') { if (attributeArguments > 0) attributeArguments--; afterValue = true; }
                        else afterValue = punctuation != ',' && punctuation != ';' && punctuation != '{' && punctuation != '}' && punctuation != ':';
                    }
                    if (Syntax != CodeSyntax.Cpp)
                    {
                        if (text[i] == '{' && enumHeader) { enumHeader = false; enumBody = enumName = true; }
                        else if (text[i] == '}' && enumBody) enumBody = enumName = false;
                        else if (text[i] == ',' && enumBody) enumName = true;
                    }
                    if (!char.IsWhiteSpace(text[i])) afterConst = false; i++; while (i < text.Length && char.IsWhiteSpace(text[i])) i++;
                }
                line.Runs.Add(new CodeRun { Start = start, End = i, Ink = ink, BaseInk = ink });
            }
            line.StateOut = state | (afterConst ? 2 : 0) | (enumHeader ? 4 : 0) | (enumBody ? 8 : 0) | (enumName ? 16 : 0) | (afterValue ? 32 : 0) | (attributeArguments << 6) | (attributeDepth << 16);
        }
    }
    internal struct CodeSelection
    {
        internal int Anchor, Caret, VirtualColumn, VirtualAnchor;
        internal int Left => Math.Min(Anchor, Caret);
        internal int Right => Math.Max(Anchor, Caret);
        internal CodeSelection(int anchor, int caret, int virtualColumn = -1) { Anchor = anchor; Caret = caret; VirtualColumn = virtualColumn; VirtualAnchor = -1; }
    }
}

