# Run by hand: needs an RVZ and its ISO.
add_executable(gc-disc-compare disc_compare.cpp)
target_link_libraries(gc-disc-compare PRIVATE starlet_disc)

add_executable(gc-ram-tracking-test ram_tracking_run.cpp)
target_link_libraries(gc-ram-tracking-test PRIVATE gcrt)
add_test(NAME ram_tracking COMMAND gc-ram-tracking-test)

add_executable(gc-virtual-memory-test virtual_memory_run.cpp)
target_link_libraries(gc-virtual-memory-test PRIVATE gcrt)
add_test(NAME virtual_memory COMMAND gc-virtual-memory-test)

add_executable(gc-gx-sync-test gx_sync_run.cpp)
target_link_libraries(gc-gx-sync-test PRIVATE gcrt)
add_test(NAME gx_sync COMMAND gc-gx-sync-test)

add_executable(gc-gx-lifetime-test gx_lifetime_run.cpp)
target_link_libraries(gc-gx-lifetime-test PRIVATE gcrt)
add_test(NAME gx_lifetime COMMAND gc-gx-lifetime-test)

add_executable(gc-gx-pending-finish-test gx_pending_finish_run.cpp)
target_link_libraries(gc-gx-pending-finish-test PRIVATE gcrt)
add_test(NAME gx_pending_finish COMMAND gc-gx-pending-finish-test)

add_executable(gc-gx-breakpoint-test gx_breakpoint_run.cpp)
target_link_libraries(gc-gx-breakpoint-test PRIVATE gcrt)
add_test(NAME gx_breakpoint COMMAND gc-gx-breakpoint-test)
add_test(NAME gx_breakpoint_threaded COMMAND gc-gx-breakpoint-test threaded)

add_executable(gc-gx-fifo-test gx_fifo_run.cpp)
target_link_libraries(gc-gx-fifo-test PRIVATE gcrt)
add_test(NAME gx_fifo COMMAND gc-gx-fifo-test)

add_executable(gc-draw-rate-test draw_rate_run.cpp)
target_link_libraries(gc-draw-rate-test PRIVATE gcrt)
add_test(NAME draw_rate COMMAND gc-draw-rate-test)

add_executable(gc-vi-picture-test vi_picture_run.cpp)
target_link_libraries(gc-vi-picture-test PRIVATE gcrt)
add_test(NAME vi_picture COMMAND gc-vi-picture-test)

add_executable(gc-vi-slip-test vi_slip_run.cpp)
target_link_libraries(gc-vi-slip-test PRIVATE gcrt)
add_test(NAME vi_slip COMMAND gc-vi-slip-test)

add_executable(gc-boot-region-test boot_region_run.cpp)
target_link_libraries(gc-boot-region-test PRIVATE gcrt)
add_test(NAME boot_region COMMAND gc-boot-region-test "${CMAKE_CURRENT_BINARY_DIR}")

add_executable(gc-boot-clock-test boot_clock_run.cpp)
target_link_libraries(gc-boot-clock-test PRIVATE gcrt)
add_test(NAME boot_clock COMMAND gc-boot-clock-test "${CMAKE_CURRENT_BINARY_DIR}")

add_executable(gc-dsp-poll-test dsp_poll_run.cpp)
target_link_libraries(gc-dsp-poll-test PRIVATE gcrt)
add_test(NAME dsp_poll COMMAND gc-dsp-poll-test)

add_executable(gc-ai-dma-test ai_dma_run.cpp)
target_link_libraries(gc-ai-dma-test PRIVATE gcrt)
add_test(NAME ai_dma COMMAND gc-ai-dma-test)

add_executable(gc-ai-clock-test ai_clock_run.cpp)
target_link_libraries(gc-ai-clock-test PRIVATE gcrt)
add_test(NAME ai_clock COMMAND gc-ai-clock-test)

add_executable(gc-hollywood-test hollywood_run.cpp)
target_include_directories(gc-hollywood-test PRIVATE ../runtime/src)
target_link_libraries(gc-hollywood-test PRIVATE gcrt)
add_test(NAME hollywood COMMAND gc-hollywood-test)

add_executable(gc-input-test input_run.cpp)
target_link_libraries(gc-input-test PRIVATE gcrt)
add_test(NAME input_script COMMAND gc-input-test)
add_executable(gc-si-test si_run.cpp)
target_link_libraries(gc-si-test PRIVATE gcrt)
add_test(NAME si COMMAND gc-si-test)

# Starlet's pinned zstd with its compressor, to write test images.
set(gc_zstd_lib "${GC_STARLET_DIR}/third_party/zstd/lib")
file(GLOB gc_zstd_compress "${gc_zstd_lib}/compress/*.c")
add_library(gc_zstd_compress STATIC ${gc_zstd_compress})
target_link_libraries(gc_zstd_compress PUBLIC starlet_zstd)
add_executable(gc-rvz-zstd-test rvz_zstd_run.cpp)
target_link_libraries(gc-rvz-zstd-test PRIVATE starlet_disc gc_zstd_compress)
add_test(NAME rvz_zstd COMMAND gc-rvz-zstd-test "${CMAKE_CURRENT_BINARY_DIR}")
add_executable(gc-rvz-zstd rvz_tool.cpp)
target_link_libraries(gc-rvz-zstd PRIVATE starlet_disc gc_zstd_compress)

if(TARGET gekko-recomp)
    add_executable(gc-ppc-gen ppc_gen.cpp)
    set(ppc_dir "${CMAKE_CURRENT_BINARY_DIR}/ppc")
    file(MAKE_DIRECTORY "${ppc_dir}")
    add_custom_command(OUTPUT "${ppc_dir}/tests.dol" "${ppc_dir}/symbols.txt"
        COMMAND gc-ppc-gen "${ppc_dir}/tests.dol" "${ppc_dir}/symbols.txt"
        DEPENDS gc-ppc-gen ppc_tests.hpp)
    gekko_recompile(gc_ppc_code DOL "${ppc_dir}/tests.dol" SYMBOLS "${ppc_dir}/symbols.txt" FILES 1 FLAGS --exact)
    add_executable(gc-ppc-tests ppc_run.cpp)
    target_link_libraries(gc-ppc-tests PRIVATE gc_ppc_code)
    add_test(NAME ppc_instructions COMMAND gc-ppc-tests)
    gekko_recompile(gc_ppc_calls_code DOL "${ppc_dir}/tests.dol" SYMBOLS "${ppc_dir}/symbols.txt" FILES 1)
    add_executable(gc-ppc-calls-test ppc_run.cpp)
    target_link_libraries(gc-ppc-calls-test PRIVATE gc_ppc_calls_code)
    add_test(NAME preserved_registers COMMAND gc-ppc-calls-test --only preserved_registers)

    add_executable(gc-discover-test discover_run.cpp ../recompiler/discover.cpp ../recompiler/image.cpp
        ../recompiler/module_entries.cpp ../recompiler/ppc.cpp)
    target_include_directories(gc-discover-test PRIVATE ../recompiler)
    target_link_libraries(gc-discover-test PRIVATE starlet_disc)
    add_test(NAME discover COMMAND gc-discover-test)

    add_executable(gc-register-flow-test register_flow_run.cpp ../recompiler/program.cpp ../recompiler/register_flow.cpp
        ../recompiler/spin_loop.cpp ../recompiler/discover.cpp ../recompiler/image.cpp ../recompiler/module_entries.cpp
        ../recompiler/ppc.cpp)
    target_include_directories(gc-register-flow-test PRIVATE ../recompiler)
    target_link_libraries(gc-register-flow-test PRIVATE starlet_disc)
    add_test(NAME register_flow COMMAND gc-register-flow-test)

    add_executable(gc-spin-loop-test spin_loop_run.cpp ../recompiler/spin_loop.cpp ../recompiler/image.cpp
        ../recompiler/ppc.cpp)
    target_include_directories(gc-spin-loop-test PRIVATE ../recompiler)
    target_link_libraries(gc-spin-loop-test PRIVATE gcrt starlet_disc)
    add_test(NAME spin_loop COMMAND gc-spin-loop-test)
endif()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME triage COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/triage_test.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tools/triage.py")
    add_test(NAME compare_runs COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/compare_runs_test.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tools/compare_runs.py")
endif()
