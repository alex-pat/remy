
if(NOT BUILD_SERVER_ONLY AND (NOT BUILD_CLIENT_NOUI_ONLY OR BUILD_CLIENT_GUI))
  include(FetchContent)
  set(FETCHCONTENT_UPDATES_DISCONNECTED TRUE)
endif()

if(NOT BUILD_SERVER_ONLY AND NOT BUILD_CLIENT_NOUI_ONLY)
  FetchContent_Declare(ftxui
    GIT_REPOSITORY https://github.com/ArthurSonzogni/ftxui
    GIT_TAG v7.0.3
  )
  FetchContent_MakeAvailable(ftxui)
endif()

if(NOT BUILD_SERVER_ONLY AND BUILD_CLIENT_GUI)
  set(FLTK_BUILD_TEST OFF CACHE BOOL "" FORCE)
  set(FLTK_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(FLTK_BUILD_FLUID OFF CACHE BOOL "" FORCE)
  set(FLTK_BUILD_FLTK_OPTIONS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(fltk
    GIT_REPOSITORY https://github.com/fltk/fltk
    GIT_TAG release-1.4.4
  )
  FetchContent_MakeAvailable(fltk)
endif()

add_definitions(-Werror -pedantic)

# Server
set(REMY_SERVER_TARGET remy-server)
add_executable(${REMY_SERVER_TARGET}
    main-server.cpp
    server.cpp
)

target_link_libraries(${REMY_SERVER_TARGET}
    PRIVATE Boost::coroutine
    PRIVATE Boost::program_options
)

if(WIN32)
  target_link_libraries(${REMY_SERVER_TARGET}
    PRIVATE ws2_32
    PRIVATE mswsock
  )
endif()

set(INSTALL_TARGETS ${REMY_SERVER_TARGET})

# Client
if(NOT BUILD_SERVER_ONLY)
  # Shared client core library
  set(REMY_CLIENT_CORE_TARGET remy-client-core)
  add_library(${REMY_CLIENT_CORE_TARGET} STATIC
      client.cpp
      sys-linux.cpp
  )
  target_link_libraries(${REMY_CLIENT_CORE_TARGET}
      PUBLIC Boost::coroutine
  )

  set(REMY_CLIENT_TARGET remy-client)

  set(REMY_CLIENT_SOURCES
      main-client.cpp
      view-client-noui.cpp
  )

  if(BUILD_CLIENT_NOUI_ONLY)
    add_compile_definitions(BUILD_CLIENT_NOUI_ONLY)
  else()
    list(APPEND REMY_CLIENT_SOURCES view-client-tui.cpp)
  endif()

  add_executable(${REMY_CLIENT_TARGET}
      ${REMY_CLIENT_SOURCES}
  )

  target_link_libraries(${REMY_CLIENT_TARGET}
      PRIVATE ${REMY_CLIENT_CORE_TARGET}
      PRIVATE Boost::program_options
  )

  if(NOT BUILD_CLIENT_NOUI_ONLY)
    target_link_libraries(${REMY_CLIENT_TARGET}
        PRIVATE ftxui::screen
        PRIVATE ftxui::dom
        PRIVATE ftxui::component
    )
  endif()

  list(APPEND INSTALL_TARGETS ${REMY_CLIENT_TARGET})

  # GUI Client (FLTK)
  if(BUILD_CLIENT_GUI)
    set(REMY_CLIENT_GUI_TARGET remy-client-gui)
    add_executable(${REMY_CLIENT_GUI_TARGET}
        main-client-gui.cpp
        view-client-gui.cpp
    )

    target_link_libraries(${REMY_CLIENT_GUI_TARGET}
        PRIVATE ${REMY_CLIENT_CORE_TARGET}
        PRIVATE Boost::program_options
        PRIVATE fltk::fltk
    )

    list(APPEND INSTALL_TARGETS ${REMY_CLIENT_GUI_TARGET})
  endif()
endif()

install(TARGETS
    ${INSTALL_TARGETS}
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
