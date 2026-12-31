# Contribute to SolidVNC server

Thank you for your interest.

**We cannot accept outside code yet.** SolidVNC has two licenses, thus each
contributor must first sign an agreement. The [draft](CLA.md) needs a legal
review. Until then, you can help with bug reports and test results.

## Rules for the code

1. Do not copy code from a program with a GPL, AGPL or proprietary license.
   Examples are TigerVNC, TightVNC, UltraVNC and RustDesk. You can test
   against these programs.
2. Put a comment with a summary and the parameters before each function.
3. Put behavior that classes share in a base class or a mixin.
4. Add a test for each change. For a new encoding, also add an encoder to
   `tests/support` and an entry to the benchmark.
5. Write the documentation in Simplified Technical English.

[docs/building.md](docs/building.md) and [docs/testing.md](docs/testing.md)
tell you how to build and test.

## Security problems

Do not write the details of a security problem in a public issue. Open an
issue that tells only that you found a problem. We will then give you a
private way to send the details.
