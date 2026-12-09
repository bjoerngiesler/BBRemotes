// Sockets on the PC builds: the BSD socket API on macOS and Linux, Winsock on Windows, behind a few helpers for the
// calls that differ (closing, non-blocking, errors, start-up). Sockets are kept in an int, as on POSIX: Winsock
// handles are small numbers in practice, and INVALID_SOCKET becomes -1.
#pragma once

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <cstdio>
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <arpa/inet.h>
#  include <unistd.h>
#  include <fcntl.h>
#  include <errno.h>
#  include <string.h>
#endif

namespace hostnet {

//! Call before the first socket (Windows: WSAStartup, once; elsewhere nothing). Returns false if sockets are unusable.
inline bool init() {
#if defined(_WIN32)
    static bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    return ok;
#else
    return true;
#endif
}

inline int socket(int domain, int type, int proto) {
    if(!init()) return -1;
#if defined(_WIN32)
    SOCKET s = ::socket(domain, type, proto);
    return s == INVALID_SOCKET ? -1 : int(s);
#else
    return ::socket(domain, type, proto);
#endif
}

inline int accept(int listenSock) {
#if defined(_WIN32)
    SOCKET s = ::accept(SOCKET(listenSock), nullptr, nullptr);
    return s == INVALID_SOCKET ? -1 : int(s);
#else
    return ::accept(listenSock, nullptr, nullptr);
#endif
}

inline void close(int sock) {
    if(sock < 0) return;
#if defined(_WIN32)
    ::closesocket(SOCKET(sock));
#else
    ::close(sock);
#endif
}

inline void setNonBlocking(int sock) {
#if defined(_WIN32)
    u_long on = 1;
    ::ioctlsocket(SOCKET(sock), FIONBIO, &on);
#else
    int flags = ::fcntl(sock, F_GETFL, 0);
    ::fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
}

//! setsockopt for an int option (Winsock wants a char pointer and, e.g. for IP_MULTICAST_TTL, a DWORD where POSIX
//! systems take a byte -- an int works for both on all three)
inline int setIntOption(int sock, int level, int name, int value) {
    return ::setsockopt(sock, level, name, (const char*)&value, sizeof(value));
}

inline int setOption(int sock, int level, int name, const void* value, int size) {
    return ::setsockopt(sock, level, name, (const char*)value, size);
}

//! The last call failed only because nothing was waiting, or the send buffer was full
inline bool wouldBlock() {
#if defined(_WIN32)
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

//! The last recvfrom failed for one bad datagram, not for the socket: Windows reports an ICMP "port unreachable"
//! for an earlier send as WSAECONNRESET, and a datagram longer than the buffer as WSAEMSGSIZE. Read on.
inline bool transientReceiveError() {
#if defined(_WIN32)
    int e = WSAGetLastError();
    return e == WSAECONNRESET || e == WSAEMSGSIZE;
#else
    return false;
#endif
}

//! Text for the last socket error, for messages
inline const char* lastError() {
#if defined(_WIN32)
    static char buf[32];
    snprintf(buf, sizeof(buf), "Winsock error %d", WSAGetLastError());
    return buf;
#else
    return strerror(errno);
#endif
}

//! Code of the last socket error (errno, or WSAGetLastError() on Windows), to tell repeats of the same error apart
inline int lastErrorCode() {
#if defined(_WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

//! What a failed sendto with this error code usually means, in plain words; nullptr if there is nothing to add
inline const char* sendErrorHint(int code) {
#if defined(_WIN32)
    if(code == WSAEHOSTUNREACH || code == WSAENETUNREACH || code == WSAEADDRNOTAVAIL)
        return "there is no route to that address from here: the destination is not in a network this computer is on";
    if(code == WSAENOBUFS || code == WSAEWOULDBLOCK)
        return "packets are piling up faster than the network sends them";
#else
    if(code == EHOSTUNREACH || code == ENETUNREACH || code == EADDRNOTAVAIL)
        return "there is no route to that address from here: the destination is not in a network this computer is on";
    if(code == ENOBUFS || code == EAGAIN || code == EWOULDBLOCK)
        return "packets are piling up faster than the network sends them";
#endif
    return nullptr;
}

} // namespace hostnet
