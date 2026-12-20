# Security Policy

PicoKernel is a security-focused embedded OS, and we take vulnerability reports seriously.

## Supported Versions

PicoKernel is pre-1.0. Security fixes are made on the latest release and on `main`.

## Reporting a Vulnerability

Please do not open a public issue for security problems. Report them privately by email to **picokernel@modprobe.dev** with:

- A description of the issue and its impact
- The affected version or commit, and the board
- Steps to reproduce, or a proof of concept if you have one

We aim to acknowledge reports within 7 days and to agree a coordinated disclosure date with you. Please allow up to 90 days for a fix before public disclosure.

## Scope

In scope: the kernel, drivers, modules and interfaces in this repository, the build and release pipeline, and release artifact signing.

Known limitations (not vulnerabilities): the serial console is currently unauthenticated and assumes physical access to the device.

## Verifying Releases

Release assets are published with a `SHA256SUMS` file, and each asset (including `SHA256SUMS`) has a detached, armored GPG signature (`.asc`).
