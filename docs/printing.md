# Printing

This page tells how a program of this computer prints on the printer of the
connected user.

## How to print

1. Connect with the SolidVNC client, and select a printer there.
2. Print from a program of this computer. Select the printer with the name of
   your printer and the text `(SolidVNC)`.

The printer is there only while a user with a printer is connected. If more
than one user has a printer, the newest user gets the documents. The other
users do not see them.

With [own desktops](own-desktops.md), each user has a different printer, and the
documents go only to this user.

The user must have the permission `print`. Refer to
[Access to the server](access.md). The connection must have encryption.

## Systems

| System of the server | Condition |
| --- | --- |
| Linux and macOS, service mode | CUPS must operate |
| Linux and macOS, user mode | You must also have the right to add a printer. On Linux, this is usually the group `lpadmin`. |
| Windows 10, Windows Server 2022 and later, service mode | None |
| Windows 10, Windows Server 2022 and later, user mode | The server must have the rights of an administrator |
| Older versions of Windows | The server cannot print |

If the print system refuses the printer, the session continues without it. The
activity log and the window show the problem.

## How it operates

The server makes a virtual printer. This is an IPP printer (RFC 8011). CUPS and
Windows have a driver for all such printers. The print system asks it for its
properties. They are those of the printer at the client: the name, the paper,
the colors, the two sides and the resolution.

1. The print system converts the document. If the client can print PDF, the
   document is a PDF file. If not, it has a picture of each page (PWG raster).
2. The virtual printer writes the document to a directory for temporary files.
3. The server compresses the pictures with zstd and sends the document.
4. The server removes the document from the disk, also after a failure.
5. The print system gets the result. A document that did not arrive is a failed
   print job.

The client makes the copies, and not the server.

## Security

- The virtual printer uses an address (127.0.0.1) and a port that only programs
  of this computer can reach. It refuses requests from web pages.
- All users of this computer can print on it, as on other printers. If each user
  has an own desktop, CUPS shows each printer only to its user. CUPS does not ask
  for a password, thus a program of a different user can use a wrong name and
  send a document to the printer. It cannot read the documents.
- The print system does not share the printer with the network.
- Only the account of the server can read the documents on the disk. CUPS can
  keep its own copy for some time. Refer to `PreserveJobFiles` in its
  configuration.
- The activity log has the title of each document and the name of the user who
  got it.

## Tests

The test `tests/rigs/printing.sh` prints with CUPS on Linux, as a PDF file and
as pictures. It examines the pages at the client. The test
`tests/rigs/own_desktops.sh` prints for two users with own desktops at the same
time. The test `service-macos.sh`
does the same with the service on macOS, and `tests/windows/service.ps1` on
Windows 11, Windows Server 2022 and Windows Server 2025. We did not test Windows
10.