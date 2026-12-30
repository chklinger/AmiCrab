HOST_CC ?= cc
VBCC_ROOT ?= $(HOME)/Developer/toolchains/vbcc-amigaos-0.9hP2
NDK_INC ?= $(VBCC_ROOT)/NDK3.2/Include_H
NDK_NET_INC ?= $(VBCC_ROOT)/NDK3.2/SANA+RoadshowTCP-IP/netinclude
VBCC_TARGET_INC ?= $(VBCC_ROOT)/targets/m68k-amigaos/include
AMISSL_SDK ?= $(VBCC_ROOT)/AmiSSL-5.27
AMISSL_INC ?= $(AMISSL_SDK)/include
VC := $(VBCC_ROOT)/bin/vc
# Application icon: generated on the host from the sources in assets/icon/.
ICON_SOURCES := assets/icon/amicrab_icon_art.py assets/icon/amicrab_icon_meta.py assets/icon/AmiCrab.info.sha256 scripts/iconkit.py
PYTHON ?= python3

# User-interface text: built-in English plus locale catalogs (scripts/catalog.py).
TEXT_SRC := src/oc_text.c src/oc_text_builtin.c
TEXT_HEADERS := include/openclaw/oc_text.h include/openclaw/oc_text_ids.h
CATALOG_SOURCES := catalogs/OpenClaw.cd $(wildcard catalogs/*.ct) scripts/catalog.py

COMMON_SRC := src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c
COMMON_HEADERS := include/openclaw/oc_base64.h include/openclaw/oc_buffer.h include/openclaw/oc_json.h include/openclaw/oc_gateway.h include/openclaw/oc_random.h include/openclaw/oc_websocket.h include/openclaw/oc_http.h include/openclaw/oc_stream.h
WORKER_SRC := src/oc_worker.c
WORKER_HEADERS := include/openclaw/oc_worker.h
CONNECTION_SRC := src/oc_connection.c
CONNECTION_HEADERS := include/openclaw/oc_connection.h
ENTROPY_SRC := src/oc_entropy.c src/oc_sha256.c src/oc_random.c
ENTROPY_HEADERS := include/openclaw/oc_entropy.h include/openclaw/oc_sha256.h include/openclaw/oc_random.h
CREDS_SRC := src/oc_credstore.c src/oc_sha256.c
CREDS_HEADERS := include/openclaw/oc_credstore.h include/openclaw/oc_sha256.h
NODE_INVOKE_SRC := src/oc_node_invoke.c src/oc_update.c src/oc_png.c src/oc_amiga_path.c src/oc_json.c src/oc_buffer.c src/oc_base64.c
NODE_INVOKE_HEADERS := include/openclaw/oc_node_invoke.h include/openclaw/oc_update.h include/openclaw/oc_png.h include/openclaw/oc_amiga_path.h include/openclaw/oc_json.h include/openclaw/oc_buffer.h include/openclaw/oc_base64.h
# The capture shared by the node's screen.snapshot and AmiCrab's screenshots.
SCREEN_GRAB_AMIGA_SRC := src/oc_screen_grab_amiga.c src/oc_shot.c
SCREEN_GRAB_AMIGA_HEADERS := include/openclaw/oc_screen_grab_amiga.h include/openclaw/oc_shot.h include/openclaw/oc_png.h
NODE_PLATFORM_AMIGA_SRC := src/oc_node_platform_amiga.c $(SCREEN_GRAB_AMIGA_SRC) src/oc_update_amiga.c src/oc_sha256.c $(NODE_INVOKE_SRC)
NODE_PLATFORM_AMIGA_HEADERS := include/openclaw/oc_node_platform_amiga.h $(SCREEN_GRAB_AMIGA_HEADERS) include/openclaw/oc_update_amiga.h include/openclaw/oc_version.h include/openclaw/oc_base64.h include/openclaw/oc_sha256.h $(NODE_INVOKE_HEADERS)
CRYPTO_SRC := src/oc_base64.c src/oc_sha256.c src/oc_identity.c
CRYPTO_HEADERS := include/openclaw/oc_base64.h include/openclaw/oc_sha256.h include/openclaw/oc_identity.h
KEYSTORE_SRC := src/oc_keystore.c src/oc_random.c $(CRYPTO_SRC)
KEYSTORE_HEADERS := include/openclaw/oc_keystore.h include/openclaw/oc_random.h $(CRYPTO_HEADERS)
AUTH_SRC := src/oc_connect_auth.c src/oc_gateway.c src/oc_buffer.c src/oc_json.c $(CRYPTO_SRC)
AUTH_HEADERS := include/openclaw/oc_connect_auth.h include/openclaw/oc_gateway.h include/openclaw/oc_buffer.h include/openclaw/oc_json.h $(CRYPTO_HEADERS)
NODE_CONNECT_SRC := src/oc_node_connect.c src/oc_buffer.c src/oc_json.c $(CRYPTO_SRC)
NODE_CONNECT_HEADERS := include/openclaw/oc_node_connect.h include/openclaw/oc_gateway.h include/openclaw/oc_buffer.h include/openclaw/oc_json.h $(CRYPTO_HEADERS)
CHAT_SRC := src/oc_chat.c src/oc_gateway.c src/oc_buffer.c src/oc_json.c
HISTORY_SRC := src/oc_history.c
HISTORY_HEADERS := include/openclaw/oc_history.h
CHAT_HEADERS := include/openclaw/oc_chat.h include/openclaw/oc_gateway.h include/openclaw/oc_buffer.h include/openclaw/oc_json.h
CHARSET_SRC := src/oc_charset.c
CHARSET_HEADERS := include/openclaw/oc_charset.h
# One locked C heap for every task (F-H1): oc_heap_amiga.c replaces vc.lib's
# malloc/free/realloc/calloc in the multi-task programs AmiCrab and OpenClawNode.
HEAP_SRC := src/oc_heap.c
HEAP_HEADERS := include/openclaw/oc_heap.h
HEAP_AMIGA_SRC := src/oc_heap_amiga.c $(HEAP_SRC)
TRANSCRIPT_STYLE_SRC := src/oc_transcript_style.c
# The heading list it reads (oc_transcript_speaker, #31); the application
# links it with the layout already.
TRANSCRIPT_STYLE_TEST_SRC := $(TRANSCRIPT_STYLE_SRC) src/oc_transcript_code.c
TRANSCRIPT_STYLE_HEADERS := include/openclaw/oc_transcript_style.h
# Figure lines (screenshot previews) inside the transcript text (0.9.30).
FIGURE_SRC := src/oc_transcript_figure.c src/oc_transcript_code.c
FIGURE_HEADERS := include/openclaw/oc_transcript_figure.h include/openclaw/oc_transcript_code.h
TRANSCRIPT_LAYOUT_SRC := src/oc_transcript_layout.c $(FIGURE_SRC)
TRANSCRIPT_LAYOUT_HEADERS := include/openclaw/oc_transcript_layout.h $(FIGURE_HEADERS)
TLS_SRC := src/oc_tls.c
TLS_HEADERS := include/openclaw/oc_tls.h
CONFIG_SRC := src/oc_config.c src/oc_token_file.c src/oc_device_name.c src/oc_screen_mode.c src/oc_shot.c $(TLS_SRC)
CONFIG_HEADERS := include/openclaw/oc_config.h include/openclaw/oc_token_file.h include/openclaw/oc_device_name.h include/openclaw/oc_screen_mode.h include/openclaw/oc_shot.h $(TLS_HEADERS)
# The Companion.prefs save transaction over ENV:/ENVARC: (1.0.20, B-W5).
CONFIG_SAVE_SRC := src/oc_config_save.c $(CONFIG_SRC)
CONFIG_SAVE_HEADERS := include/openclaw/oc_config_save.h $(CONFIG_HEADERS)
# Pending bootstrap tokens on disk (#4/#5): <path>.bind, migration, lock, atomic rewrites.
TOKEN_STORE_SRC := src/oc_token_store.c
TOKEN_STORE_HEADERS := include/openclaw/oc_token_store.h include/openclaw/oc_token_file.h include/openclaw/oc_credstore.h
TOKEN_STORE_AMIGA_SRC := src/oc_token_store_amiga.c $(TOKEN_STORE_SRC)
# A pending token's login, from its choice to its record (#4/#5).
PAIRING_SRC := src/oc_pairing.c
# #117: adoption of 1.0.20 pairings (chat half needs the settings parser).
CRED_ADOPT_SRC := src/oc_cred_adopt.c src/oc_cred_adopt_node.c
CRED_ADOPT_HEADERS := include/openclaw/oc_cred_adopt.h tests/cred117_fixtures.h
PAIRING_HEADERS := include/openclaw/oc_pairing.h $(TOKEN_STORE_HEADERS) $(CREDS_HEADERS)
TOKEN_STORE_AMIGA_HEADERS := include/openclaw/oc_token_store_amiga.h $(TOKEN_STORE_HEADERS)
SESSION_TREE_SRC := src/oc_session_tree.c
SESSION_ARCHIVE_SRC := src/oc_session_archive.c $(SESSION_TREE_SRC)
SESSION_TREE_HEADERS := include/openclaw/oc_session_tree.h include/openclaw/oc_chat.h include/openclaw/oc_gateway.h include/openclaw/oc_json.h
SESSION_ARCHIVE_HEADERS := include/openclaw/oc_session_archive.h $(SESSION_TREE_HEADERS)
DRBG_SRC := src/oc_drbg.c src/oc_sha256.c src/oc_random.c
CHAT_LINK_SRC := src/oc_chat_link.c
CHAT_LINK_HEADERS := include/openclaw/oc_chat_link.h
CHAT_OUTBOX_SRC := src/oc_chat_outbox.c
CHAT_OUTBOX_HEADERS := include/openclaw/oc_chat_outbox.h
CHAT_UNREAD_SRC := src/oc_chat_unread.c
CHAT_ACTIVITY_SRC := src/oc_chat_activity.c
CHAT_ACTIVITY_HEADERS := include/openclaw/oc_chat_activity.h
CHAT_TITLE_SRC := src/oc_chat_title.c
CHAT_TITLE_HEADERS := include/openclaw/oc_chat_title.h
APP_START_SRC := src/oc_app_start.c
APP_START_HEADERS := include/openclaw/oc_app_start.h
TRANSCRIPT_VIEW_SRC := src/oc_transcript_view.c
TRANSCRIPT_VIEW_HEADERS := include/openclaw/oc_transcript_view.h include/openclaw/oc_transcript_layout.h tests/scroll_fixture.h
TRANSCRIPT_AMIGA_SRC := src/oc_transcript_amiga.c $(TRANSCRIPT_VIEW_SRC)
TRANSCRIPT_AMIGA_HEADERS := include/openclaw/oc_transcript_amiga.h include/openclaw/oc_transcript_style.h $(TRANSCRIPT_VIEW_HEADERS)
POPUP_SRC := src/oc_popup.c
POPUP_HEADERS := include/openclaw/oc_popup.h
POPUP_AMIGA_SRC := src/oc_popup_amiga.c $(POPUP_SRC)
POPUP_AMIGA_HEADERS := include/openclaw/oc_popup_amiga.h $(POPUP_HEADERS)
NODE_LED_SRC := src/oc_node_led.c
NODE_LED_HEADERS := include/openclaw/oc_node_led.h include/openclaw/oc_node_status.h
NODE_LED_AMIGA_SRC := src/oc_node_led_amiga.c $(NODE_LED_SRC)
NODE_LED_AMIGA_HEADERS := include/openclaw/oc_node_led_amiga.h $(NODE_LED_HEADERS)
CHAT_EVENTS_SRC := src/oc_chat_events.c
CHAT_EVENTS_HEADERS := include/openclaw/oc_chat_events.h include/openclaw/oc_chat_jobs.h $(CHAT_OUTBOX_HEADERS) include/openclaw/oc_worker.h include/openclaw/oc_text_ids.h
SHOT_SRC := src/oc_shot.c
SHOT_HEADERS := include/openclaw/oc_shot.h include/openclaw/oc_text_ids.h
CHAT_ATTACH_SRC := src/oc_chat_attach.c
CHAT_ATTACH_HEADERS := include/openclaw/oc_chat_attach.h $(CHAT_OUTBOX_HEADERS)
# The attachment tests also build a real PNG and client frame.
CHAT_ATTACH_TEST_SRC := $(CHAT_ATTACH_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) src/oc_base64.c src/oc_png.c src/oc_websocket.c src/oc_random.c $(TEXT_SRC)
CHAT_ATTACH_TEST_HEADERS := $(CHAT_ATTACH_HEADERS) $(CHAT_HEADERS) include/openclaw/oc_base64.h include/openclaw/oc_png.h include/openclaw/oc_websocket.h include/openclaw/oc_random.h $(TEXT_HEADERS)
# Files to attach (0.9.35): bounded reading and the status after a drop.
CHAT_FILE_SRC := src/oc_chat_file.c
CHAT_FILE_HEADERS := $(CHAT_ATTACH_HEADERS) $(TEXT_HEADERS)
CHAT_FILE_TEST_SRC := $(CHAT_FILE_SRC) $(CHAT_ATTACH_TEST_SRC)
CHAT_FILE_TEST_HEADERS := $(CHAT_FILE_HEADERS) $(CHAT_ATTACH_TEST_HEADERS)
CHAT_SEND_SRC := src/oc_chat_send.c
CHAT_SEND_HEADERS := include/openclaw/oc_chat_send.h include/openclaw/oc_chat_attach.h $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS)
# Unsent messages across a restart (#122).
CHAT_UNSENT_SRC := src/oc_chat_unsent.c
CHAT_UNSENT_HEADERS := $(CHAT_SEND_HEADERS) $(CHAT_ATTACH_HEADERS) include/openclaw/oc_sha256.h
CHAT_UNSENT_TEST_SRC := $(CHAT_UNSENT_SRC) src/oc_sha256.c $(CHAT_SEND_SRC) $(CHAT_ATTACH_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC)
CHAT_UNSENT_TEST_HEADERS := $(CHAT_UNSENT_HEADERS) $(CHAT_SEND_HEADERS) $(CHAT_HEADERS) $(TEXT_HEADERS) tests/oc_test_tmpfile.h
APP_OPTIONS_SRC := src/oc_app_options.c
APP_OPTIONS_HEADERS := include/openclaw/oc_app_options.h include/openclaw/oc_chat_config.h $(CONFIG_HEADERS)
SIDEBAR_SRC := src/oc_sidebar.c
# The row marks in oc_sidebar.c coordinate these (host tests link them; the
# application links them anyway).
SIDEBAR_MARKS_SRC := $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC)
SIDEBAR_HEADERS := include/openclaw/oc_sidebar.h $(SESSION_TREE_HEADERS) $(CHARSET_HEADERS) include/openclaw/oc_chat_unread.h $(CHAT_ACTIVITY_HEADERS) $(CHAT_TITLE_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS)
SIDEBAR_ACTIONS_SRC := src/oc_sidebar_actions.c
SIDEBAR_ACTIONS_HEADERS := include/openclaw/oc_sidebar_actions.h include/openclaw/oc_chat_config.h $(SIDEBAR_HEADERS) $(CHAT_OUTBOX_HEADERS) $(SESSION_ARCHIVE_HEADERS) include/openclaw/oc_worker.h include/openclaw/oc_text_ids.h
# #123: pages the active list loads by itself, remembered per Gateway.
ROSTER_FILL_SRC := src/oc_roster_fill.c
ROSTER_FILL_HEADERS := include/openclaw/oc_roster_fill.h $(SESSION_TREE_HEADERS)
SIDEBAR_AMIGA_SRC := src/oc_sidebar_amiga.c $(SIDEBAR_SRC) $(SIDEBAR_ACTIONS_SRC) src/oc_roster_fill_amiga.c $(ROSTER_FILL_SRC)
SIDEBAR_AMIGA_HEADERS := include/openclaw/oc_sidebar_amiga.h $(SIDEBAR_HEADERS) $(SIDEBAR_ACTIONS_HEADERS) $(POPUP_HEADERS) include/openclaw/oc_roster_fill_amiga.h $(ROSTER_FILL_HEADERS)
LIVE_REPLY_SRC := src/oc_live_reply.c
LIVE_REPLY_HEADERS := include/openclaw/oc_live_reply.h
CHAT_TIMER_SRC := src/oc_chat_timer.c
CHAT_TIMER_HEADERS := include/openclaw/oc_chat_timer.h
CHAT_TIMER_AMIGA_SRC := src/oc_chat_timer_amiga.c $(CHAT_TIMER_SRC)
CHAT_TIMER_AMIGA_HEADERS := include/openclaw/oc_chat_timer_amiga.h $(CHAT_TIMER_HEADERS)
# History pictures loaded from the Gateway (0.9.31): zlib, PNG and JPEG into
# the preview, and the media request and response. (The loader's renamed
# socket layer, oc_socket_media_amiga.h, is a fixed list of names and is
# not listed with the application's headers: amake V1.0 takes about 100
# names per rule.)
IMAGE_DECODE_SRC := src/oc_image_decode.c src/oc_inflate.c
IMAGE_DECODE_HEADERS := include/openclaw/oc_image_decode.h include/openclaw/oc_inflate.h
MEDIA_FETCH_SRC := src/oc_media_fetch.c
MEDIA_FETCH_HEADERS := include/openclaw/oc_media_fetch.h
MEDIA_FETCH_TEST_SRC := $(MEDIA_FETCH_SRC) $(CHAT_SRC) $(TEXT_SRC)
# The previews of sent screenshots and which shown message they belong to.
CHAT_THUMBS_SRC := src/oc_chat_thumbs.c
CHAT_THUMBS_HEADERS := include/openclaw/oc_chat_thumbs.h $(CHAT_ATTACH_HEADERS) $(HISTORY_HEADERS)
# The screenshot strip below the composer (0.9.32): geometry, selection, scaling.
CHAT_STRIP_SRC := src/oc_chat_strip.c
CHAT_STRIP_HEADERS := include/openclaw/oc_chat_strip.h $(CHAT_ATTACH_HEADERS)
# The attachment row's pixel icons and hover hints (0.9.40).
# The Gateway terminal (1.0.17): screen, colours, keys, wire, sessions, grant.
TERM_SRC := src/oc_term_screen.c src/oc_term_pens.c src/oc_term_keys.c src/oc_term_proto.c src/oc_term_link.c src/oc_term_grant.c
TERM_HEADERS := include/openclaw/oc_term_screen.h include/openclaw/oc_term_pens.h include/openclaw/oc_term_keys.h include/openclaw/oc_term_proto.h include/openclaw/oc_term_link.h include/openclaw/oc_term_grant.h
TERM_TEST_SRC := $(TERM_SRC) src/oc_json.c src/oc_buffer.c src/oc_sha256.c
TERM_TEST_HEADERS := $(TERM_HEADERS) include/openclaw/oc_json.h include/openclaw/oc_buffer.h include/openclaw/oc_sha256.h
CHAT_ICONS_SRC := src/oc_chat_icons.c src/oc_chat_hint.c
SECRET_FIELD_SRC := src/oc_secret_field.c
SECRET_FIELD_HEADERS := include/openclaw/oc_secret_field.h
CHAT_ICONS_HEADERS := include/openclaw/oc_chat_icons.h include/openclaw/oc_chat_hint.h include/openclaw/oc_text_ids.h
CHAT_TRANSCRIPT_SRC := src/oc_chat_transcript.c $(CHAT_THUMBS_SRC)
CHAT_TRANSCRIPT_HEADERS := include/openclaw/oc_chat_transcript.h $(HISTORY_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHARSET_HEADERS) $(CHAT_HEADERS) $(CHAT_THUMBS_HEADERS) $(FIGURE_HEADERS)
# What a transcript test links besides oc_chat_transcript.c (which it includes).
CHAT_TRANSCRIPT_TEST_SRC := $(CHAT_THUMBS_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(TEXT_SRC)
# The preview cache's own tests (with the history decoder and the transcript).
CHAT_THUMBS_TEST_SRC := $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(TEXT_SRC)
CHAT_THUMBS_TEST_HEADERS := $(CHAT_TRANSCRIPT_HEADERS) $(TEXT_HEADERS)
CHAT_UNREAD_HEADERS := include/openclaw/oc_chat_unread.h
NODE_STATUS_SRC := src/oc_node_status.c
NODE_STATUS_HEADERS := include/openclaw/oc_node_status.h
NODE_STATUS_AMIGA_SRC := src/oc_node_status_amiga.c $(NODE_STATUS_SRC)
NODE_STATUS_AMIGA_HEADERS := include/openclaw/oc_node_status_amiga.h $(NODE_STATUS_HEADERS)
APP_PROOF_SRC := src/oc_app_proof.c
APP_PROOF_HEADERS := include/openclaw/oc_app_proof.h $(CHAT_ACTIVITY_HEADERS) $(CHAT_TITLE_HEADERS) $(CHAT_TRANSCRIPT_HEADERS) $(CHAT_UNREAD_HEADERS) $(SESSION_TREE_HEADERS) $(POPUP_HEADERS)
APP_PROOF_AMIGA_SRC := src/oc_app_proof_amiga.c $(APP_PROOF_SRC)
APP_PROOF_AMIGA_HEADERS := include/openclaw/oc_app_proof_amiga.h $(APP_PROOF_HEADERS) $(APP_OPTIONS_HEADERS) $(SIDEBAR_AMIGA_HEADERS)
CHAT_WINDOW_SRC := src/oc_chat_window.c
CHAT_WINDOW_HEADERS := include/openclaw/oc_chat_window.h include/openclaw/oc_screen_mode.h include/openclaw/oc_text_ids.h
# The movable dividers (0.9.36).
CHAT_SPLIT_SRC := src/oc_chat_split.c
CHAT_SPLIT_HEADERS := include/openclaw/oc_chat_split.h
CHAT_WINDOW_AMIGA_SRC := src/oc_chat_window_amiga.c src/oc_chat_screen_amiga.c $(CHAT_WINDOW_SRC) src/oc_chat_split_amiga.c $(CHAT_SPLIT_SRC)
CHAT_WINDOW_AMIGA_HEADERS := include/openclaw/oc_chat_window_amiga.h include/openclaw/oc_chat_screen_amiga.h $(CHAT_WINDOW_HEADERS) $(APP_PROOF_AMIGA_HEADERS)
APP_SETTINGS_SRC := src/oc_app_settings.c
APP_SETTINGS_HEADERS := include/openclaw/oc_app_settings.h include/openclaw/oc_chat_config.h $(CONFIG_HEADERS) $(CREDS_HEADERS)
APP_SETTINGS_AMIGA_SRC := src/oc_app_settings_amiga.c $(APP_SETTINGS_SRC)
APP_SETTINGS_AMIGA_HEADERS := include/openclaw/oc_app_settings_amiga.h $(APP_SETTINGS_HEADERS) include/openclaw/oc_config_amiga.h include/openclaw/oc_chat_amiga.h
DRBG_HEADERS := include/openclaw/oc_drbg.h include/openclaw/oc_sha256.h include/openclaw/oc_random.h
VENDOR_HEADERS := vendor/monocypher/monocypher.h vendor/monocypher/monocypher-ed25519.h
HOST_CFLAGS := -std=c89 -pedantic -Wall -Wextra -Werror -Iinclude
# Vendored Monocypher is upstream C99 and stays outside the strict C89 gate.
HOST_VENDOR_CFLAGS := -std=c99 -O2 -Wall -Wextra
AMIGA_CFLAGS := +aos68k -cpu=68020 -O2 -DAMISSL_NO_STATIC_FUNCTIONS -Iinclude -I$(AMISSL_INC) -I$(VBCC_TARGET_INC) -I$(NDK_NET_INC) -I$(NDK_INC)

.PHONY: all catalog-check catalogs file-lock-check test test-heap-control test-heap-tsan test-app-icon test-release test-attach-wire test-term-wire test-session-contract test-sanitize test-node-results version-check app-icon app-icon-preview amiga amiga-test amiga-package-binaries clean

all: test

version-check:
	sh tests/check_version.sh

# Every fopen..fclose of the window-task settings code runs under the
# program's file lock, and ENVARC: is never rewritten in place (1.0.20,
# F-H2, B-W5).
file-lock-check: tests/check_file_locks.py src/oc_config_amiga.c src/oc_app_settings_amiga.c src/openclaw_prefs.c
	$(PYTHON) -I -B tests/check_file_locks.py .

# The generated ID header/table must match catalogs/OpenClaw.cd, and every
# translation must be complete and keep the %s placeholders.
catalog-check: $(CATALOG_SOURCES) include/openclaw/oc_text_ids.h src/oc_text_builtin.c
	$(PYTHON) -I -B scripts/catalog.py check
	$(PYTHON) -I -B tests/test_catalog.py

# Binary locale catalogs for the Workbench package (Catalogs/<language>/).
catalogs: $(CATALOG_SOURCES)
	rm -rf build/generated/catalogs
	mkdir -p build/generated/catalogs
	$(PYTHON) -I -B scripts/catalog.py build build/generated/catalogs

# Credits and licences shown by the About page (installed as Credits.txt).
build/generated/Credits.txt: LICENSE THIRD-PARTY-NOTICES.md scripts/make-credits.py include/openclaw/oc_version.h
	mkdir -p build/generated
	$(PYTHON) -I -B scripts/make-credits.py $@

build/host/test_text: tests/test_text.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_text.c $(TEXT_SRC) -o $@

build/host/test_text_sanitize: tests/test_text.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_text.c $(TEXT_SRC) -o $@

build/host/test_gateway: tests/test_gateway.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_gateway.c $(COMMON_SRC) -o $@

build/host/test_json_ws: tests/test_json_ws.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_json_ws.c $(COMMON_SRC) -o $@

build/host/vendor/monocypher.o: vendor/monocypher/monocypher.c $(VENDOR_HEADERS)
	mkdir -p build/host/vendor
	$(HOST_CC) $(HOST_VENDOR_CFLAGS) -c vendor/monocypher/monocypher.c -o $@

build/host/vendor/monocypher-ed25519.o: vendor/monocypher/monocypher-ed25519.c $(VENDOR_HEADERS)
	mkdir -p build/host/vendor
	$(HOST_CC) $(HOST_VENDOR_CFLAGS) -c vendor/monocypher/monocypher-ed25519.c -o $@

HOST_VENDOR_OBJS := build/host/vendor/monocypher.o build/host/vendor/monocypher-ed25519.o

build/host/test_crypto: tests/test_crypto.c $(CRYPTO_SRC) $(CRYPTO_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_crypto.c $(CRYPTO_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_connect_auth: tests/test_connect_auth.c $(AUTH_SRC) $(AUTH_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_connect_auth.c $(AUTH_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_node_connect: tests/test_node_connect.c $(NODE_CONNECT_SRC) $(NODE_CONNECT_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_node_connect.c $(NODE_CONNECT_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_entropy: tests/test_entropy.c $(ENTROPY_SRC) $(ENTROPY_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_entropy.c $(ENTROPY_SRC) -o $@

build/host/test_credstore: tests/test_credstore.c $(CREDS_SRC) $(CREDS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_credstore.c $(CREDS_SRC) -o $@

build/host/test_cred_adopt: tests/test_cred_adopt.c $(CRED_ADOPT_SRC) $(CRED_ADOPT_HEADERS) $(CREDS_SRC) $(CREDS_HEADERS) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -Itests tests/test_cred_adopt.c $(CRED_ADOPT_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_cred_adopt_sanitize: tests/test_cred_adopt.c $(CRED_ADOPT_SRC) $(CRED_ADOPT_HEADERS) $(CREDS_SRC) $(CREDS_HEADERS) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -Itests -fsanitize=address,undefined tests/test_cred_adopt.c $(CRED_ADOPT_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

# #49: oc_credstore.c with AmigaOS rename() semantics (included by the test).
build/host/test_credstore_amiga_rename: tests/test_credstore_amiga_rename.c $(CREDS_SRC) $(CREDS_HEADERS) tests/cred117_fixtures.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_credstore_amiga_rename.c src/oc_sha256.c -o $@

build/host/test_node_invoke: tests/test_node_invoke.c tests/node_run_envelope.h $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_node_invoke.c $(NODE_INVOKE_SRC) -o $@

build/host/test_chat: tests/test_chat.c $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat.c $(CHAT_SRC) $(TEXT_SRC) -o $@

# The test compiles src/oc_history.c itself to inject allocation failures.
build/host/test_history: tests/test_history.c $(HISTORY_SRC) $(HISTORY_HEADERS) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_history.c $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_roster_fill: tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(ROSTER_FILL_HEADERS) $(SIDEBAR_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_session_tree: tests/test_session_tree.c $(SESSION_TREE_SRC) $(SESSION_TREE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_session_tree.c $(SESSION_TREE_SRC) $(TEXT_SRC) -o $@

build/host/test_session_archive: tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(SESSION_ARCHIVE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_session_archive_sanitize: tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(SESSION_ARCHIVE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_charset: tests/test_charset.c $(CHARSET_SRC) $(CHARSET_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_charset.c $(CHARSET_SRC) -o $@

build/host/test_transcript_style: tests/test_transcript_style.c $(TRANSCRIPT_STYLE_TEST_SRC) $(TRANSCRIPT_STYLE_HEADERS) include/openclaw/oc_transcript_code.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_style.c $(TRANSCRIPT_STYLE_TEST_SRC) $(TEXT_SRC) -o $@

# Markdown fenced code blocks and box drawing in the transcript (0.9.38).
build/host/test_transcript_code: tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(CHARSET_SRC) $(CHARSET_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_transcript_code_sanitize: tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(CHARSET_SRC) $(CHARSET_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_transcript_layout: tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TEXT_SRC) -o $@

build/host/test_screen_mode: tests/test_screen_mode.c src/oc_screen_mode.c include/openclaw/oc_screen_mode.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_screen_mode.c src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_config: tests/test_config.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_config.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_config_save: tests/test_config_save.c $(CONFIG_SAVE_SRC) $(CONFIG_SAVE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_config_save.c $(CONFIG_SAVE_SRC) $(TEXT_SRC) -o $@

build/host/test_tls: tests/test_tls.c $(TLS_SRC) $(TLS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_tls.c $(TLS_SRC) -o $@

build/host/test_keystore: tests/test_keystore.c $(KEYSTORE_SRC) $(KEYSTORE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_keystore.c $(KEYSTORE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_drbg: tests/test_drbg.c $(DRBG_SRC) $(DRBG_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_drbg.c $(DRBG_SRC) -o $@

JSON_BUILDERS_SRC := src/oc_chat.c src/oc_gateway.c src/oc_node_connect.c src/oc_buffer.c src/oc_json.c $(CRYPTO_SRC) $(TEXT_SRC)

build/host/test_json_builders: tests/test_json_builders.c $(JSON_BUILDERS_SRC) $(CHAT_HEADERS) $(NODE_CONNECT_HEADERS) $(TEXT_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_json_builders.c $(JSON_BUILDERS_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_png: tests/test_png.c src/oc_png.c include/openclaw/oc_png.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_png.c src/oc_png.c -o $@

build/host/test_chat_link: tests/test_chat_link.c $(CHAT_LINK_SRC) $(CHAT_LINK_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_link.c $(CHAT_LINK_SRC) -o $@

build/host/test_chat_outbox: tests/test_chat_outbox.c $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_outbox.c $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_outbox_sanitize: tests/test_chat_outbox.c $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_outbox.c $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_unread: tests/test_chat_unread.c $(CHAT_UNREAD_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHAT_UNREAD_HEADERS) $(SESSION_TREE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_unread.c $(CHAT_UNREAD_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_unread_sanitize: tests/test_chat_unread.c $(CHAT_UNREAD_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHAT_UNREAD_HEADERS) $(SESSION_TREE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_unread.c $(CHAT_UNREAD_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_activity: tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_ACTIVITY_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_activity_sanitize: tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_ACTIVITY_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_title: tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHAT_TITLE_HEADERS) $(SESSION_TREE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_title_sanitize: tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHAT_TITLE_HEADERS) $(SESSION_TREE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_app_start: tests/test_app_start.c $(APP_START_SRC) $(APP_START_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_start.c $(APP_START_SRC) -o $@

build/host/test_app_start_sanitize: tests/test_app_start.c $(APP_START_SRC) $(APP_START_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_start.c $(APP_START_SRC) -o $@

build/host/test_node_led: tests/test_node_led.c $(NODE_LED_SRC) $(NODE_LED_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_node_led.c $(NODE_LED_SRC) -o $@

build/host/test_node_led_sanitize: tests/test_node_led.c $(NODE_LED_SRC) $(NODE_LED_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_node_led.c $(NODE_LED_SRC) -o $@

build/host/test_popup: tests/test_popup.c $(POPUP_SRC) $(POPUP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_popup.c $(POPUP_SRC) -o $@

build/host/test_popup_sanitize: tests/test_popup.c $(POPUP_SRC) $(POPUP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_popup.c $(POPUP_SRC) -o $@

build/host/test_chat_transcript: tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_SRC) $(CHAT_TRANSCRIPT_HEADERS) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_TEST_SRC) -o $@

build/host/test_chat_transcript_sanitize: tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_SRC) $(CHAT_TRANSCRIPT_HEADERS) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_TEST_SRC) -o $@

build/host/test_chat_live: tests/test_chat_live.c $(LIVE_REPLY_SRC) $(LIVE_REPLY_HEADERS) $(CHAT_TIMER_SRC) $(CHAT_TIMER_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_live.c $(CHAT_TIMER_SRC) -o $@

build/host/test_chat_live_sanitize: tests/test_chat_live.c $(LIVE_REPLY_SRC) $(LIVE_REPLY_HEADERS) $(CHAT_TIMER_SRC) $(CHAT_TIMER_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_live.c $(CHAT_TIMER_SRC) -o $@

build/host/test_sidebar: tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_sidebar_sanitize: tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_sidebar_actions: tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SIDEBAR_ACTIONS_HEADERS) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_sidebar_actions_sanitize: tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SIDEBAR_ACTIONS_HEADERS) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_input: tests/test_chat_input.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_input.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_chat_input_sanitize: tests/test_chat_input.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_input.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_app_options: tests/test_app_options.c tests/oc_test_tmpfile.h $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_app_options_sanitize: tests/test_app_options.c tests/oc_test_tmpfile.h $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_shot: tests/test_shot.c $(SHOT_SRC) $(SHOT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_shot.c $(SHOT_SRC) -o $@

build/host/test_shot_sanitize: tests/test_shot.c $(SHOT_SRC) $(SHOT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_shot.c $(SHOT_SRC) -o $@

build/host/test_image_decode: tests/test_image_decode.c tests/image_fixtures.h $(IMAGE_DECODE_SRC) $(IMAGE_DECODE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -Itests tests/test_image_decode.c $(IMAGE_DECODE_SRC) -o $@

build/host/test_image_decode_sanitize: tests/test_image_decode.c tests/image_fixtures.h $(IMAGE_DECODE_SRC) $(IMAGE_DECODE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -Itests -fsanitize=address,undefined tests/test_image_decode.c $(IMAGE_DECODE_SRC) -o $@

build/host/test_media_fetch: tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) $(MEDIA_FETCH_HEADERS) $(CHAT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) -o $@

build/host/test_media_fetch_sanitize: tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) $(MEDIA_FETCH_HEADERS) $(CHAT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) -o $@

build/host/test_chat_thumbs: tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) $(CHAT_THUMBS_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) -o $@

build/host/test_chat_thumbs_sanitize: tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) $(CHAT_THUMBS_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) -o $@

# The Gateway terminal (1.0.17).
build/host/test_term_screen: tests/test_term_screen.c src/oc_term_screen.c include/openclaw/oc_term_screen.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_term_screen.c src/oc_term_screen.c -o $@

build/host/test_term_screen_sanitize: tests/test_term_screen.c src/oc_term_screen.c include/openclaw/oc_term_screen.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_term_screen.c src/oc_term_screen.c -o $@

build/host/test_term_input: tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c $(TERM_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c -o $@

build/host/test_term_input_sanitize: tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c $(TERM_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c -o $@

build/host/test_heap: tests/test_heap.c $(HEAP_SRC) $(HEAP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -pthread tests/test_heap.c $(HEAP_SRC) -o $@

build/host/test_heap_sanitize: tests/test_heap.c $(HEAP_SRC) $(HEAP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -pthread -fsanitize=address,undefined tests/test_heap.c $(HEAP_SRC) -o $@

# The same contention test under ThreadSanitizer (not part of test-sanitize).
build/host/test_heap_tsan: tests/test_heap.c $(HEAP_SRC) $(HEAP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -pthread -fsanitize=thread tests/test_heap.c $(HEAP_SRC) -o $@

# Negative control: the heap without exclusion must be caught, and must fail
# cleanly (exit status 1, no crash); see tests/test_heap.c.
test-heap-control: build/host/test_heap build/host/test_heap_sanitize
	@for t in ./build/host/test_heap ./build/host/test_heap_sanitize; do \
		$$t --no-lock-control > build/host/heap-control.log 2>&1; rc=$$?; cat build/host/heap-control.log; \
		if [ $$rc -ne 1 ] || ! grep -q 'FAILED as expected' build/host/heap-control.log; then \
			echo "heap no-lock control did not fail as expected ($$t, rc=$$rc)"; exit 1; fi; \
	done

test-heap-tsan: build/host/test_heap_tsan
	./build/host/test_heap_tsan

build/host/test_term_proto: tests/test_term_proto.c $(TERM_TEST_SRC) $(TERM_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_term_proto.c $(TERM_TEST_SRC) -o $@

build/host/test_term_proto_sanitize: tests/test_term_proto.c $(TERM_TEST_SRC) $(TERM_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_term_proto.c $(TERM_TEST_SRC) -o $@

# The terminal's requests (terminal.open/input/resize/close and the live
# scope upgrade), re-parsed by Node and, with OPENCLAW_DIST naming an
# installed Gateway dist, checked by its own compiled validators. Local
# files only; nothing connects to a Gateway.
test-term-wire: build/host/test_term_proto
	rm -rf build/host/term-wire
	mkdir -p build/host/term-wire
	./build/host/test_term_proto build/host/term-wire >/dev/null
	node scripts/check-term-wire.mjs build/host/term-wire $(if $(OPENCLAW_DIST),--gateway $(OPENCLAW_DIST),)

build/host/test_secret_field: tests/test_secret_field.c $(SECRET_FIELD_SRC) $(SECRET_FIELD_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_secret_field.c $(SECRET_FIELD_SRC) -o $@

build/host/test_secret_field_sanitize: tests/test_secret_field.c $(SECRET_FIELD_SRC) $(SECRET_FIELD_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_secret_field.c $(SECRET_FIELD_SRC) -o $@

build/host/test_chat_icons: tests/test_chat_icons.c $(CHAT_ICONS_SRC) $(CHAT_ICONS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_icons.c $(CHAT_ICONS_SRC) -o $@

build/host/test_chat_icons_sanitize: tests/test_chat_icons.c $(CHAT_ICONS_SRC) $(CHAT_ICONS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_icons.c $(CHAT_ICONS_SRC) -o $@

build/host/test_chat_strip: tests/test_chat_strip.c $(CHAT_STRIP_SRC) $(CHAT_STRIP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_strip.c $(CHAT_STRIP_SRC) -o $@

build/host/test_chat_strip_sanitize: tests/test_chat_strip.c $(CHAT_STRIP_SRC) $(CHAT_STRIP_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_strip.c $(CHAT_STRIP_SRC) -o $@

build/host/test_chat_file: tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) $(CHAT_FILE_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) -o $@

build/host/test_chat_file_sanitize: tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) $(CHAT_FILE_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) -o $@

build/host/test_chat_unsent: tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) $(CHAT_UNSENT_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) -o $@

build/host/test_chat_unsent_sanitize: tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) $(CHAT_UNSENT_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) -o $@

build/host/test_chat_attach: tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) $(CHAT_ATTACH_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) -o $@

build/host/test_chat_attach_sanitize: tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) $(CHAT_ATTACH_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) -o $@

build/host/test_chat_send: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_send_sanitize: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_app_proof: tests/test_app_proof.c tests/oc_test_tmpfile.h $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_app_proof_sanitize: tests/test_app_proof.c tests/oc_test_tmpfile.h $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_window: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_chat_window_sanitize: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_chat_split: tests/test_chat_split.c $(CHAT_SPLIT_SRC) $(CHAT_SPLIT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_split.c $(CHAT_SPLIT_SRC) -o $@

build/host/test_chat_split_sanitize: tests/test_chat_split.c $(CHAT_SPLIT_SRC) $(CHAT_SPLIT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_split.c $(CHAT_SPLIT_SRC) -o $@

build/host/test_token_file: tests/test_token_file.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_token_file.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_token_file_sanitize: tests/test_token_file.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_token_file.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_token_store: tests/test_token_store.c $(TOKEN_STORE_SRC) $(TOKEN_STORE_HEADERS) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_token_store.c $(TOKEN_STORE_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_token_store_sanitize: tests/test_token_store.c $(TOKEN_STORE_SRC) $(TOKEN_STORE_HEADERS) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_token_store.c $(TOKEN_STORE_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_pairing: tests/test_pairing.c $(PAIRING_SRC) $(PAIRING_HEADERS) $(TOKEN_STORE_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -pthread tests/test_pairing.c $(PAIRING_SRC) $(TOKEN_STORE_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_pairing_sanitize: tests/test_pairing.c $(PAIRING_SRC) $(PAIRING_HEADERS) $(TOKEN_STORE_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -pthread -fsanitize=address,undefined tests/test_pairing.c $(PAIRING_SRC) $(TOKEN_STORE_SRC) $(CREDS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_app_settings: tests/test_app_settings.c $(APP_SETTINGS_SRC) $(APP_SETTINGS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_settings.c $(APP_SETTINGS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_app_settings_sanitize: tests/test_app_settings.c $(APP_SETTINGS_SRC) $(APP_SETTINGS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_settings.c $(APP_SETTINGS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_events: tests/test_chat_events.c $(CHAT_EVENTS_SRC) $(CHAT_EVENTS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_events.c $(CHAT_EVENTS_SRC) -o $@

build/host/test_chat_events_sanitize: tests/test_chat_events.c $(CHAT_EVENTS_SRC) $(CHAT_EVENTS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_events.c $(CHAT_EVENTS_SRC) -o $@

build/host/test_transcript_view: tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) $(TRANSCRIPT_VIEW_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) -o $@

build/host/test_transcript_view_sanitize: tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) $(TRANSCRIPT_VIEW_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) -o $@

build/host/test_node_status: tests/test_node_status.c $(NODE_STATUS_SRC) $(NODE_STATUS_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_node_status.c $(NODE_STATUS_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_link_sanitize: tests/test_chat_link.c $(CHAT_LINK_SRC) $(CHAT_LINK_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_link.c $(CHAT_LINK_SRC) -o $@

build/host/test_node_status_sanitize: tests/test_node_status.c $(NODE_STATUS_SRC) $(NODE_STATUS_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_node_status.c $(NODE_STATUS_SRC) $(TEXT_SRC) -o $@

# Every node.invoke.result the unit tests emit, re-parsed by Node and checked
# against the installed Gateway's own NodeInvokeResultParams validator (falls
# back to JSON-only when no Gateway is installed); PNG output is inflated.
test-node-results: build/host/test_node_invoke build/host/test_png build/host/test_json_builders
	rm -rf build/host/node-results build/host/png
	mkdir -p build/host/node-results build/host/png
	OC_JSON_BUILDER_DUMP=build/host/node-results/builders.tsv ./build/host/test_json_builders
	node scripts/check-json-builders.mjs build/host/node-results/builders.tsv
	OC_NI_RESULT_DUMP=build/host/node-results/frames.jsonl ./build/host/test_node_invoke
	node scripts/check-node-results.mjs build/host/node-results/frames.jsonl
	./build/host/test_png build/host/png
	node scripts/check-png-roundtrip.mjs build/host/png

# The chat.send frames that carry a screenshot, exactly as the worker writes
# them (header, payload streamed in pieces and masked): unmasked and parsed
# by Node, the base64 content compared byte for byte with the PNG, the PNG
# inflated; with OPENCLAW_DIST also checked by the installed Gateway's own
# chat.send validator (required then) and, in a fresh scratch state under
# /tmp (removed afterwards), by its attachment parser (files offloaded with
# their bytes). Reads local files only; no Gateway is contacted.
test-attach-wire: build/host/test_chat_attach
	rm -rf build/host/attach-wire
	mkdir -p build/host/attach-wire
	./build/host/test_chat_attach build/host/attach-wire
	node scripts/check-attach-wire.mjs build/host/attach-wire $(if $(OPENCLAW_DIST),--require-gateway,)
	$(if $(OPENCLAW_DIST),scratch=$$(mktemp -d /tmp/amicrab-attach-parse.XXXXXX) && mkdir "$$scratch/state" && \
	HOME="$$scratch" OPENCLAW_STATE_DIR="$$scratch/state" \
	node scripts/check-attach-wire.mjs build/host/attach-wire --require-gateway --gateway-parse; \
	status=$$?; rm -rf "$$scratch"; exit $$status,)

# The sidebar's sessions.* requests, re-parsed by Node and, with
# OPENCLAW_DIST naming an installed Gateway dist, checked by its own
# compiled validators (required then). Reads local files only.
test-session-contract: build/host/test_session_archive
	rm -f build/host/session-requests.tsv
	OC_SESSION_REQUEST_DUMP=build/host/session-requests.tsv ./build/host/test_session_archive
	node scripts/check-session-requests.mjs build/host/session-requests.tsv $(if $(OPENCLAW_DIST),--require-gateway,)

.PHONY: config-recovery-check
config-recovery-check:
	sh tests/check_config_recovery.sh

test: version-check catalog-check file-lock-check config-recovery-check build/host/test_text build/host/test_gateway build/host/test_json_ws build/host/test_transport build/host/test_worker build/host/test_connection build/host/test_entropy build/host/test_credstore build/host/test_credstore_amiga_rename build/host/test_node_invoke build/host/test_chat build/host/test_history build/host/test_session_tree build/host/test_roster_fill build/host/test_session_archive build/host/test_charset build/host/test_transcript_style build/host/test_transcript_layout build/host/test_config build/host/test_config_save build/host/test_screen_mode build/host/test_tls build/host/test_crypto build/host/test_connect_auth build/host/test_node_connect build/host/test_keystore build/host/test_drbg build/host/test_png build/host/test_update build/host/test_install build/host/test_chat_link build/host/test_chat_outbox build/host/test_chat_unread build/host/test_chat_activity build/host/test_chat_title build/host/test_node_status build/host/test_app_start build/host/test_node_led build/host/test_popup build/host/test_transcript_view build/host/test_chat_transcript build/host/test_chat_live build/host/test_sidebar build/host/test_sidebar_actions build/host/test_chat_input build/host/test_chat_events build/host/test_app_options build/host/test_chat_send build/host/test_shot build/host/test_chat_attach build/host/test_chat_file build/host/test_chat_strip build/host/test_chat_icons build/host/test_secret_field build/host/test_chat_thumbs build/host/test_image_decode build/host/test_media_fetch build/host/test_app_proof build/host/test_chat_window build/host/test_app_settings build/host/test_token_file build/host/test_chat_split build/host/test_update_manifest build/host/test_update_net build/host/test_lha build/host/test_update_online build/host/test_transcript_code build/host/test_term_screen build/host/test_term_input build/host/test_term_proto build/host/test_token_store build/host/test_ws_amiga build/host/test_ws_amiga_defer build/host/test_socket_amiga_host build/host/test_heap build/host/test_pairing build/host/test_cred_adopt build/host/test_install_leftovers build/host/test_chat_unsent
	./build/host/test_text
	./build/host/test_gateway
	./build/host/test_json_ws
	./build/host/test_transport
	./build/host/test_worker
	./build/host/test_connection
	./build/host/test_entropy
	./build/host/test_credstore
	./build/host/test_credstore_amiga_rename
	./build/host/test_node_invoke
	./build/host/test_chat
	./build/host/test_history
	./build/host/test_session_tree
	./build/host/test_roster_fill
	./build/host/test_session_archive
	./build/host/test_charset
	./build/host/test_transcript_style
	./build/host/test_transcript_layout
	./build/host/test_transcript_code
	./build/host/test_config
	./build/host/test_config_save
	./build/host/test_screen_mode
	./build/host/test_tls
	./build/host/test_crypto
	./build/host/test_connect_auth
	./build/host/test_node_connect
	./build/host/test_keystore
	./build/host/test_drbg
	./build/host/test_update
	./build/host/test_install
	./build/host/test_install_leftovers
	./build/host/test_chat_link
	./build/host/test_chat_outbox
	./build/host/test_chat_unread
	./build/host/test_chat_activity
	./build/host/test_chat_title
	./build/host/test_node_status
	./build/host/test_app_start
	./build/host/test_node_led
	./build/host/test_popup
	./build/host/test_transcript_view
	./build/host/test_chat_transcript
	./build/host/test_chat_file
	./build/host/test_chat_strip
	./build/host/test_chat_icons
	./build/host/test_secret_field
	./build/host/test_chat_thumbs
	./build/host/test_image_decode
	./build/host/test_media_fetch
	./build/host/test_chat_live
	./build/host/test_sidebar
	./build/host/test_sidebar_actions
	./build/host/test_chat_input
	./build/host/test_chat_events
	./build/host/test_app_settings
	./build/host/test_token_file
	./build/host/test_token_store
	./build/host/test_pairing
	./build/host/test_cred_adopt
	./build/host/test_chat_window
	./build/host/test_chat_split
	./build/host/test_update_manifest
	./build/host/test_update_net
	./build/host/test_lha
	./build/host/test_update_online
	./build/host/test_app_proof
	./build/host/test_chat_send
	./build/host/test_chat_unsent
	./build/host/test_shot
	./build/host/test_app_options
	$(MAKE) test-node-results
	./build/host/test_term_screen
	./build/host/test_term_input
	./build/host/test_term_proto
	./build/host/test_ws_amiga
	./build/host/test_ws_amiga_defer
	./build/host/test_socket_amiga_host
	./build/host/test_heap
	$(MAKE) test-heap-control
	$(MAKE) test-attach-wire
	$(MAKE) test-term-wire
	$(MAKE) test-session-contract
	$(MAKE) test-app-icon
	$(MAKE) test-release

# The Amiga WebSocket layer over a fake socket (F-H3): oc_ws_amiga.c and
# its header need no Amiga include.
WS_AMIGA_TEST_SRC := src/oc_ws_amiga.c $(COMMON_SRC)
WS_AMIGA_TEST_HEADERS := include/openclaw/oc_ws_amiga.h include/openclaw/oc_socket_amiga.h $(COMMON_HEADERS)

build/host/test_ws_amiga: tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) $(WS_AMIGA_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) -o $@

build/host/test_ws_amiga_sanitize: tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) $(WS_AMIGA_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) -o $@

# The terminal worker's copy (OC_WS_DEFER_CONSUME, F-M7): the same tests
# with decoded frames left at the front of the stream until more is read.
build/host/test_ws_amiga_defer: tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) $(WS_AMIGA_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -DOC_WS_DEFER_CONSUME tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) -o $@

build/host/test_ws_amiga_defer_sanitize: tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) $(WS_AMIGA_TEST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined -DOC_WS_DEFER_CONSUME tests/test_ws_amiga.c $(WS_AMIGA_TEST_SRC) -o $@

# The real oc_socket_amiga.c and oc_ws_amiga.c over a real stalled local
# socket pair (F-H3); tests/amiga_host/ stands in for the Amiga, AmiSSL and
# OpenSSL headers, the test for their calls.
SOCKET_AMIGA_HOST_SRC := src/oc_socket_amiga.c src/oc_ws_amiga.c $(TLS_SRC) $(COMMON_SRC)
SOCKET_AMIGA_HOST_HEADERS := tests/amiga_host/amiga_host.h include/openclaw/oc_tls.h $(WS_AMIGA_TEST_HEADERS)
# A short TLS wait limit (production: 15 s) so the handshake tests (#61)
# measure it in about a second.
SOCKET_AMIGA_HOST_DEFS := -DOC_SOCKET_TLS_WAIT_MS=1000U -DOC_SOCKET_TLS_ROUNDS_MAX=4000U -DOC_SOCKET_TLS_KEEP=1

build/host/test_socket_amiga_host: tests/test_socket_amiga_host.c $(SOCKET_AMIGA_HOST_SRC) $(SOCKET_AMIGA_HOST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) $(SOCKET_AMIGA_HOST_DEFS) -Itests/amiga_host tests/test_socket_amiga_host.c $(SOCKET_AMIGA_HOST_SRC) -o $@

build/host/test_socket_amiga_host_sanitize: tests/test_socket_amiga_host.c $(SOCKET_AMIGA_HOST_SRC) $(SOCKET_AMIGA_HOST_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) $(SOCKET_AMIGA_HOST_DEFS) -Itests/amiga_host -fsanitize=address,undefined tests/test_socket_amiga_host.c $(SOCKET_AMIGA_HOST_SRC) -o $@

build/host/test_worker: tests/test_worker.c $(WORKER_SRC) $(WORKER_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_worker.c $(WORKER_SRC) -o $@

build/host/test_connection: tests/test_connection.c $(CONNECTION_SRC) $(CONNECTION_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_connection.c $(CONNECTION_SRC) -o $@

build/host/test_transport: tests/test_transport.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transport.c $(COMMON_SRC) -o $@

build/host/test_gateway_sanitize: tests/test_gateway.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_gateway.c $(COMMON_SRC) -o $@

build/host/test_json_ws_sanitize: tests/test_json_ws.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_json_ws.c $(COMMON_SRC) -o $@

build/host/test_transport_sanitize: tests/test_transport.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transport.c $(COMMON_SRC) -o $@

build/host/test_worker_sanitize: tests/test_worker.c $(WORKER_SRC) $(WORKER_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_worker.c $(WORKER_SRC) -o $@

build/host/test_connection_sanitize: tests/test_connection.c $(CONNECTION_SRC) $(CONNECTION_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_connection.c $(CONNECTION_SRC) -o $@

build/host/vendor/monocypher_sanitize.o: vendor/monocypher/monocypher.c $(VENDOR_HEADERS)
	mkdir -p build/host/vendor
	$(HOST_CC) $(HOST_VENDOR_CFLAGS) -fsanitize=address,undefined -c vendor/monocypher/monocypher.c -o $@

build/host/vendor/monocypher-ed25519_sanitize.o: vendor/monocypher/monocypher-ed25519.c $(VENDOR_HEADERS)
	mkdir -p build/host/vendor
	$(HOST_CC) $(HOST_VENDOR_CFLAGS) -fsanitize=address,undefined -c vendor/monocypher/monocypher-ed25519.c -o $@

HOST_VENDOR_SANITIZE_OBJS := build/host/vendor/monocypher_sanitize.o build/host/vendor/monocypher-ed25519_sanitize.o

build/host/test_crypto_sanitize: tests/test_crypto.c $(CRYPTO_SRC) $(CRYPTO_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_crypto.c $(CRYPTO_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_connect_auth_sanitize: tests/test_connect_auth.c $(AUTH_SRC) $(AUTH_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_connect_auth.c $(AUTH_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_node_connect_sanitize: tests/test_node_connect.c $(NODE_CONNECT_SRC) $(NODE_CONNECT_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_node_connect.c $(NODE_CONNECT_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_entropy_sanitize: tests/test_entropy.c $(ENTROPY_SRC) $(ENTROPY_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_entropy.c $(ENTROPY_SRC) -o $@

build/host/test_credstore_sanitize: tests/test_credstore.c $(CREDS_SRC) $(CREDS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_credstore.c $(CREDS_SRC) -o $@

build/host/test_credstore_amiga_rename_sanitize: tests/test_credstore_amiga_rename.c $(CREDS_SRC) $(CREDS_HEADERS) tests/cred117_fixtures.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_credstore_amiga_rename.c src/oc_sha256.c -o $@

UPDATE_SRC := src/oc_update.c src/oc_buffer.c src/oc_sha256.c
UPDATE_HEADERS := include/openclaw/oc_update.h include/openclaw/oc_buffer.h include/openclaw/oc_sha256.h
# 0.9.22: drawer-specific scripts generated by OpenClawStart SETUP.
INSTALL_SRC := src/oc_install.c
INSTALL_HEADERS := include/openclaw/oc_install.h include/openclaw/oc_version.h

build/host/test_install: tests/test_install.c $(INSTALL_SRC) $(INSTALL_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_install.c $(INSTALL_SRC) -o $@

build/host/test_install_sanitize: tests/test_install.c $(INSTALL_SRC) $(INSTALL_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_install.c $(INSTALL_SRC) -o $@

# #98: the uninstaller carried out in a temporary drawer (host only, POSIX).
INSTALL_LEFTOVER_HEADERS := $(INSTALL_HEADERS) include/openclaw/oc_credstore.h include/openclaw/oc_term_grant.h include/openclaw/oc_update.h include/openclaw/oc_update_online.h
INSTALL_RESULT_CHECK := grep -q '"AmiCrabUpdate.result"' include/openclaw/oc_update_online_amiga.h && grep -q '"AmiCrabUpdate.result"' src/openclaw_start.c

build/host/test_install_leftovers: tests/test_install_leftovers.c $(INSTALL_SRC) $(INSTALL_LEFTOVER_HEADERS)
	mkdir -p build/host
	$(INSTALL_RESULT_CHECK)
	$(HOST_CC) $(HOST_CFLAGS) tests/test_install_leftovers.c $(INSTALL_SRC) -o $@

build/host/test_install_leftovers_sanitize: tests/test_install_leftovers.c $(INSTALL_SRC) $(INSTALL_LEFTOVER_HEADERS)
	mkdir -p build/host
	$(INSTALL_RESULT_CHECK)
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_install_leftovers.c $(INSTALL_SRC) -o $@

build/amiga/test_install: tests/test_install.c $(INSTALL_SRC) $(INSTALL_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_install.c $(INSTALL_SRC) -lamiga -o $@

# The online update (0.9.38): signed manifest, settings, sources and HTTP,
# LhA table, plan. Platform-free; the worker is src/oc_update_online_amiga.c.
UPDATE_ONLINE_SRC := src/oc_update_manifest.c src/oc_update_prefs.c src/oc_update_net.c src/oc_lha.c src/oc_update_online.c src/oc_update_keys.c $(UPDATE_SRC)
UPDATE_ONLINE_HEADERS := include/openclaw/oc_update_manifest.h include/openclaw/oc_update_prefs.h include/openclaw/oc_update_net.h include/openclaw/oc_lha.h include/openclaw/oc_update_online.h include/openclaw/oc_update_keys.h include/openclaw/oc_socket_amiga.h $(UPDATE_HEADERS)

build/host/test_update_manifest: tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_update_manifest_sanitize: tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_update_net: tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_update_net_sanitize: tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_lha: tests/test_lha.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_lha.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_lha_sanitize: tests/test_lha.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_lha.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_update_online: tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_update_online_sanitize: tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

# Host check of a manifest and an LhA archive with the program's own C code
# (cross-check of scripts/update-manifest.mjs).
build/host/update-check: tools/update_check_host.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(HOST_VENDOR_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tools/update_check_host.c $(UPDATE_ONLINE_SRC) $(HOST_VENDOR_OBJS) -o $@

build/host/test_update: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_update.c $(UPDATE_SRC) -o $@

build/host/test_update_sanitize: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_update.c $(UPDATE_SRC) -o $@

build/host/test_node_invoke_sanitize: tests/test_node_invoke.c tests/node_run_envelope.h $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_node_invoke.c $(NODE_INVOKE_SRC) -o $@

build/host/test_history_sanitize: tests/test_history.c $(HISTORY_SRC) $(HISTORY_HEADERS) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_history.c $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_sanitize: tests/test_chat.c $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat.c $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_roster_fill_sanitize: tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(ROSTER_FILL_HEADERS) $(SIDEBAR_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_session_tree_sanitize: tests/test_session_tree.c $(SESSION_TREE_SRC) $(SESSION_TREE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_session_tree.c $(SESSION_TREE_SRC) $(TEXT_SRC) -o $@

build/host/test_charset_sanitize: tests/test_charset.c $(CHARSET_SRC) $(CHARSET_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_charset.c $(CHARSET_SRC) -o $@

build/host/test_transcript_style_sanitize: tests/test_transcript_style.c $(TRANSCRIPT_STYLE_TEST_SRC) $(TRANSCRIPT_STYLE_HEADERS) include/openclaw/oc_transcript_code.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_style.c $(TRANSCRIPT_STYLE_TEST_SRC) $(TEXT_SRC) -o $@

build/host/test_transcript_layout_sanitize: tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TEXT_SRC) -o $@

build/host/test_screen_mode_sanitize: tests/test_screen_mode.c src/oc_screen_mode.c include/openclaw/oc_screen_mode.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_screen_mode.c src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_config_sanitize: tests/test_config.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_config.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_config_save_sanitize: tests/test_config_save.c $(CONFIG_SAVE_SRC) $(CONFIG_SAVE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_config_save.c $(CONFIG_SAVE_SRC) $(TEXT_SRC) -o $@

build/host/test_tls_sanitize: tests/test_tls.c $(TLS_SRC) $(TLS_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_tls.c $(TLS_SRC) -o $@

build/host/test_keystore_sanitize: tests/test_keystore.c $(KEYSTORE_SRC) $(KEYSTORE_HEADERS) $(HOST_VENDOR_SANITIZE_OBJS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_keystore.c $(KEYSTORE_SRC) $(HOST_VENDOR_SANITIZE_OBJS) -o $@

build/host/test_drbg_sanitize: tests/test_drbg.c $(DRBG_SRC) $(DRBG_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_drbg.c $(DRBG_SRC) -o $@

build/host/test_png_sanitize: tests/test_png.c src/oc_png.c include/openclaw/oc_png.h
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_png.c src/oc_png.c -o $@

test-sanitize: build/host/test_text_sanitize build/host/test_gateway_sanitize build/host/test_json_ws_sanitize build/host/test_transport_sanitize build/host/test_worker_sanitize build/host/test_connection_sanitize build/host/test_entropy_sanitize build/host/test_credstore_sanitize build/host/test_credstore_amiga_rename_sanitize build/host/test_node_invoke_sanitize build/host/test_chat_sanitize build/host/test_history_sanitize build/host/test_session_tree_sanitize build/host/test_roster_fill_sanitize build/host/test_session_archive_sanitize build/host/test_charset_sanitize build/host/test_transcript_style_sanitize build/host/test_transcript_layout_sanitize build/host/test_config_sanitize build/host/test_config_save_sanitize build/host/test_screen_mode_sanitize build/host/test_tls_sanitize build/host/test_crypto_sanitize build/host/test_connect_auth_sanitize build/host/test_node_connect_sanitize build/host/test_keystore_sanitize build/host/test_drbg_sanitize build/host/test_png_sanitize build/host/test_update_sanitize build/host/test_install_sanitize build/host/test_chat_link_sanitize build/host/test_chat_outbox_sanitize build/host/test_chat_unread_sanitize build/host/test_chat_activity_sanitize build/host/test_chat_title_sanitize build/host/test_node_status_sanitize build/host/test_app_start_sanitize build/host/test_node_led_sanitize build/host/test_popup_sanitize build/host/test_transcript_view_sanitize build/host/test_chat_transcript_sanitize build/host/test_chat_live_sanitize build/host/test_sidebar_sanitize build/host/test_sidebar_actions_sanitize build/host/test_chat_input_sanitize build/host/test_chat_events_sanitize build/host/test_app_options_sanitize build/host/test_chat_send_sanitize build/host/test_shot_sanitize build/host/test_chat_attach_sanitize build/host/test_chat_file_sanitize build/host/test_chat_strip_sanitize build/host/test_chat_icons_sanitize build/host/test_secret_field_sanitize build/host/test_chat_thumbs_sanitize build/host/test_image_decode_sanitize build/host/test_media_fetch_sanitize build/host/test_app_proof_sanitize build/host/test_chat_window_sanitize build/host/test_app_settings_sanitize build/host/test_token_file_sanitize build/host/test_chat_split_sanitize build/host/test_update_manifest_sanitize build/host/test_update_net_sanitize build/host/test_lha_sanitize build/host/test_update_online_sanitize build/host/test_transcript_code_sanitize build/host/test_term_screen_sanitize build/host/test_term_input_sanitize build/host/test_term_proto_sanitize build/host/test_token_store_sanitize build/host/test_ws_amiga_sanitize build/host/test_ws_amiga_defer_sanitize build/host/test_socket_amiga_host_sanitize build/host/test_heap_sanitize build/host/test_pairing_sanitize build/host/test_cred_adopt_sanitize build/host/test_install_leftovers_sanitize build/host/test_chat_unsent_sanitize
	./build/host/test_text_sanitize
	./build/host/test_gateway_sanitize
	./build/host/test_json_ws_sanitize
	./build/host/test_transport_sanitize
	./build/host/test_worker_sanitize
	./build/host/test_connection_sanitize
	./build/host/test_entropy_sanitize
	./build/host/test_credstore_sanitize
	./build/host/test_credstore_amiga_rename_sanitize
	./build/host/test_node_invoke_sanitize
	./build/host/test_chat_sanitize
	./build/host/test_history_sanitize
	./build/host/test_session_tree_sanitize
	./build/host/test_roster_fill_sanitize
	./build/host/test_session_archive_sanitize
	./build/host/test_charset_sanitize
	./build/host/test_transcript_style_sanitize
	./build/host/test_transcript_layout_sanitize
	./build/host/test_transcript_code_sanitize
	./build/host/test_config_sanitize
	./build/host/test_config_save_sanitize
	./build/host/test_screen_mode_sanitize
	./build/host/test_tls_sanitize
	./build/host/test_crypto_sanitize
	./build/host/test_connect_auth_sanitize
	./build/host/test_node_connect_sanitize
	./build/host/test_keystore_sanitize
	./build/host/test_drbg_sanitize
	./build/host/test_update_sanitize
	./build/host/test_install_sanitize
	./build/host/test_install_leftovers_sanitize
	./build/host/test_chat_link_sanitize
	./build/host/test_chat_outbox_sanitize
	./build/host/test_chat_unread_sanitize
	./build/host/test_chat_activity_sanitize
	./build/host/test_chat_title_sanitize
	./build/host/test_node_status_sanitize
	./build/host/test_app_start_sanitize
	./build/host/test_node_led_sanitize
	./build/host/test_popup_sanitize
	./build/host/test_transcript_view_sanitize
	./build/host/test_chat_transcript_sanitize
	./build/host/test_chat_live_sanitize
	./build/host/test_sidebar_sanitize
	./build/host/test_sidebar_actions_sanitize
	./build/host/test_chat_input_sanitize
	./build/host/test_chat_events_sanitize
	./build/host/test_app_settings_sanitize
	./build/host/test_token_file_sanitize
	./build/host/test_token_store_sanitize
	./build/host/test_pairing_sanitize
	./build/host/test_cred_adopt_sanitize
	./build/host/test_chat_window_sanitize
	./build/host/test_chat_split_sanitize
	./build/host/test_update_manifest_sanitize
	./build/host/test_update_net_sanitize
	./build/host/test_lha_sanitize
	./build/host/test_update_online_sanitize
	./build/host/test_app_proof_sanitize
	./build/host/test_chat_send_sanitize
	./build/host/test_shot_sanitize
	./build/host/test_chat_attach_sanitize
	./build/host/test_chat_unsent_sanitize
	./build/host/test_chat_file_sanitize
	./build/host/test_chat_strip_sanitize
	./build/host/test_chat_icons_sanitize
	./build/host/test_secret_field_sanitize
	./build/host/test_term_screen_sanitize
	./build/host/test_term_input_sanitize
	./build/host/test_term_proto_sanitize
	./build/host/test_ws_amiga_sanitize
	./build/host/test_ws_amiga_defer_sanitize
	./build/host/test_socket_amiga_host_sanitize
	./build/host/test_heap_sanitize
	./build/host/test_chat_thumbs_sanitize
	./build/host/test_image_decode_sanitize
	./build/host/test_media_fetch_sanitize
	./build/host/test_app_options_sanitize
	mkdir -p build/host/png-sanitize
	./build/host/test_png_sanitize build/host/png-sanitize

amiga: amiga-package-binaries

build/amiga/test_gateway: tests/test_gateway.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_gateway.c $(COMMON_SRC) -lamiga -o $@

build/amiga/test_json_ws: tests/test_json_ws.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_json_ws.c $(COMMON_SRC) -lamiga -o $@

build/amiga/test_transport: tests/test_transport.c $(COMMON_SRC) $(COMMON_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_transport.c $(COMMON_SRC) -lamiga -o $@

build/amiga/test_worker_amiga: tests/test_worker_amiga.c src/oc_worker_amiga.c include/openclaw/oc_worker_amiga.h $(WORKER_SRC) $(WORKER_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_worker_amiga.c src/oc_worker_amiga.c $(WORKER_SRC) -lamiga -o $@

build/amiga/test_connection: tests/test_connection.c $(CONNECTION_SRC) $(CONNECTION_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_connection.c $(CONNECTION_SRC) -lamiga -o $@

# Only the vendored Monocypher units get C99; wrappers and tests stay C89.
build/amiga/vendor/monocypher.o: vendor/monocypher/monocypher.c $(VENDOR_HEADERS)
	mkdir -p build/amiga/vendor
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -c99 -c vendor/monocypher/monocypher.c -o $@

build/amiga/vendor/monocypher-ed25519.o: vendor/monocypher/monocypher-ed25519.c $(VENDOR_HEADERS)
	mkdir -p build/amiga/vendor
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -c99 -c vendor/monocypher/monocypher-ed25519.c -o $@

AMIGA_VENDOR_OBJS := build/amiga/vendor/monocypher.o build/amiga/vendor/monocypher-ed25519.o

build/amiga/test_crypto: tests/test_crypto.c $(CRYPTO_SRC) $(CRYPTO_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_crypto.c $(CRYPTO_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_connect_auth: tests/test_connect_auth.c $(AUTH_SRC) $(AUTH_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_connect_auth.c $(AUTH_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_node_connect: tests/test_node_connect.c $(NODE_CONNECT_SRC) $(NODE_CONNECT_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_node_connect.c $(NODE_CONNECT_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_entropy: tests/test_entropy.c $(ENTROPY_SRC) $(ENTROPY_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_entropy.c $(ENTROPY_SRC) -lamiga -o $@

build/amiga/test_entropy_amiga: tests/test_entropy_amiga.c src/oc_entropy_amiga.c include/openclaw/oc_entropy_amiga.h $(ENTROPY_SRC) $(ENTROPY_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_entropy_amiga.c src/oc_entropy_amiga.c $(ENTROPY_SRC) -lamiga -o $@

build/amiga/test_credstore: tests/test_credstore.c $(CREDS_SRC) $(CREDS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_credstore.c $(CREDS_SRC) -lamiga -o $@

build/amiga/test_node_invoke: tests/test_node_invoke.c tests/node_run_envelope.h $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_node_invoke.c $(NODE_INVOKE_SRC) -lamiga -o $@

build/amiga/test_history: tests/test_history.c $(HISTORY_SRC) $(HISTORY_HEADERS) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_history.c $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat: tests/test_chat.c $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat.c $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_activity: tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_ACTIVITY_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_activity.c $(CHAT_ACTIVITY_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_title: tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHAT_TITLE_HEADERS) $(SESSION_TREE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_title.c $(CHAT_TITLE_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_app_start: tests/test_app_start.c $(APP_START_SRC) $(APP_START_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_start.c $(APP_START_SRC) -lamiga -o $@

build/amiga/test_node_led: tests/test_node_led.c $(NODE_LED_SRC) $(NODE_LED_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_node_led.c $(NODE_LED_SRC) -lamiga -o $@

build/amiga/test_popup: tests/test_popup.c $(POPUP_SRC) $(POPUP_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_popup.c $(POPUP_SRC) -lamiga -o $@

build/amiga/test_transcript_code: tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(CHARSET_SRC) $(CHARSET_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_transcript_code.c $(TRANSCRIPT_LAYOUT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_transcript: tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_SRC) $(CHAT_TRANSCRIPT_HEADERS) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_TEST_SRC) -lamiga -o $@

build/amiga/test_chat_live: tests/test_chat_live.c $(LIVE_REPLY_SRC) $(LIVE_REPLY_HEADERS) $(CHAT_TIMER_SRC) $(CHAT_TIMER_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_live.c $(CHAT_TIMER_SRC) -lamiga -o $@

build/amiga/test_sidebar_actions: tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SIDEBAR_ACTIONS_HEADERS) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_sidebar_actions.c $(SIDEBAR_ACTIONS_SRC) $(SIDEBAR_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(SESSION_ARCHIVE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_input: tests/test_chat_input.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_input.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -lamiga -o $@

build/amiga/test_sidebar: tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_sidebar.c $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_app_options: tests/test_app_options.c tests/oc_test_tmpfile.h $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_send: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_shot: tests/test_shot.c $(SHOT_SRC) $(SHOT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_shot.c $(SHOT_SRC) -lamiga -o $@

build/amiga/test_image_decode: tests/test_image_decode.c tests/image_fixtures.h $(IMAGE_DECODE_SRC) $(IMAGE_DECODE_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -Itests tests/test_image_decode.c $(IMAGE_DECODE_SRC) -lamiga -o $@

build/amiga/test_media_fetch: tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) $(MEDIA_FETCH_HEADERS) $(CHAT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_media_fetch.c $(MEDIA_FETCH_TEST_SRC) -lamiga -o $@

build/amiga/test_chat_thumbs: tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) $(CHAT_THUMBS_TEST_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_thumbs.c $(CHAT_THUMBS_TEST_SRC) -lamiga -o $@

build/amiga/test_term_screen: tests/test_term_screen.c src/oc_term_screen.c include/openclaw/oc_term_screen.h
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_term_screen.c src/oc_term_screen.c -lamiga -o $@

build/amiga/test_term_input: tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c $(TERM_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_term_input.c src/oc_term_keys.c src/oc_term_pens.c -lamiga -o $@

build/amiga/test_heap: tests/test_heap_amiga.c $(HEAP_AMIGA_SRC) $(HEAP_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -DOC_HEAP_TEST_HOOKS tests/test_heap_amiga.c $(HEAP_AMIGA_SRC) -lamiga -o $@

build/amiga/test_term_proto: tests/test_term_proto.c $(TERM_TEST_SRC) $(TERM_TEST_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_term_proto.c $(TERM_TEST_SRC) -lamiga -o $@

build/amiga/test_chat_icons: tests/test_chat_icons.c $(CHAT_ICONS_SRC) $(CHAT_ICONS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_icons.c $(CHAT_ICONS_SRC) -lamiga -o $@

build/amiga/test_chat_strip: tests/test_chat_strip.c $(CHAT_STRIP_SRC) $(CHAT_STRIP_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_strip.c $(CHAT_STRIP_SRC) -lamiga -o $@

build/amiga/test_chat_file: tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) $(CHAT_FILE_TEST_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_file.c $(CHAT_FILE_TEST_SRC) -lamiga -o $@

build/amiga/test_chat_unsent: tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) $(CHAT_UNSENT_TEST_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_unsent.c $(CHAT_UNSENT_TEST_SRC) -lamiga -o $@

build/amiga/test_chat_attach: tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) $(CHAT_ATTACH_TEST_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_attach.c $(CHAT_ATTACH_TEST_SRC) -lamiga -o $@

build/amiga/test_app_proof: tests/test_app_proof.c tests/oc_test_tmpfile.h $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(CHAT_ATTACH_SRC) $(FIGURE_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_window: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_split: tests/test_chat_split.c $(CHAT_SPLIT_SRC) $(CHAT_SPLIT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_split.c $(CHAT_SPLIT_SRC) -lamiga -o $@

build/amiga/test_token_file: tests/test_token_file.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_token_file.c $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_token_store: tests/test_token_store.c $(TOKEN_STORE_SRC) $(TOKEN_STORE_HEADERS) $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_token_store.c $(TOKEN_STORE_SRC) $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_app_settings: tests/test_app_settings.c $(APP_SETTINGS_SRC) $(APP_SETTINGS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_settings.c $(APP_SETTINGS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_events: tests/test_chat_events.c $(CHAT_EVENTS_SRC) $(CHAT_EVENTS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_events.c $(CHAT_EVENTS_SRC) -lamiga -o $@

build/amiga/test_transcript_view: tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) $(TRANSCRIPT_VIEW_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) -lamiga -o $@

build/amiga/test_roster_fill: tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(ROSTER_FILL_HEADERS) $(SIDEBAR_SRC) $(SIDEBAR_HEADERS) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_roster_fill.c $(ROSTER_FILL_SRC) $(SIDEBAR_SRC) $(SIDEBAR_MARKS_SRC) $(SESSION_TREE_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_session_tree: tests/test_session_tree.c $(SESSION_TREE_SRC) $(SESSION_TREE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_session_tree.c $(SESSION_TREE_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_session_archive: tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(SESSION_ARCHIVE_HEADERS) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_session_archive.c $(SESSION_ARCHIVE_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_charset: tests/test_charset.c $(CHARSET_SRC) $(CHARSET_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_charset.c $(CHARSET_SRC) -lamiga -o $@

build/amiga/test_screen_mode: tests/test_screen_mode.c src/oc_screen_mode.c include/openclaw/oc_screen_mode.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_screen_mode.c src/oc_screen_mode.c $(TEXT_SRC) -lamiga -o $@

build/amiga/test_config: tests/test_config.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_config.c $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_config_save: tests/test_config_save.c $(CONFIG_SAVE_SRC) $(CONFIG_SAVE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_config_save.c $(CONFIG_SAVE_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_tls: tests/test_tls.c $(TLS_SRC) $(TLS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_tls.c $(TLS_SRC) -lamiga -o $@

build/amiga/test_update_manifest: tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_update_manifest.c $(UPDATE_ONLINE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_update_net: tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_update_net.c $(UPDATE_ONLINE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_lha: tests/test_lha.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_lha.c $(UPDATE_ONLINE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_update_online: tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(UPDATE_ONLINE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_update_online.c $(UPDATE_ONLINE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_update: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_update.c $(UPDATE_SRC) -lamiga -o $@

build/amiga/test_node_platform_amiga: tests/test_node_platform_amiga.c tests/node_run_envelope.h $(NODE_PLATFORM_AMIGA_SRC) $(NODE_PLATFORM_AMIGA_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_node_platform_amiga.c $(NODE_PLATFORM_AMIGA_SRC) -lamiga -o $@

build/amiga/test_keystore: tests/test_keystore.c $(KEYSTORE_SRC) $(KEYSTORE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_keystore.c $(KEYSTORE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/test_drbg: tests/test_drbg.c $(DRBG_SRC) $(DRBG_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_drbg.c $(DRBG_SRC) -lamiga -o $@

AMIGA_AUTH_PROBE_SRC := src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c src/oc_sha256.c src/oc_identity.c src/oc_keystore.c src/oc_connect_auth.c src/oc_socket_amiga.c $(TLS_SRC) src/oc_worker.c src/oc_worker_amiga.c
AMIGA_AUTH_PROBE_HEADERS := $(COMMON_HEADERS) $(AUTH_HEADERS) $(KEYSTORE_HEADERS) $(TLS_HEADERS) include/openclaw/oc_socket_amiga.h $(WORKER_HEADERS) include/openclaw/oc_worker_amiga.h
WS_AMIGA_SRC := src/oc_ws_amiga.c src/oc_socket_amiga.c
WS_AMIGA_HEADERS := include/openclaw/oc_ws_amiga.h include/openclaw/oc_socket_amiga.h
# The node session is shared by the production node and the fixture runner.
AMIGA_NODE_PROOF_SRC := src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c src/oc_sha256.c src/oc_identity.c src/oc_keystore.c src/oc_credstore.c src/oc_node_connect.c src/oc_node_invoke.c src/oc_update.c src/oc_update_amiga.c src/oc_png.c src/oc_amiga_path.c src/oc_node_platform_amiga.c $(SCREEN_GRAB_AMIGA_SRC) $(TLS_SRC) $(WS_AMIGA_SRC) src/oc_node_session_amiga.c src/oc_connection.c src/oc_worker.c src/oc_worker_amiga.c
AMIGA_NODE_PROOF_HEADERS := $(COMMON_HEADERS) $(TLS_HEADERS) $(CRYPTO_HEADERS) $(KEYSTORE_HEADERS) $(CREDS_HEADERS) $(NODE_CONNECT_HEADERS) $(NODE_PLATFORM_AMIGA_HEADERS) $(WS_AMIGA_HEADERS) include/openclaw/oc_node_session_amiga.h include/openclaw/oc_connection.h include/openclaw/oc_worker.h include/openclaw/oc_worker_amiga.h include/openclaw/oc_version.h
AMIGA_NODE_SRC := $(HEAP_AMIGA_SRC) src/openclaw_node.c src/oc_token_file.c $(TOKEN_STORE_AMIGA_SRC) src/oc_device_name.c src/oc_drbg.c $(NODE_STATUS_AMIGA_SRC) $(TEXT_SRC) $(AMIGA_NODE_PROOF_SRC) $(PAIRING_SRC)
AMIGA_NODE_HEADERS := $(HEAP_HEADERS) $(CONFIG_HEADERS) $(TOKEN_STORE_AMIGA_HEADERS) $(AMIGA_NODE_PROOF_HEADERS) $(DRBG_HEADERS) $(NODE_STATUS_AMIGA_HEADERS) $(TEXT_HEADERS) $(PAIRING_HEADERS)
# Screenshots: the capture controller with its hotkey broker, windows and
# pick, on the capture shared with the node; and the attached pictures.
SHOT_AMIGA_SRC := src/oc_shot_amiga.c src/oc_shot_cx_amiga.c src/oc_shot_req_amiga.c src/oc_shot_pick_amiga.c src/oc_shot_cue_amiga.c src/oc_screen_grab_amiga.c src/oc_png.c $(SHOT_SRC) $(CHAT_ATTACH_SRC)
SHOT_AMIGA_HEADERS := include/openclaw/oc_shot_amiga.h include/openclaw/oc_shot_cx_amiga.h include/openclaw/oc_shot_req_amiga.h include/openclaw/oc_shot_pick_amiga.h include/openclaw/oc_shot_cue_amiga.h $(SCREEN_GRAB_AMIGA_HEADERS) $(SHOT_HEADERS) $(CHAT_ATTACH_HEADERS)
# The online update in the chat program (0.9.38): the platform-free plan,
# its worker with an own socket layer, its window and the controller.
UPDATE_AMIGA_APP_SRC := src/oc_update_manifest.c src/oc_update_prefs.c src/oc_update_net.c src/oc_lha.c src/oc_update_online.c src/oc_update_keys.c src/oc_update.c src/oc_update_amiga.c src/oc_socket_update_amiga.c src/oc_update_online_amiga.c src/oc_update_req_amiga.c src/oc_app_update_amiga.c src/oc_launch_amiga.c
UPDATE_AMIGA_APP_HEADERS := $(UPDATE_ONLINE_HEADERS) include/openclaw/oc_update_amiga.h include/openclaw/oc_update_online_amiga.h include/openclaw/oc_update_req_amiga.h include/openclaw/oc_app_update_amiga.h include/openclaw/oc_launch_amiga.h
AMIGA_APP_SRC := $(HEAP_AMIGA_SRC) src/openclaw_app.c $(UPDATE_AMIGA_APP_SRC) $(SHOT_AMIGA_SRC) src/oc_chat_file_amiga.c $(CHAT_FILE_SRC) src/oc_chat_thumb_amiga.c src/oc_chat_strip_amiga.c $(CHAT_STRIP_SRC) src/oc_chat_icons_amiga.c $(CHAT_ICONS_SRC) src/oc_media_amiga.c src/oc_socket_media_amiga.c $(MEDIA_FETCH_SRC) $(IMAGE_DECODE_SRC) $(APP_SETTINGS_AMIGA_SRC) $(CHAT_WINDOW_AMIGA_SRC) $(APP_PROOF_AMIGA_SRC) $(CHAT_SEND_SRC) $(CHAT_UNSENT_SRC) $(APP_OPTIONS_SRC) $(APP_START_SRC) $(CHAT_TRANSCRIPT_SRC) $(LIVE_REPLY_SRC) $(CHAT_TIMER_AMIGA_SRC) $(SIDEBAR_AMIGA_SRC) $(CHAT_EVENTS_SRC) $(TRANSCRIPT_AMIGA_SRC) $(POPUP_AMIGA_SRC) $(NODE_LED_AMIGA_SRC) src/openclaw_prefs.c $(SECRET_FIELD_SRC) $(TEXT_SRC) src/oc_text_amiga.c src/oc_config.c src/oc_token_file.c src/oc_device_name.c src/oc_screen_mode.c src/oc_config_save.c src/oc_config_amiga.c src/oc_chat_amiga.c $(CHAT_LINK_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(NODE_STATUS_AMIGA_SRC) src/oc_chat.c $(HISTORY_SRC) $(SESSION_ARCHIVE_SRC) $(CHARSET_SRC) $(TRANSCRIPT_STYLE_SRC) $(TRANSCRIPT_LAYOUT_SRC) src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c src/oc_sha256.c src/oc_identity.c src/oc_keystore.c src/oc_credstore.c src/oc_connect_auth.c src/oc_drbg.c src/oc_entropy.c src/oc_entropy_amiga.c $(TLS_SRC) $(WS_AMIGA_SRC) src/oc_worker.c src/oc_worker_amiga.c $(TERM_SRC) src/oc_term_amiga.c src/oc_ws_term_amiga.c src/oc_token_store.c src/oc_token_store_amiga.c $(PAIRING_SRC) $(CRED_ADOPT_SRC)
AMIGA_APP_HEADERS := $(HEAP_HEADERS) $(UPDATE_AMIGA_APP_HEADERS) $(SHOT_AMIGA_HEADERS) $(CHAT_FILE_HEADERS) include/openclaw/oc_chat_thumb_amiga.h $(CHAT_STRIP_HEADERS) include/openclaw/oc_chat_icons_amiga.h $(CHAT_ICONS_HEADERS) $(MEDIA_FETCH_HEADERS) $(IMAGE_DECODE_HEADERS) $(CHAT_THUMBS_HEADERS) $(FIGURE_HEADERS) $(APP_SETTINGS_AMIGA_HEADERS) $(CHAT_WINDOW_AMIGA_HEADERS) $(APP_PROOF_AMIGA_HEADERS) $(CHAT_SEND_HEADERS) $(CHAT_UNSENT_HEADERS) $(APP_OPTIONS_HEADERS) $(APP_START_HEADERS) $(CHAT_TRANSCRIPT_HEADERS) $(LIVE_REPLY_HEADERS) $(CHAT_TIMER_AMIGA_HEADERS) $(SIDEBAR_AMIGA_HEADERS) $(CHAT_EVENTS_HEADERS) $(TRANSCRIPT_AMIGA_HEADERS) $(POPUP_AMIGA_HEADERS) $(NODE_LED_AMIGA_HEADERS) $(TEXT_HEADERS) include/openclaw/oc_text_amiga.h include/openclaw/oc_session_archive.h include/openclaw/oc_prefs_amiga.h $(SECRET_FIELD_HEADERS) include/openclaw/oc_config.h include/openclaw/oc_token_file.h include/openclaw/oc_device_name.h include/openclaw/oc_screen_mode.h include/openclaw/oc_config_save.h include/openclaw/oc_config_amiga.h include/openclaw/oc_chat_amiga.h include/openclaw/oc_chat_jobs.h $(CHAT_LINK_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_UNREAD_HEADERS) $(CHAT_ACTIVITY_HEADERS) $(CHAT_TITLE_HEADERS) $(NODE_STATUS_AMIGA_HEADERS) include/openclaw/oc_chat.h $(HISTORY_HEADERS) $(SESSION_TREE_HEADERS) include/openclaw/oc_version.h $(CHARSET_HEADERS) $(TRANSCRIPT_STYLE_HEADERS) $(TRANSCRIPT_LAYOUT_HEADERS) $(COMMON_HEADERS) $(CRYPTO_HEADERS) $(KEYSTORE_HEADERS) $(CREDS_HEADERS) $(AUTH_HEADERS) $(DRBG_HEADERS) $(ENTROPY_HEADERS) include/openclaw/oc_entropy_amiga.h $(WS_AMIGA_HEADERS) include/openclaw/oc_worker.h include/openclaw/oc_worker_amiga.h $(TERM_HEADERS) include/openclaw/oc_term_amiga.h include/openclaw/oc_ws_term_amiga.h include/openclaw/oc_token_store.h include/openclaw/oc_token_store_amiga.h include/openclaw/oc_pairing.h
# The installed Gateway (2026.10.3) predates the canonical openclaw-amiga
# client id, so the shipped node and chat keep the compatible ids it accepts.
NODE_CLIENT_ID_TOKEN ?= node-host
APP_CLIENT_ID_TOKEN ?= openclaw-macos

build/amiga/AmiCrab: $(AMIGA_APP_SRC) $(AMIGA_APP_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -DOC_CLIENT_ID_TOKEN=$(APP_CLIENT_ID_TOKEN) $(AMIGA_APP_SRC) $(AMIGA_VENDOR_OBJS) -lreaction -lamiga -o $@

build/amiga/OpenClawNode: $(AMIGA_NODE_SRC) $(AMIGA_NODE_HEADERS) $(AMIGA_VENDOR_OBJS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) -DOC_NODE_CLIENT_ID_TOKEN=$(NODE_CLIENT_ID_TOKEN) $(AMIGA_NODE_SRC) $(AMIGA_VENDOR_OBJS) -lamiga -o $@

build/amiga/MakeInstallerIcon: tools/make_installer_icon_amiga.c include/openclaw/oc_version.h
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tools/make_installer_icon_amiga.c -lamiga -o $@

LAUNCH_AMIGA_SRC := src/oc_launch_amiga.c
LAUNCH_AMIGA_HEADERS := include/openclaw/oc_launch_amiga.h

START_UPDATE_SRC := src/oc_update.c src/oc_update_amiga.c src/oc_buffer.c src/oc_sha256.c src/oc_install.c
START_UPDATE_HEADERS := include/openclaw/oc_update.h include/openclaw/oc_update_amiga.h include/openclaw/oc_buffer.h include/openclaw/oc_sha256.h include/openclaw/oc_install.h

build/amiga/OpenClawStart: src/openclaw_start.c $(LAUNCH_AMIGA_SRC) $(LAUNCH_AMIGA_HEADERS) $(START_UPDATE_SRC) $(START_UPDATE_HEADERS) include/openclaw/oc_version.h
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) src/openclaw_start.c $(LAUNCH_AMIGA_SRC) $(START_UPDATE_SRC) -lamiga -o $@

# The application icon is generated on the host, byte-reproducibly, from
# assets/icon/ (see assets/README.md); `iconkit.py check` compares it with the
# pinned SHA-256. The C header carries the same planar data for native tools.
build/generated/AmiCrab.info: $(ICON_SOURCES)
	mkdir -p build/generated
	$(PYTHON) -I -B scripts/iconkit.py build build/generated
	$(PYTHON) -I -B scripts/iconkit.py check $@

build/generated/amicrab_icon_data.h: build/generated/AmiCrab.info
	test -f $@

app-icon: build/generated/AmiCrab.info

app-icon-preview: $(ICON_SOURCES)
	$(PYTHON) -I -B scripts/iconkit.py build build/generated --previews

test-app-icon: build/generated/AmiCrab.info
	$(PYTHON) -I -B tests/test_app_icon.py

# The release trust key setup, Keychain release signing and the promotion of
# one signed archive + manifest (scripts/release-sign.mjs, release-key.mjs,
# promote-release.mjs, tools/release-signer); only
# disposable fixtures in temporary directories, never the login Keychain.
test-release: build/host/update-check
	node --test tests/test_release_promotion.mjs

# Everything the Workbench package stager needs: the programs, catalogs,
# credits, the host-built application icon and the native Installer-icon tool.
amiga-package-binaries: catalogs build/generated/Credits.txt build/amiga/AmiCrab build/amiga/OpenClawNode build/amiga/OpenClawStart build/generated/AmiCrab.info build/amiga/MakeInstallerIcon

# m68k builds of the unit-test runners; each runs standalone on any Amiga
# (68020+, AmigaOS 3.x) and exits with RC 0 on success.
amiga-test: build/amiga/test_update build/amiga/test_update_manifest build/amiga/test_update_net build/amiga/test_lha build/amiga/test_update_online build/amiga/test_install build/amiga/test_chat_activity build/amiga/test_chat_title build/amiga/test_app_start build/amiga/test_node_led build/amiga/test_popup build/amiga/test_transcript_view build/amiga/test_gateway build/amiga/test_json_ws build/amiga/test_transport build/amiga/test_worker_amiga build/amiga/test_connection build/amiga/test_entropy build/amiga/test_entropy_amiga build/amiga/test_credstore build/amiga/test_node_invoke build/amiga/test_chat build/amiga/test_history build/amiga/test_session_tree build/amiga/test_roster_fill build/amiga/test_session_archive build/amiga/test_charset build/amiga/test_config build/amiga/test_config_save build/amiga/test_screen_mode build/amiga/test_tls build/amiga/test_node_platform_amiga build/amiga/test_crypto build/amiga/test_connect_auth build/amiga/test_node_connect build/amiga/test_keystore build/amiga/test_drbg build/amiga/test_chat_transcript build/amiga/test_chat_live build/amiga/test_sidebar build/amiga/test_sidebar_actions build/amiga/test_chat_input build/amiga/test_chat_events build/amiga/test_app_options build/amiga/test_chat_send build/amiga/test_shot build/amiga/test_chat_attach build/amiga/test_chat_file build/amiga/test_chat_strip build/amiga/test_chat_icons build/amiga/test_chat_thumbs build/amiga/test_image_decode build/amiga/test_media_fetch build/amiga/test_app_proof build/amiga/test_chat_window build/amiga/test_app_settings build/amiga/test_token_file build/amiga/test_chat_split build/amiga/test_transcript_code build/amiga/test_term_screen build/amiga/test_term_input build/amiga/test_term_proto build/amiga/test_token_store build/amiga/test_heap build/amiga/test_chat_unsent

clean:
	rm -rf build
