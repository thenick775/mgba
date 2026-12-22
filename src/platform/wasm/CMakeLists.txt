set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} \
	-O3 \
	-s USE_SDL=2 \
	-s INITIAL_MEMORY=256mb \
	-s EXPORTED_RUNTIME_METHODS=[\"FS\",\"cwrap\",\"addFunction\",\"removeFunction\"] \
	-s ALLOW_TABLE_GROWTH=1 \
	-s ENVIRONMENT='web,worker' \
	-s EXPORT_ES6=1 \
	-s MODULARIZE=1 \
	-s EXPORT_NAME=${CMAKE_PROJECT_NAME} \
	-s MIN_WEBGL_VERSION=2 \
	-s MAX_WEBGL_VERSION=2 \
	-gsource-map \
	--flto \
	--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/pre.js \
	--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/shaders@/shaders")

# Clean .DS_Store files before building (prevents them from being baked into WASM bundle)
add_custom_target(clean_ds_store ALL
	COMMAND find ${CMAKE_CURRENT_SOURCE_DIR}/shaders -name ".DS_Store" -delete
)

add_executable(${BINARY_NAME}.js main.c memory.c draw-fps.c ../sdl/sdl-audio.c ../sdl/sdl-events.c)
set_target_properties(${BINARY_NAME}.js PROPERTIES
	COMPILE_DEFINITIONS "${OS_DEFINES};${FEATURE_DEFINES};${FUNCTION_DEFINES}"
	COMPILE_OPTIONS "-s;USE_SDL=2"
	LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pre.js"
	OUTPUT_NAME ${BINARY_NAME})
target_link_libraries(${BINARY_NAME}.js ${BINARY_NAME} ${OS_LIB})
if(WASM_THREADS)
	target_compile_options(${BINARY_NAME}.js PRIVATE -pthread)
	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -pthread -sPTHREAD_POOL_SIZE=5")
endif()

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/mgba.d.ts ${CMAKE_CURRENT_BINARY_DIR}/${BINARY_NAME}.d.ts)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/mgba.wrapper.js ${CMAKE_CURRENT_BINARY_DIR}/${BINARY_NAME}.wrapper.js)
