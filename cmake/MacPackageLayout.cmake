if(CPACK_GENERATOR STREQUAL "DragNDrop")
    # Finder needs the app next to the Applications shortcut at the image root.
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY OFF)
endif()
