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
  if(LIBYAML_FOUND)
    target_sources(csp_tests PRIVATE yaml.c)
    target_compile_definitions(csp_tests PRIVATE CSP_HAVE_LIBYAML=1)
  endif()
  if(LIBZMQ_FOUND)
    target_sources(csp_tests PRIVATE zmqhub.c)
    target_include_directories(csp_tests PRIVATE ${LIBZMQ_INCLUDE_DIRS})
    target_link_libraries(csp_tests PRIVATE ${LIBZMQ_LIBRARIES})
  endif()
endif()
