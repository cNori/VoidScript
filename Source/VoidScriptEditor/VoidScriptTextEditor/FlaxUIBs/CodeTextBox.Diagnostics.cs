using System;
using System.Collections.Generic;
using FlaxEngine;

namespace VoidScript.Editor
{
    internal sealed partial class CodeTextBox
    {
        private sealed class ErrorRange { internal CodeDiagnostic Diagnostic; internal int Row, LastRow, Start, End; }
        private readonly List<ErrorRange> _errorRanges = new List<ErrorRange>();
        internal int LastUnderlinedRanges { get; private set; }
        internal void SetDiagnostics(IEnumerable<CodeDiagnostic> diagnostics, string path)
        {
            _errorRanges.Clear(); TooltipText = null; var doc = Document;
            foreach (var diagnostic in diagnostics)
            {
                if (!diagnostic.HasLocation || !CodeDiagnostic.SameFile(diagnostic.File, path) || diagnostic.Line > doc.Lines.Count) continue;
                int start = diagnostic.Offset(_text), row = doc.LineAt(start), end = start;
                if (diagnostic.EndLine > 0) end = new CodeDiagnostic { Line = diagnostic.EndLine, Column = diagnostic.EndColumn }.Offset(_text);
                else
                {
                    var line = doc.Lines[row]; int limit = line.Start + line.Text.Length;
                    while (end < limit && (CodeLanguage.IsIdentifier(_text[end]) || _text[end] == '.')) end++;
                    if (end == start && end < limit) end++;
                }
                _errorRanges.Add(new ErrorRange { Diagnostic = diagnostic, Row = row, LastRow = doc.LineAt(Math.Max(start, end - 1)), Start = start, End = Math.Max(start, end) });
            }
        }
        internal CodeDiagnostic DiagnosticAt(Float2 location)
        {
            if (!TextRectangle.Contains(ref location)) return null;
            var point = location + _viewOffset; int row = Math.Max(0, (int)((point.Y - TextTop) / _lineHeight));
            if (row >= Document.Lines.Count) return null;
            foreach (var range in _errorRanges)
            {
                if (row < range.Row || row > range.LastRow) continue;
                ErrorColumns(range, row, out var a, out var b);
                float x = point.X - Gutter;
                if (x >= a * _cell - 2 && x <= Math.Max(a * _cell + _cell * 0.6f, b * _cell) + 2) return range.Diagnostic;
            }
            return null;
        }
        private void UpdateDiagnosticHover(Float2 location) { TooltipText = DiagnosticAt(location)?.Display; }
        private void ErrorColumns(ErrorRange range, int row, out int a, out int b)
        {
            var line = Document.Lines[row];
            a = line.Columns[Math.Max(0, Math.Min(line.Text.Length, range.Start - line.Start))];
            b = line.Columns[Math.Max(0, Math.Min(line.Text.Length, range.End - line.Start))];
        }
        private void PaintDiagnostics(int row, float y)
        {
            foreach (var range in _errorRanges)
            {
                if (row < range.Row || row > range.LastRow) continue;
                ErrorColumns(range, row, out var a, out var b);
                float left = Math.Max(Gutter, Gutter + a * _cell - _viewOffset.X), right = Math.Min(Width - Bar, Gutter + Math.Max(a * _cell + _cell * 0.6f, b * _cell) - _viewOffset.X);
                if (right <= left) continue;
                LastUnderlinedRanges++; var color = Color.FromRGB(range.Diagnostic.Severity == "warning" ? 0xd7ba7du : range.Diagnostic.Severity == "note" || range.Diagnostic.Severity == "info" ? 0x9cdcfeu : 0xf44747u);
                float baseline = y + _lineHeight - 2;
                for (float x = left; x < right; x += 4)
                { float middle = Math.Min(right, x + 2), end = Math.Min(right, x + 4); Render2D.DrawLine(new Float2(x, baseline), new Float2(middle, baseline - 2), color); Render2D.DrawLine(new Float2(middle, baseline - 2), new Float2(end, baseline), color); }
            }
        }
    }
}
