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
| `Paired over another transport or certificate, or by an earlier AmiCrab: nothing was sent ...` (node log: `paired over another transport or certificate, or by an earlier version`) | The pairing was made over another TLS setting or pin than the one now set; or a pairing of an earlier version whose saved settings named several connections was not confirmed at the start (the question `Keep it for the connection set now`), or the connection now set is none of those it was used over. | Switch TLS and the fingerprint back to what was paired, then restart AmiCrab and answer `Keep pairing`; otherwise enter a new `Gateway token` for this connection (`Use`, send, approve on the Gateway). Nothing is deleted. |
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
| `The update check failed: this AmiCrab has no update key` | A build made before the publisher's release key existed | Nothing to fix: install a version that has the key by hand. No source is contacted meanwhile. |
| `The update check failed: the update description is not valid or not signed` | The source's `AmiCrab-Update.txt` is not signed with the key this AmiCrab trusts, was changed, or is malformed | Use the official source, or ask whoever runs the LAN source to copy both files of the release unchanged. Nothing is offered or installed. |
| `The update was not installed: LhA was not found (C:LhA)` | No `LhA` in `C:`, `SYS:C`, `SYS:Utilities` or `SYS:Tools` | Install LhA (Aminet `util/arc/lha`), or set `LHA=<path>` in `ENVARC:OpenClaw/AmiCrabUpdate.prefs`. |
| `The update was not installed: the archive does not match its signed description` | Broken or changed download, or an archive whose names would leave its drawer | Try again later or from another source. Nothing was changed; the private drawer `AmiCrabUpdate.<number>` is removed. |
| `The update was undone; ... is installed again` | `UNDONE:` note: the new AmiCrab could not be started, ended without confirming, or did not confirm within 90 s (`and got CTRL-C`: the watchdog stopped the AmiCrab it had started) | The previous files are back. The note says which; see `T:AmiCrabUpdate.log`. An AmiCrab you started yourself is never sent CTRL-C. |
| `The update could not be undone; ...` with an `UNDO FAILED:` note | The new AmiCrab did not confirm and putting the old files back failed | `OpenClawStart UPDATEROLLBACK UPDATEDIR=<AmiCrab drawer>` in a Shell, or copy the `*.bak` files back; `T:AmiCrabUpdate.log` names the file. |
| `The update was neither confirmed nor undone` (`NOT UNDONE:`) | An AmiCrab kept running: one the watchdog did not start (yours, or the previous one ending) ran 150 s (60 + 90) without confirming and was left alone, the new one ignored CTRL-C, or another AmiCrab ran when the files were to be put back; the watchdog changed nothing under it | Quit every AmiCrab, then start AmiCrab again: that start confirms the update (or undoes it when the previous version starts). |
| New AmiCrab never starts after an update | Crash before its window opens | In a Shell: `OpenClawStart UPDATEROLLBACK UPDATEDIR=<AmiCrab drawer>` (while the record `AmiCrabUpdate.pending` exists), or copy the `*.bak` files back. |
| `The background job could not be started.` / node log `Error: the worker could not be started` | Process creation failed (usually memory) | Close other programs; the worker needs a 64 KiB stack plus buffers. |
| `Not enough memory ...` variants, e.g. `Not enough memory for the conversation` | Out of memory for transcript/history/connection | Close programs, reduce `Messages per history page`, or add RAM. History loading degrades gracefully (`[Not enough memory: older messages are not loaded]`). |
| `The session list is too large` / `The session list has too many elements` | A sessions page exceeded the decoder's bounds | Update: since 0.7.7/0.8.8 the roster uses a 16 384-token workspace and 64-row pages; on current code this indicates an abnormal Gateway response. |
| `Settings could not be written` | Writing `ENV:`/`ENVARC:OpenClaw/Companion.prefs` failed | Check that `ENVARC:` (SYS:Prefs/Env-Archive) is writable and the disk is not full. Since 1.0.20 a failed Save or Use puts `ENVARC:` and `ENV:` back as they were, so the settings are unchanged; save again once the cause is fixed. A settings file that exists but cannot be read (in use, damaged, larger than 4 KB) also stops the save without touching it. |
| `Not saved; ENV:/ENVARC: may be inconsistent, retry` | A save failed and putting a settings file back failed too (disk full, write-protected, RAM: full) | Fix the cause, then Save (or Use) again: that rewrites both files consistently. |
| `Settings file invalid; defaults used` | Corrupt `Companion.prefs` | Re-save your settings (`Save`); the file is rewritten completely. |
| `Settings saved; node settings not written` | Settings saved, but `PROGDIR:OpenClawNode.prefs` could not be rewritten: write- or delete-protected, unreadable, `OpenClawNode.prefs.bak` could not be put back, or busy (`OpenClawStart SETUP` or the node held it for more than 5 s) | Save again. If it stays: check the protection (`Protect OpenClawNode.prefs +wd`) and the drawer; the node keeps its old endpoint until this succeeds and it is restarted. |
| `OpenClawStart: busy ...` / `... .bak cannot be put back ...` / `... cannot be checked (in use?) ...` / `cannot read ...` (SETUP) | Another program was saving `OpenClawNode.prefs`, or the file is damaged or locked | Run the installer (or `OpenClawStart SETUP EXEC=...`) again; nothing was changed. |
| Node log `OpenClawNode.prefs is busy (being saved); not read`, `... cannot be checked (in use?)` or `.bak cannot be put back` | The node does not start without its settings rather than start without Gateway and trust mode | Start the node again; if the `.bak` error stays, rename `OpenClawNode.prefs.bak` to `OpenClawNode.prefs` by hand. |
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
| `approval-required: ... touches a system or program location; SAFE takes no caller approval for it` | SAFE mode: writes, new files, mkdir, rename or delete in `C:`, `S:`, `L:`, `LIBS:`, `DEVS:`, `ENV(ARC):`, `REXX:`, `LOCALE:`, `FONTS:`, `KEYMAPS:`, `WBStartup`, `SYS:Classes`, `SYS:Locale`, `SYS:Fonts`, `SYS:Storage` and similar, or on the node's own programs, and every `app.update`, need a trusted approval, which `"approved":true` is not | Use TRUSTED mode, or run the change through `system.run` with a Gateway exec approval. |
| Update refused: file not in the package list | `app.update` only accepts the package file names | Identity, credentials, tokens, and `OpenClawNode.prefs` can never be replaced remotely; this is by design. |
| `fs.writeFile` with `offset` fails, IoErr 219 | The file's current size does not equal `offset` (strict append) | Restart the upload from the actual size (`fs.hash` reports it). |
| Screenshot (`screen.snapshot`) times out on big screens | Encoding a large (RTG) screen on a slow CPU takes many seconds | Use a longer invoke timeout or pass `maxWidth`/`maxHeight`; PNGs are capped at 2 MiB. |
| Shell hangs after `Run >NIL: ... OpenClawNode` (very old installs) | Legacy `Run` launcher inherited the Shell's console | Use `Start-OpenClawNode` (it uses `OpenClawStart`, which detaches fully). Installed packages ≥ 0.6.1 replace the stale launcher automatically. |
| Terminal window: `The Gateway terminal needs administrator access ... openclaw devices approve <requestId>` | First terminal of this Amiga; terminal methods need `operator.admin`, the chat has read/write only | Run the shown command on the Gateway host (or approve it in an admin Control UI with `operator.pairing`). Keep the window open while you approve; closing it stops waiting (the request then expires on the Gateway; a new window asks again). |
| Terminal window: `The Gateway owner rejected the request` / `The request expired without an answer` | The request was rejected, or not approved in time | Open a new terminal window to ask again. The chat is not affected. |
| Terminal window: `The Gateway did not accept the access request: ...` | The Gateway refused the upgrade itself, e.g. `requested scopes exceed your assigned operator role` (role ceiling) or a narrowed token | An administrator must allow administrator access for this person/role first; device approval alone cannot. |
| Terminal window: `The terminal is switched off on the Gateway (gateway.terminal.enabled)` | `gateway.terminal.enabled: false` on the Gateway | Switch it on in the Gateway configuration (owner decision). |
| Terminal window: `The Gateway refused the terminal: ...` | e.g. Gateway-local terminals disabled by deployment policy, the default agent runs fully sandboxed, no default agent, or the session limit is reached | The message is the Gateway's own; fix it on the Gateway. Nothing is retried. |
| Terminal window: `This Gateway offers no terminal` / `cannot grant a paired device administrator access` | The Gateway lacks `terminal.open` or `device.scopes.requestUpgrade` | Update the Gateway (checked with OpenClaw 2026.12.12; agent selection with 2026.12.14). |
| Terminal window: `This chat names no agent and the Gateway has several` | The chat's session has no agent of its own (`main`, an old chat) and the Gateway lists several agents without a default | Open the terminal from a chat of the agent whose workspace it should use. |
| Status line: `The session of this chat names no valid agent` | The chat's session key starts with `agent:` but its agent part is not a valid agent id | Open the terminal from another chat. |
| Terminal: the scrollback holds fewer lines than chosen in `Settings > Scrollback` | Less than about 512 KiB of memory was free while output arrived (on an Amiga without fast memory: chip memory); the scrollback then reuses its oldest lines (since 1.0.19) | Close other programs or terminal windows, or choose fewer lines; it grows again once memory is free. |
| Terminal: a new window ignores what the `Settings` menu of another window chose | Since 1.0.20 that menu sets only its own window; new windows start with the defaults | Set the defaults on `Project/Settings ... > Terminal` and press `Save` or `Use`. |
| Terminal: an open window did not follow a new default | Open windows keep their own settings (since 1.0.20) | Choose `Settings > Restore defaults` in that window. |
| Terminal defaults are back to the old ones after a reboot | They were set with `Use` (`ENV:` only, until the Amiga starts again) | Choose them again and press `Save`. |
| Terminal: coloured text looks darker or black on the grey Workbench | The contrast rule (since 1.0.19): colours that would not stand out from their background are drawn darker, on four colours in black | Choose `Settings > Colours > Light background` or `Dark background` for more colours. |
| Terminal window: `AmiCrab is not paired with this Gateway yet` | No device token stored yet (only a bootstrap token, or none) | Let the chat connect once (pairing), then open the terminal. |
| Terminal window: `The administrator access of this Amiga is no longer valid. Asking for it again` | The stored token lost operator.admin (rotated/narrowed on the Gateway); the marker was removed | Approve the new request, or leave it; the chat keeps working with read/write. |
| Terminal window: `[The connection to the Gateway was lost ...]` | Network or Gateway interruption | Close the window and open a new one. Nothing typed is sent again; the Gateway ends the lost session after its detach timeout (300 s by default). |
| Terminal window: `[Output too large for this Amiga was skipped.]` | A single Gateway output frame above 256 KiB | Harmless; the screen may miss some lines. Clear with `reset` or `clear` in the shell. |
| Chat cannot log in after terminal access was taken away | The operator token was rotated or the device removed on the Gateway; the stored token is invalid | Re-pair the chat (`Settings > Connection > Re-pair ...`) with a fresh token. |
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
