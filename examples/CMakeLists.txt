function(yopp_example NAME)
  add_executable(${NAME} ${NAME}/main.cpp)
  target_link_libraries(${NAME} PRIVATE yopp)
  if(MINGW)
    # Self-contained binaries: no libstdc++/libgcc DLLs needed on PATH.
    target_link_options(${NAME} PRIVATE -static)
  endif()
endfunction()

yopp_example(hello)
yopp_example(counter)
yopp_example(layouts)
yopp_example(gpu)

# These examples depend on service backends (net / secure / fs / device / tray /
# dialogs / pty) that only have Win32 implementations so far. Build them only
# where those services exist.
if(NOT YOPP_LINUX)
  yopp_example(devices)
  yopp_example(conduish)
  yopp_example(gallery)
  yopp_example(pro)
  yopp_example(terminal)
endif()
