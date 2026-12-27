cmake_minimum_required(VERSION 3.7)
project(Filters)

include(filters.cmake)

# Hidden symbols: the mesh_*.c files are in several modules of the same page.
add_definitions(-fpic -fvisibility=hidden)

SET(METAFILE_SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/dmx_metafile.c
        ${CMAKE_CURRENT_SOURCE_DIR}/metafile.c
        ${CMAKE_CURRENT_SOURCE_DIR}/mf_wmf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/mf_emf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/gdi.c
)

SET(METAFILE_INC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_filter(metafile
        "${METAFILE_SRC}"
        ""
        []
        ""
        "${METAFILE_INC}"
        ""
        "1")
