# Each tests/unit/test_*.c and tests/integration/test_*.c is its own Check
# executable registered with CTest. End-to-end tests are shell scripts.
file(GLOB FP_UNIT_TESTS CONFIGURE_DEPENDS unit/test_*.c)
file(GLOB FP_INT_TESTS CONFIGURE_DEPENDS integration/test_*.c)

# Helper program used by process/engine tests.
add_executable(fp_test_helper helpers/fp_test_helper.c)

foreach(src ${FP_UNIT_TESTS} ${FP_INT_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(${name} ${src})
  add_dependencies(${name} fp_test_helper)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit)
  target_compile_definitions(${name} PRIVATE FP_HELPER="$<TARGET_FILE:fp_test_helper>"
    FP_ENGINE_BIN="$<TARGET_FILE:flowpilot-engine>")
  target_link_libraries(${name} PRIVATE flowpilot_core PkgConfig::CHECK)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 300)
endforeach()

file(GLOB FP_E2E_TESTS CONFIGURE_DEPENDS end_to_end/e2e_*.sh)
foreach(script ${FP_E2E_TESTS})
  get_filename_component(name ${script} NAME_WE)
  add_test(NAME ${name} COMMAND bash ${script} $<TARGET_FILE:flowpilot-engine>
           $<TARGET_FILE:flowpilotctl> $<TARGET_FILE:fp_test_helper> $<TARGET_FILE:fp-run>)
  set_tests_properties(${name} PROPERTIES TIMEOUT 300)
endforeach()

# ---- M0 quality gates (read-only checks, no behaviour) ----------------------
add_test(NAME gate_format COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_format.sh)
add_test(NAME gate_no_system COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_no_system.sh)

# GUI smoke: launch + clean exit under Xvfb. Not visual verification.
if(TARGET flowpilot-gui)
  find_program(FP_XVFB_RUN xvfb-run)
  if(FP_XVFB_RUN)
    add_test(NAME gui_smoke COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/gui_smoke.sh
             $<TARGET_FILE:flowpilot-gui> $<TARGET_FILE:flowpilot-engine>
             $<TARGET_FILE:flowpilotctl>)
    set_tests_properties(gui_smoke PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
  endif()
endif()
