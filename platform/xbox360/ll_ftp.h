// LAIKA Launch - an FTP server (port 21, user xbox, password xbox unless set otherwise), as
// Aurora's: "/" lists the drives (Hdd1, Usb0, Usb1, Usb2, Dvd, Game) and
// "/Hdd1/Games" is Hdd1:\Games. Passive and active transfers, resuming
// (REST), appending (APPE), renaming, folders; up to four clients at once.
#ifndef LL_FTP_H
#define LL_FTP_H

// Starts the server on its own thread once the network is up.
void FtpStart(void);
// Its settings (Ajustes > Consola > Red): on or off, the user and password asked, the port; a new port or turning it
// off closes the listening socket (clients already in finish), a new one listens.
void FtpConfigure(int on, const char *user, const char *pass, int port);
// The port it listens on now (0: not listening).
int FtpPort(void);
// "192.168.1.20" while it listens, "" before (or without a network).
const char *FtpAddress(void);
// Clients connected now.
int FtpClients(void);

#endif
