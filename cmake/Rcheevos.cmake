set(RCHEEVOS_DIR
	"${CMAKE_CURRENT_SOURCE_DIR}/external/rcheevos"
)

file(GLOB RCHEEVOS_CORE_SOURCES
	"${RCHEEVOS_DIR}/src/rcheevos/*.c"
)

file(GLOB RCHEEVOS_RAPI_SOURCES
	"${RCHEEVOS_DIR}/src/rapi/*.c"
)

file(GLOB RCHEEVOS_HASH_SOURCES
	"${RCHEEVOS_DIR}/src/rhash/*.c"
)

set(RCHEEVOS_CLIENT_SOURCES
	"${RCHEEVOS_DIR}/src/rc_client.c"
	"${RCHEEVOS_DIR}/src/rc_client_external.c"
	"${RCHEEVOS_DIR}/src/rc_client_raintegration.c"
	"${RCHEEVOS_DIR}/src/rc_compat.c"
	"${RCHEEVOS_DIR}/src/rc_util.c"
	"${RCHEEVOS_DIR}/src/rc_version.c"
)

add_library(rcheevos STATIC
	${RCHEEVOS_CORE_SOURCES}
	${RCHEEVOS_RAPI_SOURCES}
	${RCHEEVOS_HASH_SOURCES}
	${RCHEEVOS_CLIENT_SOURCES}
)

target_include_directories(rcheevos
	PUBLIC
		"${RCHEEVOS_DIR}/include"

	PRIVATE
		"${RCHEEVOS_DIR}/src"
		"${RCHEEVOS_DIR}/src/rcheevos"
		"${RCHEEVOS_DIR}/src/rapi"
		"${RCHEEVOS_DIR}/src/rhash"
)

if(WIN32)
	target_compile_definitions(rcheevos
		PUBLIC
			RC_CLIENT_SUPPORTS_RAINTEGRATION
	)
endif()