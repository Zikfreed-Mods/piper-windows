# Remplace libpiper/src/main/CMakeLists.txt de piper1-gpl.
add_executable(piper_exe main.cpp piper.manifest)
set_target_properties(piper_exe PROPERTIES OUTPUT_NAME piper)
target_link_libraries(piper_exe PRIVATE piper)
install(TARGETS piper_exe RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
