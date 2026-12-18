target_sources(csp PRIVATE
  csp_clock.c
  csp_queue.c
  csp_semaphore.c
  csp_time.c
  pthread_queue.c
  )

if(CSP_QNX)
  # QNX differs from the other POSIX systems in two places: the system
  # hooks, and <endian.h>, which ../qnx/endian.h provides. Both live in
  # src/arch/qnx so that the Waf and Meson builds, which take every file
  # in this directory, do not pick them up.
  target_sources(csp PRIVATE ../qnx/csp_system.c)
  target_include_directories(csp PRIVATE ../qnx)
else()
  target_sources(csp PRIVATE csp_system.c)
endif()

find_package(Threads REQUIRED)
target_link_libraries(csp PRIVATE Threads::Threads)
