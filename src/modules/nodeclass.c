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
#include <sys/wait.h>
#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/common/err.h"
#include "src/common/hostlist.h"
#include "src/common/list.h"
#include "src/common/split.h"
#include "src/common/xmalloc.h"
#include "src/common/xstring.h"
#include "src/pdsh/mod.h"

#if STATIC_MODULES
#  define pdsh_module_info nodeclass_module_info
#  define pdsh_module_priority nodeclass_module_priority
#endif

int pdsh_module_priority = DEFAULT_MODULE_PRIORITY;

/*
 *  Location of GPFS commands if they are not in PATH
 */
#define GPFS_BINDIR "/usr/lpp/mmfs/bin"

/*
 *  More fields than any record we use has
 */
#define MAX_FIELDS 64

struct node {
    long  number;
    char *admin;
    char *daemon;
};

/*
 *  One record of -Y output, and the names of its fields
 */
struct record {
    char *cmd;
    char *names[MAX_FIELDS];
    char *values[MAX_FIELDS];
    int   nnames;
    int   nvalues;
};

typedef void (*RecordF) (struct record *, void *);

static int nodeclass_opt_n (opt_t *, int, char *);
static int mod_nodeclass_exit (void);
static hostlist_t mod_nodeclass_wcoll (opt_t *);

static List node_args = NULL;
static List nodes     = NULL;
static List classes   = NULL;   /* classes with no output yet */

/*
 * Export pdsh module operations structure
 */
struct pdsh_module_operations nodeclass_module_ops = {
    (ModInitF)       NULL,
    (ModExitF)       mod_nodeclass_exit,
    (ModReadWcollF)  mod_nodeclass_wcoll,
    (ModPostOpF)     NULL
};

/*
 * Export rcmd module operations
 */
struct pdsh_rcmd_operations nodeclass_rcmd_ops = {
    (RcmdInitF)  NULL,
    (RcmdSigF)   NULL,
    (RcmdF)      NULL,
};

/*
 * Export module options
 */
struct pdsh_module_option nodeclass_module_options[] =
 { { 'n', "class,...", "target GPFS node classes or node numbers",
     DSH | PCP, (optFunc) nodeclass_opt_n
   },
   PDSH_OPT_TABLE_END
 };

/*
 * Nodeclass module info
 */
struct pdsh_module pdsh_module_info = {
  "misc",
  "nodeclass",
  "Chris Maestas",
  "target nodes by GPFS node class or node number",
  DSH | PCP,

  &nodeclass_module_ops,
  &nodeclass_rcmd_ops,
  &nodeclass_module_options[0],
};

static int nodeclass_opt_n (opt_t *pdsh_opt, int opt, char *arg)
{
    node_args = list_split_append (node_args, ",", arg);
    return (0);
}

static int mod_nodeclass_exit (void)
{
    if (node_args)
        list_destroy (node_args);
    if (nodes)
        list_destroy (nodes);
    if (classes)
        list_destroy (classes);
    return (0);
}

static void node_destroy (struct node *n)
{
    Free ((void **) &n->admin);
    Free ((void **) &n->daemon);
    Free ((void **) &n);
}

/*
 *  Run a GPFS command and return a stream to read its stdout. Its stderr
 *    is not changed, so that users see any errors it prints.
 */
static FILE * command_open (char *argv[], pid_t *pid)
{
    char path[1024];
    FILE *fp;
    int fds[2];

    /*  waitpid() fails if the caller of pdsh ignores SIGCHLD */
    signal (SIGCHLD, SIG_DFL);

    if (pipe (fds) < 0)
        errx ("%p: nodeclass: pipe: %m\n");

    if ((*pid = fork ()) < 0)
        errx ("%p: nodeclass: fork: %m\n");

    if (*pid == 0) {
        dup2 (fds[1], STDOUT_FILENO);
        close (fds[0]);
        close (fds[1]);
        execvp (argv[0], argv);
        snprintf (path, sizeof (path), "%s/%s", GPFS_BINDIR, argv[0]);
        execv (path, argv);
        err ("%p: nodeclass: %s: %m\n", path);
        _exit (127);
    }

    close (fds[1]);
    if (!(fp = fdopen (fds[0], "r")))
        errx ("%p: nodeclass: fdopen: %m\n");

    return (fp);
}

/*
 *  Decode %XX in place. GPFS uses it for `:' and other characters that
 *    are special in -Y output.
 */
static char * decode_field (char *field)
{
    char *in = field;
    char *out = field;
    char hex[3] = "";
    int c;

    while (*in) {
        if (in[0] == '%' && isxdigit ((unsigned char) in[1])
                         && isxdigit ((unsigned char) in[2])) {
            memcpy (hex, in + 1, 2);
            if ((c = strtol (hex, NULL, 16)) != 0) {
                *out++ = c;
                in += 3;
                continue;
            }
        }
        *out++ = *in++;
    }
    *out = '\0';

    return (field);
}

/*
 *  Split line on `:', keeping empty fields.
 */
static int split_fields (char *line, char *fields[])
{
    int n = 0;

    line[strcspn (line, "\n")] = '\0';
    while (line && n < MAX_FIELDS)
        fields[n++] = decode_field (strsep (&line, ":"));

    return (n);
}

static char * record_get (struct record *r, char *name)
{
    int i;

    for (i = 0; i < r->nnames && i < r->nvalues; i++) {
        if (strcmp (r->names[i], name) == 0)
            return (r->values[i]);
    }
    errx ("%p: nodeclass: no %s in output of %s\n", name, r->cmd);
    return (NULL);
}

/*
 *  Run a GPFS command with -Y output, which has lines of the form
 *
 *    command:type:HEADER:name:name:...
 *    command:type:0:value:value:...
 *
 *   and call f for each record of the given type.
 */
static void command_read (char *argv[], char *type, RecordF f, void *arg)
{
    struct record r;
    char *header = NULL;
    char *line = NULL;
    size_t size = 0;
    ssize_t len;
    pid_t pid;
    int status;
    int count = 0;
    bool cut = false;
    FILE *fp = command_open (argv, &pid);

    memset (&r, 0, sizeof (r));
    r.cmd = argv[0];

    while ((len = getline (&line, &size, fp)) > 0) {
        if ((cut = (line[len - 1] != '\n')))
            break;

        r.nvalues = split_fields (line, r.values);
        if (r.nvalues < 3 || strcmp (r.values[1], type) != 0)
            continue;

        if (strcmp (r.values[2], "HEADER") == 0) {
            memcpy (r.names, r.values, sizeof (r.names));
            r.nnames = r.nvalues;
            /*  names now point into this line, so keep it */
            free (header);
            header = line;
            line = NULL;
            size = 0;
        } else {
            f (&r, arg);
            count++;
        }
    }

    fclose (fp);
    free (header);
    free (line);

    /*  With an unknown class, mmlsnodeclass prints the classes that it
     *   did find, and then fails.
     */
    if (waitpid (pid, &status, 0) < 0)
        errx ("%p: nodeclass: waitpid: %m\n");
    if (status != 0)
        errx ("%p: nodeclass: %s failed\n", argv[0]);
    if (cut || count == 0)
        errx ("%p: nodeclass: output of %s is incomplete\n", argv[0]);
}

static void add_node (struct record *r, void *arg)
{
    struct node *n = Malloc (sizeof (*n));

    n->number = strtol (record_get (r, "nodeNumber"), NULL, 10);
    n->admin  = Strdup (record_get (r, "adminNodeName"));
    n->daemon = Strdup (record_get (r, "daemonNodeName"));
    list_append (nodes, n);
}

static int find_daemon_name (struct node *n, char *name)
{
    return (strcmp (n->daemon, name) == 0);
}

static int find_string (char *s, char *key)
{
    return (strcmp (s, key) == 0);
}

/*
 *  Append members of one class to hostlist. pdsh connects to the admin
 *    name of a node, which may differ from its daemon name.
 */
static void add_class (struct record *r, void *arg)
{
    hostlist_t hl = arg;
    List members = list_split (",", record_get (r, "allMembers"));
    ListIterator i = list_iterator_create (members);
    struct node *n;
    char *name;

    name = record_get (r, "nodeClass");
    list_delete_all (classes, (ListFindF) find_string, name);

    if (list_is_empty (members))
        err ("%p: nodeclass: class %s has no nodes\n", name);

    while ((name = list_next (i))) {
        n = list_find_first (nodes, (ListFindF) find_daemon_name, name);
        hostlist_push_host (hl, n ? n->admin : name);
    }

    list_iterator_destroy (i);
    list_destroy (members);
}

/*
 *  Append nodes with a number in range to hostlist. A range is one of
 *    "N", "N-M", or "N..M".
 */
static void add_range (hostlist_t hl, char *range)
{
    ListIterator i;
    struct node *n;
    char *p = range;
    long lo, hi;
    int found = 0;

    lo = hi = strtol (p, &p, 10);
    if (*p == '-' || strncmp (p, "..", 2) == 0) {
        p += (*p == '-') ? 1 : 2;
        hi = (*p >= '0' && *p <= '9') ? strtol (p, &p, 10) : -1;
    }
    if (*p != '\0' || lo < 1 || lo > hi)
        errx ("%p: nodeclass: invalid argument `%s' passed to -n\n", range);

    i = list_iterator_create (nodes);
    while ((n = list_next (i))) {
        if (n->number >= lo && n->number <= hi) {
            hostlist_push_host (hl, n->admin);
            found++;
        }
    }
    list_iterator_destroy (i);

    if (!found)
        errx ("%p: nodeclass: no node with number %s\n", range);
}

/*
 *  Return the nodes requested with -n. The hostlist may be empty, so that
 *    pdsh does not look for targets elsewhere if a class has no nodes.
 */
static hostlist_t mod_nodeclass_wcoll (opt_t *opt)
{
    char *cluster_argv[] = { "mmlscluster", "-Y", NULL };
    char *class_argv[]   = { "mmlsnodeclass", NULL, "-Y", NULL };
    char *class_arg = NULL;
    char *arg;
    hostlist_t hl;
    ListIterator i;

    if (!node_args)
        return (NULL);

    nodes = list_create ((ListDelF) node_destroy);
    command_read (cluster_argv, "clusterNode", add_node, NULL);

    classes = list_create (NULL);
    hl = hostlist_create (NULL);
    i = list_iterator_create (node_args);
    while ((arg = list_next (i))) {
        /*  Names may not start with `-', which would be an option */
        if (*arg == '-' || arg[strspn (arg, "0123456789-.")] == '\0')
            add_range (hl, arg);
        else {
            if (class_arg)
                xstrcatchar (&class_arg, ',');
            xstrcat (&class_arg, arg);
            list_append (classes, arg);
        }
    }
    list_iterator_destroy (i);

    if (class_arg) {
        class_argv[1] = class_arg;
        command_read (class_argv, "", add_class, hl);
        Free ((void **) &class_arg);

        if ((arg = list_peek (classes)))
            errx ("%p: nodeclass: no class %s in output of mmlsnodeclass\n",
                  arg);
    }

    hostlist_uniq (hl);

    return (hl);
}

/*
 * vi: tabstop=4 shiftwidth=4 expandtab
 */
