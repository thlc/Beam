# Beam IMAP rewrite — working notes

Context for continuing the IMAP-support work without re-deriving everything
from scratch. Beam has had only "preliminary" IMAP support since ~2002-2006:
it behaves like a POP3 client tunneled over IMAP (single hardcoded `INBOX`,
one-way download, no folder concept, no bidirectional flag/move/delete sync,
no `APPEND`). The goal of this effort is to build real IMAP support
incrementally. Clean break on the old single-folder behavior is acceptable
(no back-compat mode needed).

## Staging plan

- **Stage 0 — test infrastructure: DONE.**
  `testing/dovecot/` — a Docker-based Dovecot test server.
  - `cd testing/dovecot && docker compose up -d --build`
  - IMAP on `localhost:1143`, plaintext auth, user `testuser` / `testpass`.
  - Pre-seeded mailboxes: `INBOX` (2 msgs), `Work` (1 msg), `Archive` (1 msg),
    hierarchy separator `.`.
  - Teardown: `docker compose down` (stateless container, reseeds on next
    `up`).
  - Verified with Python `imaplib` and a raw-socket protocol dump.
  - Raw IMAP protocol log: Dovecot's `rawlog_dir` writes every session's
    exact client commands/server responses to
    `/home/testuser/rawlog/*.in`/`*.out` inside the container; a small
    background tailer in `seed-mailbox.sh` streams new rawlog files to
    stdout (prefixed with filename), so `docker compose logs` (or
    `docker compose logs -f`) shows the raw wire traffic live — no
    `docker exec` needed. This is protocol-only (no `mail_debug`/
    `auth_debug` noise), by design.

- **Stage 1 — read-only multi-folder discovery & sync: DONE, builds on Haiku,
  RUNTIME-TESTED (folder discovery/creation confirmed working; one real bug
  found and fixed, see below).**
  Changed files: `src-bmDaemon/BmImap.h`, `src-bmDaemon/BmImap.cpp`,
  `src-bmMailKit/BmImapAccount.h`, `src-bmMailKit/BmImapAccount.cpp`,
  `src-bmMailKit/BmMailFilter.cpp`.
  - `BmImap` gained an `IMAP_LIST` state (`LIST "" "*"`) that discovers all
    mailboxes, then loops per-folder `CheckOneFolder` / `RetrieveOneFolder` /
    cleanup instead of only ever touching `INBOX`.
  - Per-folder EXPUNGE is now issued right after any deletion in that folder
    (the old single-mailbox code only ever expunged once, at disconnect —
    that becomes wrong once >1 mailbox exists).
  - `BmImapAccount` gained per-folder UID/UIDVALIDITY tracking (IMAP UIDs are
    only unique per-mailbox, so the flat map inherited from
    `BmRecvAccount`/POP can't be reused) and a folder → local-subfolder path
    mapping: `INBOX` → account's `HomeFolder()`, everything else → a
    same-named subfolder of `HomeFolder()` (with path-traversal sanitizing
    against a hostile/buggy server). New local folders are auto-created and
    the code polls for the node-monitor to pick them up before storing mail
    into them (mirrors the existing system-folder auto-create logic in
    `BmMail::DestFolder()`).
  - `ShouldSyncFolder()` on `BmImapAccount` is the intended hook for a future
    "which folders to sync" settings UI — it currently always returns
    `true` (sync everything discovered).
  - Still read-only: download + age-based delete-from-server only, same as
    before, just now per-folder.
  - One real build bug was hit and fixed: `BMessage::FindString` has no
    overload taking `BmString*`; must use `const char*` out-params (see the
    existing pattern in `BmRecvAccount.cpp`'s archive-loading code) and
    assign into a `BmString` afterwards.
  - One real runtime bug was hit and fixed: folder discovery and local
    subfolder creation worked correctly (confirmed via temporary diagnostic
    logging, since removed), but messages downloaded from `Work`/`Archive`
    were being filed into the account's home folder (`INBOX`'s local
    mapping) instead of their mapped subfolder. Root cause:
    `BmMailFilter::Execute()` (`src-bmMailKit/BmMailFilter.cpp`)
    unconditionally reset `mail->SetDestFolderName(recvAcc->HomeFolder())`
    at the start of every inbound-filter run, clobbering whatever
    destination `BmImap::RetrieveOneFolder()` had already set via the
    per-folder mapping — this predates Stage 1 and was previously harmless
    only because POP and pre-Stage-1 IMAP always pre-set the exact same
    value anyway. Fixed by only applying that default when no destination
    has been set yet (`!mail->DestFolderName().Length()`); a filter rule
    that explicitly matches can still reroute the mail as before.

- **Stage 2 — bidirectional flag sync: DONE, builds on Haiku,
  RUNTIME-TESTED (confirmed working end-to-end, flags sync correctly
  between multiple IMAP clients; one real bug found and fixed along the
  way, see below).**
  Changed files: `src-bmMailKit/BmMail.{h,cpp}`, `src-bmMailKit/BmMailRef.{h,cpp}`,
  `src-bmMailKit/BmImapAccount.{h,cpp}`, `src-bmDaemon/BmImap.{h,cpp}`,
  `src-beam/BmMailRefView.cpp`, `src-beam/BmMsgTypes.h`, `src-beam/BeamApp.cpp`,
  `src-beam/BmMailViewWin.cpp`, `src-beam/BmMainWindow.cpp`,
  `resources/BmIcons.rdef`.
  - Design decisions (confirmed with user before implementing):
    - `\Seen`/`\Answered`/`\Draft` map onto the existing single-value status
      attribute as before (Read/Replied/Draft), now bidirectionally.
    - `\Flagged` got its own new, independent boolean attribute
      (`BM_MAIL_ATTR_FLAGGED`, `MAIL:beam/flagged`) rather than being forced
      into the single-value status model — surfaced in the UI as a new
      "Flagged" icon-only column in `BmMailRefView` (no separate text
      column - removed after user feedback, see below), with a real
      hand-generated 16x16 gold star icon (`resources/BmIcons.rdef`,
      resource id 37, name `"Flagged"` - generated programmatically via a
      Python/Pillow script rendering a 5-point star at 8x supersampling
      then downscaling for anti-aliasing, emitted as raw `B_RGBA32`
      (`BGRA` byte order) hex data matching the existing hand-authored
      icons' format; verified via `listres` on the built binary that the
      `BBMP "Flagged"` resource lands correctly; confirmed looking fine on
      real Haiku hardware, no further iteration requested by user).
    - Local status/flagged changes are queued per-account
      (`BmImapAccount::mPendingOutboundFlags`, keyed by remote folder then
      uid, archived the same way as the Stage-1 UID maps) and flushed as
      `UID STORE` commands at the very start of `CheckOneFolder()` for that
      folder (before pulling), given the one-shot-per-check connection
      model (no persistent/IDLE connection to push through immediately).
    - Conflict policy is last-write-wins, as originally planned.
    - Flag-refresh for already-downloaded mail piggybacks on
      `CheckOneFolder()`'s existing per-check `FETCH ... flags` (no new
      network round-trip) via a diff-and-apply pass (`ReconcilePulledFlags`).
  - Implementation notes / deviations from the original plan:
    - The original plan called for a `RemoteFolderForLocalSubPath()` reverse
      mapping (inverse of Stage 1's `LocalSubPathForRemoteFolder()`) so a
      changed `BmMailRef` could figure out which remote mailbox to target.
      This turned out to be unnecessary: instead, the remote folder name is
      now stored directly on the mail file itself as a new attribute
      (`BM_MAIL_ATTR_IMAP_FOLDER`, `MAIL:beam/imap-folder`, set once at
      download time in `RetrieveOneFolder()`), sidestepping any need to
      derive it from the local folder hierarchy later. Simpler and more
      robust (survives local folder reorganization, though Stage 3 doesn't
      exist yet so that's currently moot).
    - The IMAP flag bitmask constants (`FLAG_SEEN`/`FLAG_ANSWERED`/etc.)
      were previously private to `BmImap` (`src-bmDaemon`). Since
      `BmMailRef::QueueFlagChangeForServer()` (in `src-bmMailKit`, which
      `src-bmDaemon` links *against*, not the other way round) needs the
      same bit values to build the pending-outbound bitmask without a
      circular header dependency, they were promoted to free-standing
      `BM_IMAP_FLAG_*` enum constants in `BmImapAccount.h`; `BmImap.{h,cpp}`
      now uses those instead of its own private copy.
    - Reconciling already-downloaded mail's pulled flags needs to locate the
      actual local `BmMailRef` object for a given remote UID. Rather than
      depending on a folder's `BmMailRefList` job-based population (which
      may not have been triggered/loaded yet for a folder nobody has
      browsed), `BmImap.cpp` gained a small helper
      (`CollectLocalImapRefs()`) that scans the local folder's on-disk
      directory directly, reads each file's `BM_MAIL_ATTR_IMAP_UID`
      attribute, and resolves each match through
      `BmMailRef::CreateInstance()` (which transparently returns the live,
      already-cached ref if one exists, keyed by node_ref - no duplicate
      objects). Runs once per folder per check, only if that folder has at
      least one already-known UID to reconcile.
    - `ReconcilePulledFlags()`/`MapImapFlagsToStatus()` deliberately only
      reconcile among the four states IMAP flags can represent
      (New/Read/Replied/Draft); any other local-only status
      (Forwarded/Redirected/Sent/Pending/Error/...) is left untouched on
      purpose, since the server has no equivalent for those and blindly
      reconciling would silently revert e.g. a locally-forwarded mail back
      to "Read" on the next check.
    - `BmMailRef::MarkAs()`/new `SetFlagged()` both gained a
      `queueForServer` parameter (default `true`) specifically to avoid an
      echo loop: IMAP's own pull-side writes (in `RetrieveOneFolder()` for
      new mail, `ReconcilePulledFlags()` for known mail) call with
      `queueForServer=false` so they don't immediately re-queue the very
      change they just pulled as a redundant outbound push. All other
      callers (UI actions, filter rules) use the default (`true`).
    - `BmImapAccount::UidValidityForFolder()`'s existing UIDVALIDITY-changed
      handling (which already dropped the known-UID map on renumbering) now
      also drops any pending outbound flag-changes for that folder, since
      they'd refer to now-meaningless (possibly reused) UIDs otherwise.
  - One real runtime bug was hit and fixed: on the *second* mail-check after
    Stage 2 landed, every message (not just ones the user had actually
    marked) flipped to "Read" locally. Root cause: `RetrieveOneFolder()`
    downloaded message bodies via plain `UID FETCH <uid> body[]`. Per
    RFC 3501 §6.4.5, fetching `BODY[<section>]` without `.PEEK` implicitly
    sets `\Seen` on the message **server-side** as a side effect of the
    fetch itself - this predates Stage 1/2 entirely, but was invisible
    before Stage 2 since nothing ever re-checked a message's flags after
    its initial download. Stage 2's `ReconcilePulledFlags()` now correctly
    re-checks flags every cycle, and was faithfully mirroring this
    "download implicitly marks Seen" side effect into local status on the
    very next check. Fixed by switching to `UID FETCH <uid> body.peek[]`,
    which fetches the same content without the implicit `\Seen` side
    effect (the server still labels the response `BODY[]` either way, no
    parsing changes needed).
  - Also per user feedback after the first partial runtime test: removed
    the separate "Flagged [text]" column (icon-only column is sufficient,
    mirrors how attachment/priority icon columns already work without a
    mandatory text twin being shown by default), and replaced the
    `Priority_1` icon placeholder with a real dedicated star icon (see
    above).
  - Not implemented (out of scope for this pass, flagged as-is):
    - No keyboard shortcut for "Toggle flagged" (menu-item only, matching
      the pre-existing "Mark as" actions which are also menu-only).
    - Multi-level nested remote hierarchies were never exercised against a
      real server in this stage (the Dovecot test fixture is flat); the
      remote-folder-name-on-file approach should still work regardless of
      nesting depth, but hasn't been verified with an actual nested mailbox.

- **Stage 3 — move/delete sync: NOT STARTED.**
  Hook `BmMailMover` (local drag/move between folders) to issue
  `UID COPY`/`MOVE` (or `COPY` + `STORE \Deleted` + `EXPUNGE` if the server
  lacks `MOVE`) between the two folders' mapped remote mailboxes. Hook the
  local delete/trash path (`MoveToTrash()` in `BmStorageUtil.cpp`,
  `BmMailRefView`'s delete-key handling) to also do
  `STORE \Deleted` + `EXPUNGE` server-side for IMAP-origin mail. Needs an
  outbound-queue for the "acted upon while disconnected" case.

- **Stage 4 — outbound APPEND: NOT STARTED.**
  On successful send (`BmSmtp.cpp`, after `mail->MarkAs(BM_MAIL_STATUS_SENT)`)
  and optionally on save-as-draft, `APPEND` the message to the account's
  mapped Sent/Drafts remote folder. There is currently zero `APPEND` usage
  anywhere in the repo.

Not planned unless explicitly requested later: persistent/IDLE connections.
`BmNetJobModel`/`BmJobModel` is a one-shot-thread-per-check design (the job
*is* the connection's lifetime); supporting IDLE or concurrent per-folder
syncs would need a new persistent-connection manager, out of scope for
"basic IMAP features".

## Testing constraints / division of labor

The agent has no way to run or operate Beam itself (no Haiku GUI access, no
remote-control of the Haiku box beyond `ssh`/`rsync` for build purposes).
Build verification (`jam`) can be driven by the agent via ssh, but all
*runtime* testing (launching Beam, configuring an IMAP account, checking
mailboxes/messages, inspecting logs, etc.) has to be performed by the user
on the real Haiku machine. The working pattern is:

1. Agent implements a stage, builds it (via the rsync/ssh/jam command
   below), fixes any compile errors, and updates this file.
2. Agent writes explicit step-by-step manual test directives (what to
   configure, what to click/check, what output/log lines to look for) for
   the user to execute on the Haiku box against the Dovecot test server.
3. User runs those steps and reports back results (success, unexpected
   behavior, log excerpts, crashes, etc.).
4. Agent interprets results, fixes issues, and iterates.

### Stage 1 manual test directives (to run once picked up)

1. `cd testing/dovecot && docker compose up -d --build` on the Linux box
   (reachable from the Haiku box's network).
2. In Beam, create/edit an IMAP receive-account pointing at the Linux box's
   IP, port `1143`, no encryption, user `testuser`, password `testpass`.
3. Trigger a manual mail-check for that account.
4. Expected: local sub-folders named `Work` and `Archive` get created
   under the account's home-folder, and get auto-created under it (in
   addition to the home-folder itself receiving INBOX's 2 messages);
   `Work` should receive 1 message, `Archive` should receive 1 message.
5. Check Beam's log window / log file for the account (`BM_LogRecv`) for
   any `BM_network_error` / "Strange: server indicated..." / "Could not
   create/find local folder" messages — none of these are expected on a
   clean first run against the seeded Dovecot server.
6. Re-run the mail-check a second time: expected no new messages
   downloaded (all UIDs already known), no duplicate local folders
   created, no errors.
7. Report back: did the folders/messages appear as expected, any log
   warnings/errors, anything that looked wrong in the folder tree or
   message list.

### Stage 1 re-test directives (after the BmMailFilter.cpp folder-routing fix)

Context: first runtime test found `Work`/`Archive` messages landing in the
account's home folder (`INBOX`'s local mapping) instead of their own
subfolders — root cause fixed in `BmMailFilter::Execute()`, see above. Also
note: the first test round was accidentally run against the stock/official
Beam binary instead of the freshly built one — **make sure the binary being
launched is `Beam/generated/distro-haiku/Beam` from this checkout** (or
whatever it's installed/symlinked to) before testing again.

1. Rebuild is already done (this fix ships with the same `rsync`+`jam`
   command as always).
2. Because the `Work`/`Archive` messages were already downloaded once (their
   UIDs are marked as known, tied to the wrong local folder), simply
   re-running the mail-check will NOT re-fetch them — they'll be skipped as
   already-known. To get a clean re-test:
   - `cd testing/dovecot && docker compose down && docker compose up -d --build`
     (stateless container, this reseeds fresh UIDs on Dovecot's side), AND
   - either delete/recreate the IMAP receive-account in Beam (to drop its
     persisted UID-tracking state), or manually delete the wrongly-filed
     `Work item 1` / `Old archived mail` messages from the Inbox folder and
     make sure the account's per-folder UID tracking is cleared (recreating
     the account is the simplest reliable option).
3. Trigger a manual mail-check.
4. Expected this time: `Work item 1` ends up in the local `Work` folder,
   `Old archived mail` ends up in the local `Archive` folder, and only
   INBOX's own 2 messages remain in the home folder.
5. Report back: did the messages land in the correct folders this time, any
   `BM_LogRecv` warnings/errors.

### Stage 2 manual test directives (to run once picked up)

Uses the same Dovecot test server/account setup as Stage 1 - no new
infrastructure needed. Use an account/mailbox state where `INBOX`'s 2
seeded messages are already downloaded locally (a normal Stage-1 test run
gets you there).

1. In Beam's folder view, select one of the already-downloaded `INBOX`
   messages. Mark it "Read" via right-click → "Set status to" → "Read" (or
   just open it, if `MarkAsReadOnOpen`-style behavior applies), then
   right-click → "Toggle flagged".
2. Confirm locally: the message list should show a gold star icon in the
   new icon-only "Flagged" column, next to the existing status/attachment
   icon columns (right-click the column header area to show it if hidden).
3. Trigger a manual mail-check for the account.
4. Verify server-side that the flags actually got pushed - from the Linux
   box: `python3 -c "import imaplib; c=imaplib.IMAP4('localhost',1143); \
   c.login('testuser','testpass'); c.select('INBOX'); \
   print(c.fetch('1:2','(FLAGS)'))"` (adjust message sequence number to the
   one you marked) - expect to see `\Seen` and `\Flagged` in the returned
   flags for that message.
5. Check `IMAP.log` on `beix` for a `UID STORE ... FLAGS (...)` command
   during that check, and confirm no error/exception was thrown.
6. Now do the reverse: from the Linux box, set a flag on the *other* INBOX
   message directly via `imaplib` (e.g.
   `c.store('2', '+FLAGS', '\\Answered')`), then trigger another manual
   mail-check in Beam. Verify that message's local status becomes
   "Replied" without you touching it in the UI.
7. Re-run the mail-check once more immediately after step 6 with no further
   local or server-side changes: confirm `IMAP.log` shows no redundant
   `UID STORE` for either message this time (i.e. no echo-loop - pulled
   changes should not get pushed back).
8. Report back: did the flagged-column icon appear/toggle correctly, did
   the push (steps 3-5) and pull (step 6) work as expected, any log
   warnings/errors, and whether step 7 showed any unexpected `UID STORE`
   traffic (which would indicate the echo-suppression isn't working).

### Stage 2 re-test directives (after the body.peek[] / column / icon fixes)

Context: first partial runtime test confirmed flag-push works (verified via
a second IMAP client), but found every message flipping to "Read" on the
*second* check - root cause was the pre-existing implicit-`\Seen`-on-download
bug, fixed by switching to `body.peek[]` (see above). Also addressed:
removed the redundant "Flagged [text]" column, and replaced the
`Priority_1` icon placeholder with a real dedicated gold star icon.

1. Rebuild is already done (ships with the same `rsync`+`jam` command as
   always). Confirm you're launching the freshly-built binary.
2. Fresh test state recommended: `docker compose down && docker compose up
   -d --build` on the Dovecot container, and recreate the IMAP account in
   Beam (clears local UID-tracking so all 4 seeded messages get
   re-downloaded cleanly under the fixed code).
3. Trigger a manual mail-check (downloads all messages for the first time
   under the `body.peek[]` fix).
4. Mark one message "Read" and toggle "Flagged" on another (or the same)
   message locally; confirm the star icon appears in its own column (no
   text column alongside it anymore).
5. Trigger a second manual mail-check. Expected this time: only the
   message(s) you explicitly marked/flagged show "Read"/flagged status;
   everything else remains "New" (this is the specific regression being
   re-tested - previously *all* messages flipped to "Read" here).
6. Repeat steps 4-8 of the original Stage 2 test directive above (push/pull
   verification via `imaplib`, echo-loop check) to confirm those still work
   correctly with the `body.peek[]` change.
7. Report back: does the star icon look reasonable (it's a small
   programmatically-generated 16x16 icon, first attempt - happy to
   iterate on size/color/shape if it looks off), does the second-check
   regression stay fixed, any log warnings/errors.

## How to build & test

- **Build** (this sandbox has no Haiku toolchain — must build on the real
  Haiku box):
  exact sync/build/run/VNC commands are in `../CLAUDE.md` (host
  `beix.home.netnix.in`, user `user`, key `../beix`). Run from the parent of
  the local `Beam/` checkout — the rsync destination path is relative
  (`Beam/` → `Beam/`), and `--exclude=/generated/` protects the remote build
  output.
- **Test IMAP server**: `cd testing/dovecot && docker compose up -d --build`,
  point Beam's IMAP account at the Linux box's IP, port `1143`, no
  encryption, `testuser`/`testpass`. Teardown: `docker compose down`.
- No IMAP unit tests exist in `src-tests` — validation is manual, end to end
  against the Dovecot test server plus a real Haiku build.

## Architecture notes worth remembering (don't re-derive)

- Local mail status is a single BFS attribute (`BM_MAIL_ATTR_STATUS`), one
  mutually-exclusive string value (`Read`/`Replied`/`Draft`/...), not a
  flags bitmask. As of Stage 2, `\Flagged` is tracked as a separate boolean
  attribute (`BM_MAIL_ATTR_FLAGGED`) rather than folded into this value.
- Local move (`BmMailMover`) and delete (`MoveToTrash` → Tracker's
  `B_DELETE_PROPERTY`) are pure filesystem operations today with zero
  network hooks. Matters for Stage 3.
- `BmImapAccount`/`BmRecvAccount`/`BmPopAccount`: POP and IMAP share almost
  all fields via `BmRecvAccount`; `BmImapAccount` only overrides
  port/auth-type plus (as of Stage 1) the new per-folder UID/UIDVALIDITY
  maps and folder-mapping methods, and (as of Stage 2) the per-folder
  pending-outbound-flags map.
- Everything in `src-bmDaemon` links against `bmMailKit.so` already (via
  `BmMail`, `BmImapAccount`, `BmFilter`, etc.), so using
  `TheMailFolderList`/`TheRecvAccountList` from `BmImap.cpp` is fine
  architecturally — already relied upon.

## Repo state

- Uncommitted, on purpose: `src-bmDaemon/BmImap.{h,cpp}`,
  `src-bmMailKit/BmImapAccount.{h,cpp}`, `src-bmMailKit/BmMailFilter.cpp`
  (Stage 1 changes), `src-bmMailKit/BmMail.{h,cpp}`,
  `src-bmMailKit/BmMailRef.{h,cpp}`, `src-beam/BmMailRefView.cpp`,
  `src-beam/BmMsgTypes.h`, `src-beam/BeamApp.cpp`,
  `src-beam/BmMailViewWin.cpp`, `src-beam/BmMainWindow.cpp`,
  `resources/BmIcons.rdef` (Stage 2 changes, `BmImapAccount.{h,cpp}` and
  `BmImap.{h,cpp}` further extended on top of their Stage 1 changes), plus
  untracked `testing/` (Stage 0). Per standing instructions, nothing gets
  committed or pushed without an explicit request to do so.
