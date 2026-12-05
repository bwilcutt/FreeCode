#include "app_state.h"
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

static AppState g_state;

/*************************************************************
 * Function:    app_state_get
 * Input:       void
 * Output:      AppState* — pointer to the singleton
 *************************************************************/
AppState *app_state_get(void)
{
    return &g_state;
}

/*************************************************************
 * Function:    app_state_init
 * Input:       void
 * Output:      void
 * Description: Zero-initialises the singleton at startup.
 *************************************************************/
void app_state_init(void)
{
    memset(&g_state, 0, sizeof(g_state));
}

/*************************************************************
 * Function:    app_status_set
 * Input:       fmt (const char*) — printf-style format string
 * Output:      void
 * Description: Formats a message and sets the status bar label.
 *************************************************************/
void app_status_set(const char *fmt, ...)
{
    char    buf[512];
    va_list ap;

    if (!g_state.status_bar) return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gtk_label_set_text(GTK_LABEL(g_state.status_bar), buf);
}

/*************************************************************
 * Function:    app_output_append
 * Input:       text (const char*) — text to append
 * Output:      void
 * Description: Appends text to the output view and scrolls
 *              to the end so the latest result is visible.
 *              While File → Save output is on, the same text
 *              also goes into the chosen file.
 *************************************************************/
void app_output_append(const char *text)
{
    GtkTextIter end;

    /* saving to a file: write it there too, and flush now — output
       that dies with a crash in a stdio buffer was never saved */
    if (g_state.out_file && text)
    {
        fputs(text, g_state.out_file);
        fflush(g_state.out_file);
    }

    if (!g_state.output_buf) return;
    gtk_text_buffer_get_end_iter(g_state.output_buf, &end);
    gtk_text_buffer_insert(g_state.output_buf, &end, text, -1);

    /* scroll to end */
    gtk_text_buffer_get_end_iter(g_state.output_buf, &end);
    if (g_state.output_view)
    {
        GtkTextMark *mark = gtk_text_buffer_get_insert(g_state.output_buf);
        gtk_text_buffer_place_cursor(g_state.output_buf, &end);
        gtk_text_view_scroll_mark_onscreen(
            GTK_TEXT_VIEW(g_state.output_view), mark);
    }
}

/*************************************************************
 * Function:    app_output_clear
 * Input:       void
 * Output:      void
 * Description: Clears all text from the output view.
 *************************************************************/
void app_output_clear(void)
{
    if (!g_state.output_buf) return;
    gtk_text_buffer_set_text(g_state.output_buf, "", -1);
}

/*************************************************************
 * Function:    app_output_save_open
 * Input:       path (const char*) — file to save the output to
 * Output:      gboolean — TRUE if the file is open and recording
 * Description: Opens (replacing) the file and writes a dated
 *              first line, so a saved file says when it was made.
 *              Any file already open is closed first.
 *************************************************************/
gboolean app_output_save_open(const char *path)
{
    GDateTime *now;
    char      *stamp;

    app_output_save_close();

    g_state.out_file = fopen(path, "w");
    if (!g_state.out_file) return FALSE;
    g_strlcpy(g_state.out_path, path, sizeof(g_state.out_path));

    /* first line: who and when */
    now   = g_date_time_new_now_local();
    stamp = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
    fprintf(g_state.out_file, "Mathrix v%s output — saved %s\n\n", MATHRIX_VERSION, stamp);
    fflush(g_state.out_file);
    g_free(stamp);
    g_date_time_unref(now);
    return TRUE;
}

/*************************************************************
 * Function:    app_output_save_close
 * Input:       void
 * Output:      void
 * Description: Stops saving and closes the file.
 *************************************************************/
void app_output_save_close(void)
{
    if (!g_state.out_file) return;
    fclose(g_state.out_file);
    g_state.out_file    = NULL;
    g_state.out_path[0] = '\0';
}

/*************************************************************
 * Function:    app_output_saving
 * Input:       void
 * Output:      gboolean — TRUE while output is being saved
 *************************************************************/
gboolean app_output_saving(void)
{
    return g_state.out_file != NULL;
}
