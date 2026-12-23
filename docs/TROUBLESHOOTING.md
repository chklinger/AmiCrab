# AmiCrab - Troubleshooting

The user interface is English by default (since 0.9.18); all quoted chat messages are the exact English built-in texts
(`catalogs/OpenClaw.cd`). With the German catalog installed and German
preferred in Locale prefs, the window shows the German equivalents from
`catalogs/deutsch.ct` instead. Chat messages appear in the window's status
area or transcript; node messages appear in `T:OpenClawNode.log`. The node
log is not localized: its lines are fixed ASCII text (largely German, e.g.
`Error: ...` for errors) regardless of the UI language and are quoted
here exactly as written.

## Quick reference

| Symptom | Likely cause | Fix |
|---|---|---|
| Chat window empty after boot, no conversation | Gateway not reachable yet when the chat started | Since 0.8.9 the chat retries by itself (10/20/40 s, then every 60 s) and shows `No connection; retrying in %s s`. Wait, or press `Test connection`. Only missing AmiSSL or a wrong pin stop the retries. |
| `No Gateway: enter its address under Project/Settings > Connection` | Fresh install; no Gateway configured | Enter address, port (and TLS/token if needed) in `Settings > Connection` and press `Use` or `Save`. |
| `Gateway is not reachable` | Wrong address/port, Gateway down, no route | Check `Settings > Connection` (`Address`, `Port`), the TCP/IP stack, and that the Gateway is running. |
| `Gateway does not answer (time limit)` | A service accepted the TCP connection but never answered the HTTP upgrade (30 s limit) | You are probably connecting to the wrong port or a non-OpenClaw service. Verify the Gateway port. |
| `No TLS answer: port without wss:// or TLS error` | TLS enabled, but the port speaks plain `ws://` (or the handshake failed) | Either disable `Secure connection with AmiSSL (wss://)` for this profile or point it at the Gateway's TLS endpoint. |
| `The TLS certificate does not match the SHA-256 fingerprint` | The pinned fingerprint does not match the certificate presented | Re-read the fingerprint from the Gateway's certificate and re-enter it (64 hex digits). The connection fails closed; nothing was sent. Not retried automatically. |
| `AmiSSL 5 is not installed or too old` | wss:// profile without a usable AmiSSL 5 runtime | Install/update AmiSSL 5 (the Companion is built against 5.27), or use a plain `ws://` profile on a trusted LAN. Not retried automatically. |
| `Error: TLS=1 needs a valid SHA-256 fingerprint` (node log) | `OpenClawNode.prefs` has `TLS=1` but no valid pin | Enter the fingerprint in Settings and `Save` (this rewrites the node prefs), then restart the node. There is no plaintext fallback (`Error: invalid TLS setting; no fallback to WS`). |
| `Gateway credentials are invalid` | The stored device token is not accepted (revoked/deleted on the Gateway) | `Settings > Connection > Re-pair ...` (click twice), enter a fresh `Gateway token`, `Use`, send a message, approve the pairing on the Gateway. |
| `Pairing belongs to another Gateway address: Settings, Re-pair` | The credential file is bound to a different `host:port` and no bootstrap token is stored | Enter a token and re-pair, or restore the old address. With a stored bootstrap token the chat re-pairs automatically after an address/port change (the old record is kept as `OpenClawChat.credentials.old`). |
| `Gateway credentials missing` | No credential and no token stored for this profile | Pair: enter a `Gateway token`, `Use`, send, approve on the Gateway. |
| `Waiting for pairing approval ...` stays forever | Pairing not yet approved on the Gateway | Approve the device on the Gateway (pairing approval). The chat retries on its own. |
| Node log: `Sign-in rejected or pairing pending`; chat status line `Node: sign-in rejected; check the pairing` | Node not approved yet — or (0.8.4 and earlier) a large Gateway hello-ok broke the parser although the device was paired | Approve the node's pairing on the Gateway. If it persists on a paired device, update to ≥ 0.8.5, which parses hello-ok of any size. |
| Node shown disconnected although it runs | A second node process with the same identity took over the single per-device registration and then closed | The Gateway keeps **one node registration per device**. Run one node at a time: `Stop-OpenClawNode`, then `Start-OpenClawNode`. Never start parallel node processes. |
| `Please wait: a job is still running` | A worker job (send/history/test) is still running; one job at a time | Wait for it, or press `Cancel`. The composer stays editable meanwhile. |
| `Test: no answer (time limit 150 s)` | `Test connection` hit the GUI watchdog | Whatever the worker waited on did not answer within 150 s. Check address, port, TLS setting, and network. |
| `Test: address or port invalid` / `Test: address, port or TLS pin invalid` | The test was refused before connecting: malformed host/port, or TLS enabled with an invalid fingerprint | Fix the fields on the `Connection` page. |
| `The message is too long` | Composer text exceeds the 32 KiB message bound | Shorten or split the message. |
| `The reply could not be displayed` | One message was too large for the decode workspace even after the page was shrunk to a single message | The placeholder stands in for that message; the rest of the history is intact. Nothing to fix on the Amiga. |
| `Connection lost during the reply; the conversation shows it later` | The connection dropped while a reply streamed | The reply completed on the Gateway; the next history load shows it. The window refreshes itself. |
| `(Empty reply)` | A reply carried no decodable text (historic 0.3.3 defect with terminal-event-only text; fixed in 0.3.4) | On current versions this should not appear for normal replies; if it does, the event carried no text at all. |
| `New identity: please type and move the mouse (0/256)` and controls locked | First start: the fail-closed entropy collector needs 256 bits before creating the device identity | Type into the window and move the mouse until the counter completes. |
| `Identity missing or damaged` / node log `Error: identity missing or damaged: ...` | `OpenClaw.identity` missing or corrupt | Start the chat once to (re)create an identity (the node never creates one). A new identity is a new device: pairing must be approved again. |
| `The identity could not be saved; please check the drive.` | The install volume is full or write-protected | Free space / enable writes on the install drawer. |
| `No identity and no timer.device: please check the installation` | `timer.device` could not be opened, so no entropy timestamps | Broken OS installation; check `DEVS:`. |
| `The background job could not be started.` / node log `Error: the worker could not be started` | Process creation failed (usually memory) | Close other programs; the worker needs a 64 KiB stack plus buffers. |
| `Not enough memory ...` variants, e.g. `Not enough memory for the conversation` | Out of memory for transcript/history/connection | Close programs, reduce `History per page`, or add RAM. History loading degrades gracefully (`[Not enough memory: older messages are not loaded]`). |
| `The session list is too large` / `The session list has too many elements` | A sessions page exceeded the decoder's bounds | Update: since 0.7.7/0.8.8 the roster uses a 16 384-token workspace and 64-row pages; on current code this indicates an abnormal Gateway response. |
| `Settings could not be written` | Writing `ENV:`/`ENVARC:OpenClaw/Companion.prefs` failed | Check that `ENVARC:` (SYS:Prefs/Env-Archive) is writable and the disk is not full. |
| `Settings file invalid; defaults used` | Corrupt `Companion.prefs` | Re-save your settings (`Save`); the file is rewritten completely. |
| `Settings saved; node settings not written` | Settings saved, but `PROGDIR:OpenClawNode.prefs` could not be rewritten | Check the install drawer for write protection; the node keeps its old endpoint until this succeeds and it is restarted. |
| `Settings saved; the token could not be written` | The token file could not be written | Check the install drawer; re-enter the token. |
| Checkboxes looked wrong when opening Settings (e.g. the AmiSSL box empty although TLS is on) | 0.8.5-and-earlier redraw defect | Fixed in 0.8.6; update. Switching tabs redraws the page as a workaround. |
| Node log: `Error: credentials unreadable or for another Gateway: ...` | The node's `credentials.occr` is corrupt or was written for another gateway id | Delete the node's pairing on the Gateway, remove `credentials.occr`, put a fresh one-shot token into `gateway-token` (the chat's pairing flow does this for you), restart the node, approve. |
| Node log: `Error: neither credentials nor a Gateway token: ...` | Node started without any credential and without a bootstrap token | Pair via the chat (`Settings > Connection > Gateway token`), which writes the node token and starts the node. |
| Node log: `Error: the Gateway token could not be saved` | Persisting the promoted device token failed | Check the install drawer for space/write protection; until fixed, the node re-pairs on every start and the one-shot token is consumed. |
| `The device token could not be saved` (chat) | Same as above, for the chat credential | Check the install drawer; the pairing will be retried. |
| UI shows English although German is preferred | The German catalog is missing (`Catalogs/deutsch/OpenClaw.catalog` in the AmiCrab drawer), it is from another package version (`locale.library` rejects a catalog whose version does not match the program), `locale.library` could not be opened, or `deutsch` is not among the preferred languages in `Prefs/Locale` | Reinstall the package so the catalog matching the program is in `Catalogs/deutsch` of the program drawer; check `Prefs/Locale` (put `deutsch` first, save); then quit and restart OpenClaw — the language is chosen only at start. English is the intended fallback in all these cases; a single string missing from the catalog is also shown in English. The installer never changes Locale prefs or `LOCALE:`. |
| `Open guide ...` (About page) does nothing visible | The status line says why: `Not installed: ...` — neither `Help/<language>/AmiCrab.guide` nor `AmiCrab.guide` is in the program drawer; `MultiView could not be started` — `SYS:Utilities/MultiView` is missing or could not be run | Reinstall to restore the guide files, or restore `SYS:Utilities/MultiView` from your OS installation. The same applies to `Credits & licenses ...` and `Credits.txt`. |
| `exec host=node` fails with an approval error although the Gateway policy is `full/off` | Node in SAFE mode: `system.run.prepare` reports `ask:always` for everything outside its small allow list, and the caller cannot register approvals | Expected in SAFE mode. Either register the approval, or set the node to TRUSTED (`Settings > Amiga`, restart the node) — see the User Guide for what TRUSTED allows. |
| `fs.rename`/`fs.delete`/overwrite refused with approval message | SAFE mode requires `"approved":true` (overwrite also `"overwrite":true`) | Include the flags, or use TRUSTED mode (overwrite still needs `"overwrite":true`). |
| Remote update rolls back | New node did not reach the Gateway within `confirmSeconds` (default 120), or a swap failed | `OpenClawStart RESTART` restored the `.bak` files automatically. Check `T:OpenClawNode.log`, fix the cause (often network or a bad binary), retry. A corrupted upload never installs: files are hash-verified first. |
| Update refused: file not in the package list | `app.update` only accepts the package file names | Identity, credentials, tokens, and `OpenClawNode.prefs` can never be replaced remotely; this is by design. |
| `fs.writeFile` with `offset` fails, IoErr 219 | The file's current size does not equal `offset` (strict append) | Restart the upload from the actual size (`fs.hash` reports it). |
| Screenshot (`screen.snapshot`) times out on big screens | Encoding a large (RTG) screen on a slow CPU takes many seconds | Use a longer invoke timeout or pass `maxWidth`/`maxHeight`; PNGs are capped at 2 MiB. |
| Shell hangs after `Run >NIL: ... OpenClawNode` (very old installs) | Legacy `Run` launcher inherited the Shell's console | Use `Start-OpenClawNode` (it uses `OpenClawStart`, which detaches fully). Installed packages ≥ 0.6.1 replace the stale launcher automatically. |
| GUI does not start on MorphOS | The vbcc ReAction startup cannot open the required classes there | MorphOS is not a supported target; only the non-GUI node is known to execute under its 68k compatibility. A MorphOS client would need a separate MUI frontend. |

## Notes

- **"Test connection" outcomes** (all bounded, since 0.8.7): success is
  `Gateway reachable (challenge received)`; failures are one of the
  messages above (`Gateway is not reachable`, `Gateway does not answer
  (time limit)`, `No TLS answer: port without wss:// or TLS error`,
  `The TLS certificate does not match the SHA-256 fingerprint`, `AmiSSL 5
  is not installed or too old`, `The answer is not from an OpenClaw
  Gateway`), or the 150 s watchdog. `Test address missing` appears when no
  address was entered.
- **Wrong-pin behavior is fail-closed and verifiable:** with a mismatched
  pin the node logs `Error: TLS-Zertifikat passt nicht zum
  SHA-256-Fingerabdruck` with growing backoff, and no HTTP upgrade or
  credential byte leaves the Amiga (proven in the 0.8.5 A2000 acceptance,
  where the TLS proxy recorded zero client bytes after the handshake).
- **Where to look:** chat problems → window status line; node problems →
  `T:OpenClawNode.log` (lines are prefixed `Error: ` for errors; the log
  survives the update restart but lives in `T:` and is lost at reboot).
- **Connection hints while idle:** `Ready; Gateway connection lost,
  retrying ...` and `Ready; Gateway connection: ...` are informational; the
  session subscription reconnects with its own backoff and messages are
  reconciled by sequence number, so nothing is lost while it is down.
- **Diagnostics for history refresh problems:** `Ready; the conversation
  could not be refreshed` and `Ready; session list missing: ...` mean the
  main action succeeded but a follow-up refresh failed; it is retried with
  the startup backoff.
- **Language:** the chat window, settings and sidebar headers follow the
  catalog chosen at start; the node log (`T:OpenClawNode.log`) and the
  messages of `OpenClawStart` are always English.
