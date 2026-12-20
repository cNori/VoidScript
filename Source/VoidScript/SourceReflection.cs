using System;

namespace VoidScript
{
    /// <summary>Array initializer layout for source builders and field editing.</summary>
    public enum VEArrayLayout
    {
        /// <summary>Leave the existing source unchanged.</summary>
        Preserve,
        /// <summary>Use an inline initializer up to the element limit; otherwise put each element on a line.</summary>
        Layout,
        /// <summary>Place each array element on its own line.</summary>
        Force1ElementLayout
    }
    /// <summary>Source-tree reflection, scoped to one native parsed document.</summary>
    public sealed class VE_SourceReflect
    {
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VESourceDocument Document { get; }
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_SourceReflect(VESourceDocument document) { Document = document ?? throw new ArgumentNullException(nameof(document)); }
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_container GetContainer(string name) => string.IsNullOrEmpty(Document.GetContainerKind(name)) ? null : new VE_container(Document, name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_lib GetLibrary(string name) => Document.GetContainerKind(name) == "library" ? new VE_lib(Document, name) : null;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_container GetGraph(string name) => Document.GetContainerKind(name) == "graph" ? GetContainer(name) : null;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_container GetBlueprint(string name) => Document.GetContainerKind(name) == "blueprint" ? GetContainer(name) : null;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_container GetStruct(string name) => Document.GetContainerKind(name) == "struct" ? GetContainer(name) : null;
        /// <summary>Finds an enum declaration.</summary>
        public VE_container GetEnum(string name) => Document.GetContainerKind(name) == "enum" ? GetContainer(name) : null;
        /// <summary>Finds an interface declaration.</summary>
        public VE_container GetInterface(string name) => Document.GetContainerKind(name) == "interface" ? GetContainer(name) : null;
        /// <summary>Adds a parsed root declaration.</summary>
        public bool Add(string declaration) => Document.AddDeclaration(declaration);
    }
    /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
    public class VE_container
    {
        /// <summary>The native document that owns this declaration.</summary>
        protected readonly VESourceDocument Document;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string Name { get; }
        internal VE_container(VESourceDocument document, string name) { Document = document; Name = name; }
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string Kind => Document.GetContainerKind(Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string[] Fields => Document.GetFieldNames(Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string[] Declarations => Document.GetDeclarationNames(Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_field GetField(string name) => Array.IndexOf(Fields, name) >= 0 ? new VE_field(Document, Name, name) : null;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public bool AddField(string type, string name, string initializer = "", bool isConst = false, bool isReference = false) => Document.AddField(Name, type, name, initializer, isConst, isReference);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public VE_container GetDeclaration(string name) => string.IsNullOrEmpty(Document.GetContainerKind(Name + "." + name)) ? null : new VE_container(Document, Name + "." + name);
        /// <summary>Adds a parsed member to this container.</summary>
        public bool AddMember(string declaration) => Document.AddMember(Name, declaration);
    }
    /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
    public sealed class VE_lib : VE_container { internal VE_lib(VESourceDocument document, string name) : base(document, name) { } }
    /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
    public sealed class VE_field
    {
        private readonly VESourceDocument _document;
        private readonly string _container;
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string Name { get; }
        internal VE_field(VESourceDocument document, string container, string name) { _document = document; _container = container; Name = name; }
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string Type => _document.GetFieldType(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public bool IsConst => _document.IsFieldConst(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public bool IsReference => _document.IsFieldReference(_container, Name);
        /// <summary>Input/output direction for a node parameter.</summary>
        public string Direction => _document.GetFieldDirection(_container, Name);
        /// <summary>Complete declaration source, including retained attributes.</summary>
        public string Source => _document.GetFieldSource(_container, Name);
        /// <summary>Initializer source without evaluating it.</summary>
        public string Initializer => _document.GetFieldInitializer(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public string ReadString() => _document.ReadStringField(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public bool ReadBoolean() => _document.ReadBooleanField(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public ulong ReadUnsigned() => _document.ReadUnsignedField(_container, Name);
        /// <summary>Accesses or edits the shared parsed VoidScript source tree.</summary>
        public bool FormatArray(VEArrayLayout layout = VEArrayLayout.Layout, int elementsPerLine = 4) => _document.FormatFieldArray(_container, Name, (int)layout, elementsPerLine);
        /// <summary>Replaces the field initializer after parsing it.</summary>
        public bool SetInitializer(string source) => _document.SetFieldInitializer(_container, Name, source);
    }
}