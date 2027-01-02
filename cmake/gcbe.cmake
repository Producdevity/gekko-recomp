option(GC_BACKEND "Build the AArch64 backend (gcbe), its loader and runners" ${PROJECT_IS_TOP_LEVEL})
if(NOT GC_BACKEND)
    return()
endif()
set(gcbe_root "${CMAKE_CURRENT_LIST_DIR}/..")

add_library(gcbe_translator STATIC
    ${gcbe_root}/recompiler/a64_backend.cpp
    ${gcbe_root}/recompiler/a64_sched.cpp
    ${gcbe_root}/recompiler/a64_translate.cpp
    ${gcbe_root}/recompiler/discover.cpp
    ${gcbe_root}/recompiler/program.cpp
    ${gcbe_root}/recompiler/register_flow.cpp
    ${gcbe_root}/recompiler/spin_loop.cpp
    ${gcbe_root}/recompiler/image.cpp
    ${gcbe_root}/recompiler/ppc.cpp)
target_include_directories(gcbe_translator PUBLIC ${gcbe_root}/recompiler ${gcbe_root}/backend/include
    ${gcbe_root}/runtime/include "${GC_STARLET_DIR}/include")
target_compile_features(gcbe_translator PUBLIC cxx_std_17)

add_executable(gcbe ${gcbe_root}/recompiler/gcbe_main.cpp ${gcbe_root}/recompiler/module_entries.cpp)
target_link_libraries(gcbe PRIVATE gcbe_translator starlet_disc)

add_library(gcbe_loader STATIC ${gcbe_root}/backend/loader.cpp)
target_include_directories(gcbe_loader PUBLIC ${gcbe_root}/backend/include)
target_link_libraries(gcbe_loader PUBLIC gcrt ${CMAKE_DL_LIBS})

add_library(gcbe_modules STATIC ${gcbe_root}/backend/modules.cpp ${gcbe_root}/backend/module_linker.cpp)
target_link_libraries(gcbe_modules PUBLIC gcbe_loader gcbe_translator)

add_executable(gc-headless-gcbe ${gcbe_root}/tools/headless.cpp)
target_link_libraries(gc-headless-gcbe PRIVATE gcbe_modules)
target_compile_definitions(gc-headless-gcbe PRIVATE GCRT_TRANSLATED)
set_target_properties(gc-headless-gcbe PROPERTIES ENABLE_EXPORTS ON)

function(gcbe_test_images prefix target dol symbols)
    foreach(layout "" "-base")
        add_custom_command(OUTPUT "${prefix}${layout}.gcbe"
            COMMAND gcbe --dol "${dol}" --symbols "${symbols}" ${ARGN} $<$<STREQUAL:${layout},-base>:--no-zero-mem>
                    --out "${prefix}${layout}.gcbe"
            COMMAND_EXPAND_LISTS DEPENDS gcbe "${dol}" "${symbols}")
    endforeach()
    add_custom_target(${target} ALL DEPENDS "${prefix}.gcbe" "${prefix}-base.gcbe")
endfunction()

# NAME runs in the zero-based layout, which macOS does not allow, and NAME_base in the other.
function(gcbe_add_layout_tests name zero base)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME ${name} COMMAND ${zero})
    endif()
    add_test(NAME ${name}_base COMMAND ${base})
    set_tests_properties(${name}_base PROPERTIES ENVIRONMENT "GCRT_NO_ZERO_MEM=1")
endfunction()

if(GC_TESTS AND TARGET gc-ppc-gen)
    set(gcbe_ppc "${CMAKE_BINARY_DIR}/gcbe-ppc")
    file(MAKE_DIRECTORY "${gcbe_ppc}")
    add_custom_command(OUTPUT "${gcbe_ppc}/tests.dol" "${gcbe_ppc}/symbols.txt"
        COMMAND gc-ppc-gen "${gcbe_ppc}/tests.dol" "${gcbe_ppc}/symbols.txt"
        DEPENDS gc-ppc-gen)
    gcbe_test_images("${gcbe_ppc}/tests" gcbe_ppc_image "${gcbe_ppc}/tests.dol" "${gcbe_ppc}/symbols.txt" --exact)
    add_executable(gc-ppc-tests-gcbe ${gcbe_root}/tests/ppc_run.cpp)
    target_link_libraries(gc-ppc-tests-gcbe PRIVATE gcbe_loader)
    target_compile_definitions(gc-ppc-tests-gcbe PRIVATE GCRT_TRANSLATED)
    add_dependencies(gc-ppc-tests-gcbe gcbe_ppc_image)
    gcbe_add_layout_tests(ppc_instructions_gcbe
        "gc-ppc-tests-gcbe;${gcbe_ppc}/tests.gcbe;${gcbe_ppc}/tests-base.gcbe"
        "gc-ppc-tests-gcbe;${gcbe_ppc}/tests-base.gcbe;${gcbe_ppc}/tests.gcbe")
    gcbe_test_images("${gcbe_ppc}/calls" gcbe_ppc_calls_image "${gcbe_ppc}/tests.dol" "${gcbe_ppc}/symbols.txt")
    add_dependencies(gcbe_ppc_calls_image gcbe_ppc_image)
    add_dependencies(gc-ppc-tests-gcbe gcbe_ppc_calls_image)
    gcbe_add_layout_tests(preserved_registers_gcbe
        "gc-ppc-tests-gcbe;--only;preserved_registers;${gcbe_ppc}/calls.gcbe"
        "gc-ppc-tests-gcbe;--only;preserved_registers;${gcbe_ppc}/calls-base.gcbe")
endif()

if(GC_TESTS)
    add_executable(gc-rel-modules-test ${gcbe_root}/tests/rel_modules_run.cpp)
    target_link_libraries(gc-rel-modules-test PRIVATE gcbe_modules)
    set_target_properties(gc-rel-modules-test PROPERTIES ENABLE_EXPORTS ON)
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/rel-modules" "${CMAKE_BINARY_DIR}/rel-modules-base")
    gcbe_add_layout_tests(rel_modules "gc-rel-modules-test;${CMAKE_BINARY_DIR}/rel-modules"
        "gc-rel-modules-test;${CMAKE_BINARY_DIR}/rel-modules-base")
endif()

set(GC_NATIVES_DOL "" CACHE FILEPATH "Luigi's Mansion (GLME01) main.dol for the natives test")
set(GC_NATIVES_SMS_DOL "" CACHE FILEPATH "Super Mario Sunshine (GMSE01) main.dol for its natives in that test")
set(GC_NATIVES_WII_DOL "" CACHE FILEPATH "New Super Mario Bros. Wii (SMNE01 rev 2) main.dol for its natives in that test")
if(GC_TESTS AND GC_NATIVES_DOL)
    set(gcbe_nat "${CMAKE_BINARY_DIR}/gcbe-natives")
    file(MAKE_DIRECTORY "${gcbe_nat}")
    add_executable(gc-natives-gen ${gcbe_root}/tests/natives_gen.cpp)
    target_link_libraries(gc-natives-gen PRIVATE gcbe_translator)
    set(gcbe_nat_games)
    if(GC_NATIVES_SMS_DOL)
        list(APPEND gcbe_nat_games --sunshine "${GC_NATIVES_SMS_DOL}")
    endif()
    if(GC_NATIVES_WII_DOL)
        list(APPEND gcbe_nat_games --wii "${GC_NATIVES_WII_DOL}")
    endif()
    add_custom_command(OUTPUT "${gcbe_nat}/natives.dol" "${gcbe_nat}/symbols.txt"
        COMMAND gc-natives-gen "${GC_NATIVES_DOL}" "${gcbe_nat}/natives.dol" "${gcbe_nat}/symbols.txt" ${gcbe_nat_games}
        DEPENDS gc-natives-gen "${GC_NATIVES_DOL}" ${GC_NATIVES_SMS_DOL} ${GC_NATIVES_WII_DOL})
    gcbe_test_images("${gcbe_nat}/natives" gcbe_natives_image "${gcbe_nat}/natives.dol" "${gcbe_nat}/symbols.txt" --no-natives --exact)
    add_executable(gc-natives-test ${gcbe_root}/tests/natives_run.cpp)
    target_link_libraries(gc-natives-test PRIVATE gcbe_loader)
    if(GC_NATIVES_SMS_DOL)
        target_compile_definitions(gc-natives-test PRIVATE GCBE_NATIVES_SMS_DOL="${GC_NATIVES_SMS_DOL}")
    endif()
    if(GC_NATIVES_WII_DOL)
        target_compile_definitions(gc-natives-test PRIVATE GCBE_NATIVES_WII=1)
    endif()
    add_dependencies(gc-natives-test gcbe_natives_image)
    gcbe_add_layout_tests(natives_exact "gc-natives-test;${gcbe_nat}/natives.gcbe" "gc-natives-test;${gcbe_nat}/natives-base.gcbe")
endif()
foreach(t gcbe_translator gcbe gcbe_loader gcbe_modules)
    target_compile_options(${t} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
endforeach()

if(GC_TESTS)
    set(gcbe_fuzz "${CMAKE_BINARY_DIR}/gcbe-fuzz")
    set(GCBE_FUZZ_SEED 1 CACHE STRING "Seed of the backend differential test program")
    file(MAKE_DIRECTORY "${gcbe_fuzz}")
    add_executable(gc-gcbe-fuzz-gen ${gcbe_root}/tests/gcbe_fuzz_gen.cpp)
    target_link_libraries(gc-gcbe-fuzz-gen PRIVATE gcbe_translator)
    add_custom_command(OUTPUT "${gcbe_fuzz}/fuzz.dol" "${gcbe_fuzz}/symbols.txt" "${gcbe_fuzz}/layout.list"
        COMMAND gc-gcbe-fuzz-gen "${gcbe_fuzz}/fuzz.dol" "${gcbe_fuzz}/symbols.txt" "${gcbe_fuzz}/layout.list" ${GCBE_FUZZ_SEED}
        DEPENDS gc-gcbe-fuzz-gen ${gcbe_root}/tests/gcbe_fuzz.hpp)
    gekko_recompile(gc_gcbe_fuzz_code DOL "${gcbe_fuzz}/fuzz.dol" SYMBOLS "${gcbe_fuzz}/symbols.txt" FILES 4)
    gcbe_test_images("${gcbe_fuzz}/fuzz" gcbe_fuzz_image "${gcbe_fuzz}/fuzz.dol" "${gcbe_fuzz}/symbols.txt")
    gcbe_test_images("${gcbe_fuzz}/fuzz-layout" gcbe_fuzz_layout_image "${gcbe_fuzz}/fuzz.dol" "${gcbe_fuzz}/symbols.txt"
        --layout "${gcbe_fuzz}/layout.list")
    add_executable(gc-gcbe-fuzz ${gcbe_root}/tests/gcbe_fuzz_run.cpp)
    target_link_libraries(gc-gcbe-fuzz PRIVATE gc_gcbe_fuzz_code gcbe_loader)
    add_dependencies(gc-gcbe-fuzz gcbe_fuzz_image gcbe_fuzz_layout_image)
    gcbe_add_layout_tests(gcbe_differential "gc-gcbe-fuzz;${gcbe_fuzz}/fuzz.gcbe;${GCBE_FUZZ_SEED}"
        "gc-gcbe-fuzz;${gcbe_fuzz}/fuzz-base.gcbe;${GCBE_FUZZ_SEED}")
    gcbe_add_layout_tests(gcbe_differential_layout "gc-gcbe-fuzz;${gcbe_fuzz}/fuzz-layout.gcbe;${GCBE_FUZZ_SEED}"
        "gc-gcbe-fuzz;${gcbe_fuzz}/fuzz-layout-base.gcbe;${GCBE_FUZZ_SEED}")
    add_executable(gc-layout-fallback ${gcbe_root}/tests/layout_fallback_run.cpp)
    target_link_libraries(gc-layout-fallback PRIVATE gcbe_translator)
    add_test(NAME layout_fallback COMMAND gc-layout-fallback "${CMAKE_CURRENT_BINARY_DIR}/layout-fallback")
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME layout_tool COMMAND "${Python3_EXECUTABLE}" -I "${gcbe_root}/tests/layout_test.py" $<TARGET_FILE:gcbe> "${gcbe_fuzz}")
    endif()

    gekko_recompile(gc_gcbe_fuzz_exact DOL "${gcbe_fuzz}/fuzz.dol" SYMBOLS "${gcbe_fuzz}/symbols.txt" FILES 4 FLAGS --exact)
    gcbe_test_images("${gcbe_fuzz}/fuzz-exact" gcbe_fuzz_exact_image "${gcbe_fuzz}/fuzz.dol" "${gcbe_fuzz}/symbols.txt" --exact)
    add_executable(gc-gcbe-fuzz-exact ${gcbe_root}/tests/gcbe_fuzz_run.cpp)
    target_link_libraries(gc-gcbe-fuzz-exact PRIVATE gc_gcbe_fuzz_exact gcbe_loader)
    target_compile_definitions(gc-gcbe-fuzz-exact PRIVATE GCBE_FUZZ_EXACT)
    add_dependencies(gc-gcbe-fuzz-exact gcbe_fuzz_exact_image)
    gcbe_add_layout_tests(gcbe_differential_exact "gc-gcbe-fuzz-exact;${gcbe_fuzz}/fuzz-exact.gcbe;${GCBE_FUZZ_SEED}"
        "gc-gcbe-fuzz-exact;${gcbe_fuzz}/fuzz-exact-base.gcbe;${GCBE_FUZZ_SEED}")
endif()
