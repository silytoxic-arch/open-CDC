find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent)
qt_standard_project_setup()

qt_add_executable(opencdc-gui
    main.cpp
    AnalysisController.cpp
    AnalysisController.h
    CdcViews.cpp
    CdcViews.h
    ClockView.cpp
    ClockView.h
    HierarchyModel.cpp
    HierarchyModel.h
    MainWindow.cpp
    MainWindow.h
    MessageModel.cpp
    MessageModel.h
    ProjectEditor.cpp
    ProjectEditor.h
    ReportExport.cpp
    ReportExport.h
    SchematicView.cpp
    SchematicView.h
    SourceViewer.cpp
    SourceViewer.h
    WaiverDialog.cpp
    WaiverDialog.h)

target_link_libraries(opencdc-gui PRIVATE
    opencdc_engine
    opencdc_schematic
    Qt6::Widgets
    Qt6::Concurrent)
opencdc_set_warnings(opencdc-gui)

set_target_properties(opencdc-gui PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON)
if(APPLE)
    add_library(opencdc_project_input STATIC ProjectInputRead.cpp ProjectInputRead.h)
    set_target_properties(opencdc_project_input PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    target_link_libraries(opencdc_project_input PUBLIC opencdc_core)
    opencdc_set_warnings(opencdc_project_input)
    target_link_libraries(opencdc-gui PRIVATE opencdc_project_input)
    target_sources(opencdc-gui PRIVATE ClockTopology.cpp ClockTopology.h ClockReview.cpp ClockReview.h)
    # OpenCDC.app (Contents/MacOS/OpenCDC); the CLI stays bin/opencdc
    set_target_properties(opencdc-gui PROPERTIES
        OUTPUT_NAME "OpenCDC"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/MacOSInfo.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "OpenCDC Analyzer"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.opencdc.analyzer"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_INFO_STRING "OpenCDC Analyzer ${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "OpenCDC maintainers")
endif()

install(TARGETS opencdc-gui
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT ${OPENCDC_COMPONENT}
    BUNDLE DESTINATION . COMPONENT ${OPENCDC_COMPONENT})
if(WIN32 OR APPLE)
    # Runs windeployqt / macdeployqt at install time, so that the installed
    # tree and the packages work without a Qt installation.
    qt_generate_deploy_app_script(
        TARGET opencdc-gui
        OUTPUT_SCRIPT _opencdc_deploy_script
        NO_TRANSLATIONS
        NO_UNSUPPORTED_PLATFORM_ERROR)
    install(SCRIPT ${_opencdc_deploy_script} COMPONENT ${OPENCDC_COMPONENT})
    if(APPLE)
        install(SCRIPT "${PROJECT_SOURCE_DIR}/cmake/MacDeployPrune.cmake" COMPONENT ${OPENCDC_COMPONENT})
        set(_opencdc_macos_deploy_args
            "-DGUI_BUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DAPP_OUTPUT_DIR=${PROJECT_BINARY_DIR}/local-macos/$<CONFIG>"
            "-DAPP_CONFIG=$<CONFIG>"
            "-DAPP_COMPONENT=${OPENCDC_COMPONENT}")
        if(DEFINED _opencdc_macos_scratch_dir)
            file(MAKE_DIRECTORY "${_opencdc_macos_scratch_dir}/deploy")
            list(APPEND _opencdc_macos_deploy_args "-DAPP_STAGING_ROOT=${_opencdc_macos_scratch_dir}/deploy")
        endif()
        add_custom_target(opencdc-macos-app
            COMMAND "${CMAKE_COMMAND}" ${_opencdc_macos_deploy_args}
                -P "${PROJECT_SOURCE_DIR}/cmake/MacDevelopmentApp.cmake"
            DEPENDS opencdc-gui
            USES_TERMINAL
            VERBATIM)
        add_custom_target(opencdc-macos-app-checked
            COMMAND "${CMAKE_COMMAND}"
                ${_opencdc_macos_deploy_args}
                "-DAPP_STARTUP_CHECK=${PROJECT_SOURCE_DIR}/tools/macos/check-app-launch.sh"
                -P "${PROJECT_SOURCE_DIR}/cmake/MacDevelopmentApp.cmake"
            DEPENDS opencdc-gui
            USES_TERMINAL
            VERBATIM)
    endif()
endif()
