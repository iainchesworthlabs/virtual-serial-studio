---
# The Downloads page. The table, the version and the date come from the newest release (tools/docs/release/, written by
# tools/docs/refresh_release.py), through the releases: markers of tools/docs/site_release_hook.py. Nothing here is typed by hand
# that the release changes. How the release data works is in docs/ci.md, "Release data and the update feed".
template: marketing.html
layout: prose
title: Downloads
title_tag: "Downloads: Virtual Serial Studio"
description: "Download Virtual Serial Studio for Windows, macOS and Linux. Every file has a signature, and a checksum file lists them all, so you can check what you got."
---

# Downloads

Pick the file for your system below. Every file comes from the project's releases on GitHub, and each link goes straight to the file. Every file has a signature, and a checksum file lists them all, so you can [check what you downloaded](#verify).

The newest release is version <!-- releases:version -->, published on <!-- releases:date -->. It is a <!-- releases:kind -->.
Use a beta, a release candidate or another pre-release to try Studio and to find faults. Do not rely on one for work that matters.
[Every file of <!-- releases:tag -->, and earlier releases, on GitHub](<!-- releases:url -->).

<!-- releases:downloads -->

The official plugins are not on this page. They are in the Pro release, and [Plugins](products/plugins.md#official-plugins) says how to get them.

## What your system needs

Virtual Serial Studio runs on Windows, Linux and macOS.

- **Windows:** x86-64 only. There is no Arm build. The installer, the programs and the virtual COM port driver are test-signed, so Windows warns you before it opens the installer. Windows accepts the driver only on a computer that trusts the test certificate. On any other computer the installer installs Studio but not the driver, and Studio cannot make `COM` ports for other programs. Read [what the test signature means](user-guide/windows.md#the-signature-on-the-windows-files) before you install.
- **macOS:** Apple silicon only. The files are not signed or notarised, so macOS asks you to confirm before it opens Studio.
- **Linux:** x86-64, with glibc 2.38 or newer and the C++ library from GCC 13.2 or newer. This is Ubuntu 24.04, Debian 13, or later. On an older system the packages do not install and the archive does not start.

The guide has the steps for [getting started](user-guide/getting-started.md) and [what this build cannot do](user-guide/limits.md).

## How to verify a download { #verify }

Each file has a signature beside it. The signature has the same name with `.asc` added. `SHA512SUMS` lists a checksum for every file. It is signed as
well. Each package also has a GitHub build-provenance attestation, and each release has a software bill of materials.

The key is not on a keyserver. A key that arrives with a download proves nothing by itself.

1. **Get the release key.** Download [the public key](signing-key.asc) from this site.
2. Import the key into GnuPG.
3. Compare its fingerprint with the one below and with the one in [`SECURITY.md`](https://github.com/iainchesworthlabs/virtual-serial-studio/blob/develop/SECURITY.md)
   on GitHub.
4. **Check the signature.** Put the file and its `.asc` file in one folder.
5. Ask GnuPG to check the file against its signature.
6. **Or check the checksums.** Check `SHA512SUMS` with its signature.
7. Check your file against `SHA512SUMS`.

```sh
gpg --import signing-key.asc
gpg --fingerprint FD13CB8CAC8316648CD974D08149254C41894DBE
gpg --verify FILE.asc FILE

gpg --verify SHA512SUMS.asc SHA512SUMS
sha512sum --check --ignore-missing SHA512SUMS
gh attestation verify FILE --repo iainchesworthlabs/virtual-serial-studio
```

Put the name of the file you downloaded in place of `FILE`. The release key is `Iain Chesworth Labs Releases`. It is an Ed25519 key, and it
expires on 21 October 2028. Its fingerprint is `FD13 CB8C AC83 1664 8CD9 74D0 8149 254C 4189 4DBE`. If the fingerprint is different, the
key did not sign a release of this project.
