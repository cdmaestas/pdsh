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

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netdb.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/common/err.h"
#include "src/common/fd.h"
#include "src/common/hostlist.h"
#include "src/common/xmalloc.h"
#include "src/common/xpoll.h"
#include "src/pdsh/mod.h"
#include "src/pdsh/rcmd.h"

#if STATIC_MODULES
#  define pdsh_module_info reachable_module_info
#  define pdsh_module_priority reachable_module_priority
#endif

/*
 *  Give this module low priority, so that targets are checked after
 *    other modules have finished changing the list.
 */
int pdsh_module_priority = 5;

#define DEFAULT_CHECK_TIMEOUT 2

/*
 *  Port used by each rcmd module. Targets of other rcmd modules are
 *    not checked.
 */
static struct rcmd_port {
    char *name;
    int   port;
} rcmd_ports[] = {
    { "ssh",  22    },
    { "rsh",  514   },
    { "mrsh", 21212 },
    { "krb4", 544   },
    { NULL,   0     }
};

/*
 *  Result of a check, used as the exit code of the process doing it
 */
#define TARGET_UP      10
#define TARGET_DOWN    11
#define TARGET_UNKNOWN 12   /* lookup failed */

struct target {
    char *host;
    pid_t pid;
    int   status;
};

static int reachable_opt_v (opt_t *, int, char *);
static int reachable_opt_U (opt_t *, int, char *);
static int reachable_opt_W (opt_t *, int, char *);
static int reachable_opt_o (opt_t *, int, char *);
static int mod_reachable_exit (void);
static int mod_reachable_postop (opt_t *);

static bool  verify        = false;
static bool  need_verify   = false;
static char *report_file   = NULL;
static int   check_timeout = DEFAULT_CHECK_TIMEOUT;
static int   check_status  = TARGET_UNKNOWN;

/*
 * Export pdsh module operations structure
 */
struct pdsh_module_operations reachable_module_ops = {
    (ModInitF)       NULL,
    (ModExitF)       mod_reachable_exit,
    (ModReadWcollF)  NULL,
    (ModPostOpF)     mod_reachable_postop
};

/*
 * Export rcmd module operations
 */
struct pdsh_rcmd_operations reachable_rcmd_ops = {
    (RcmdInitF)  NULL,
    (RcmdSigF)   NULL,
    (RcmdF)      NULL,
};

/*
 * Export module options
 */
struct pdsh_module_option reachable_module_options[] =
 { { 'v', NULL, "exclude targets that do not answer",
     DSH | PCP, (optFunc) reachable_opt_v
   },
   { 'U', "file", "with -v, write excluded targets to file",
     DSH | PCP, (optFunc) reachable_opt_U
   },
   { 'W', "seconds", "with -v, time to wait for an answer",
     DSH | PCP, (optFunc) reachable_opt_W
   },
   { 'o', "port", "with -v, port to check for ssh targets",
     DSH | PCP, (optFunc) reachable_opt_o
   },
   PDSH_OPT_TABLE_END
 };

/*
 * Reachable module info
 */
struct pdsh_module pdsh_module_info = {
  "misc",
  "reachable",
  "Chris Maestas",
  "remove targets that do not answer",
  DSH | PCP,

  &reachable_module_ops,
  &reachable_rcmd_ops,
  &reachable_module_options[0],
};

static int mod_reachable_exit (void)
{
    if (report_file)
        Free ((void **) &report_file);
    return (0);
}

static int parse_number (int opt, char *arg, int max)
{
    char *end;
    long  n = strtol (arg, &end, 10);

    if (*arg == '\0' || *end != '\0' || n < 1 || n > max)
        errx ("%p: Invalid argument `%s' passed to -%c.\n", arg, opt);

    return ((int) n);
}

static int reachable_opt_v (opt_t *pdsh_opt, int opt, char *arg)
{
    verify = true;
    return (0);
}

static int reachable_opt_U (opt_t *pdsh_opt, int opt, char *arg)
{
    if (report_file)
        Free ((void **) &report_file);
    report_file = Strdup (arg);
    need_verify = true;
    return (0);
}

static int reachable_opt_W (opt_t *pdsh_opt, int opt, char *arg)
{
    check_timeout = parse_number (opt, arg, 3600);
    need_verify = true;
    return (0);
}

static int reachable_opt_o (opt_t *pdsh_opt, int opt, char *arg)
{
    /*  ssh is first in the list */
    rcmd_ports[0].port = parse_number (opt, arg, 65535);
    need_verify = true;
    return (0);
}

/*
 *  Return the port to check for host, or 0 if it should not be checked.
 */
static int host_port (char *host)
{
    struct rcmd_port *p;
    char *name = rcmd_get_host_module (host);

    for (p = rcmd_ports; name && p->name; p++) {
        if (strcmp (p->name, name) == 0)
            return (p->port);
    }
    return (0);
}

static void check_alarm (int signum)
{
    _exit (check_status);
}

/*
 *  Start connecting to every address in list ai, and store the sockets
 *    in xfds. Return the number of sockets, or -1 if connected.
 */
static int connect_all (struct addrinfo *ai, struct xpollfd *xfds)
{
    int fd, n = 0;

    for (; ai != NULL; ai = ai->ai_next) {
        fd = socket (ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            if (errno == EAFNOSUPPORT)
                continue;
            errx ("%p: reachable: socket: %m\n");
        }
        if (fd_set_nonblocking (fd) < 0)
            errx ("%p: reachable: fcntl: %m\n");

        if (connect (fd, ai->ai_addr, ai->ai_addrlen) == 0)
            return (-1);
        if (errno != EINPROGRESS) {
            close (fd);
            continue;
        }
        xfds[n].fd = fd;
        xfds[n++].events = XPOLLWRITE;
    }
    return (n);
}

/*
 *  Check one target. Any one of its addresses answering is enough,
 *    since ssh tries each address in turn.
 */
static int check_target (char *host, int port)
{
    struct addrinfo hints, *res, *ai;
    struct xpollfd *xfds;
    char service[16];
    int status = TARGET_DOWN;
    int i, n = 0;

    memset (&hints, 0, sizeof (hints));
    hints.ai_socktype = SOCK_STREAM;
    snprintf (service, sizeof (service), "%d", port);

    if (getaddrinfo (host, service, &hints, &res) != 0)
        return (TARGET_UNKNOWN);

    check_status = TARGET_DOWN;

    for (ai = res; ai != NULL; ai = ai->ai_next)
        n++;
    xfds = Malloc (n * sizeof (*xfds));

    if ((n = connect_all (res, xfds)) < 0)
        status = TARGET_UP;

    while (n > 0 && status == TARGET_DOWN) {
        if (xpoll (xfds, n, -1) < 0) {
            if (errno == EINTR)
                continue;
            errx ("%p: reachable: poll: %m\n");
        }
        for (i = n - 1; i >= 0; i--) {
            int e = 0;
            socklen_t len = sizeof (e);

            if (!xfds[i].revents)
                continue;
            if (!getsockopt (xfds[i].fd, SOL_SOCKET, SO_ERROR, &e, &len) && !e)
                status = TARGET_UP;
            close (xfds[i].fd);
            xfds[i] = xfds[--n];
        }
    }

    freeaddrinfo (res);
    Free ((void **) &xfds);

    return (status);
}

/*
 *  Check n targets at once, each in its own process, since there is no
 *    other portable way to put a time limit on getaddrinfo().
 */
static void check_targets (struct target *targets, int n)
{
    int i, port, status;

    /*  waitpid() fails if the caller of pdsh ignores SIGCHLD */
    signal (SIGCHLD, SIG_DFL);

    for (i = 0; i < n; i++) {
        targets[i].pid = 0;
        targets[i].status = TARGET_UP;
        if ((port = host_port (targets[i].host)) == 0)
            continue;
        if ((targets[i].pid = fork ()) < 0)
            errx ("%p: reachable: fork: %m\n");
        if (targets[i].pid == 0) {
            signal (SIGALRM, check_alarm);
            alarm (check_timeout);
            _exit (check_target (targets[i].host, port));
        }
    }

    for (i = 0; i < n; i++) {
        if (targets[i].pid == 0)
            continue;
        while (waitpid (targets[i].pid, &status, 0) < 0) {
            if (errno != EINTR)
                errx ("%p: reachable: waitpid: %m\n");
        }
        if (!WIFEXITED (status) || WEXITSTATUS (status) < TARGET_UP
                                || WEXITSTATUS (status) > TARGET_UNKNOWN)
            errx ("%p: reachable: failed to check %S\n", targets[i].host);
        targets[i].status = WEXITSTATUS (status);
    }
}

/*
 *  List excluded hosts on stderr, and in file fp if it is not NULL
 */
static void report_hosts (char *reason, hostlist_t hosts, FILE *fp)
{
    hostlist_iterator_t i;
    char buf[1024];
    char *host;

    if (hostlist_count (hosts) > 0) {
        int n = hostlist_ranged_string (hosts, sizeof (buf), buf);
        err ("%p: excluding %s: %s%s\n", reason, buf,
             n < 0 ? "[truncated]" : "");
    }

    if (fp == NULL)
        return;

    i = hostlist_iterator_create (hosts);
    while ((host = hostlist_next (i))) {
        fprintf (fp, "%s\n", host);
        free (host);
    }
    hostlist_iterator_destroy (i);
}

/*
 *  Replace opt->wcoll with the targets that answer, checking up to
 *    fanout targets at a time.
 */
static int mod_reachable_postop (opt_t *opt)
{
    hostlist_t up, down, unknown, hl;
    struct target *targets;
    FILE *fp = NULL;
    char *host;
    int max = opt->fanout > 0 ? opt->fanout : 1;
    int i, n;

    if (!verify && need_verify) {
        err ("%p: -U, -W and -o require -v\n");
        return (1);
    }

    if (!verify || !opt->wcoll)
        return (0);

    if (report_file && !(fp = fopen (report_file, "w")))
        errx ("%p: %s: %m\n", report_file);

    up = hostlist_create (NULL);
    down = hostlist_create (NULL);
    unknown = hostlist_create (NULL);
    targets = Malloc (max * sizeof (*targets));

    do {
        for (n = 0; n < max; n++) {
            if (!(host = hostlist_shift (opt->wcoll)))
                break;
            targets[n].host = host;
        }

        check_targets (targets, n);

        for (i = 0; i < n; i++) {
            if (targets[i].status == TARGET_UP)
                hl = up;
            else if (targets[i].status == TARGET_DOWN)
                hl = down;
            else
                hl = unknown;
            hostlist_push_host (hl, targets[i].host);
            free (targets[i].host);
        }
    } while (n > 0);

    report_hosts ("unreachable hosts", down, fp);
    report_hosts ("hosts that failed lookup", unknown, fp);

    if (fp && fclose (fp) != 0)
        errx ("%p: %s: %m\n", report_file);

    Free ((void **) &targets);
    hostlist_destroy (down);
    hostlist_destroy (unknown);
    hostlist_destroy (opt->wcoll);
    opt->wcoll = up;

    return (0);
}

/*
 * vi: tabstop=4 shiftwidth=4 expandtab
 */
