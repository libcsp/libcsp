if(CHECK_FOUND)
  add_executable(csp_tests)
  target_include_directories(csp_tests PRIVATE ${CHECK_INCLUDE_DIRS})
  target_link_libraries(csp_tests PRIVATE csp ${CHECK_LINK_LIBRARIES})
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
    target_link_libraries(csp_tests PRIVATE ${LIBZMQ_LINK_LIBRARIES})
  endif()
endif()
