# RC6 Debian Riecoin changes

Windows and Ubuntu components in the complete RC6 bundle are byte-identical to the prior delivered components. RC3,RC4 and RC5 archives are not modified.

The Debian Riecoin GPU-only component changes:

- Extended exact canonical P114 basis adaptation to requested P107–P114, with a checked two-factor quotient for P107 and complete independent GPU inverse/root verification. Out-of-range exact fallback remains.
- Added GMP-reference canonical bridge tests.
- Rebuilt from public sources in Debian12; linked Boost.JSON statically to remove its distro-version-specific shared dependency.
- Added Debian12/13 modular runtime/build/reinstall diagnostics; driver/toolkit installation is never silently performed.
- Replaced the handwritten curses draft with Rich Live/Layout/Table/Panel full-screen rendering, resize handling, safe-stop input and terminal restoration.
- Clear Speed, rolling60s average with actual observed duration, accurately labeled PRP GPU-time average, r, shares and pool/network/device information.
- Preserved session-level pool counter ownership and honest partial5min/1h/24h windows.
- Corrected process ownership under chroot using executable digest+process birth, with fail-closed legacy handling.
- Added cooperative cleanup on controller exit; default maximum stage duration3600s avoids unnecessary short scheduled restarts.
- Added preparation locking, recovery of verified interrupted files, preservation of incomplete files and free-space checks.
- Added CLI regression tests and rewrote this component's user/build/developer/troubleshooting documentation.
- Kept JSON mining events on stdout and human diagnostics on stderr; added a regression test.
- Included a machine-generated RC5-to-RC6 text patch plus file/binary change hashes; top-level integrity manifest identifies the exact packaged source.

This is a scoped RC5→RC6 change log, not the promised exhaustive historical Golden→all-releases action archive. That broader project archive remains a separate outstanding item.
