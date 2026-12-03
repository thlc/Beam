# ![icon](icon.png) Beamap
_A fork of Beam (BEware, Another Mailer) with native IMAP_

On first start, Beamap copies the settings of an existing Beam installation
(`~/config/settings/Beam` → `~/config/settings/Beamap`); Beam's own files are
not changed.

Beamap fork by Thomas Lecomte, with the help of Claude Opus:
<https://github.com/thlc/Beamap>. Beam itself is (c) Oliver Tappe and the Beam
contributors (upstream: <https://github.com/HaikuArchives/Beam>).

### Main features

- Multiple mail accounts (IMAP & SMTP), with support for default-accounts and automatic selection of appropriate account when replying, etc.
- Fully MIME compliant (Beam passes the MIME-Torture-Test)
- Performance adequate for large mail folders (>10,000 messages)
- Native IMAP support:
  - every subscribed mailbox is mirrored locally as regular Haiku mail files (Tracker queries keep working)
  - a persistent connection pushes new mail immediately (IDLE) and syncs efficiently (CONDSTORE/QRESYNC)
  - read/replied/flagged state, moving and deleting mails (via the server's Trash) are synchronized both ways
  - folders can be created, renamed, deleted and (un)subscribed; non-ASCII folder names are supported
  - drafts and sent mails are stored on the server (Drafts/Sent special-use folders)
  - the server folders used for Trash, Drafts, Sent and Spam can be chosen per account; new mails in Trash and Spam are not counted
  - offline changes are queued and replayed on reconnect
  - TLS (STARTTLS or implicit), CRAM-MD5, PLAIN and LOGIN authentication
- HTML mails rendered with the system's WebKit engine (optional): JavaScript never runs, embedded images are shown, remote content stays blocked until allowed per mail, sender or domain
- Passwords kept in the Haiku keystore
- SMTP-authentication (PLAIN, LOGIN, CRAM-MD5, DIGEST-MD5)
- Full header-control, mail-headers can be edited directly before sending
- Identities, separating the user info (name, mail address, signature) from the network info (server address, login & password)
- Multiple signatures that can be dynamic by using scripts
- Filter capabilities (using SIEVE and a SPAM-filter)
- Customized filter chains to help with sorting emails
- Customizable shortcuts
- Customizable icon set

![screenshot](screenshot.png)

Beam was originally developed by Oliver Tappe and is distributed under the GPL (see GnuGeneralPublicLicense.txt).   
If you have questions, suggestions, complaints or a nice set of icons, file a ticket at the [issue tracker](https://github.com/thlc/Beamap/issues) or submit a pull-request.

### Frequently asked questions

1. **Can't send mail because of a missing 'sending account'?**   
Make sure you have selected an _SMTP account_ in your Identity preferences.

2. **What are identities?**   
An identity represents the information about a personality that you'd like to use. Identities separate the personal information (name, mail-address, signature) from the network information (server, username, password).   
You can for instance set up one identity representing your private personality and another one representing your work personality while both are actually using the same mail-account.   
Beamap will use the appropriate identity (and thus its mail-address and signature) automatically.

3. **Why identities?**   
Only with identities it is possible to create different user personalities for one mail-account. This is of particular interest if you own a domain and have a catch-all rule in place. With identities you can consistently use any (faked) mail-address without ever exposing your other addresses to the respective communication partners.

4. **How do I set up identities?**   
Whenever you create a receiving mail-account, one identity will automatically be created with it (the identity shares its name with the account). After you have set up the account, please select the new identity and (optionally) enter your name, mail-address and select a signature, that's all.   
You can always create additional identities, you just have to select the mail-accounts that shall be used by the new identity (Beamap will tell you to do so, if you haven't).

5. **Is the IMAP support safe to use on my real mailbox?**   
It is new code. Back up the server mailbox before the first use, for instance with `imapsync` to another account or `doveadm backup` on a Dovecot server you run. Keep in mind:
   - deleting a folder in Beamap deletes it, its sub-folders and their messages on the server, permanently;
   - deleting a mail inside the Trash folder expunges it from the server;
   - if the server resets a mailbox (its UIDVALIDITY changes), the old local copies are kept in the local folder `IMAP quarantine` rather than deleted.

6. **What's the difference between forwarding and redirecting a mail?**   
Forwarding a mail means to hand the content of a mail that you have received to another person. This is useful if you want to pass ("forward") a mail you received on to someone else, with your own comments.   
Redirecting a mail means to bend the communication channel away from you to another person. Let's say you have received a support query, but you are the wrong person to ask. You know the person who can answer the query, so you redirect the mail to him/her. This way, the receiver of the redirect will get all the info he/she needs to answer the original author of the mail (a reply will go to the original author, not to you!).

### Software required by / used within Beamap

- The Layout Library (liblayout.so), by Marco Nelissen. Beamap requires this to run!
- PCRE, Perl-Compatible-Regular-Expression library, by Philip Hazel. Beamap requires this to run!
- Parts from SantasGiftBag, by Brian Tietz, hacked up a bit for use in Beam.
- Regexx, a C++-Regular-Expression library, by Gustavo Niemeyer, ported to BString and hacked up a bit for use in Beam.
- Libiconv, a library that does conversion between different characterset-encodings, by Bruno Haible.
- OSBF from crm114, a bayes-like filter that's good for SPAM-filtering, by Fidelis Assis and Bill Yerazunis.
- openssl (if available), by the OpenSSL-team, is used to provide transport layer security for all network traffic.
- haikuwebkit (WebKitLegacy, if available) renders HTML mails in the optional HtmlView add-on.

### Build instructions

The original Beam is available in HaikuDepot ([HaikuPorts](https://github.com/haikuports/haikuports/wiki) recipe); Beamap is not packaged there yet. `scripts/make-hpkg.sh` builds a Beamap package. To build Beamap manually, make sure you have all needed dependencies. You install them with pkgman:

```
pkgman install devel:libiconv devel:liblayout devel:libpcre devel:libssl haikuwebkit_devel
```

Beamap is built as C++14 (gcc 13 or later).

After that it's a simple `jam -qj1` from the top directory of the cloned GitHub repo (`-j1` forces building with just 1 thread, because there may be issues with more).
The resulting binary and add-ons etc. are found in the subfolder `generated/distro-haiku`.