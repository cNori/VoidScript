# VoidScript

A language and source format for visual scripting, with typed Void Assembly, an interpreter, generated C++ and Flax editor integration.

## Documentation

Read the [local documentation](wiki/Home.md) or the published [VoidScript wiki](https://github.com/cNori/VoidScript/wiki/Home).

For C++ work, start with the [source map](wiki/Source-Map.md) and [development guide](wiki/Development.md).

- [VoidScript language](https://github.com/cNori/VoidScript/wiki/VoidScript)
- [Void Assembly](https://github.com/cNori/VoidScript/wiki/Void-Assembly)
- [Templates, arrays and groups](https://github.com/cNori/VoidScript/wiki/VoidScript-Templates)
- [Project settings](https://github.com/cNori/VoidScript/wiki/Projects)
- [Native reflection](https://github.com/cNori/VoidScript/wiki/Native-Reflection)
- [Flax integration](https://github.com/cNori/VoidScript/wiki/Flax-Integration)
- [Development and validation](https://github.com/cNori/VoidScript/wiki/Development)

Current execution backends are the interpreter and generated C++. Direct x86, WebAssembly and GPU emission remain target designs. See each feature page for implementation limits.

Standard source is in Content/Standard; maintained examples are in Content/Examples. Core language/runtime code is under Source/VoidScript/Core, with Flax adapters in Host and VoidScriptEditor.
