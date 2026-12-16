#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$root/Binaries/Tools"
case "$(uname -s)" in Darwin) libs="";; *) libs="-ldl";; esac
${CXX:-c++} -std=c++14 -O2 -Wall -Wextra "$root/Tools/VEReflect/Main.cpp" "$root/Source/VoidScript/Core/Text/Source.cpp" "$root/Source/VoidScript/Core/Text/SourceModel.cpp" "$root/Source/VoidScript/Core/Project/Settings.cpp" "$root/Source/VoidScript/Core/Graph/NodeInstance.cpp" "$root/Source/VoidScript/Diagnostic.cpp" -o "$root/Binaries/Tools/VE_Reflect" $libs