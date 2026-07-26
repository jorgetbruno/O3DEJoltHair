o3de_pal_dir(pal_dir ${CMAKE_CURRENT_LIST_DIR}/Platform/${PAL_PLATFORM_NAME} "${gem_restricted_path}" "${gem_path}" "${gem_parent_relative_path}")

include(${pal_dir}/PAL_${PAL_PLATFORM_NAME_LOWERCASE}.cmake)

# Hair runs on Jolt's DirectX 12 compute backend, which only exists on Windows. On any
# other platform the gem builds to nothing rather than to a component that cannot work.
if(NOT PAL_TRAIT_JOLTHAIR_SUPPORTED)
    return()
endif()

ly_add_target(
    NAME ${gem_name}.API INTERFACE
    NAMESPACE Gem
    FILES_CMAKE
        jolthair_api_files.cmake
        ${pal_dir}/jolthair_api_files.cmake
    INCLUDE_DIRECTORIES
        INTERFACE
            Include
    BUILD_DEPENDENCIES
        INTERFACE
            AZ::AzCore
            AZ::AzFramework
            Gem::JoltPhysics.API
)

ly_add_target(
    NAME ${gem_name}.Private.Object STATIC
    NAMESPACE Gem
    FILES_CMAKE
        jolthair_private_files.cmake
        ${pal_dir}/jolthair_private_files.cmake
    TARGET_PROPERTIES
        O3DE_PRIVATE_TARGET TRUE
    INCLUDE_DIRECTORIES
        PRIVATE
            Include
            Source
    BUILD_DEPENDENCIES
        PUBLIC
            AZ::AzCore
            AZ::AzFramework
            Gem::JoltPhysics.API
            # Atom's RHI for the device, and the DX12 interface that publishes its native
            # ID3D12Device - the whole reason hair can share the renderer's device rather
            # than creating a second one and copying every strand across the bus.
            Gem::Atom_RHI.Public
            Gem::Atom_RHI_DX12.Interface
            # RPI for milestone two: the feature processor that draws the strands from
            # the GPU buffer, and the buffer system the positions are copied into.
            Gem::Atom_RPI.Public
)

ly_add_target(
    NAME ${gem_name} ${PAL_TRAIT_MONOLITHIC_DRIVEN_MODULE_TYPE}
    NAMESPACE Gem
    FILES_CMAKE
        jolthair_shared_files.cmake
        ${pal_dir}/jolthair_shared_files.cmake
    INCLUDE_DIRECTORIES
        PUBLIC
            Include
        PRIVATE
            Source
    BUILD_DEPENDENCIES
        PUBLIC
            Gem::${gem_name}.API
        PRIVATE
            Gem::${gem_name}.Private.Object
    RUNTIME_DEPENDENCIES
        Gem::JoltPhysics
)

# --- Runtime files Jolt's compute backend needs beside the executable --------------
#
# Two things, neither of which O3DE puts there on its own:
#
# 1. Jolt's precompiled compute shaders (.dxil). ComputeSystem has no default shader
#    loader at all, and these live in the fetched Jolt source tree, which is not a
#    place a shipped binary can read from.
# 2. dxcompiler.dll. Jolt does not compile anything at runtime, but it reads the
#    shaders' reflection data through DXC to work out their binding slots. O3DE ships
#    the DLL under bin/.../Builders, which is not on the executable's search path, so
#    Jolt's LoadLibraryA("dxcompiler.dll") fails and the whole backend refuses to start.
#
# Missing either one is reported as a warning and leaves the gem inert at runtime with
# a message naming the file. It is never a hard configure error: this gem is an
# experiment, and it should not be able to stop a project building.

# The physics gem fetches Jolt in its own directory scope, so its ${joltphysics_SOURCE_DIR}
# is not visible here. FetchContent records the location globally, which is; the build
# tree layout is the fallback for a source-only or externally provided Jolt.
include(FetchContent)
FetchContent_GetProperties(joltphysics SOURCE_DIR jolt_hair_jolt_source)
if(NOT jolt_hair_jolt_source)
    set(jolt_hair_jolt_source "${CMAKE_BINARY_DIR}/_deps/joltphysics-src")
endif()

set(jolt_hair_shader_dir "${jolt_hair_jolt_source}/Jolt/Shaders")
file(GLOB jolt_hair_shaders "${jolt_hair_shader_dir}/Hair*.dxil")
if(jolt_hair_shaders)
    ly_add_target_files(
        TARGETS ${gem_name}
        FILES ${jolt_hair_shaders}
        OUTPUT_SUBDIRECTORY JoltHairShaders
    )
else()
    message(WARNING
        "JoltHair: no Hair*.dxil found in '${jolt_hair_shader_dir}'. The gem will build, but hair "
        "will report at runtime that its shaders were not deployed.")
endif()

set(jolt_hair_dxc "${LY_ROOT_FOLDER}/bin/${PAL_PLATFORM_NAME}/profile/Default/Builders/DirectXShaderCompiler/dxcompiler.dll")
if(EXISTS "${jolt_hair_dxc}")
    ly_add_target_files(
        TARGETS ${gem_name}
        FILES "${jolt_hair_dxc}"
    )
else()
    message(WARNING
        "JoltHair: dxcompiler.dll not found at '${jolt_hair_dxc}'. Hair will report at runtime that "
        "it could not start its compute backend.")
endif()

ly_add_source_properties(
    SOURCES
        Source/JoltHairModule.cpp
    PROPERTY COMPILE_DEFINITIONS
        VALUES
            O3DE_GEM_NAME=${gem_name}
            O3DE_GEM_VERSION=${gem_version}
)

ly_create_alias(NAME ${gem_name}.Clients NAMESPACE Gem TARGETS Gem::${gem_name})
ly_create_alias(NAME ${gem_name}.Unified NAMESPACE Gem TARGETS Gem::${gem_name})
ly_create_alias(NAME ${gem_name}.Clients.API NAMESPACE Gem TARGETS Gem::${gem_name}.API)
ly_create_alias(NAME ${gem_name}.Unified.API NAMESPACE Gem TARGETS Gem::${gem_name}.API)

# Deliberately no Servers alias: a dedicated server has no renderer, so it has no device
# to lend and nothing to draw. This is the payoff for hair being its own gem - the
# physics gem stays free of any Atom dependency.
o3de_add_variant_dependencies_for_gem_dependencies(GEM_NAME ${gem_name} VARIANTS Clients Unified)

if(PAL_TRAIT_BUILD_HOST_TOOLS)
    ly_add_target(
        NAME ${gem_name}.Editor.API INTERFACE
        NAMESPACE Gem
        FILES_CMAKE
            jolthair_editor_api_files.cmake
            ${pal_dir}/jolthair_editor_api_files.cmake
        INCLUDE_DIRECTORIES
            INTERFACE
                Include
        BUILD_DEPENDENCIES
            INTERFACE
                AZ::AzToolsFramework
                Gem::JoltPhysics.API
    )

    ly_add_target(
        NAME ${gem_name}.Editor.Private.Object STATIC
        NAMESPACE Gem
        AUTOMOC
        FILES_CMAKE
            jolthair_editor_private_files.cmake
        TARGET_PROPERTIES
            O3DE_PRIVATE_TARGET TRUE
        INCLUDE_DIRECTORIES
            PRIVATE
                Include
                Source
        BUILD_DEPENDENCIES
            PUBLIC
                AZ::AzCore
                AZ::AzFramework
                AZ::AzToolsFramework
                Gem::JoltPhysics.API
                ${gem_name}.Private.Object
    )

    ly_add_target(
        NAME ${gem_name}.Editor GEM_MODULE
        NAMESPACE Gem
        AUTOMOC
        FILES_CMAKE
            jolthair_editor_shared_files.cmake
        INCLUDE_DIRECTORIES
            PRIVATE
                Source
            PUBLIC
                Include
        BUILD_DEPENDENCIES
            PUBLIC
                Gem::${gem_name}.Editor.API
            PRIVATE
                Gem::${gem_name}.Editor.Private.Object
        RUNTIME_DEPENDENCIES
            Gem::JoltPhysics.Editor
    )

    ly_create_alias(NAME ${gem_name}.Tools NAMESPACE Gem TARGETS Gem::${gem_name}.Editor)
    ly_create_alias(NAME ${gem_name}.Builders NAMESPACE Gem TARGETS Gem::${gem_name}.Editor)
    ly_create_alias(NAME ${gem_name}.Tools.API NAMESPACE Gem TARGETS Gem::${gem_name}.Editor.API)
    ly_create_alias(NAME ${gem_name}.Builders.API NAMESPACE Gem TARGETS Gem::${gem_name}.Editor.API)

    o3de_add_variant_dependencies_for_gem_dependencies(GEM_NAME ${gem_name} VARIANTS Tools Builders)
endif()

if(PAL_TRAIT_BUILD_TESTS_SUPPORTED)
    if(PAL_TRAIT_JOLTHAIR_TEST_SUPPORTED)
        ly_add_target(
            NAME ${gem_name}.Tests ${PAL_TRAIT_TEST_TARGET_TYPE}
            NAMESPACE Gem
            FILES_CMAKE
                jolthair_tests_files.cmake
            INCLUDE_DIRECTORIES
                PRIVATE
                    Tests
                    Source
                    Include
            BUILD_DEPENDENCIES
                PRIVATE
                    AZ::AzTest
                    AZ::AzFramework
                    Gem::${gem_name}.Private.Object
        )

        ly_add_googletest(
            NAME Gem::${gem_name}.Tests
        )
    endif()
endif()
