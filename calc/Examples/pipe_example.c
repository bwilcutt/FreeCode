/*************************************************************
 * File:         pipe_example.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-24
 * Description:  Shows how a C program talks to parse through
 *               the pipe manager (PipeMgr/pipe_mgr.c): one
 *               calculation, one engineering command, and one
 *               list read back at full precision.
 *************************************************************/
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pipe_mgr.h"

#define REPLY_SIZE 65536    /* roomy: a full reply buffer loses the rest */

/*************************************************************
 * Function:    ask
 * Input:       cmd   (const char*) - one command, ending in \n
 *              reply (char*)       - receives the answer
 *              size  (size_t)      - capacity of reply
 * Output:      void - ends the program if parse has gone away
 * Description: Sends one command and waits for the whole answer.
 *************************************************************/
static void ask(const char *cmd, char *reply, size_t size)
{
    if (!pipe_transact(cmd, reply, size))
    {
        fprintf(stderr, "parse has left the building\n");
        exit(1);
    }
}

/*************************************************************
 * Function:    get_list
 * Input:       name (const char*) - matrix variable, without the $
 *              out  (double*)     - receives the values
 *              max  (int)         - most values to accept
 * Output:      int - how many values arrived, or -1 on error
 * Description: Reads a list with dump, which sends every digit,
 *              one value per line, between two marker lines.
 *************************************************************/
static int get_list(const char *name, double *out, int max)
{
    static char reply[REPLY_SIZE];
    char        cmd[128];
    char       *cursor;
    int         count;
    int         i;

    /* Ask for no more than we have room for. */
    snprintf(cmd, sizeof(cmd), "dump $%s start=0 count=%d\n", name, max);
    ask(cmd, reply, sizeof(reply));

    /* The first line says how many values follow. Anything else is an
       error message, and parse writes those for people, not programs. */
    if (sscanf(reply, "dump:begin %d", &count) != 1) return -1;
    if (count > max) count = max;

    /* Step over the marker line, then pick up one number per line. */
    cursor = strchr(reply, '\n');
    for (i = 0; i < count && cursor; i++) out[i] = strtod(cursor, &cursor);
    return i;
}

/*************************************************************
 * Function:    main
 * Input:       argv[1] - path to parse (default "./parse")
 * Output:      int - 0 on success, 1 if parse cannot be used
 * Description: Opens the pipe, holds a short conversation, and
 *              closes it again like a civilised program.
 *************************************************************/
int main(int argc, char **argv)
{
    static char reply[REPLY_SIZE];
    double      top[6];
    int         count;
    int         i;

    /* Without this, writing to a dead parse kills us as well. */
    signal(SIGPIPE, SIG_IGN);

    /* pipe_open succeeds even if the path is wrong. The first
       pipe_recv is what finds out, so check both. It also swallows
       the greeting, which would otherwise be our first "answer". */
    if (!pipe_open(argc > 1 ? argv[1] : "./parse") ||
        !pipe_recv(reply, sizeof(reply)))
    {
        fprintf(stderr, "could not start parse\n");
        return 1;
    }

    /* 1. A plain sum: the reply is just the number. */
    ask("sqrt(3^2 + 4^2)\n", reply, sizeof(reply));
    printf("hypotenuse  = %g\n", strtod(reply, NULL));

    /* 2. An engineering command: ignore the report and ask for the
          stored result by name. Never pick numbers out of a report. */
    ask("darcy f=0.018 L=150 D=0.08 V=1.5\n", reply, sizeof(reply));
    ask("$darcy_hf\n", reply, sizeof(reply));
    printf("head loss   = %g m\n", strtod(reply, NULL));

    /* 3. A list: the three largest loads and where they were. vtop
          has two columns, so its values arrive in pairs. */
    ask("$load = [12 48 7 31 48 19]\n", reply, sizeof(reply));
    ask("$top = vtop($load, 3)\n", reply, sizeof(reply));
    count = get_list("top", top, 6);
    for (i = 0; i + 1 < count; i += 2)
        printf("load %g at position %g\n", top[i], top[i + 1]);

    pipe_close();   /* sends exit and waits for parse to finish */
    return 0;
}
