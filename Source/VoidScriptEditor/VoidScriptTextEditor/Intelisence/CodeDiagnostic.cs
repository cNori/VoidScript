using System;
using System.Collections.Generic;
using System.IO;

namespace VoidScript.Editor
{
    // Visual Studio's file(line,column): severity CODE: message is the wire format.
    internal sealed class CodeDiagnostic
    {
        internal string File, Severity = "error", Code = "", Message, Raw;
        internal int Line, Column, EndLine, EndColumn;
        internal bool HasLocation => Line > 0 && Column > 0;
        internal string Display => HasLocation ? File + "(" + Line + "," + Column + "): " + Severity + " " + Code + ": " + Message : File + ": " + Severity + " " + Code + ": " + Message;
        internal static bool SameFile(string a, string b)
        {
            if (string.IsNullOrEmpty(a) || string.IsNullOrEmpty(b)) return false;
            try { return string.Equals(Path.GetFullPath(a), Path.GetFullPath(b), StringComparison.OrdinalIgnoreCase); }
            catch (ArgumentException) { return string.Equals(a, b, StringComparison.OrdinalIgnoreCase); }
        }
        private static int ReadNumber(string text, int start)
        { int end = start; while (end < text.Length && char.IsDigit(text[end])) end++; return end > start && int.TryParse(text.Substring(start, end - start), out var value) ? value : 0; }
        private static void NormalizeLegacyMessage(CodeDiagnostic diagnostic)
        {
            string text = diagnostic.Message;
            if (text.StartsWith("error ", StringComparison.OrdinalIgnoreCase) || text.StartsWith("warning ", StringComparison.OrdinalIgnoreCase))
            { int codeEnd = text.IndexOf(':'); if (codeEnd >= 0) text = text.Substring(codeEnd + 1).TrimStart(); }
            if (text.StartsWith("line ", StringComparison.OrdinalIgnoreCase))
            {
                int columnAt = text.IndexOf("column ", StringComparison.OrdinalIgnoreCase);
                int detailAt = columnAt < 0 ? -1 : text.IndexOf(':', columnAt);
                if (detailAt >= 0)
                {
                    if (!diagnostic.HasLocation) { diagnostic.Line = ReadNumber(text, 5); diagnostic.Column = ReadNumber(text, columnAt + 7); }
                    text = text.Substring(detailAt + 1).TrimStart();
                }
            }
            diagnostic.Message = text;
        }
        internal static CodeDiagnostic Parse(string text, string defaultFile)
        {
            if (string.IsNullOrWhiteSpace(text)) return null;
            var diagnostic = new CodeDiagnostic { File = defaultFile, Raw = text, Message = text };
            int marker = -1; string severity = "error";
            foreach (var candidate in new[] {"error", "warning", "info", "note"})
            {
                int found = text.IndexOf(": " + candidate + " ", StringComparison.OrdinalIgnoreCase);
                if (found >= 0 && (marker < 0 || found < marker)) { marker = found; severity = candidate; }
            }
            if (marker >= 0)
            {
                string prefix = text.Substring(0, marker).Trim(); int open = prefix.LastIndexOf('(');
                if (prefix.EndsWith(")", StringComparison.Ordinal) && open >= 0)
                {
                    var positions = prefix.Substring(open + 1, prefix.Length - open - 2).Split(',');
                    if (positions.Length >= 1 && int.TryParse(positions[0], out var line))
                    {
                        if (open > 0) diagnostic.File = prefix.Substring(0, open); diagnostic.Line = line; diagnostic.Column = positions.Length > 1 && int.TryParse(positions[1], out var col) ? col : 1;
                        if (positions.Length == 4) { int.TryParse(positions[2], out diagnostic.EndLine); int.TryParse(positions[3], out diagnostic.EndColumn); }
                    }
                }
                else if (prefix.Length > 0) diagnostic.File = prefix;
                diagnostic.Severity = severity;
                string body = text.Substring(marker + severity.Length + 3); int colon = body.IndexOf(':');
                if (colon >= 0) { diagnostic.Code = body.Substring(0, colon).Trim(); diagnostic.Message = body.Substring(colon + 1).Trim(); }
                else diagnostic.Message = body.Trim();
                NormalizeLegacyMessage(diagnostic); return diagnostic;
            }
            // Compatibility for the parser's pre-existing location-bearing messages.
            int lineAt = text.IndexOf("line ", StringComparison.OrdinalIgnoreCase), columnAt = text.IndexOf("column ", StringComparison.OrdinalIgnoreCase);
            if (lineAt >= 0 && columnAt >= 0) { diagnostic.Line = ReadNumber(text, lineAt + 5); diagnostic.Column = ReadNumber(text, columnAt + 7); }
            int header = text.IndexOf(':'); string first = header >= 0 ? text.Substring(0, header) : "";
            if (first.StartsWith("warning ", StringComparison.OrdinalIgnoreCase)) { diagnostic.Severity = "warning"; diagnostic.Code = first.Substring(8).Trim(); }
            else if (first.StartsWith("error ", StringComparison.OrdinalIgnoreCase)) diagnostic.Code = first.Substring(6).Trim();
            if (header >= 0 && (first.StartsWith("error ", StringComparison.OrdinalIgnoreCase) || first.StartsWith("warning ", StringComparison.OrdinalIgnoreCase))) diagnostic.Message = text.Substring(header + 1).Trim();
            NormalizeLegacyMessage(diagnostic); return diagnostic;
        }
        internal static List<CodeDiagnostic> ParseAll(IEnumerable<string> messages, string defaultFile)
        {
            var result = new List<CodeDiagnostic>();
            foreach (var message in messages)
            {
                foreach (var line in (message ?? "").Replace("\r", "").Split('\n'))
                {
                    if (string.IsNullOrWhiteSpace(line)) continue;
                    if (result.Count > 0 && line.IndexOf(": error ", StringComparison.OrdinalIgnoreCase) < 0 && line.IndexOf(": warning ", StringComparison.OrdinalIgnoreCase) < 0 && line.IndexOf(": info ", StringComparison.OrdinalIgnoreCase) < 0 && line.IndexOf(": note ", StringComparison.OrdinalIgnoreCase) < 0 && !line.StartsWith("error ", StringComparison.OrdinalIgnoreCase) && !line.StartsWith("warning ", StringComparison.OrdinalIgnoreCase))
                    { result[result.Count - 1].Message += "\n" + line; continue; }
                    var diagnostic = Parse(line, defaultFile); if (diagnostic != null) result.Add(diagnostic);
                }
            }
            return result;
        }
        internal int Offset(string source)
        {
            if (!HasLocation) return 0; int start = 0;
            for (int line = 1; line < Line; line++) { int next = source.IndexOf('\n', start); if (next < 0) return source.Length; start = next + 1; }
            int end = source.IndexOf('\n', start); if (end < 0) end = source.Length;
            return Math.Min(end, start + Math.Max(0, Column - 1));
        }
    }
}
