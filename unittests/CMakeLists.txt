if(CHECK_FOUND)
  add_executable(csp_tests)
  target_link_libraries(csp_tests PRIVATE csp ${CHECK_LIBRARIES})
  target_sources(csp_tests PRIVATE
    main.c
    queue.c
    buffer.c
    can.c
    hmac.c
    route.c
    dedup.c
    wire.c
    kiss.c
  )
  if(LIBZMQ_FOUND)
    target_sources(csp_tests PRIVATE zmqhub.c)
    target_include_directories(csp_tests PRIVATE ${LIBZMQ_INCLUDE_DIRS})
    target_link_libraries(csp_tests PRIVATE ${LIBZMQ_LIBRARIES})
  endif()
endif()

# Linker wrapping needs the queue references in the static archive.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND NOT BUILD_SHARED_LIBS)
  add_executable(csp_conn_rx_test EXCLUDE_FROM_ALL conn_rx.c)
  target_include_directories(csp_conn_rx_test PRIVATE ${csp_inc_src})
  target_link_libraries(csp_conn_rx_test PRIVATE csp csp_common)
  target_link_options(csp_conn_rx_test PRIVATE LINKER:--wrap=csp_queue_enqueue)
endif()
