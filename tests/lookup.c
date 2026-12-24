/*****************************************************************************\
 *  $Id$
 *****************************************************************************
 *  Copyright (C) 2026 Chris Maestas.
 *
 *  This file is part of Pdsh, a parallel remote shell program.
 *  For details, see <http://www.llnl.gov/linux/pdsh/>.
 *
 *  Pdsh is free software; you can redistribute it and/or modify it under
 *  the terms of the GNU General Public License as published by the Free
 *  Software Foundation; either version 2 of the License, or (at your option)
 *  any later version.
 *
 *  Pdsh is distributed in the hope that it will be useful, but WITHOUT ANY
 *  WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 *  FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 *  details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with Pdsh; if not, write to the Free Software Foundation, Inc.,
 *  59 Temple Place, Suite 330, Boston, MA  02111-1307  USA.
\*****************************************************************************/
#if HAVE_CONFIG_H
#  include "config.h"
#endif

#ifndef _GNU_SOURCE
#  define _GNU_SOURCE 1   /* RTLD_NEXT */
#endif

#include <sys/types.h>
#include <sys/socket.h>
#include <dlfcn.h>
#include <netdb.h>
#include <string.h>
#include <unistd.h>

/*
 *  Preloaded into pdsh to replace getaddrinfo() for some hosts:
 *
 *   slow*     takes 2 seconds, then resolves to 127.0.0.1
 *   unknown*  does not resolve
 */
typedef int (*lookup_f) (const char *, const char *,
                         const struct addrinfo *, struct addrinfo **);

#if __APPLE__
static int test_getaddrinfo (const char *, const char *,
                             const struct addrinfo *, struct addrinfo **);

__attribute__ ((used, section ("__DATA,__interpose")))
static struct { lookup_f new, old; } interpose = {
    test_getaddrinfo, getaddrinfo
};

#  define real_getaddrinfo getaddrinfo
static
#else
#  define real_getaddrinfo ((lookup_f) dlsym (RTLD_NEXT, "getaddrinfo"))
#  define test_getaddrinfo getaddrinfo
#endif
int test_getaddrinfo (const char *host, const char *service,
                      const struct addrinfo *hints, struct addrinfo **res)
{
    if (strncmp (host, "unknown", 7) == 0)
        return (EAI_NONAME);

    if (strncmp (host, "slow", 4) == 0) {
        sleep (2);
        host = "127.0.0.1";
    }
    return (real_getaddrinfo (host, service, hints, res));
}

/*
 * vi: tabstop=4 shiftwidth=4 expandtab
 */
