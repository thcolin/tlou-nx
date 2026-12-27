// SPDX-License-Identifier: GPL-2.0-or-later
// Le moteur de PS4Recomp donne au jeu les codes d'erreur de l'hôte tels quels : ils doivent être ceux de BSD, comme sur
// Mac et sur PS4. newlib a les siens au-delà de 34, et pour EAGAIN et EDEADLK.
#pragma once
#include_next <errno.h>
#ifdef __cplusplus
extern "C" {
#endif
int *portage_errno(void);   // le errno de newlib, traduit à la première lecture
int portage_erreur(int newlib);
#ifdef __cplusplus
}
#endif
#undef errno
#define errno (*portage_errno())
#define PORTAGE_ERREURS(X) \
    X(45, 11) X(11, 35) X(119, 36) X(120, 37) X(108, 38) X(121, 39) X(122, 40) X(107, 41) \
    X(109, 42) X(123, 43) X(95, 45) X(106, 47) X(112, 48) X(125, 49) X(115, 50) X(114, 51) \
    X(126, 52) X(113, 53) X(104, 54) X(105, 55) X(127, 56) X(128, 57) X(116, 60) X(111, 61) \
    X(92, 62) X(91, 63) X(117, 64) X(118, 65) X(90, 66) X(132, 69) X(133, 70) X(46, 77) \
    X(88, 78) X(36, 82) X(35, 83) X(139, 84) X(140, 85) X(138, 86) X(77, 89) X(71, 92)
#undef EDEADLK
#define EDEADLK 11
#undef EAGAIN
#define EAGAIN 35
#undef EINPROGRESS
#define EINPROGRESS 36
#undef EALREADY
#define EALREADY 37
#undef ENOTSOCK
#define ENOTSOCK 38
#undef EDESTADDRREQ
#define EDESTADDRREQ 39
#undef EMSGSIZE
#define EMSGSIZE 40
#undef EPROTOTYPE
#define EPROTOTYPE 41
#undef ENOPROTOOPT
#define ENOPROTOOPT 42
#undef EPROTONOSUPPORT
#define EPROTONOSUPPORT 43
#undef EOPNOTSUPP
#define EOPNOTSUPP 45
#undef EAFNOSUPPORT
#define EAFNOSUPPORT 47
#undef EADDRINUSE
#define EADDRINUSE 48
#undef EADDRNOTAVAIL
#define EADDRNOTAVAIL 49
#undef ENETDOWN
#define ENETDOWN 50
#undef ENETUNREACH
#define ENETUNREACH 51
#undef ENETRESET
#define ENETRESET 52
#undef ECONNABORTED
#define ECONNABORTED 53
#undef ECONNRESET
#define ECONNRESET 54
#undef ENOBUFS
#define ENOBUFS 55
#undef EISCONN
#define EISCONN 56
#undef ENOTCONN
#define ENOTCONN 57
#undef ETIMEDOUT
#define ETIMEDOUT 60
#undef ECONNREFUSED
#define ECONNREFUSED 61
#undef ELOOP
#define ELOOP 62
#undef ENAMETOOLONG
#define ENAMETOOLONG 63
#undef EHOSTDOWN
#define EHOSTDOWN 64
#undef EHOSTUNREACH
#define EHOSTUNREACH 65
#undef ENOTEMPTY
#define ENOTEMPTY 66
#undef EDQUOT
#define EDQUOT 69
#undef ESTALE
#define ESTALE 70
#undef ENOLCK
#define ENOLCK 77
#undef ENOSYS
#define ENOSYS 78
#undef EIDRM
#define EIDRM 82
#undef ENOMSG
#define ENOMSG 83
#undef EOVERFLOW
#define EOVERFLOW 84
#undef ECANCELED
#define ECANCELED 85
#undef EILSEQ
#define EILSEQ 86
#undef EBADMSG
#define EBADMSG 89
#undef EPROTO
#define EPROTO 92
#undef EWOULDBLOCK
#define EWOULDBLOCK 35
#undef ENOTSUP
#define ENOTSUP 45
