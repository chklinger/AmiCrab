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
NODE_PLATFORM_AMIGA_SRC := src/oc_node_platform_amiga.c src/oc_update_amiga.c src/oc_sha256.c $(NODE_INVOKE_SRC)
NODE_PLATFORM_AMIGA_HEADERS := include/openclaw/oc_node_platform_amiga.h include/openclaw/oc_update_amiga.h include/openclaw/oc_version.h include/openclaw/oc_base64.h include/openclaw/oc_sha256.h $(NODE_INVOKE_HEADERS)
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
TRANSCRIPT_STYLE_SRC := src/oc_transcript_style.c
TRANSCRIPT_STYLE_HEADERS := include/openclaw/oc_transcript_style.h
TRANSCRIPT_LAYOUT_SRC := src/oc_transcript_layout.c
TRANSCRIPT_LAYOUT_HEADERS := include/openclaw/oc_transcript_layout.h
TLS_SRC := src/oc_tls.c
TLS_HEADERS := include/openclaw/oc_tls.h
CONFIG_SRC := src/oc_config.c src/oc_device_name.c src/oc_screen_mode.c $(TLS_SRC)
CONFIG_HEADERS := include/openclaw/oc_config.h include/openclaw/oc_device_name.h include/openclaw/oc_screen_mode.h $(TLS_HEADERS)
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
TRANSCRIPT_VIEW_HEADERS := include/openclaw/oc_transcript_view.h include/openclaw/oc_transcript_layout.h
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
CHAT_SEND_SRC := src/oc_chat_send.c
CHAT_SEND_HEADERS := include/openclaw/oc_chat_send.h $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS)
APP_OPTIONS_SRC := src/oc_app_options.c
APP_OPTIONS_HEADERS := include/openclaw/oc_app_options.h include/openclaw/oc_chat_config.h $(CONFIG_HEADERS)
SIDEBAR_SRC := src/oc_sidebar.c
# The row marks in oc_sidebar.c coordinate these (host tests link them; the
# application links them anyway).
SIDEBAR_MARKS_SRC := $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC)
SIDEBAR_HEADERS := include/openclaw/oc_sidebar.h $(SESSION_TREE_HEADERS) $(CHARSET_HEADERS) include/openclaw/oc_chat_unread.h $(CHAT_ACTIVITY_HEADERS) $(CHAT_TITLE_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_HEADERS)
SIDEBAR_ACTIONS_SRC := src/oc_sidebar_actions.c
SIDEBAR_ACTIONS_HEADERS := include/openclaw/oc_sidebar_actions.h $(SIDEBAR_HEADERS) $(CHAT_OUTBOX_HEADERS) $(SESSION_ARCHIVE_HEADERS) include/openclaw/oc_worker.h include/openclaw/oc_text_ids.h
SIDEBAR_AMIGA_SRC := src/oc_sidebar_amiga.c $(SIDEBAR_SRC) $(SIDEBAR_ACTIONS_SRC)
SIDEBAR_AMIGA_HEADERS := include/openclaw/oc_sidebar_amiga.h $(SIDEBAR_HEADERS) $(SIDEBAR_ACTIONS_HEADERS) $(POPUP_HEADERS)
LIVE_REPLY_SRC := src/oc_live_reply.c
LIVE_REPLY_HEADERS := include/openclaw/oc_live_reply.h
CHAT_TIMER_SRC := src/oc_chat_timer.c
CHAT_TIMER_HEADERS := include/openclaw/oc_chat_timer.h
CHAT_TIMER_AMIGA_SRC := src/oc_chat_timer_amiga.c $(CHAT_TIMER_SRC)
CHAT_TIMER_AMIGA_HEADERS := include/openclaw/oc_chat_timer_amiga.h $(CHAT_TIMER_HEADERS)
CHAT_TRANSCRIPT_SRC := src/oc_chat_transcript.c
CHAT_TRANSCRIPT_HEADERS := include/openclaw/oc_chat_transcript.h $(HISTORY_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHARSET_HEADERS) $(CHAT_HEADERS)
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
CHAT_WINDOW_AMIGA_SRC := src/oc_chat_window_amiga.c src/oc_chat_screen_amiga.c $(CHAT_WINDOW_SRC)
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

.PHONY: all catalog-check catalogs test test-app-icon test-session-contract test-sanitize test-node-results version-check app-icon app-icon-preview amiga amiga-test amiga-package-binaries clean

all: test

version-check:
	sh tests/check_version.sh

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

build/host/test_node_invoke: tests/test_node_invoke.c $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_node_invoke.c $(NODE_INVOKE_SRC) -o $@

build/host/test_chat: tests/test_chat.c $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat.c $(CHAT_SRC) $(TEXT_SRC) -o $@

# The test compiles src/oc_history.c itself to inject allocation failures.
build/host/test_history: tests/test_history.c $(HISTORY_SRC) $(HISTORY_HEADERS) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_history.c $(CHAT_SRC) $(TEXT_SRC) -o $@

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

build/host/test_transcript_style: tests/test_transcript_style.c $(TRANSCRIPT_STYLE_SRC) $(TRANSCRIPT_STYLE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_style.c $(TRANSCRIPT_STYLE_SRC) $(TEXT_SRC) -o $@

build/host/test_transcript_layout: tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TEXT_SRC) -o $@

build/host/test_screen_mode: tests/test_screen_mode.c src/oc_screen_mode.c include/openclaw/oc_screen_mode.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_screen_mode.c src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_config: tests/test_config.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_config.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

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
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_transcript.c $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_transcript_sanitize: tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_SRC) $(CHAT_TRANSCRIPT_HEADERS) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_transcript.c $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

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

build/host/test_app_options: tests/test_app_options.c $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_app_options_sanitize: tests/test_app_options.c $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_send: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_send_sanitize: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_app_proof: tests/test_app_proof.c $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_app_proof_sanitize: tests/test_app_proof.c $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_window: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_chat_window_sanitize: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -o $@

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

# The sidebar's sessions.* requests, re-parsed by Node and, with
# OPENCLAW_DIST naming an installed Gateway dist, checked by its own
# compiled validators (required then). Reads local files only.
test-session-contract: build/host/test_session_archive
	rm -f build/host/session-requests.tsv
	OC_SESSION_REQUEST_DUMP=build/host/session-requests.tsv ./build/host/test_session_archive
	node scripts/check-session-requests.mjs build/host/session-requests.tsv $(if $(OPENCLAW_DIST),--require-gateway,)

test: version-check catalog-check build/host/test_text build/host/test_gateway build/host/test_json_ws build/host/test_transport build/host/test_worker build/host/test_connection build/host/test_entropy build/host/test_credstore build/host/test_node_invoke build/host/test_chat build/host/test_history build/host/test_session_tree build/host/test_session_archive build/host/test_charset build/host/test_transcript_style build/host/test_transcript_layout build/host/test_config build/host/test_screen_mode build/host/test_tls build/host/test_crypto build/host/test_connect_auth build/host/test_node_connect build/host/test_keystore build/host/test_drbg build/host/test_png build/host/test_update build/host/test_install build/host/test_chat_link build/host/test_chat_outbox build/host/test_chat_unread build/host/test_chat_activity build/host/test_chat_title build/host/test_node_status build/host/test_app_start build/host/test_node_led build/host/test_popup build/host/test_transcript_view build/host/test_chat_transcript build/host/test_chat_live build/host/test_sidebar build/host/test_sidebar_actions build/host/test_chat_input build/host/test_chat_events build/host/test_app_options build/host/test_chat_send build/host/test_app_proof build/host/test_chat_window build/host/test_app_settings
	./build/host/test_text
	./build/host/test_gateway
	./build/host/test_json_ws
	./build/host/test_transport
	./build/host/test_worker
	./build/host/test_connection
	./build/host/test_entropy
	./build/host/test_credstore
	./build/host/test_node_invoke
	./build/host/test_chat
	./build/host/test_history
	./build/host/test_session_tree
	./build/host/test_session_archive
	./build/host/test_charset
	./build/host/test_transcript_style
	./build/host/test_transcript_layout
	./build/host/test_config
	./build/host/test_screen_mode
	./build/host/test_tls
	./build/host/test_crypto
	./build/host/test_connect_auth
	./build/host/test_node_connect
	./build/host/test_keystore
	./build/host/test_drbg
	./build/host/test_update
	./build/host/test_install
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
	./build/host/test_chat_live
	./build/host/test_sidebar
	./build/host/test_sidebar_actions
	./build/host/test_chat_input
	./build/host/test_chat_events
	./build/host/test_app_settings
	./build/host/test_chat_window
	./build/host/test_app_proof
	./build/host/test_chat_send
	./build/host/test_app_options
	$(MAKE) test-node-results
	$(MAKE) test-session-contract
	$(MAKE) test-app-icon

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

build/amiga/test_install: tests/test_install.c $(INSTALL_SRC) $(INSTALL_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_install.c $(INSTALL_SRC) -lamiga -o $@

build/host/test_update: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) tests/test_update.c $(UPDATE_SRC) -o $@

build/host/test_update_sanitize: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_update.c $(UPDATE_SRC) -o $@

build/host/test_node_invoke_sanitize: tests/test_node_invoke.c $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_node_invoke.c $(NODE_INVOKE_SRC) -o $@

build/host/test_history_sanitize: tests/test_history.c $(HISTORY_SRC) $(HISTORY_HEADERS) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_history.c $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_chat_sanitize: tests/test_chat.c $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_chat.c $(CHAT_SRC) $(TEXT_SRC) -o $@

build/host/test_session_tree_sanitize: tests/test_session_tree.c $(SESSION_TREE_SRC) $(SESSION_TREE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_session_tree.c $(SESSION_TREE_SRC) $(TEXT_SRC) -o $@

build/host/test_charset_sanitize: tests/test_charset.c $(CHARSET_SRC) $(CHARSET_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_charset.c $(CHARSET_SRC) -o $@

build/host/test_transcript_style_sanitize: tests/test_transcript_style.c $(TRANSCRIPT_STYLE_SRC) $(TRANSCRIPT_STYLE_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_style.c $(TRANSCRIPT_STYLE_SRC) $(TEXT_SRC) -o $@

build/host/test_transcript_layout_sanitize: tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TRANSCRIPT_LAYOUT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_transcript_layout.c $(TRANSCRIPT_LAYOUT_SRC) $(TEXT_SRC) -o $@

build/host/test_screen_mode_sanitize: tests/test_screen_mode.c src/oc_screen_mode.c include/openclaw/oc_screen_mode.h $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_screen_mode.c src/oc_screen_mode.c $(TEXT_SRC) -o $@

build/host/test_config_sanitize: tests/test_config.c $(CONFIG_SRC) $(CONFIG_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/host
	$(HOST_CC) $(HOST_CFLAGS) -fsanitize=address,undefined tests/test_config.c $(CONFIG_SRC) $(TEXT_SRC) -o $@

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

test-sanitize: build/host/test_text_sanitize build/host/test_gateway_sanitize build/host/test_json_ws_sanitize build/host/test_transport_sanitize build/host/test_worker_sanitize build/host/test_connection_sanitize build/host/test_entropy_sanitize build/host/test_credstore_sanitize build/host/test_node_invoke_sanitize build/host/test_chat_sanitize build/host/test_history_sanitize build/host/test_session_tree_sanitize build/host/test_session_archive_sanitize build/host/test_charset_sanitize build/host/test_transcript_style_sanitize build/host/test_transcript_layout_sanitize build/host/test_config_sanitize build/host/test_screen_mode_sanitize build/host/test_tls_sanitize build/host/test_crypto_sanitize build/host/test_connect_auth_sanitize build/host/test_node_connect_sanitize build/host/test_keystore_sanitize build/host/test_drbg_sanitize build/host/test_png_sanitize build/host/test_update_sanitize build/host/test_install_sanitize build/host/test_chat_link_sanitize build/host/test_chat_outbox_sanitize build/host/test_chat_unread_sanitize build/host/test_chat_activity_sanitize build/host/test_chat_title_sanitize build/host/test_node_status_sanitize build/host/test_app_start_sanitize build/host/test_node_led_sanitize build/host/test_popup_sanitize build/host/test_transcript_view_sanitize build/host/test_chat_transcript_sanitize build/host/test_chat_live_sanitize build/host/test_sidebar_sanitize build/host/test_sidebar_actions_sanitize build/host/test_chat_input_sanitize build/host/test_chat_events_sanitize build/host/test_app_options_sanitize build/host/test_chat_send_sanitize build/host/test_app_proof_sanitize build/host/test_chat_window_sanitize build/host/test_app_settings_sanitize
	./build/host/test_text_sanitize
	./build/host/test_gateway_sanitize
	./build/host/test_json_ws_sanitize
	./build/host/test_transport_sanitize
	./build/host/test_worker_sanitize
	./build/host/test_connection_sanitize
	./build/host/test_entropy_sanitize
	./build/host/test_credstore_sanitize
	./build/host/test_node_invoke_sanitize
	./build/host/test_chat_sanitize
	./build/host/test_history_sanitize
	./build/host/test_session_tree_sanitize
	./build/host/test_session_archive_sanitize
	./build/host/test_charset_sanitize
	./build/host/test_transcript_style_sanitize
	./build/host/test_transcript_layout_sanitize
	./build/host/test_config_sanitize
	./build/host/test_screen_mode_sanitize
	./build/host/test_tls_sanitize
	./build/host/test_crypto_sanitize
	./build/host/test_connect_auth_sanitize
	./build/host/test_node_connect_sanitize
	./build/host/test_keystore_sanitize
	./build/host/test_drbg_sanitize
	./build/host/test_update_sanitize
	./build/host/test_install_sanitize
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
	./build/host/test_chat_window_sanitize
	./build/host/test_app_proof_sanitize
	./build/host/test_chat_send_sanitize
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

build/amiga/test_node_invoke: tests/test_node_invoke.c $(NODE_INVOKE_SRC) $(NODE_INVOKE_HEADERS)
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

build/amiga/test_chat_transcript: tests/test_chat_transcript.c $(CHAT_TRANSCRIPT_SRC) $(CHAT_TRANSCRIPT_HEADERS) $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(CHAT_HEADERS) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_transcript.c $(HISTORY_SRC) $(CHAT_OUTBOX_SRC) $(CHARSET_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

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

build/amiga/test_app_options: tests/test_app_options.c $(APP_OPTIONS_SRC) $(APP_OPTIONS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_options.c $(APP_OPTIONS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_send: tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_SEND_HEADERS) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_send.c $(CHAT_SEND_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_app_proof: tests/test_app_proof.c $(APP_PROOF_SRC) $(APP_PROOF_HEADERS) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_proof.c $(APP_PROOF_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_TRANSCRIPT_SRC) $(HISTORY_SRC) $(POPUP_SRC) $(SESSION_TREE_SRC) $(CHAT_SRC) $(CHARSET_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_window: tests/test_chat_window.c $(CHAT_WINDOW_SRC) $(CHAT_WINDOW_HEADERS) include/openclaw/oc_version.h src/oc_screen_mode.c $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_window.c $(CHAT_WINDOW_SRC) src/oc_screen_mode.c $(TEXT_SRC) -lamiga -o $@

build/amiga/test_app_settings: tests/test_app_settings.c $(APP_SETTINGS_SRC) $(APP_SETTINGS_HEADERS) $(CONFIG_SRC) $(TEXT_SRC) $(TEXT_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_app_settings.c $(APP_SETTINGS_SRC) $(CONFIG_SRC) $(TEXT_SRC) -lamiga -o $@

build/amiga/test_chat_events: tests/test_chat_events.c $(CHAT_EVENTS_SRC) $(CHAT_EVENTS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_chat_events.c $(CHAT_EVENTS_SRC) -lamiga -o $@

build/amiga/test_transcript_view: tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) $(TRANSCRIPT_VIEW_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_transcript_view.c $(TRANSCRIPT_VIEW_SRC) -lamiga -o $@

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

build/amiga/test_tls: tests/test_tls.c $(TLS_SRC) $(TLS_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_tls.c $(TLS_SRC) -lamiga -o $@

build/amiga/test_update: tests/test_update.c $(UPDATE_SRC) $(UPDATE_HEADERS)
	mkdir -p build/amiga
	VBCC=$(VBCC_ROOT) PATH=$(VBCC_ROOT)/bin:$$PATH $(VC) $(AMIGA_CFLAGS) tests/test_update.c $(UPDATE_SRC) -lamiga -o $@

build/amiga/test_node_platform_amiga: tests/test_node_platform_amiga.c $(NODE_PLATFORM_AMIGA_SRC) $(NODE_PLATFORM_AMIGA_HEADERS)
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
AMIGA_NODE_PROOF_SRC := src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c src/oc_sha256.c src/oc_identity.c src/oc_keystore.c src/oc_credstore.c src/oc_node_connect.c src/oc_node_invoke.c src/oc_update.c src/oc_update_amiga.c src/oc_png.c src/oc_amiga_path.c src/oc_node_platform_amiga.c $(TLS_SRC) $(WS_AMIGA_SRC) src/oc_node_session_amiga.c src/oc_connection.c src/oc_worker.c src/oc_worker_amiga.c
AMIGA_NODE_PROOF_HEADERS := $(COMMON_HEADERS) $(TLS_HEADERS) $(CRYPTO_HEADERS) $(KEYSTORE_HEADERS) $(CREDS_HEADERS) $(NODE_CONNECT_HEADERS) $(NODE_PLATFORM_AMIGA_HEADERS) $(WS_AMIGA_HEADERS) include/openclaw/oc_node_session_amiga.h include/openclaw/oc_connection.h include/openclaw/oc_worker.h include/openclaw/oc_worker_amiga.h include/openclaw/oc_version.h
AMIGA_NODE_SRC := src/openclaw_node.c src/oc_device_name.c src/oc_drbg.c $(NODE_STATUS_AMIGA_SRC) $(TEXT_SRC) $(AMIGA_NODE_PROOF_SRC)
AMIGA_NODE_HEADERS := $(CONFIG_HEADERS) $(AMIGA_NODE_PROOF_HEADERS) $(DRBG_HEADERS) $(NODE_STATUS_AMIGA_HEADERS) $(TEXT_HEADERS)
AMIGA_APP_SRC := src/openclaw_app.c $(APP_SETTINGS_AMIGA_SRC) $(CHAT_WINDOW_AMIGA_SRC) $(APP_PROOF_AMIGA_SRC) $(CHAT_SEND_SRC) $(APP_OPTIONS_SRC) $(APP_START_SRC) $(CHAT_TRANSCRIPT_SRC) $(LIVE_REPLY_SRC) $(CHAT_TIMER_AMIGA_SRC) $(SIDEBAR_AMIGA_SRC) $(CHAT_EVENTS_SRC) $(TRANSCRIPT_AMIGA_SRC) $(POPUP_AMIGA_SRC) $(NODE_LED_AMIGA_SRC) src/openclaw_prefs.c $(TEXT_SRC) src/oc_text_amiga.c src/oc_config.c src/oc_device_name.c src/oc_screen_mode.c src/oc_config_amiga.c src/oc_chat_amiga.c $(CHAT_LINK_SRC) $(CHAT_OUTBOX_SRC) $(CHAT_UNREAD_SRC) $(CHAT_ACTIVITY_SRC) $(CHAT_TITLE_SRC) $(NODE_STATUS_AMIGA_SRC) src/oc_chat.c $(HISTORY_SRC) $(SESSION_ARCHIVE_SRC) $(CHARSET_SRC) $(TRANSCRIPT_STYLE_SRC) $(TRANSCRIPT_LAYOUT_SRC) src/oc_base64.c src/oc_buffer.c src/oc_json.c src/oc_gateway.c src/oc_random.c src/oc_websocket.c src/oc_http.c src/oc_stream.c src/oc_sha256.c src/oc_identity.c src/oc_keystore.c src/oc_credstore.c src/oc_connect_auth.c src/oc_drbg.c src/oc_entropy.c src/oc_entropy_amiga.c $(TLS_SRC) $(WS_AMIGA_SRC) src/oc_worker.c src/oc_worker_amiga.c
AMIGA_APP_HEADERS := $(APP_SETTINGS_AMIGA_HEADERS) $(CHAT_WINDOW_AMIGA_HEADERS) $(APP_PROOF_AMIGA_HEADERS) $(CHAT_SEND_HEADERS) $(APP_OPTIONS_HEADERS) $(APP_START_HEADERS) $(CHAT_TRANSCRIPT_HEADERS) $(LIVE_REPLY_HEADERS) $(CHAT_TIMER_AMIGA_HEADERS) $(SIDEBAR_AMIGA_HEADERS) $(CHAT_EVENTS_HEADERS) $(TRANSCRIPT_AMIGA_HEADERS) $(POPUP_AMIGA_HEADERS) $(NODE_LED_AMIGA_HEADERS) $(TEXT_HEADERS) include/openclaw/oc_text_amiga.h include/openclaw/oc_session_archive.h include/openclaw/oc_prefs_amiga.h include/openclaw/oc_config.h include/openclaw/oc_device_name.h include/openclaw/oc_screen_mode.h include/openclaw/oc_config_amiga.h include/openclaw/oc_chat_amiga.h include/openclaw/oc_chat_jobs.h $(CHAT_LINK_HEADERS) $(CHAT_OUTBOX_HEADERS) $(CHAT_UNREAD_HEADERS) $(CHAT_ACTIVITY_HEADERS) $(CHAT_TITLE_HEADERS) $(NODE_STATUS_AMIGA_HEADERS) include/openclaw/oc_chat.h $(HISTORY_HEADERS) $(SESSION_TREE_HEADERS) include/openclaw/oc_version.h $(CHARSET_HEADERS) $(TRANSCRIPT_STYLE_HEADERS) $(TRANSCRIPT_LAYOUT_HEADERS) $(COMMON_HEADERS) $(CRYPTO_HEADERS) $(KEYSTORE_HEADERS) $(CREDS_HEADERS) $(AUTH_HEADERS) $(DRBG_HEADERS) $(ENTROPY_HEADERS) include/openclaw/oc_entropy_amiga.h $(WS_AMIGA_HEADERS) include/openclaw/oc_worker.h include/openclaw/oc_worker_amiga.h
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

# Everything the Workbench package stager needs: the programs, catalogs,
# credits, the host-built application icon and the native Installer-icon tool.
amiga-package-binaries: catalogs build/generated/Credits.txt build/amiga/AmiCrab build/amiga/OpenClawNode build/amiga/OpenClawStart build/generated/AmiCrab.info build/amiga/MakeInstallerIcon

# m68k builds of the unit-test runners; each runs standalone on any Amiga
# (68020+, AmigaOS 3.x) and exits with RC 0 on success.
amiga-test: build/amiga/test_update build/amiga/test_install build/amiga/test_chat_activity build/amiga/test_chat_title build/amiga/test_app_start build/amiga/test_node_led build/amiga/test_popup build/amiga/test_transcript_view build/amiga/test_gateway build/amiga/test_json_ws build/amiga/test_transport build/amiga/test_worker_amiga build/amiga/test_connection build/amiga/test_entropy build/amiga/test_entropy_amiga build/amiga/test_credstore build/amiga/test_node_invoke build/amiga/test_chat build/amiga/test_history build/amiga/test_session_tree build/amiga/test_session_archive build/amiga/test_charset build/amiga/test_config build/amiga/test_screen_mode build/amiga/test_tls build/amiga/test_node_platform_amiga build/amiga/test_crypto build/amiga/test_connect_auth build/amiga/test_node_connect build/amiga/test_keystore build/amiga/test_drbg build/amiga/test_chat_transcript build/amiga/test_chat_live build/amiga/test_sidebar build/amiga/test_sidebar_actions build/amiga/test_chat_input build/amiga/test_chat_events build/amiga/test_app_options build/amiga/test_chat_send build/amiga/test_app_proof build/amiga/test_chat_window build/amiga/test_app_settings

clean:
	rm -rf build
