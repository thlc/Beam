# Beamap (Beam as a native IMAP client): working notes

The application is named Beamap (binary, signature `application/x-vnd.beamap`,
settings `~/config/settings/Beamap`, logs `/var/log/beamap`). Source names
(`Beam*`, `Bm*`) and on-disk formats (state headers, attributes) keep Beam.
On first start, `BmRoster::ImportBeamSettings` copies `~/config/settings/Beam`
(with attributes) when `Beamap` does not exist yet.

Beam is an IMAP + SMTP client. The BeOS Mail Kit dependency and POP3
(including SMTP-after-POP) were removed. Each IMAP account is mirrored
locally, one BFS file per message with `MAIL:*` attributes, so Tracker
queries and the Deskbar replicant keep working. A persistent session per
account keeps the mirror in sync and pushes local actions immediately.

Branch `imap-native`, one commit per stage (see `git log`).

## Architecture

```
GUI (src-beam) ── BmImapBridge (src-bmMailKit, abstract, TheImapBridge)
                        │ queue ops / SyncNow / mailbox list
                        ▼
BmImapSessionManager (src-bmDaemon/imap) ── one thread per account
   ├─ imap::Session      portable: op replay, sync, IDLE, reconnect
   │    ├─ imap::Connection   portable: commands, literals, capabilities, auth
   │    │    └─ imap::Parser  portable: streaming response parser
   │    ├─ imap::StateFile    ~/config/settings/Beamap/IMAP/<account>.state
   │    └─ imap::OpQueue      ~/config/settings/Beamap/IMAP/<account>.ops
   ├─ BmImapLocalStore   Haiku: mirror under <mailbox>/<account>/
   └─ BmImapClient       Haiku: BmNetEndpoint transport, TLS policy, login
```

- **Portable engine** (`src-bmDaemon/imap/Imap*.{h,cpp}`, namespace `imap`):
  std C++14 only, no Haiku API. It is tested on Linux and Haiku by
  `src-tests/imap` (unit tests plus live tests against Dovecot).
- **Message identity** is `(mailbox wire name, uid)`, stored in the
  attributes `MAIL:beam/imap-folder` and `MAIL:beam/imap-uid`
  (`"<uidvalidity>:<uid>"`) plus `MAIL:account`. It is not derived from the
  directory, so a mail moved locally keeps its identity until the server
  confirms the move (COPYUID → retag).
- **Local ids** are node refs `"device:node"`, stable across moves.
  `BmImapLocalStore::FindRef` rescans the account tree when a cached
  entry_ref is stale.
- **Mailbox mirror directories** carry `MAIL:beam/imap-account` and
  `MAIL:beam/imap-mailbox` (wire name). The account root carries only the
  account attribute. Path = `<account>/` + UTF-8 mailbox components; INBOX
  maps to `<account>/INBOX`.
- **Sync** (`Session::SyncMailbox`) uses the QRESYNC fast path (SELECT with
  QRESYNC: VANISHED + changed FETCH, then `UID FETCH uidnext:*`), or else a
  full `UID FETCH 1:* (UID FLAGS RFC822.SIZE)` diff.
  - New messages are fetched in batches with `BODY.PEEK[]`.
  - `\Deleted` messages are treated as gone.
  - A UIDVALIDITY change moves the old copies to the local folder
    `IMAP quarantine/<mirror path> (<old uidvalidity>)` (IMAP attributes
    stripped) and refetches the mailbox. The new UIDVALIDITY is saved
    right away, so an interrupted refetch does not quarantine fresh copies.
  - A pending local FLAGS op wins over server flags until it is pushed.
  - A mailbox whose sync keeps breaking the connection (3 times) is skipped
    until the next Check.
- **Ops** (FLAGS, MOVE, EXPUNGE[keep-local], APPEND, CREATE, DELETE,
  RENAME, (UN)SUBSCRIBE) are persisted on every enqueue and replayed in
  FIFO order before each sync.
  - Failures with NO/BAD drop the op, which is logged. The next sync
    repairs local state.
  - Other failures keep the op (FIFO order kept) and count an attempt; it
    is dropped after 5 attempts.
  - FLAGS/MOVE/EXPUNGE ops carry the UIDVALIDITY of their uids and are
    skipped if the mailbox was reset meanwhile.
  - After a MOVE, queued ops naming the old (mailbox, uid) are rewritten to
    the new one (`OpQueue::Redirect`), so a mail moved twice offline ends
    where the user put it last. Every local move in an account queues a
    MOVE, even into the mailbox the mail's identity names.
  - APPEND may carry a follow-up EXPUNGE (`then*`: cross-account move,
    re-saved draft), queued only once the APPEND succeeded. Once uploaded,
    an APPEND is never repeated, even if the uid lookup fails.
  - Without UIDPLUS, `UidExpunge` unflags other clients' `\Deleted`
    messages around the plain EXPUNGE, and restores them on failure.
- **Run loop**: connect → ops → full sync (at start, on Check, on list
  change, every `CheckInterval` minutes or 15 min) → IDLE on INBOX.
  - IDLE is re-issued every 25 min.
  - `Wake()` from the GUI interrupts IDLE within 250 ms.
  - Without IDLE, INBOX is polled every 60 s.
  - Reconnects back off from 5 s up to 300 s.
  - `Stop()` aborts network reads and the TLS handshake within 250 ms
    (abort flag down to the transport and `BmNetEndpoint`). Session threads
    are joined outside the manager lock.
  - An `AuthError` waits for the user (Wake after the prefs are saved).
- **Flags ↔ status**: `BmImapFlagsForStatus` / `BmStatusForImapFlags` in
  `BmImapBridge.cpp`.
  - `\Seen`, `\Answered` and `\Draft` map onto the single-valued
    `MAIL:status`; `\Flagged` maps onto `MAIL:beam/flagged`.
  - `LocalStore::Canonical()` avoids flip-flopping on combinations Beam
    cannot represent.

## GUI hooks

| Action | Where | Server op |
|---|---|---|
| status / flag change | `BmMailRef::QueueFlagChangeForServer` | FLAGS (+/-FLAGS.SILENT) |
| move (drag & drop, Move to) | `BmMailMover::StartJob` → `BmImapMailMoved` | MOVE (same account), APPEND+EXPUNGE (other account / local→IMAP), EXPUNGE (IMAP→local) |
| delete | `BeamApp.cpp TrashMails` | move to account Trash (special-use or common name); in Trash: EXPUNGE, file to Haiku Trash |
| folder new/rename/delete | `BmMailFolderView::MessageReceived` → `BmImapFolder*` | CREATE / RENAME / DELETE (children first); INBOX and account root protected |
| subscriptions | `BmImapFoldersWin` (folder context menu "IMAP folders…") | SUBSCRIBE / UNSUBSCRIBE (unsubscribe drops the mirror) |
| save draft | `BmMailEditWin::SaveMail` | APPEND to Drafts; re-save EXPUNGE(keep-local) old copy |
| send | `BmMailEditWin::SendMail` (draft copy), `BmSmtp::StateSendMails` → `BmImapFileSentMail` | EXPUNGE draft copy, move file to Sent mirror, APPEND \Seen |
| Check button / interval | `BmRecvAccountList::CheckMailFor` → `SyncNow` | full sync |
| prefs save | `BmPrefsRecvMailView::SaveData` → `AccountsChanged` | restart changed sessions; renamed accounts migrate mirror + state |
| spam (Spam button / filter) | `BmMailFilter::Execute` → `BmImapSpamToJunk` | IMAP mails go to the account's Junk mirror instead of local `spam`, MOVE |

Server folders: `BmImapSessionManager::SpecialMailbox(account, use)` returns
the account's own choice (`BmImapAccount::ServerFolder`, prefs "Server
folders": Trash, Drafts, Sent, Spam) if that mailbox is still listed, else
`AutoSpecialMailbox`: the SPECIAL-USE flag, then common names, full name
first, then last hierarchy component (`INBOX.Trash`). Changing them does not
restart the session.

New-mail counts: `BmMailFolderList::UpdateCountExclusions` marks the local
`spam` folder and each IMAP account's Trash and Junk mirrors
(`BmMailFolder::SetExcludedFromCounts`): their new mails are not shown,
not bold, not added to parents. Run after the sessions start, on every
connected/idle status and on prefs save. The Deskbar item gets the same
folders with the `BM_DESKBAR_GET_MBOX` reply ("excluded") and re-asks every
30 s.

The session status is shown in the main window title (`BM_IMAP_STATUS`
messages). Logs are written to `/var/log/beamap/IMAP_<account>.log`. Protocol
traffic is logged at Recv log level 2, with credentials hidden.

## Security

- Encryption `<auto>` uses STARTTLS when offered and refuses to connect
  otherwise. Plaintext only happens when `<none>` is chosen explicitly.
  "Check and suggest" sets `<none>` for servers without TLS.
- The TLS add-on (`BmOpenSslNetEndpoint`) sends SNI, honours `SSL_pending`
  in `IsDataPending`, and no longer has the certificate use-after-free.
- LOGIN arguments are quoted or sent as literals; LOGINDISABLED is
  honoured. SASL: CRAM-MD5 > PLAIN > LOGIN.

## Testing

- Dovecot fixture: `testing/dovecot` (special-use, nested, UTF-7,
  unsubscribed folder, second user, `SEED_BULK`). Server-side checks:
  `testing/imapctl.py`. SMTP sink: `testing/smtp-sink.py`.
- Engine tests: `make -C src-tests/imap check` on Linux (ASan/UBSan). Set
  `IMAP_TEST_HOST=localhost` for the live tests. On Haiku:
  `make CXXFLAGS="-std=gnu++14 -O1 -Wall -Werror -Wno-unused-result" LDLIBS=-lnetwork`.
- End to end: build on beix, drive the GUI through VNC (see `../CLAUDE.md`).

## Known limitations / not done

- Not tested against real providers (Gmail, Fastmail, Microsoft 365,
  Cyrus, servers without UIDPLUS/MOVE/CONDSTORE). Only Dovecot.
- No read-only account mode.

- No OAuth2 (XOAUTH2/OAUTHBEARER), so Gmail and Microsoft 365 need app
  passwords.
- IDLE watches INBOX only. Other mailboxes are synced periodically and on
  Check (no NOTIFY, no multiple connections).
- Inbound filters are not applied to IMAP mail (server-side Sieve is the
  modern equivalent). Beam's spam filter does not move mail to Junk.
- Tracker-side renames/moves inside an account tree are not mirrored to
  the server. Use Beam's folder actions.
- Some servers (Gmail) store sent mail themselves, so Sent copies are
  duplicated there (no per-account switch yet).
- Body search runs over the local mirror only (no server SEARCH UI).
