##################################################################################################################################
# CMakeLists.txt    Profil de compilation de l'interface API Abls
# Projet Abls-Habitat version 4.7      Gestion d'habitat
# Auteur: LEFEVRE Sebastien                                                                              26.02.2026
##################################################################################################################################

cmake_minimum_required(VERSION 3.16)

# Récupération de la version depuis git (git describe renvoie
# quelque chose comme "v4.7-3-g9f2d1a").
# Si la commande échoue on retombe sur le numéro figé dans PROJECT_VERSION.
execute_process(
  COMMAND git describe --tags
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE ABLS_API_VERSION
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)

# le projet doit connaître sa version dès l'appel à project().
# on se sert de la valeur récupérée ou, si elle est vide, de celle
# fournie en dur ci‑dessous.
if(ABLS_API_VERSION MATCHES "^v?([0-9]+\\.[0-9]+)")
  set(ABLS_API_VERSION_NUMBER "${CMAKE_MATCH_1}")
else()
  set(ABLS_API_VERSION_NUMBER "unknown")
endif()

project(Abls-Habitat-API
  VERSION ${ABLS_API_VERSION_NUMBER}
  DESCRIPTION "Abls Habitat API"
  HOMEPAGE_URL "https://docs.abls-habitat.fr"
  LANGUAGES C
)

# Flags de compilation — seront appliquées par cible en fonction du compilateur
# (globales précédemment, mais cela polluait d'autres projets et n'était pas
# portable). Le drapeau -g/-ggdb est géré par la configuration Debug.

add_compile_definitions(
  ABLS_API_VERSION="${ABLS_API_VERSION}"
  ABLS_API_PKGDATADIR="${CMAKE_INSTALL_PREFIX}/share/${PROJECT_NAME}"
)

include_directories(${CMAKE_SOURCE_DIR}/Include)

# pkg-config
find_package(PkgConfig REQUIRED)
find_package(FLEX REQUIRED)
find_package(BISON REQUIRED)

pkg_check_modules(GLIB       REQUIRED glib-2.0)
pkg_check_modules(OPENSSL    REQUIRED openssl)
pkg_check_modules(GTHREAD    REQUIRED gthread-2.0)
pkg_check_modules(JSON_GLIB  REQUIRED json-glib-1.0)
pkg_check_modules(ABLS_LIBS  REQUIRED abls-libs)
pkg_check_modules(LIBSOUP    REQUIRED libsoup-3.0)
pkg_check_modules(LIBJWT     REQUIRED libjwt)
pkg_check_modules(MOSQUITTO  REQUIRED libmosquitto)
pkg_check_modules(MEMCACHED  REQUIRED libmemcached)
# memcached_pool_* est dans libmemcachedutil, absente du .pc de certaines distributions (Debian libmemcached 1.0.x)
find_library(MEMCACHEDUTIL_LIBRARY memcachedutil)
if(NOT MEMCACHEDUTIL_LIBRARY)
  message(FATAL_ERROR "libmemcachedutil not found")
endif()

# mariadb
find_program(MARIADB_CONFIG mariadb_config REQUIRED)
execute_process(COMMAND ${MARIADB_CONFIG} --libs OUTPUT_VARIABLE MARIADB_LIBS OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${MARIADB_CONFIG} --cflags OUTPUT_VARIABLE MARIADB_CFLAGS OUTPUT_STRIP_TRAILING_WHITESPACE)
separate_arguments(MARIADB_LIBS_LIST   UNIX_COMMAND "${MARIADB_LIBS}")
separate_arguments(MARIADB_CFLAGS_LIST UNIX_COMMAND "${MARIADB_CFLAGS}")

# Sous-répertoire TraductionDLS (produit la lib statique tradDLS)
add_subdirectory(TraductionDLS)

# Sources de l'exécutable principal
add_executable(abls-habitat-api
  Http.c
  database.c
  memcache.c
  domains.c
  agent.c
  assistant.c
  facilities.c
  server.c
  camera.c
  icons.c
  status.c
  visuel.c
  audit_log.c
  tableaux.c
  shelly.c
  mqtt.c
  users.c
  mnemos.c
  archive.c
  imsg.c
  sms.c
  ia.c
  ia_actions.c
  ia_context.c
  ia_provider.c
  ia_stream.c
  voice.c
  dls.c
  dls_package.c
  dls_params.c
  dls_monitor.c
  message.c
  dictionnaire.c
  histo.c
  meteo.c
  alexa.c
  gpiod.c
  mnemo_BI.c
  mnemo_MONO.c
  mnemo_DI.c
  mnemo_TRIGGER.c
  mnemo_HORLOGE.c
  mnemo_DO.c
  mnemo_AI.c
  mnemo_AO.c
  mnemo_TEMPO.c
  mnemo_REGISTRE.c
  mnemo_WATCHDOG.c
  mnemo_CI.c
  mnemo_CH.c
  mnemo_VISUEL.c
  modbus.c
  phidget.c
  mail.c
  audio.c
  mapping.c
  synoptiques.c
  syn_cameras.c
  syn_motifs.c
  ups.c
  teleinfoedf.c
)

target_include_directories(abls-habitat-api PRIVATE
  ${GLIB_INCLUDE_DIRS}
  ${OPENSSL_INCLUDE_DIRS}
  ${GTHREAD_INCLUDE_DIRS}
  ${JSON_GLIB_INCLUDE_DIRS}
  ${ABLS_LIBS_INCLUDE_DIRS}
  ${LIBSOUP_INCLUDE_DIRS}
  ${LIBJWT_INCLUDE_DIRS}
  ${MOSQUITTO_INCLUDE_DIRS}
  ${MEMCACHED_INCLUDE_DIRS}
)

target_compile_options(abls-habitat-api PRIVATE
  ${MARIADB_CFLAGS_LIST}
  -Wno-discarded-qualifiers
)

target_link_libraries(abls-habitat-api PRIVATE
  tradDLS
  ${GLIB_LIBRARIES}
  ${OPENSSL_LIBRARIES}
  ${GTHREAD_LIBRARIES}
  ${JSON_GLIB_LIBRARIES}
  ${ABLS_LIBS_LIBRARIES}
  ${LIBSOUP_LIBRARIES}
  ${LIBJWT_LIBRARIES}
  ${MOSQUITTO_LIBRARIES}
  ${MEMCACHED_LIBRARIES}
  ${MEMCACHEDUTIL_LIBRARY}
  ${MARIADB_LIBS_LIST}
)

# Installation
include(GNUInstallDirs)

install(TARGETS abls-habitat-api
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(PROGRAMS abls-commit-plugin.sh
  DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES
  abls-habitat-api.service
  abls-habitat-api.conf.sample
  mosquitto.conf
  abls-commit-plugin.sh
  DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}
)

execute_process(
  COMMAND pkg-config --variable=systemdsystemunitdir systemd
  OUTPUT_VARIABLE ABLS_SYSTEMD_UNIT_INSTALL_DIR
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)

if(NOT ABLS_SYSTEMD_UNIT_INSTALL_DIR)
  set(ABLS_SYSTEMD_UNIT_INSTALL_DIR "${CMAKE_INSTALL_PREFIX}/lib/systemd/system")
endif()

install(FILES abls-habitat-api.service
  DESTINATION ${ABLS_SYSTEMD_UNIT_INSTALL_DIR}
)

install(FILES packaging/systemd/whisper.container packaging/systemd/ollama.container
  DESTINATION /etc/containers/systemd
)

# ldconfig post-install
install(CODE "execute_process(COMMAND /sbin/ldconfig)")
