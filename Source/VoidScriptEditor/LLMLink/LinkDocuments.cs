using System.Collections.Concurrent;

namespace VoidScript.Editor
{
    // The pipe owns document tracking. Only the editor thread consumes updates.
    internal sealed class LinkDocuments
    {
        internal sealed record Update(string Path, string Source, string ExpectedSource, bool Saved);
        private readonly ConcurrentQueue<Update> _updates = new ConcurrentQueue<Update>();
        private string _path, _source;

        internal void Open(string path, string source)
        {
            // Reopening the linked file replaces that snapshot, while preserving divergent UI edits.
            if (path != null && string.Equals(path, _path, System.StringComparison.OrdinalIgnoreCase))
                Changed(source);
            _path = path;
            _source = source;
        }

        internal void Changed(string source)
        {
            if (_path != null && source != _source)
                _updates.Enqueue(new Update(_path, source, _source, false));
            _source = source;
        }

        internal void Saved(string path, string source, string expectedSource)
        {
            _updates.Enqueue(new Update(path, source, expectedSource, true));
        }

        internal bool TryRead(out Update update) => _updates.TryDequeue(out update);
        internal static string Normalize(string source) => source?.Replace("\r\n", "\n").Replace('\r', '\n');
        internal static bool CanApply(string current, string expected, string incoming) =>
            current == Normalize(expected) || current == Normalize(incoming);
    }
}
