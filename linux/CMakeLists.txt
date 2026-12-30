cmake_minimum_required(VERSION 3.20)
project(GhostDeskLinux LANGUAGES C)

option(GHOSTDESK_ENABLE_HUB_UI "Build full host (ON) or headless CLI (OFF)" ON)
# For .blocks/reach-e2e.py, which builds networks of veth pairs. Never in a package.
option(GHOSTDESK_TEST_HOOKS "Take interfaces named by GHOSTDESK_TEST_LAN_IF for real ones" OFF)
if(GHOSTDESK_TEST_HOOKS)
  add_compile_definitions(GHOSTDESK_TEST_HOOKS)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

include(CheckCCompilerFlag)
include(CheckLinkerFlag)

set(TR_RELEASE_OPT_FLAG "-Os")
if((CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 12.0)
   OR CMAKE_C_COMPILER_ID MATCHES "Clang")
  check_c_compiler_flag("-Oz" TR_HAVE_C_OZ)
  if(TR_HAVE_C_OZ)
    set(TR_RELEASE_OPT_FLAG "-Oz")
  endif()
endif()
check_linker_flag(C "-Wl,-z,pack-relative-relocs" TR_HAVE_LD_PACK_REL)

# Reuse shared pure-C11 TailRTC with system OpenSSL 3
set(TAILRTC_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TAILRTC_CRYPTO_BACKEND "openssl" CACHE STRING "" FORCE)
set(TAILRTC_DTLS_SERVER_ONLY ON CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc" "${CMAKE_CURRENT_BINARY_DIR}/tailrtc")

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(WAYLAND_SERVER QUIET IMPORTED_TARGET wayland-server)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
pkg_check_modules(PIPEWIRE QUIET IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(SYSTEMD QUIET IMPORTED_TARGET libsystemd)
pkg_check_modules(LIBEI QUIET IMPORTED_TARGET libei-1.0>=1.1)

set(TR_WL_GENERATED_HDRS "")
set(TR_WL_GENERATED_SRCS "")

function(tr_add_wayland_protocol XML_PATH NAME)
  set(_hdr "${CMAKE_CURRENT_BINARY_DIR}/${NAME}-client-protocol.h")
  set(_src "${CMAKE_CURRENT_BINARY_DIR}/${NAME}-protocol.c")
  add_custom_command(
    OUTPUT "${_hdr}"
    COMMAND ${WAYLAND_SCANNER} client-header "${XML_PATH}" "${_hdr}"
    DEPENDS "${XML_PATH}"
    COMMENT "Generating ${NAME}-client-protocol.h"
  )
  add_custom_command(
    OUTPUT "${_src}"
    COMMAND ${WAYLAND_SCANNER} private-code "${XML_PATH}" "${_src}"
    DEPENDS "${XML_PATH}"
    COMMENT "Generating ${NAME}-protocol.c"
  )
  list(APPEND TR_WL_GENERATED_HDRS "${_hdr}")
  list(APPEND TR_WL_GENERATED_SRCS "${_src}")
  set(TR_WL_GENERATED_HDRS "${TR_WL_GENERATED_HDRS}" PARENT_SCOPE)
  set(TR_WL_GENERATED_SRCS "${TR_WL_GENERATED_SRCS}" PARENT_SCOPE)
endfunction()

tr_add_wayland_protocol("${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-screencopy-unstable-v1.xml" "wlr-screencopy-unstable-v1")
tr_add_wayland_protocol("${WAYLAND_PROTOCOLS_DIR}/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml" "linux-dmabuf-unstable-v1")
tr_add_wayland_protocol("${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-virtual-pointer-unstable-v1.xml" "wlr-virtual-pointer-unstable-v1")
tr_add_wayland_protocol("${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml" "wlr-layer-shell-unstable-v1")
tr_add_wayland_protocol("${CMAKE_CURRENT_SOURCE_DIR}/protocols/virtual-keyboard-unstable-v1.xml" "virtual-keyboard-unstable-v1")
tr_add_wayland_protocol("${CMAKE_CURRENT_SOURCE_DIR}/protocols/ext-data-control-v1.xml" "ext-data-control-v1")
tr_add_wayland_protocol("${WAYLAND_PROTOCOLS_DIR}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml" "idle-inhibit-unstable-v1")
tr_add_wayland_protocol("${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-output/xdg-output-unstable-v1.xml" "xdg-output-unstable-v1")
tr_add_wayland_protocol("${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml" "xdg-shell")
tr_add_wayland_protocol("${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml" "xdg-decoration-unstable-v1")
set(TR_WL_FRACTIONAL_XML "${WAYLAND_PROTOCOLS_DIR}/staging/fractional-scale/fractional-scale-v1.xml")
set(TR_WL_VIEWPORTER_XML "${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml")
set(TR_HAS_FRACTIONAL_SCALE 0)
if(EXISTS "${TR_WL_FRACTIONAL_XML}" AND EXISTS "${TR_WL_VIEWPORTER_XML}")
  tr_add_wayland_protocol("${TR_WL_FRACTIONAL_XML}" "fractional-scale-v1")
  tr_add_wayland_protocol("${TR_WL_VIEWPORTER_XML}" "viewporter")
  set(TR_HAS_FRACTIONAL_SCALE 1)
endif()

set(TR_SHARED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../shared")

add_library(tailopus STATIC
  "${TR_SHARED_DIR}/TailOpus.c"
)
target_include_directories(tailopus PUBLIC
  "${TR_SHARED_DIR}"
)
target_compile_options(tailopus PRIVATE
  $<$<CONFIG:Release>:${TR_RELEASE_OPT_FLAG}>
  $<$<NOT:$<CONFIG:Release>>:-O2>
  -ffunction-sections -fdata-sections
  $<$<CONFIG:Release>:-fvisibility=hidden -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fomit-frame-pointer -fno-ident -fmerge-all-constants>
  $<$<AND:$<CONFIG:Release>,$<C_COMPILER_ID:GNU>>:-flto=auto>
)

# Reach: find keys, sealing and the outer-network trace (icm/docs/reach.md)
add_subdirectory("${TR_SHARED_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/shared")

add_library(tailhttp STATIC
  src/tailhttp/tailhttp.c
  src/tailhttp/tailhttp_request.c
  src/tailhttp/tailhttp_response.c
)
target_include_directories(tailhttp
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
  PRIVATE "${TR_SHARED_DIR}"
)
target_compile_definitions(tailhttp PRIVATE _GNU_SOURCE)
target_compile_options(tailhttp PRIVATE
  -Wall -Wextra -Werror
  $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  $<$<CONFIG:Release>:${TR_RELEASE_OPT_FLAG} -ffunction-sections -fdata-sections -fvisibility=hidden -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fomit-frame-pointer -fno-ident -fmerge-all-constants>
  $<$<AND:$<CONFIG:Release>,$<C_COMPILER_ID:GNU>>:-flto=auto>
)
target_link_options(tailhttp INTERFACE
  $<$<AND:$<CONFIG:Release>,$<C_COMPILER_ID:GNU>>:-flto=auto>
)
target_link_libraries(tailhttp PRIVATE pthread)

set(TR_WOL_SOURCES
  src/wol/tr_wol.c
  src/wol/tr_wol_cache.c
  src/wol/tr_wol_relay.c
)

set(TR_LINUX_SOURCES
  src/tr_json.c
  src/tr_proc.c
  src/util/tr_proc_spawn.c
  src/util/tr_curl.c
  src/util/tr_diag.c
  src/util/tr_hypr.c
  src/util/gd_png.c
  src/util/gd_service.c
  src/util/gd_stop_watch.c
  src/util/gd_edge.c
  src/tr_settings.c
  src/tr_tailscale.c
  src/transfer/tr_transfer.c
  src/transfer/tr_transfer_keep.c
  src/transfer/tr_transfer_clipboard.c
  ${TR_WOL_SOURCES}
  src/mdns/tr_mdns.c
  src/mdns/tr_mdns_browse.c
  src/nearby/tr_nearby_wire.c
  src/nearby/tr_nearby_wire_pair.c
  src/nearby/tr_nearby_identity.c
  src/nearby/tr_nearby_srp.c
  src/nearby/tr_nearby_trust.c
  src/nearby/tr_nearby_account.c
  src/nearby/tr_nearby_tls.c
  src/nearby/tr_ble_hint.c
  src/nearby/tr_ble_l2cap.c
  src/nearby/tr_ble_state.c
  src/nearby/tr_ble_bluez.c
  src/nearby/tr_ble_bluez_adv.c
  src/nearby/tr_ble_bridge.c
  src/nearby/tr_nearby_guard.c
  src/nearby/tr_nearby.c
  src/nearby/tr_nearby_auto.c
  src/nearby/tr_nearby_access.c
  src/nearby/tr_nearby_wire_access.c
  src/nearby/tr_nearby_wire_service.c
  src/nearby/tr_nearby_devices.c
  src/nearby/tr_nearby_discovery.c
  src/nearby/tr_nearby_beacon.c
  src/nearby/tr_nearby_scan.c
  src/nearby/tr_nearby_tailnet.c
  src/nearby/tr_nearby_mesh.c
  src/nearby/tr_invite.c
  src/nearby/tr_nearby_receive.c
  src/nearby/tr_nearby_receive_files.c
  src/nearby/tr_nearby_qr.c
  "${TR_SHARED_DIR}/MiniQr.c"
  src/nearby/tr_nearby_service.c
  src/nearby/tr_nearby_friends.c
  src/nearby/tr_nearby_friends_file.c
  src/nearby/tr_nearby_friend_service.c
  src/nearby/tr_person.c
  src/nearby/tr_person_file.c
  src/nearby/tr_card.c
  src/nearby/tr_nearby_direct.c
  src/nearby/tr_nearby_channel.c
  src/nearby/tr_reach.c
  src/nearby/tr_reach_stream.c
  src/nearby/tr_reach_pass.c
  src/nearby/tr_nearby_send.c
  src/nearby/tr_nearby_connect.c
  src/nearby/tr_nearby_transfers.c
  src/nearby/tr_nearby_resume.c
  src/nearby/tr_nearby_outbox.c
  src/nearby/tr_nearby_parts.c
  src/nearby/tr_nearby_pair.c
  src/nearby/tr_nearby_pair_ask.c
  src/nearby/tr_nearby_pair_asked.c
  src/nearby/tr_nearby_text.c
  src/nearby/tr_nearby_notify.c
  src/nearby/tr_nearby_notify_pair.c
  src/nearby/tr_nearby_notify_access.c
  src/nearby/tr_nearby_menu.c
  src/nearby/tr_nearby_menu_files.c
  src/host/tr_host.c
  src/host/tr_host_http.c
  src/host/tr_host_portal.c
  src/host/tr_tailscale_proxy_peer.c
  src/host/tr_host_status.c
  src/host/tr_host_peers.c
  src/host/tr_host_media.c
  src/host/tr_host_offer.c
  src/host/tr_host_route.c
  src/host/tr_host_sessions.c
  src/host/tr_host_session_ctrl.c
  src/host/tr_host_transfer.c
  src/host/tr_host_clipboard.c
  src/host/tr_host_nearby.c
  src/host/tr_host_nearby_pair.c
  src/host/tr_host_nearby_access.c
  src/host/tr_host_grants.c
  src/host/tr_host_access.c
  src/host/tr_host_hub.c
  src/host/tr_host_still.c
  src/services/gd_services.c
  src/services/gd_ways.c
  src/services/gd_can.c
  src/services/gd_transfer_log.c
  src/services/gd_friends.c
  src/services/gd_chat.c
  src/services/gd_chat_deliver.c
  src/services/gd_chat_page.c
  src/services/gd_chat_actions.c
  src/services/gd_chat_compose.c
  src/services/gd_chat_voice.c
  src/services/gd_chat_store.c
  src/services/gd_chat_msg.c
  src/services/gd_chat_contacts.c
  src/services/gd_chat_media.c
  src/services/gd_chat_blob.c
  src/services/gd_chat_pace.c
  src/services/gd_chat_fetch.c
  src/services/gd_chat_fetch_serve.c
  src/services/gd_chat_fetch_store.c
  src/services/gd_chat_sync.c
  src/services/gd_chat_mail.c
  src/services/gd_chat_mail_in.c
  src/services/gd_mail.c
  src/services/gd_call.c
  src/services/gd_call_page.c
  src/services/gd_call_bridge.c
  src/services/gd_call_serve.c
  src/services/gd_clip.c
  src/services/gd_clip_page.c
  src/services/gd_face.c
  src/services/gd_face_store.c
  src/services/gd_node.c
  src/services/gd_node_store.c
  src/services/gd_node_log.c
  src/services/gd_node_peers.c
  src/services/gd_node_page.c
  src/services/gd_node_done.c
  src/services/gd_node_take.c
  src/services/gd_node_tick.c
  src/services/gd_node_check.c
  src/services/gd_node_measure.c
  src/services/gd_node_wan.c
  src/services/gd_node_fetch.c
  src/services/gd_node_traffic.c
  src/services/gd_sync.c
  src/services/gd_sync_records.c
  src/services/gd_sync_store.c
  src/services/gd_remote.c
  src/services/gd_remote_page.c
  src/services/gd_remote_wire.c
  src/services/gd_share.c
  src/services/gd_share_fs.c
  src/services/gd_share_page.c
  src/services/gd_share_look.c
  src/services/gd_share_serve.c
  src/services/gd_share_store.c
  src/services/gd_share_visit.c
  src/services/gd_audio_io.c
  src/services/gd_jitter.c
  src/services/gd_walkie.c
  src/services/gd_walkie_channel.c
  src/services/gd_walkie_judge.c
  src/services/gd_walkie_page.c
  src/services/gd_walkie_room.c
  src/services/gd_walkie_sound.c
  src/services/gd_voice.c
  src/services/gd_av.c
  src/services/gd_av_page.c
  src/services/gd_av_sink.c
  src/services/gd_vcam.c
  src/services/gd_cast_cache.c
  src/services/gd_cast_source.c
  src/services/gd_cast_hls.c
  src/services/gd_cast_http.c
  src/services/gd_cast_net.c
  src/services/gd_cast.c
  src/services/gd_cast_link.c
  src/services/gd_cast_page.c
  src/services/gd_link.c
  src/services/gd_link_peer.c
  src/services/gd_screen.c
  src/services/gd_screen_page.c
  src/util/gd_hotspot.c
  src/host/tr_ota.c
  src/host/tr_update.c
  src/session/tr_game_presets.c
  src/session/tr_kde_power.c
  src/session/tr_session_lock.c
  src/session/tr_isolated_session.c
  src/session/tr_session_env.c
  src/cli_commands.c
  src/cli_authorize.c
  src/cli_link.c
  src/cli_cast.c
  src/cli_nearby.c
  src/cli_nearby_send.c
  src/cli_nearby_pair.c
  src/cli_account.c
  src/cli_node.c
  src/cli_net.c
  src/net/gd_net.c
  src/net/gd_net_page.c
  src/net/gd_net_send.c
  src/net/gd_net_link.c
  src/net/gd_net_relay.c
  src/net/gd_net_people.c
  src/net/gd_net_invite.c
  src/net/gd_net_ws.c
  src/net/gd_dir.c
  src/net/gd_dir_check.c
  src/net/gd_dir_jobs.c
  src/net/gd_dir_turn.c
  src/net/gd_dir_list.c
  src/net/gd_dir_page.c
  src/net/gd_login.c
  src/net/gd_posts.c
  src/net/gd_servers.c
  src/net/gd_masters.c
  src/net/gd_masters_get.c
  src/capture/tr_capture_hypr.c
  src/capture/tr_capture_displays.c
  src/capture/tr_capture_sway.c
  src/capture/tr_capture_wayland.c
  src/capture/tr_capture_wayland_dmabuf.c
  src/capture/tr_portal_session.c
  src/capture/tr_portal_virtual.c
  src/capture/tr_portal_monitor.c
  src/capture/tr_portal_eis.c
  src/capture/tr_portal_dbus_input.c
  src/capture/tr_capture_pipewire.c
  src/capture/tr_capture_pipewire_cursor.c
  src/encoder/tr_encoder_nvenc.c
  src/encoder/tr_encoder_nvenc_probe.c
  src/encoder/tr_encoder_vaapi.c
  src/encoder/tr_vaapi_device.c
  src/encoder/tr_vaapi_upload.c
  src/encoder/tr_vaapi_bitstream.c
  src/encoder/tr_vaapi_buffers.c
  src/encoder/tr_sw_csc.c
  src/encoder/tr_encoder_sw.c
  src/encoder/tr_encoder.c
  src/tr_input_wayland.c
  src/tr_input_keyboard.c
  src/input/tr_input_outputs.c
  src/input/tr_gamepad.c
  src/input/tr_uinput_remote.c
  src/input/tr_input_portal.c
  src/input/tr_input_xkb.c
  src/input/tr_input_hypr.c
  src/tr_clipboard_wayland.c
  src/tr_wayland_dnd.c
  src/tr_wayland_dnd_protocol.c
  src/tr_drop_target_hypr.c
  src/tr_drop_target_geometry.c
  src/tr_audio_pipewire.c
  src/tr_omarchy.c
  src/main.c
  ${TR_WL_GENERATED_SRCS}
  ${TR_WL_GENERATED_HDRS}
)

if(GHOSTDESK_ENABLE_HUB_UI)
  set(GD_TARGET_NAME ghostdesk)
  list(APPEND TR_LINUX_SOURCES
    src/cli_desktop.c
    src/tray/tr_tray_sni.c
  )
else()
  set(GD_TARGET_NAME ghostdesk-cli)
endif()

add_executable(${GD_TARGET_NAME} ${TR_LINUX_SOURCES})
target_include_directories(${GD_TARGET_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${TR_SHARED_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}"
)
if(NOT DEFINED GHOSTDESK_VERSION)
  set(GHOSTDESK_VERSION "3.6.0")
endif()
target_compile_definitions(${GD_TARGET_NAME} PRIVATE
  GHOSTDESK_VERSION="${GHOSTDESK_VERSION}"
  GHOSTDESK_HAS_VAAPI=1
  _GNU_SOURCE
)
if(NOT GHOSTDESK_ENABLE_HUB_UI)
  target_compile_definitions(${GD_TARGET_NAME} PRIVATE GHOSTDESK_HEADLESS_ONLY=1)
endif()
target_compile_options(${GD_TARGET_NAME} PRIVATE
  -Wall -Wextra -Werror
  $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  $<$<CONFIG:Release>:${TR_RELEASE_OPT_FLAG} -ffunction-sections -fdata-sections -fvisibility=hidden -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fomit-frame-pointer -fno-ident -fmerge-all-constants>
  $<$<AND:$<CONFIG:Release>,$<C_COMPILER_ID:GNU>>:-flto=auto>
)
set_source_files_properties(src/encoder/tr_sw_csc.c PROPERTIES
  COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>"
)
set_source_files_properties(${TR_WL_GENERATED_SRCS} PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")

target_link_options(${GD_TARGET_NAME} PRIVATE
  $<$<CONFIG:Release>:-Wl,--gc-sections -Wl,--as-needed -Wl,--build-id=none>
  $<$<AND:$<CONFIG:Release>,$<BOOL:${TR_HAVE_LD_PACK_REL}>>:-Wl,-z,pack-relative-relocs>
  $<$<AND:$<CONFIG:Release>,$<C_COMPILER_ID:GNU>>:-flto=auto>
)
find_package(OpenSSL REQUIRED)
target_link_libraries(${GD_TARGET_NAME} PRIVATE
  lo_reach
  tailrtc
  tailopus
  tailhttp
  OpenSSL::SSL
  OpenSSL::Crypto
  PkgConfig::WAYLAND_CLIENT
  dl
  pthread
  m
)
if(PIPEWIRE_FOUND)
  target_compile_definitions(${GD_TARGET_NAME} PRIVATE GHOSTDESK_HAS_PIPEWIRE=1)
  target_link_libraries(${GD_TARGET_NAME} PRIVATE PkgConfig::PIPEWIRE)
endif()
if(SYSTEMD_FOUND)
  target_compile_definitions(${GD_TARGET_NAME} PRIVATE GHOSTDESK_HAS_SDBUS=1)
  target_link_libraries(${GD_TARGET_NAME} PRIVATE PkgConfig::SYSTEMD)
endif()
if(TR_HAS_FRACTIONAL_SCALE)
  target_compile_definitions(${GD_TARGET_NAME} PRIVATE GHOSTDESK_HAS_FRACTIONAL_SCALE=1)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(test_reach_find tests/test_reach_find.c)
  target_compile_definitions(test_reach_find PRIVATE
    REACH_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/reach-find.json")
  target_compile_options(test_reach_find PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_reach_find PRIVATE lo_reach)
  add_test(NAME test_reach_find COMMAND test_reach_find)

  # DHT, meeting, stream, records and Nostr events (R6), on a simulated network. No socket is used.
  foreach(t test_reach_dht test_reach_stream test_reach_nostr test_reach_rank test_reach_turn test_reach_ways)
    add_executable(${t} tests/${t}.c)
    target_compile_definitions(${t} PRIVATE _GNU_SOURCE
      NOSTR_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/nostr-events.json"
      TURN_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/turn.json")
    target_compile_options(${t} PRIVATE -Wall -Wextra -Werror)
    target_include_directories(${t} PRIVATE "${TR_SHARED_DIR}/third_party/monocypher")
    target_link_libraries(${t} PRIVATE lo_reach)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()

  add_executable(test_input_xkb
    tests/test_input_xkb.c
    src/input/tr_input_xkb.c
    src/input/tr_input_hypr.c
    src/util/tr_hypr.c
    src/tr_proc.c
    src/tr_json.c
  )
  target_include_directories(test_input_xkb PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_input_xkb PRIVATE _GNU_SOURCE)
  target_compile_options(test_input_xkb PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_input_xkb PRIVATE dl)
  add_test(NAME test_input_xkb COMMAND test_input_xkb)

  add_executable(test_proc
    tests/test_proc.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_proc PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_proc PRIVATE _GNU_SOURCE)
  target_compile_options(test_proc PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_proc COMMAND test_proc)

  add_executable(test_edge
    tests/test_edge.c
    src/util/gd_edge.c
    src/tr_json.c
  )
  target_include_directories(test_edge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_edge PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
    FAKE_EDGE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fake-edge.py")
  target_compile_options(test_edge PRIVATE -Wall -Wextra -Werror -UNDEBUG)
  target_link_libraries(test_edge PRIVATE pthread)
  add_test(NAME test_edge COMMAND test_edge)

  add_executable(test_update_check
    tests/test_update_check.c
    src/host/tr_ota.c
    src/util/gd_service.c
  src/host/tr_update.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_update_check PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_update_check PRIVATE _GNU_SOURCE)
  target_compile_options(test_update_check PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_update_check PRIVATE OpenSSL::Crypto pthread m)
  add_test(NAME test_update_check COMMAND test_update_check $<TARGET_FILE:${GD_TARGET_NAME}>)

  add_executable(test_ota
    tests/test_ota.c
    src/host/tr_ota.c
    src/util/gd_service.c
    src/host/tr_update.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_ota PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_ota PRIVATE _GNU_SOURCE)
  target_compile_options(test_ota PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_ota PRIVATE OpenSSL::Crypto pthread m)
  add_test(NAME test_ota COMMAND test_ota)

  add_executable(test_wol
    tests/test_wol.c
    ${TR_WOL_SOURCES}
    src/util/tr_curl.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_wol PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_wol PRIVATE _GNU_SOURCE)
  target_compile_options(test_wol PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_wol PRIVATE dl pthread)
  add_test(NAME test_wol COMMAND test_wol)

  add_executable(test_local_auth
    tests/test_local_auth.c
    src/tr_settings.c
    src/tr_json.c
    src/tailhttp/tailhttp_request.c
  )
  target_include_directories(test_local_auth PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_local_auth PRIVATE _GNU_SOURCE)
  target_compile_options(test_local_auth PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_local_auth COMMAND test_local_auth)

  add_executable(test_vaapi_hevc_geom
    tests/test_vaapi_hevc_geom.c
    src/encoder/tr_vaapi_buffers.c
    src/encoder/tr_vaapi_bitstream.c
  )
  target_include_directories(test_vaapi_hevc_geom PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_vaapi_hevc_geom PRIVATE _GNU_SOURCE)
  target_compile_options(test_vaapi_hevc_geom PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_vaapi_hevc_geom COMMAND test_vaapi_hevc_geom)

  add_executable(test_encoder_sw
    tests/test_encoder_sw.c
    src/encoder/tr_sw_csc.c
    src/encoder/tr_encoder_sw.c
  )
  target_include_directories(test_encoder_sw PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_encoder_sw PRIVATE _GNU_SOURCE TR_SW_TEST_HOOKS=1)
  target_compile_options(test_encoder_sw PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_encoder_sw PRIVATE dl)
  add_test(NAME test_encoder_sw COMMAND test_encoder_sw)

  # Skipped without libpng16.so.16, which the host loads when needed.
  add_executable(test_png tests/test_png.c src/util/gd_png.c)
  target_include_directories(test_png PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_png PRIVATE _GNU_SOURCE)
  target_compile_options(test_png PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_png PRIVATE ${CMAKE_DL_LIBS} pthread)
  add_test(NAME test_png COMMAND test_png)
  set_tests_properties(test_png PROPERTIES SKIP_RETURN_CODE 77)

  # The capture, the portal and the lock are faked: no screen is read and no window can open.
  add_executable(test_host_still tests/test_host_still.c src/host/tr_host_still.c)
  target_include_directories(test_host_still PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc/include"
  )
  target_compile_definitions(test_host_still PRIVATE _GNU_SOURCE
    GD_STILL_DRM_DIR="${CMAKE_CURRENT_BINARY_DIR}/test-drm")
  target_compile_options(test_host_still PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_host_still PRIVATE pthread)
  add_test(NAME test_host_still COMMAND test_host_still)

  add_executable(test_game_presets
    tests/test_game_presets.c
    src/session/tr_game_presets.c
  )
  target_include_directories(test_game_presets PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_options(test_game_presets PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_game_presets COMMAND test_game_presets)

  add_executable(test_frame_pacer
    tests/test_frame_pacer.c
  )
  target_include_directories(test_frame_pacer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_options(test_frame_pacer PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_frame_pacer COMMAND test_frame_pacer)

  add_executable(test_session_control
    tests/test_session_control.c
    src/session/tr_kde_power.c
    src/session/tr_session_lock.c
    src/session/tr_isolated_session.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_session_control PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_session_control PRIVATE _GNU_SOURCE)
  target_compile_options(test_session_control PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_session_control PRIVATE dl pthread)
  add_test(NAME test_session_control COMMAND test_session_control)

  add_executable(test_session_env
    tests/test_session_env.c
    src/session/tr_session_env.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_session_env PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_session_env PRIVATE _GNU_SOURCE)
  target_compile_options(test_session_env PRIVATE -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_session_env COMMAND test_session_env)

  add_executable(tailhttp_test_host
    tests/tailhttp_test_host.c
    src/tr_json.c
  )
  target_include_directories(tailhttp_test_host PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(tailhttp_test_host PRIVATE _GNU_SOURCE)
  target_compile_options(tailhttp_test_host PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(tailhttp_test_host PRIVATE
    tailhttp
    pthread
  )

  add_executable(test_tailhttp_guards
    tests/test_tailhttp_guards.c
    src/tr_json.c
  )
  target_include_directories(test_tailhttp_guards PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_tailhttp_guards PRIVATE _GNU_SOURCE)
  target_compile_options(test_tailhttp_guards PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_tailhttp_guards PRIVATE
    tailhttp
    pthread
  )
  add_test(NAME test_tailhttp_guards COMMAND test_tailhttp_guards)

  add_executable(test_tailscale_proxy_peer
    tests/test_tailscale_proxy_peer.c
    src/host/tr_tailscale_proxy_peer.c
  )
  target_include_directories(test_tailscale_proxy_peer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_tailscale_proxy_peer PRIVATE _GNU_SOURCE)
  target_compile_options(test_tailscale_proxy_peer PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_tailscale_proxy_peer COMMAND test_tailscale_proxy_peer)

  add_executable(test_tailscale
    tests/test_tailscale.c
    src/tr_tailscale.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_tailscale PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_tailscale PRIVATE _GNU_SOURCE TR_TAILSCALE_TEST_HOOKS=1)
  target_compile_options(test_tailscale PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_tailscale COMMAND test_tailscale)

  add_executable(test_host_route
    tests/test_host_route.c
    src/host/tr_host_route.c
    src/tr_tailscale.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_host_route PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_host_route PRIVATE _GNU_SOURCE)
  target_compile_options(test_host_route PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_host_route COMMAND test_host_route)

  add_executable(test_service
    tests/test_service.c
    src/util/gd_service.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_service PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  # A packaged unit of this computer must not change what the test sees.
  target_compile_definitions(test_service PRIVATE
    _GNU_SOURCE
    GD_SERVICE_PACKAGED="packaged.service"
    GD_TEST_UNIT_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/packaging/app-ghostdesk.service"
  )
  target_compile_options(test_service PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_service COMMAND test_service)

  add_executable(test_serve_error_log
    tests/test_serve_error_log.c
  )
  target_include_directories(test_serve_error_log PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_serve_error_log PRIVATE _GNU_SOURCE)
  target_compile_options(test_serve_error_log PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_serve_error_log COMMAND test_serve_error_log)

  add_executable(test_transfer_sanitize
    tests/test_transfer_sanitize.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
  )
  target_include_directories(test_transfer_sanitize PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_transfer_sanitize PRIVATE _GNU_SOURCE)
  target_compile_options(test_transfer_sanitize PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_transfer_sanitize PRIVATE tailhttp pthread)
  add_test(NAME test_transfer_sanitize COMMAND test_transfer_sanitize)

  add_executable(test_portal_pipewire
    tests/test_portal_pipewire.c
    src/capture/tr_portal_session.c
    src/capture/tr_portal_virtual.c
    src/capture/tr_portal_monitor.c
    src/capture/tr_portal_eis.c
    src/capture/tr_portal_dbus_input.c
    src/capture/tr_capture_pipewire.c
    src/capture/tr_capture_pipewire_cursor.c
    src/input/tr_input_portal.c
    src/input/tr_input_xkb.c
    src/tr_settings.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    "${CMAKE_CURRENT_BINARY_DIR}/xdg-output-unstable-v1-protocol.c"
    "${CMAKE_CURRENT_BINARY_DIR}/xdg-output-unstable-v1-client-protocol.h"
  )
  target_include_directories(test_portal_pipewire PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}"
  )
  target_compile_definitions(test_portal_pipewire PRIVATE _GNU_SOURCE)
  target_compile_options(test_portal_pipewire PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_portal_pipewire PRIVATE
    PkgConfig::WAYLAND_CLIENT
    dl
    pthread
    m
  )
  if(PIPEWIRE_FOUND)
    target_compile_definitions(test_portal_pipewire PRIVATE GHOSTDESK_HAS_PIPEWIRE=1)
    target_link_libraries(test_portal_pipewire PRIVATE PkgConfig::PIPEWIRE)
  endif()
  if(SYSTEMD_FOUND)
    target_compile_definitions(test_portal_pipewire PRIVATE GHOSTDESK_HAS_SDBUS=1)
    target_link_libraries(test_portal_pipewire PRIVATE PkgConfig::SYSTEMD)
  endif()
  add_test(NAME test_portal_pipewire COMMAND test_portal_pipewire)

  add_executable(test_sway_displays
    tests/test_sway_displays.c
    src/capture/tr_capture_sway.c
    src/util/tr_hypr.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    src/tr_json.c
  )
  target_include_directories(test_sway_displays PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_sway_displays PRIVATE _GNU_SOURCE)
  target_compile_options(test_sway_displays PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_sway_displays PRIVATE pthread)
  add_test(NAME test_sway_displays COMMAND test_sway_displays)

  add_executable(test_peers_auth
    tests/test_peers_auth.c
    src/host/tr_host_http.c
    src/host/tr_host_grants.c
    src/host/tr_host_access.c
    src/host/tr_host_peers.c
    src/host/tr_host_session_ctrl.c
    src/session/tr_kde_power.c
    src/session/tr_session_lock.c
    src/session/tr_isolated_session.c
    src/mdns/tr_mdns.c
    ${TR_WOL_SOURCES}
    src/util/tr_curl.c
    src/tr_tailscale.c
    src/tr_settings.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_peers_auth PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc/include"
  )
  target_compile_definitions(test_peers_auth PRIVATE _GNU_SOURCE)
  target_compile_options(test_peers_auth PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_peers_auth PRIVATE tailhttp OpenSSL::Crypto dl pthread)
  # The permission route comes with a portal that gives nothing: no window can open here.
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/no_portal.c" CONTENT [=[
#include "capture/tr_portal_session.h"
tr_portal_session_t *tr_portal_phys_acquire(bool c) { (void)c; return NULL; }
tr_portal_session_t *tr_portal_session_open_virtual(bool c) { (void)c; return NULL; }
bool tr_portal_session_has_virtual_stream(const tr_portal_session_t *s) { (void)s; return false; }
void tr_portal_session_unref(tr_portal_session_t *s) { (void)s; }
bool tr_portal_token_load(char *out, size_t cap) { (void)out; (void)cap; return false; }
]=] @ONLY)
  target_sources(test_peers_auth PRIVATE src/host/tr_host_portal.c "${CMAKE_CURRENT_BINARY_DIR}/no_portal.c")
  add_test(NAME test_peers_auth COMMAND test_peers_auth)

  add_executable(test_host_grants tests/test_host_grants.c src/host/tr_host_grants.c)
  target_include_directories(test_host_grants PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_host_grants PRIVATE _GNU_SOURCE)
  target_compile_options(test_host_grants PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_host_grants PRIVATE OpenSSL::Crypto pthread)
  add_test(NAME test_host_grants COMMAND test_host_grants)

  add_executable(test_mdns
    tests/test_mdns.c
    src/mdns/tr_mdns.c
  )
  target_include_directories(test_mdns PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_mdns PRIVATE _GNU_SOURCE)
  target_compile_options(test_mdns PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_mdns PRIVATE pthread)
  add_test(NAME test_mdns COMMAND test_mdns)

  add_executable(test_mdns_browse
    tests/test_mdns_browse.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
  )
  target_include_directories(test_mdns_browse PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_mdns_browse PRIVATE _GNU_SOURCE)
  target_compile_options(test_mdns_browse PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_mdns_browse PRIVATE pthread)
  add_test(NAME test_mdns_browse COMMAND test_mdns_browse)

  add_executable(test_nearby_wire
    tests/test_nearby_wire.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_wire PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_wire PRIVATE
    _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures"
  )
  target_compile_options(test_nearby_wire PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_wire PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_wire COMMAND test_nearby_wire)

  add_executable(test_nearby_service_wire
    tests/test_nearby_service_wire.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_service_wire PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_service_wire PRIVATE
    _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures"
  )
  target_compile_options(test_nearby_service_wire PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_service_wire PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_service_wire COMMAND test_nearby_service_wire)

  add_executable(test_nearby_srp
    tests/test_nearby_srp.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_srp PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_srp PRIVATE
    _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures"
  )
  target_compile_options(test_nearby_srp PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_srp PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_srp COMMAND test_nearby_srp)

  add_executable(test_nearby_trust
    tests/test_nearby_trust.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_trust PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_trust PRIVATE _GNU_SOURCE)
  target_compile_options(test_nearby_trust PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_trust PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_trust COMMAND test_nearby_trust)

  add_executable(test_reach
    tests/test_reach.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_reach PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_reach PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_reach PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_reach PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_reach COMMAND test_reach)

  add_executable(test_nearby
    tests/test_nearby.c
    tests/test_nearby_peer.c
    tests/test_nearby_hostile.c
    tests/test_nearby_util.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby COMMAND test_nearby)

  add_executable(test_nearby_account
    tests/test_nearby_account.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_wire_access.c
    src/tr_settings.c
    src/tr_json.c
  )
  add_executable(test_person
    tests/test_person.c
    tests/test_person_sync.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_person PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_person PRIVATE _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
  target_compile_options(test_person PRIVATE -Wall -Wextra -Werror -UNDEBUG
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_person PRIVATE OpenSSL::Crypto pthread)
  add_test(NAME test_person COMMAND test_person)

  add_executable(test_invite tests/test_invite.c src/nearby/tr_invite.c src/tr_json.c)
  target_include_directories(test_invite PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_invite PRIVATE _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
  target_compile_options(test_invite PRIVATE -Wall -Wextra -Werror -UNDEBUG
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_invite COMMAND test_invite)

  # The access, automatic pairing and channel tests run what test_nearby runs.
  get_target_property(NEARBY_SOURCES test_nearby SOURCES)
  list(FILTER NEARBY_SOURCES EXCLUDE REGEX "test_nearby(_hostile)?\\.c$")
  add_executable(test_nearby_access tests/test_nearby_access.c ${NEARBY_SOURCES})
  add_executable(test_nearby_auto tests/test_nearby_auto.c ${NEARBY_SOURCES})
  add_executable(test_nearby_channel tests/test_nearby_channel.c tests/test_nearby_channel_raw.c
    ${NEARBY_SOURCES})
  add_executable(test_nearby_friends tests/test_nearby_friends.c ${NEARBY_SOURCES})
  add_executable(test_nearby_beacon tests/test_nearby_beacon.c ${NEARBY_SOURCES})
  add_executable(test_nearby_qr tests/test_nearby_qr.c ${NEARBY_SOURCES})
  add_executable(test_nearby_routes tests/test_nearby_nonip_routes.c ${NEARBY_SOURCES})
  target_compile_definitions(test_nearby_routes PRIVATE TR_NEARBY_TLS_NO_WEAK_BLE=1)
  target_link_options(test_nearby_routes PRIVATE -Wl,--wrap=tr_ble_connect)
  add_executable(test_bt_services
    tests/test_bt_services.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_share.c
    src/services/gd_share_fs.c
    src/services/gd_share_page.c
    src/services/gd_share_look.c
    src/services/gd_share_serve.c
    src/services/gd_share_store.c
    src/services/gd_share_visit.c
    src/services/gd_walkie.c
    src/services/gd_walkie_channel.c
    src/services/gd_walkie_judge.c
    src/services/gd_walkie_page.c
    src/services/gd_walkie_room.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/services/gd_av.c
    src/services/gd_av_page.c
    src/services/gd_av_sink.c
    src/services/gd_vcam.c
    src/services/gd_cast.c
    src/services/gd_cast_link.c
    src/services/gd_cast_page.c
    src/services/gd_cast_cache.c
    src/services/gd_cast_source.c
    src/services/gd_cast_hls.c
    src/services/gd_cast_http.c
    src/services/gd_cast_net.c
    src/util/tr_curl.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_bt_services PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_bt_services PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
    TR_NEARBY_TLS_NO_WEAK_BLE=1 GD_SHARE_TEST_HOOKS GD_CAST_TEST_HOOKS
    WEB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../web")
  target_compile_options(test_bt_services PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_options(test_bt_services PRIVATE -Wl,--wrap=tr_ble_connect)
  target_link_libraries(test_bt_services PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_bt_services COMMAND test_bt_services)
  add_executable(test_hotspot tests/test_hotspot.c src/util/gd_hotspot.c src/tr_settings.c src/tr_json.c
    src/tr_proc.c src/util/tr_proc_spawn.c)
  add_executable(test_link tests/test_link.c src/services/gd_services.c src/services/gd_ways.c src/services/gd_friends.c src/services/gd_link.c
    src/services/gd_link_peer.c src/util/gd_hotspot.c src/tr_proc.c src/util/tr_proc_spawn.c ${NEARBY_SOURCES})
  target_compile_definitions(test_link PRIVATE GD_LINK_TEST_HOOKS)
  foreach(t test_hotspot test_link)
    target_include_directories(${t} PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/include"
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(${t} PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
    target_compile_options(${t} PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
    target_link_libraries(${t} PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()
  add_executable(test_net tests/test_net.c src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c
    src/net/gd_net_link.c src/net/gd_net_relay.c src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_masters.c src/net/gd_masters_get.c src/util/tr_curl.c
    src/nearby/tr_invite.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_net PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_net PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_net PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_net PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_net COMMAND test_net)
  add_executable(test_net_relay tests/test_net_relay.c src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c
    src/net/gd_net_link.c src/net/gd_net_relay.c src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_masters.c src/net/gd_masters_get.c src/util/tr_curl.c
    src/nearby/tr_invite.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_net_relay PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_net_relay PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_net_relay PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_net_relay PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_net_relay COMMAND test_net_relay)
  add_executable(test_dir tests/test_dir.c src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c
    src/net/gd_net_link.c src/net/gd_net_relay.c src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_masters.c src/net/gd_masters_get.c src/util/tr_curl.c
    src/nearby/tr_invite.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_dir PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_dir PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_dir PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_dir PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_dir COMMAND test_dir)
  add_executable(test_dir_jobs tests/test_dir_jobs.c src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c
    src/net/gd_net_link.c src/net/gd_net_relay.c src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_masters.c src/net/gd_masters_get.c src/util/tr_curl.c
    src/nearby/tr_invite.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_dir_jobs PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_dir_jobs PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_dir_jobs PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_dir_jobs PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_dir_jobs COMMAND test_dir_jobs)
  add_executable(test_servers tests/test_servers.c src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c
    src/net/gd_net_link.c src/net/gd_net_relay.c src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_masters.c src/net/gd_masters_get.c src/util/tr_curl.c
    src/nearby/tr_invite.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_servers PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_servers PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_servers PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_servers PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_servers COMMAND test_servers)
  add_executable(test_masters tests/test_masters.c src/net/gd_masters.c src/net/gd_masters_get.c
    src/net/gd_dir.c src/net/gd_dir_check.c src/net/gd_dir_jobs.c src/net/gd_dir_turn.c src/net/gd_dir_list.c src/net/gd_dir_page.c
    src/net/gd_login.c src/net/gd_posts.c src/net/gd_servers.c
    src/net/gd_net.c src/net/gd_net_page.c src/net/gd_net_send.c src/net/gd_net_link.c src/net/gd_net_relay.c
    src/net/gd_net_people.c src/net/gd_net_ws.c src/net/gd_net_invite.c src/nearby/tr_invite.c
    src/util/tr_curl.c "${TR_SHARED_DIR}/MiniQr.c" ${NEARBY_SOURCES})
  target_include_directories(test_masters PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_masters PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_masters PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_masters PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_masters COMMAND test_masters)
  foreach(t test_nearby_account test_nearby_access test_nearby_auto test_nearby_channel test_nearby_friends test_nearby_routes
      test_nearby_beacon test_nearby_qr)
    target_include_directories(${t} PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/include"
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(${t} PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
      FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
    target_compile_options(${t} PRIVATE
      -Wall -Wextra -Werror
      $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
    )
    target_link_libraries(${t} PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()

  add_executable(test_call
    tests/test_call.c
    src/services/gd_call.c
    src/services/gd_call_page.c
    src/services/gd_call_bridge.c
    src/services/gd_call_serve.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_chat.c
    src/services/gd_chat_deliver.c
    src/services/gd_chat_page.c
    src/services/gd_chat_actions.c
    src/services/gd_chat_compose.c
    src/services/gd_chat_voice.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/services/gd_walkie.c
    src/services/gd_walkie_channel.c
    src/services/gd_walkie_judge.c
    src/services/gd_walkie_page.c
    src/services/gd_walkie_room.c
    src/services/gd_chat_store.c
    src/services/gd_chat_msg.c
    src/services/gd_chat_contacts.c
    src/services/gd_chat_media.c
    src/services/gd_chat_blob.c
    src/services/gd_chat_pace.c
    src/services/gd_chat_fetch.c
    src/services/gd_chat_fetch_serve.c
    src/services/gd_chat_fetch_store.c
    src/services/gd_chat_sync.c
    src/services/gd_sync.c
    src/services/gd_sync_records.c
    src/services/gd_sync_store.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_call PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_call PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_call PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_call PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_call COMMAND test_call)

  add_executable(test_node
    tests/test_node.c
    src/services/gd_node.c
    src/services/gd_node_store.c
    src/services/gd_node_log.c
    src/services/gd_node_peers.c
    src/services/gd_node_page.c
    src/services/gd_node_done.c
    src/services/gd_node_take.c
    src/services/gd_node_tick.c
    src/services/gd_node_check.c
    src/services/gd_node_measure.c
    src/services/gd_node_wan.c
    src/services/gd_node_fetch.c
  src/services/gd_node_traffic.c
    src/util/gd_edge.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_node PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_node PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_node PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_node PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread)
  add_test(NAME test_node COMMAND test_node)

  add_executable(test_node_wan
    tests/test_node_wan.c
    src/services/gd_node.c
    src/services/gd_node_store.c
    src/services/gd_node_log.c
    src/services/gd_node_peers.c
    src/services/gd_node_page.c
    src/services/gd_node_done.c
    src/services/gd_node_take.c
    src/services/gd_node_tick.c
    src/services/gd_node_check.c
    src/services/gd_node_measure.c
    src/services/gd_node_wan.c
    src/services/gd_node_fetch.c
  src/services/gd_node_traffic.c
    src/util/gd_edge.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_node_wan PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_node_wan PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_node_wan PRIVATE
    -Wall -Wextra -Werror -UNDEBUG
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_node_wan PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread)
  add_test(NAME test_node_wan COMMAND test_node_wan)

  add_executable(test_node_check
    tests/test_node_check.c
    src/services/gd_node_check.c
    src/services/gd_node_measure.c
    src/services/gd_node_wan.c
    src/services/gd_node_fetch.c
  src/services/gd_node_traffic.c
    src/util/gd_edge.c
    src/net/gd_dir.c
    src/net/gd_dir_check.c
    src/net/gd_dir_jobs.c
  src/net/gd_dir_turn.c
    src/net/gd_dir_list.c
    src/net/gd_dir_page.c
    src/net/gd_login.c
    src/net/gd_posts.c
    src/net/gd_servers.c
    src/net/gd_masters.c
    src/net/gd_masters_get.c
    src/net/gd_net.c
    src/net/gd_net_page.c
    src/net/gd_net_send.c
    src/net/gd_net_link.c
    src/net/gd_net_relay.c
    src/net/gd_net_people.c
    src/net/gd_net_ws.c
    src/net/gd_net_invite.c
    src/services/gd_node.c
    src/services/gd_node_store.c
    src/services/gd_node_log.c
    src/services/gd_node_peers.c
    src/services/gd_node_page.c
    src/services/gd_node_done.c
    src/services/gd_node_take.c
    src/services/gd_node_tick.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/util/tr_curl.c
    src/nearby/tr_invite.c
    "${TR_SHARED_DIR}/MiniQr.c"
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_node_check PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_node_check PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_node_check PRIVATE
    -Wall -Wextra -Werror -UNDEBUG
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_node_check PRIVATE lo_reach tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_node_check COMMAND test_node_check)

  add_executable(test_chat
    tests/test_chat.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_chat.c
    src/services/gd_chat_deliver.c
    src/services/gd_chat_page.c
    src/services/gd_chat_actions.c
    src/services/gd_chat_compose.c
    src/services/gd_chat_voice.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/services/gd_walkie.c
    src/services/gd_walkie_channel.c
    src/services/gd_walkie_judge.c
    src/services/gd_walkie_page.c
    src/services/gd_walkie_room.c
    src/services/gd_chat_store.c
    src/services/gd_chat_msg.c
    src/services/gd_chat_contacts.c
    src/services/gd_chat_media.c
    src/services/gd_chat_blob.c
    src/services/gd_chat_pace.c
    src/services/gd_chat_fetch.c
    src/services/gd_chat_fetch_serve.c
    src/services/gd_chat_fetch_store.c
    src/services/gd_chat_sync.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_chat PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_chat PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_chat PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_chat PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_chat COMMAND test_chat)

  add_executable(test_chat_media
    tests/test_chat_media.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_chat.c
    src/services/gd_chat_deliver.c
    src/services/gd_chat_page.c
    src/services/gd_chat_actions.c
    src/services/gd_chat_compose.c
    src/services/gd_chat_voice.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/services/gd_chat_store.c
    src/services/gd_chat_msg.c
    src/services/gd_chat_contacts.c
    src/services/gd_chat_media.c
    src/services/gd_chat_blob.c
    src/services/gd_chat_pace.c
    src/services/gd_chat_fetch.c
    src/services/gd_chat_fetch_serve.c
    src/services/gd_chat_fetch_store.c
    src/services/gd_chat_sync.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_chat_media PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_chat_media PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_chat_media PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_chat_media PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_chat_media COMMAND test_chat_media)

  add_executable(test_sync
    tests/test_sync.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_chat.c
    src/services/gd_chat_deliver.c
    src/services/gd_chat_page.c
    src/services/gd_chat_actions.c
    src/services/gd_chat_compose.c
    src/services/gd_chat_voice.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/services/gd_chat_store.c
    src/services/gd_chat_msg.c
    src/services/gd_chat_contacts.c
    src/services/gd_chat_media.c
    src/services/gd_chat_blob.c
    src/services/gd_chat_pace.c
    src/services/gd_chat_fetch.c
    src/services/gd_chat_fetch_serve.c
    src/services/gd_chat_fetch_store.c
    src/services/gd_chat_sync.c
    src/services/gd_sync.c
    src/services/gd_sync_records.c
    src/services/gd_sync_store.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_sync PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_sync PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_sync PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_sync PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_sync COMMAND test_sync)

  get_target_property(MAIL_SOURCES test_chat SOURCES)
  list(FILTER MAIL_SOURCES EXCLUDE REGEX "test_chat\\.c$")
  add_executable(test_mail
    tests/test_mail.c
    src/services/gd_mail.c
    src/services/gd_chat_mail.c
    src/services/gd_chat_mail_in.c
    src/services/gd_node.c
    src/services/gd_node_store.c
    src/services/gd_node_log.c
    src/services/gd_node_peers.c
    src/services/gd_node_page.c
    src/services/gd_node_done.c
    src/services/gd_node_take.c
    src/services/gd_node_tick.c
    src/services/gd_node_check.c
    src/services/gd_node_measure.c
    src/services/gd_node_wan.c
    src/services/gd_node_fetch.c
  src/services/gd_node_traffic.c
    src/util/gd_edge.c
    ${MAIL_SOURCES})
  get_target_property(MAIL_INCLUDES test_chat INCLUDE_DIRECTORIES)
  target_include_directories(test_mail PRIVATE ${MAIL_INCLUDES})
  target_compile_definitions(test_mail PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
    MAIL_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/mail.json")
  get_target_property(MAIL_OPTIONS test_chat COMPILE_OPTIONS)
  target_compile_options(test_mail PRIVATE ${MAIL_OPTIONS})
  get_target_property(MAIL_LIBRARIES test_chat LINK_LIBRARIES)
  target_link_libraries(test_mail PRIVATE ${MAIL_LIBRARIES})
  add_test(NAME test_mail COMMAND test_mail)

  add_executable(test_chat_pace
    tests/test_chat_pace.c
    src/services/gd_chat_pace.c
  )
  target_include_directories(test_chat_pace PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_options(test_chat_pace PRIVATE -Wall -Wextra -Werror -UNDEBUG)
  add_test(NAME test_chat_pace COMMAND test_chat_pace)

  add_executable(test_chat_store
    tests/test_chat_store.c
    src/services/gd_chat_store.c
    src/services/gd_chat_msg.c
    src/services/gd_chat_contacts.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_chat_store PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_chat_store PRIVATE _GNU_SOURCE GD_CHAT_TEST_HOOKS)
  target_compile_options(test_chat_store PRIVATE -Wall -Wextra -Werror -UNDEBUG
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_chat_store PRIVATE OpenSSL::Crypto pthread)
  add_test(NAME test_chat_store COMMAND test_chat_store)

  # The test fakes the input devices and the keyboard layout: nothing reaches this desktop.
  add_executable(test_remote_wire
    tests/test_remote_wire.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_remote.c
    src/services/gd_remote_page.c
    src/services/gd_remote_wire.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_remote_wire PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_remote_wire PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
  target_compile_options(test_remote_wire PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_remote_wire PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_remote_wire COMMAND test_remote_wire)

  add_executable(test_jitter tests/test_jitter.c src/services/gd_jitter.c)
  target_include_directories(test_jitter PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_options(test_jitter PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_jitter COMMAND test_jitter)

  add_executable(test_walkie_room tests/test_walkie_room.c src/services/gd_walkie_room.c)
  target_include_directories(test_walkie_room PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_options(test_walkie_room PRIVATE -Wall -Wextra -Werror)
  add_test(NAME test_walkie_room COMMAND test_walkie_room)

  add_executable(test_voice tests/test_voice.c src/services/gd_voice.c)
  target_include_directories(test_voice PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_options(test_voice PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_voice PRIVATE ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_voice COMMAND test_voice)

  # The test fakes the sound streams: no microphone is opened and nothing is played.
  add_executable(test_walkie
    tests/test_walkie.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_walkie.c
    src/services/gd_walkie_channel.c
    src/services/gd_walkie_judge.c
    src/services/gd_walkie_page.c
    src/services/gd_walkie_room.c
    src/services/gd_walkie_sound.c
    src/services/gd_voice.c
    src/services/gd_jitter.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_walkie PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_walkie PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_walkie PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_walkie PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto ${CMAKE_DL_LIBS} pthread m)
  add_test(NAME test_walkie COMMAND test_walkie)

  # ThreadSanitizer cannot map its memory on kernels that randomize addresses widely.
  if(CMAKE_C_FLAGS MATCHES "-fsanitize=thread")
    set(GD_TSAN_LAUNCHER setarch -R)
  endif()

  # The test fakes the sound streams, the webcam's outputs and pw-metadata: no device is opened,
  # nothing is played and the default output stays as it is.
  add_executable(test_av
    tests/test_av.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_av.c
    src/services/gd_av_page.c
    src/services/gd_av_sink.c
    src/services/gd_vcam.c
    src/services/gd_jitter.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_av PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_av PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GD_VCAM_TEST_HOOKS)
  target_compile_options(test_av PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_av PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  target_link_options(test_av PRIVATE -Wl,--wrap=gd_vcam_open) # a camera that is slow to change
  add_test(NAME test_av COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_av>)

  add_executable(test_nearby_resume
    tests/test_nearby_resume.c
    tests/test_nearby_util.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES}
  )
  target_include_directories(test_nearby_resume PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_resume PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby_resume PRIVATE -Wall -Wextra -Werror $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
  target_link_libraries(test_nearby_resume PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_resume COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_nearby_resume>)

  add_executable(test_nearby_parts
    tests/test_nearby_parts.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_outbox.c
    src/tr_json.c
    src/tr_settings.c
  )
  target_include_directories(test_nearby_parts PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_parts PRIVATE _GNU_SOURCE)
  target_link_libraries(test_nearby_parts PRIVATE pthread)
  add_test(NAME test_nearby_parts COMMAND $<TARGET_FILE:test_nearby_parts>)

  add_executable(test_transfer_log
    tests/test_transfer_log.c
    src/services/gd_transfer_log.c
    src/services/gd_services.c
    src/services/gd_ways.c
    src/services/gd_friends.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES}
  )
  target_include_directories(test_transfer_log PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_transfer_log PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GHOSTDESK_VERSION="${GHOSTDESK_VERSION}")
  target_compile_options(test_transfer_log PRIVATE
    -Wall -Wextra -Werror=implicit-function-declaration -Wno-unused-parameter -fPIE
  )
  target_link_libraries(test_transfer_log PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_transfer_log COMMAND $<TARGET_FILE:test_transfer_log>)

  add_executable(test_can
    tests/test_can.c
    src/services/gd_services.c
    src/services/gd_ways.c
    src/services/gd_can.c
    src/services/gd_friends.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES}
  )
  target_include_directories(test_can PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_can PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GHOSTDESK_VERSION="${GHOSTDESK_VERSION}")
  target_compile_options(test_can PRIVATE
    -Wall -Wextra -Werror=implicit-function-declaration -Wno-unused-parameter -fPIE
  )
  target_link_libraries(test_can PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_can COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_can>)

  add_executable(test_screen
    tests/test_screen.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_screen.c
    src/services/gd_screen_page.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_screen PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_screen PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GD_SCREEN_TEST_HOOKS)
  target_compile_options(test_screen PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_screen PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  target_link_options(test_screen PRIVATE -Wl,--wrap=tr_nearby_service_accept) # trust that ends right then
  add_test(NAME test_screen COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_screen>)

  # Profile pictures between peers on loopback, and the checks of a picture.
  add_executable(test_face
    tests/test_face.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_face.c
    src/services/gd_face_store.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_face PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_face PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
  target_compile_options(test_face PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_face PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_face COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_face>)

  # The clipboard of an own device; the clipboard of this computer is faked.
  add_executable(test_clip
    tests/test_clip.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_clip.c
    src/services/gd_clip_page.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_clip PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_clip PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_clip PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_clip PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_clip COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_clip>)

  add_executable(test_share_fs
    tests/test_share_fs.c
    src/services/gd_share_fs.c
    src/services/gd_share_store.c
    src/tr_settings.c
    src/tr_json.c)
  target_include_directories(test_share_fs PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_share_fs PRIVATE _GNU_SOURCE GD_SHARE_TEST_HOOKS)
  target_compile_options(test_share_fs PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_share_fs PRIVATE tailhttp OpenSSL::Crypto pthread)
  add_test(NAME test_share_fs COMMAND test_share_fs)

  # Loopback stands for the servers and the receivers; nothing leaves this computer.
  add_executable(test_cast_relay
    tests/test_cast_relay.c
    tests/test_cast_upstream.c
    src/services/gd_cast_cache.c
    src/services/gd_cast_source.c
    src/services/gd_cast_hls.c
    src/services/gd_cast_http.c
    src/services/gd_cast_net.c
    src/util/tr_curl.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c)
  target_include_directories(test_cast_relay PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_cast_relay PRIVATE _GNU_SOURCE GD_CAST_TEST_HOOKS)
  target_compile_options(test_cast_relay PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_cast_relay PRIVATE tailhttp dl pthread)
  add_test(NAME test_cast_relay COMMAND test_cast_relay)

  # Peers on loopback; PATH holds a fake xdg-open only, so no browser is ever opened.
  add_executable(test_cast
    tests/test_cast.c
    tests/test_cast_upstream.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_cast.c
    src/services/gd_cast_link.c
    src/services/gd_cast_page.c
    src/services/gd_cast_cache.c
    src/services/gd_cast_source.c
    src/services/gd_cast_hls.c
    src/services/gd_cast_http.c
    src/services/gd_cast_net.c
    src/util/tr_curl.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_cast PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_cast PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GD_CAST_TEST_HOOKS
    WEB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../web")
  target_compile_options(test_cast PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_cast PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto dl pthread)
  add_test(NAME test_cast COMMAND test_cast)

  # Everything stays in temporary folders: HOME, settings and Downloads are all there.
  add_executable(test_share
    tests/test_share.c
    src/services/gd_transfer_log.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/services/gd_share.c
    src/services/gd_share_fs.c
    src/services/gd_share_page.c
    src/services/gd_share_look.c
    src/services/gd_share_serve.c
    src/services/gd_share_store.c
    src/services/gd_share_visit.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
    ${NEARBY_SOURCES})
  target_include_directories(test_share PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_share PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS GD_SHARE_TEST_HOOKS)
  target_compile_options(test_share PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_share PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_share COMMAND ${GD_TSAN_LAUNCHER} $<TARGET_FILE:test_share>)

  add_executable(test_nearby_pairing
    tests/test_nearby_pairing.c
    tests/test_nearby_pairing_owner.c
    tests/test_nearby_pairing_util.c
    tests/test_nearby_peer.c
    tests/test_nearby_util.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_pairing PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_pairing PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby_pairing PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_pairing PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_pairing COMMAND test_nearby_pairing)

  add_executable(test_nearby_tailnet
    tests/test_nearby_tailnet.c
    tests/test_nearby_routes.c
    tests/test_nearby_relay.c
    tests/test_nearby_pair.c
    tests/test_nearby_peer.c
    tests/test_nearby_util.c
    src/cli_nearby.c
    src/cli_nearby_send.c
    src/cli_nearby_pair.c
    src/tr_proc.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_tailnet PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_tailnet PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby_tailnet PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_tailnet PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_tailnet COMMAND test_nearby_tailnet)

  add_executable(test_nearby_mesh
    tests/test_nearby_mesh.c
    tests/test_nearby_util.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_mesh PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_mesh PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby_mesh PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_mesh PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_mesh COMMAND test_nearby_mesh)

  add_executable(test_nearby_notify
    tests/test_nearby_notify.c
    tests/test_nearby_notify_text.c
    src/nearby/tr_nearby_notify.c
    src/nearby/tr_nearby_notify_pair.c
    src/nearby/tr_nearby_notify_access.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_nearby_notify PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_notify PRIVATE _GNU_SOURCE)
  target_compile_options(test_nearby_notify PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_notify PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_notify COMMAND test_nearby_notify)

  add_executable(test_ble
    tests/test_ble.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_ble PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_ble PRIVATE
    _GNU_SOURCE
    FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures"
  )
  target_compile_options(test_ble PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_ble PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  if(SYSTEMD_FOUND)
    target_compile_definitions(test_ble PRIVATE GHOSTDESK_HAS_SDBUS=1)
    target_link_libraries(test_ble PRIVATE PkgConfig::SYSTEMD)
  endif()
  add_test(NAME test_ble COMMAND test_ble)

  add_executable(test_stop_watch
    tests/test_stop_watch.c
    src/util/gd_stop_watch.c
  )
  target_include_directories(test_stop_watch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_stop_watch PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_stop_watch PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_stop_watch PRIVATE pthread)
  add_test(NAME test_stop_watch COMMAND test_stop_watch)

  add_executable(test_nearby_arrival
    tests/test_nearby_arrival.c
    src/nearby/tr_nearby_guard.c
  )
  target_include_directories(test_nearby_arrival PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(test_nearby_arrival PRIVATE _GNU_SOURCE)
  target_compile_options(test_nearby_arrival PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_nearby_arrival COMMAND test_nearby_arrival)

  # The hub with the real routes of the host, over real sockets; the nearby engine is faked.
  add_executable(test_host_hub
    tests/test_host_hub.c
    src/host/tr_host_hub.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/nearby/tr_card.c
    src/host/tr_host_http.c
    src/host/tr_host_portal.c
    src/host/tr_host_grants.c
    src/host/tr_host_access.c
    src/host/tr_host_peers.c
    src/host/tr_host_session_ctrl.c
    src/session/tr_kde_power.c
    src/session/tr_session_lock.c
    src/session/tr_isolated_session.c
    src/mdns/tr_mdns.c
    ${TR_WOL_SOURCES}
    src/util/tr_curl.c
    src/tr_tailscale.c
    src/tr_settings.c
    src/tr_json.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_host_hub PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc/include"
  )
  target_compile_definitions(test_host_hub PRIVATE _GNU_SOURCE)
  target_compile_options(test_host_hub PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_host_hub PRIVATE tailhttp OpenSSL::Crypto dl pthread)
  add_test(NAME test_host_hub COMMAND test_host_hub)

  add_executable(test_host_nearby
    tests/test_host_nearby.c
    src/host/tr_host_nearby.c
    src/util/gd_stop_watch.c
    src/host/tr_host_nearby_pair.c
    src/host/tr_host_nearby_access.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_identity.c
    src/tr_settings.c
    src/host/tr_host_hub.c
    src/services/gd_services.c
  src/services/gd_ways.c
    src/services/gd_friends.c
    src/tr_json.c
    "${TR_SHARED_DIR}/MiniQr.c"
  )
  target_include_directories(test_host_nearby PRIVATE
    "${TR_SHARED_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc/include"
  )
  target_compile_definitions(test_host_nearby PRIVATE _GNU_SOURCE)
  target_compile_options(test_host_nearby PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_host_nearby PRIVATE OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_host_nearby COMMAND test_host_nearby)

  add_executable(test_nearby_menu
    tests/test_nearby_menu.c
    src/nearby/tr_nearby_menu.c
    src/nearby/tr_nearby_menu_files.c
    src/nearby/tr_nearby.c
    src/nearby/tr_nearby_auto.c
    src/nearby/tr_nearby_access.c
    src/nearby/tr_nearby_wire_access.c
    src/nearby/tr_nearby_devices.c
    src/nearby/tr_nearby_discovery.c
    src/nearby/tr_nearby_beacon.c
    src/nearby/tr_nearby_scan.c
    src/nearby/tr_nearby_tailnet.c
    src/nearby/tr_nearby_mesh.c
    src/nearby/tr_nearby_receive.c
    src/nearby/tr_nearby_service.c
    src/nearby/tr_nearby_friends.c
    src/nearby/tr_nearby_friends_file.c
    src/nearby/tr_nearby_friend_service.c
    src/nearby/tr_person.c
    src/nearby/tr_person_file.c
    src/nearby/tr_card.c
    src/nearby/tr_nearby_direct.c
    src/nearby/tr_nearby_channel.c
    src/nearby/tr_nearby_wire_service.c
    src/nearby/tr_nearby_send.c
    src/nearby/tr_nearby_connect.c
    src/nearby/tr_nearby_transfers.c
    src/nearby/tr_nearby_resume.c
    src/nearby/tr_nearby_outbox.c
    src/nearby/tr_nearby_parts.c
    src/nearby/tr_nearby_pair.c
    src/nearby/tr_nearby_pair_ask.c
    src/nearby/tr_nearby_pair_asked.c
    src/nearby/tr_nearby_text.c
    src/nearby/tr_nearby_tls.c
    src/nearby/tr_ble_hint.c
    src/nearby/tr_ble_l2cap.c
    src/nearby/tr_ble_state.c
    src/nearby/tr_ble_bluez.c
    src/nearby/tr_ble_bluez_adv.c
    src/nearby/tr_ble_bridge.c
    src/nearby/tr_nearby_guard.c
    src/nearby/tr_nearby_wire.c
    src/nearby/tr_nearby_wire_pair.c
    src/nearby/tr_nearby_identity.c
    src/nearby/tr_nearby_trust.c
    src/nearby/tr_nearby_account.c
    src/nearby/tr_nearby_srp.c
    src/mdns/tr_mdns.c
    src/mdns/tr_mdns_browse.c
    src/transfer/tr_transfer.c
    src/transfer/tr_transfer_keep.c
    src/tr_settings.c
    src/tr_json.c
  )
  target_include_directories(test_nearby_menu PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_nearby_menu PRIVATE _GNU_SOURCE TR_NEARBY_TEST_HOOKS)
  target_compile_options(test_nearby_menu PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_nearby_menu PRIVATE tailhttp OpenSSL::SSL OpenSSL::Crypto pthread)
  add_test(NAME test_nearby_menu COMMAND test_nearby_menu)

  if(GHOSTDESK_ENABLE_HUB_UI)
    add_executable(test_cli_desktop
      tests/test_cli_desktop.c
      src/cli_desktop.c
    )
    target_include_directories(test_cli_desktop PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(test_cli_desktop PRIVATE _GNU_SOURCE)
    target_compile_options(test_cli_desktop PRIVATE -Wall -Wextra -Werror)
    add_test(NAME test_cli_desktop COMMAND test_cli_desktop)
  endif()

  add_executable(test_cli_link
    tests/test_cli_link.c
    src/cli_link.c
    src/tr_json.c
    src/tr_tailscale.c
    src/tr_proc.c
    src/util/tr_proc_spawn.c
  )
  target_include_directories(test_cli_link PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
  )
  target_compile_definitions(test_cli_link PRIVATE _GNU_SOURCE)
  target_compile_options(test_cli_link PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  add_test(NAME test_cli_link COMMAND test_cli_link)

  add_executable(test_gamepad
    tests/test_gamepad.c
    src/input/tr_gamepad.c
  )
  target_include_directories(test_gamepad PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
  target_compile_definitions(test_gamepad PRIVATE _GNU_SOURCE)
  target_compile_options(test_gamepad PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(test_gamepad PRIVATE pthread)
  add_test(NAME test_gamepad COMMAND test_gamepad)

  add_executable(test_host_media_wire
    tests/test_host_media_wire.c
    src/host/tr_host_media.c
    src/host/tr_host_offer.c
    src/host/tr_host_route.c
    src/host/tr_host_grants.c
    src/host/tr_host_sessions.c
    src/input/tr_gamepad.c
    src/session/tr_game_presets.c
    src/tr_json.c
  )
  # The test stubs the pad's device calls; decode and ordering stay real.
  target_link_options(test_host_media_wire PRIVATE
    -Wl,--wrap=gd_gamepad_create
    -Wl,--wrap=gd_gamepad_update
    -Wl,--wrap=gd_gamepad_destroy
  )
  target_include_directories(test_host_media_wire PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TR_SHARED_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../tailrtc/include"
  )
  target_compile_definitions(test_host_media_wire PRIVATE _GNU_SOURCE)
  target_compile_options(test_host_media_wire PRIVATE
    -Wall -Wextra -Werror
    $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>
  )
  target_link_libraries(test_host_media_wire PRIVATE OpenSSL::Crypto pthread m)
  add_test(NAME test_host_media_wire COMMAND test_host_media_wire)

  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME test_tailhttp_contract
      COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/linux/test_tailhttp_contract.py"
        --host $<TARGET_FILE:tailhttp_test_host>
    )
  endif()
endif()

# Whatever links the nearby engine also links its later parts, the service `reach` and lo_reach (the
# outer-network trace).
get_property(TR_ALL_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target ${TR_ALL_TARGETS})
  get_target_property(TR_SOURCES_OF ${target} SOURCES)
  if(target MATCHES "^test_" AND "src/nearby/tr_nearby.c" IN_LIST TR_SOURCES_OF)
    target_sources(${target} PRIVATE src/nearby/tr_nearby_receive_files.c src/nearby/tr_nearby_qr.c)
    if(NOT "src/nearby/tr_reach.c" IN_LIST TR_SOURCES_OF)
      target_sources(${target} PRIVATE src/nearby/tr_reach.c src/nearby/tr_reach_stream.c src/nearby/tr_reach_pass.c)
    endif()
    target_link_libraries(${target} PRIVATE lo_reach)
  endif()
endforeach()

if(LIBEI_FOUND AND SYSTEMD_FOUND)
  foreach(target ${GD_TARGET_NAME} test_portal_pipewire)
    if(TARGET ${target})
      target_compile_definitions(${target} PRIVATE GHOSTDESK_HAS_LIBEI=1)
      target_link_libraries(${target} PRIVATE PkgConfig::LIBEI)
    endif()
  endforeach()
endif()
