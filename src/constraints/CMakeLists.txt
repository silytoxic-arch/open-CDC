add_library(opencdc_constraints STATIC
    Sdc.cpp
    Lpf.cpp
    Nextpnr.cpp
    Lpf.h
    Nextpnr.h
    Sdc.h)

target_link_libraries(opencdc_constraints PUBLIC opencdc_core opencdc_graph)

if(APPLE)
    find_library(OPENCDC_TCL_FRAMEWORK Tcl REQUIRED)
    target_sources(opencdc_constraints PRIVATE TclBuiltins.cpp TclBuiltins.h TclSourceEncoding.cpp TclSourceEncoding.h)
    target_link_libraries(opencdc_constraints PRIVATE "${OPENCDC_TCL_FRAMEWORK}")
    target_compile_definitions(opencdc_constraints PRIVATE OPENCDC_HAS_TCL_REGEXP=1)
    set_source_files_properties(TclBuiltins.cpp TclSourceEncoding.cpp PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
endif()

opencdc_set_warnings(opencdc_constraints)
