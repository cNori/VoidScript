cmake_minimum_required(VERSION 3.15)
project(VE_Reflect LANGUAGES CXX)
add_library(VE_Reflect STATIC VE_Reflect.cpp)
target_include_directories(VE_Reflect PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(VE_Reflect PUBLIC cxx_std_14)

option(VE_REFLECT_BUILD_TOOL "Build the standalone native libclang generator" ON)
if(VE_REFLECT_BUILD_TOOL)
    add_executable(VE_ReflectTool ../../Tools/VEReflect/Main.cpp
        ../VoidScript/Core/Text/Source.cpp ../VoidScript/Core/Text/SourceModel.cpp
        ../VoidScript/Core/Project/Settings.cpp ../VoidScript/Core/Graph/NodeInstance.cpp ../VoidScript/Diagnostic.cpp)
    set_target_properties(VE_ReflectTool PROPERTIES OUTPUT_NAME VE_Reflect)
    target_compile_features(VE_ReflectTool PRIVATE cxx_std_14)
    target_link_libraries(VE_ReflectTool PRIVATE ${CMAKE_DL_LIBS})
    if(MSVC)
        target_compile_options(VE_ReflectTool PRIVATE /utf-8)
        target_compile_definitions(VE_ReflectTool PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endif()