#include <gtk/gtk.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "app_state.h"
#include "module_desc.h"
#include "input_form.h"
#include "pipe_mgr.h"
#include "colors.h"

/* ═══════════════════════════════════════════════════════════
   FORWARD DECLARATIONS
   ═══════════════════════════════════════════════════════════ */

static void     build_menu_bar     (GtkWidget *box);
static void     build_command_bar  (GtkWidget *box);
static void     build_center_panes (GtkWidget *box);
static void     build_status_bar   (GtkWidget *box);
static void     on_activate        (GtkApplication *app, gpointer user_data);
static void     on_cmd_activate    (GtkEntry *entry, gpointer user_data);
static void     on_module_selected (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static void     on_about           (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static void     on_manual          (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static void     on_clear           (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static void     on_save_output     (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static void     on_quit            (GSimpleAction *action, GVariant *param,
                                    gpointer user_data);
static const char *resolve_parse_path(char *out, size_t outlen);
static gboolean connect_to_parse   (void);
static void     query_parse_version(void);

/* ═══════════════════════════════════════════════════════════
   CSS — visual styling
   ═══════════════════════════════════════════════════════════ */

static const char *CSS =
    /* ── Catppuccin Macchiato — all colors from colors.h ── */

    /* ── global resets ── */
    "* {"
    "  -gtk-icon-style: symbolic;"
    "}"
    "label {"
    "  color: " MX_TEXT ";"
    "}"
    "window {"
    "  background-color: " MX_BASE ";"
    "}"

    /* ── global entry fields ── */
    "entry {"
    "  caret-color: " MX_BLUE ";"
    "  color: " MX_TEXT ";"
    "}"
    "headerbar {"
    "  background-color: " MX_MANTLE ";"
    "  border-bottom: 1px solid " MX_SURFACE0 ";"
    "  min-height: 38px;"
    "  padding: 0 8px;"
    "}"
    "headerbar .title {"
    "  color: " MX_BLUE ";"
    "  font-weight: 600;"
    "  font-size: 13px;"
    "  letter-spacing: 0.5px;"
    "}"
    "headerbar label {"
    "  color: " MX_BLUE ";"
    "  font-size: 13px;"
    "}"
    "headerbar button {"
    "  background: transparent;"
    "  border: none;"
    "  border-radius: 6px;"
    "  color: " MX_OVERLAY1 ";"
    "  min-width: 28px;"
    "  min-height: 28px;"
    "  padding: 4px;"
    "}"
    "headerbar button:hover {"
    "  background-color: " MX_SURFACE0 ";"
    "  color: " MX_TEXT ";"
    "}"
    "headerbar button:active {"
    "  background-color: " MX_SURFACE1 ";"
    "}"
    "headerbar windowcontrols button {"
    "  color: " MX_OVERLAY1 ";"
    "  border-radius: 50%;"
    "  min-width: 24px;"
    "  min-height: 24px;"
    "}"
    "headerbar windowcontrols button.close {"
    "  background-color: " MX_RED ";"
    "  color: " MX_CRUST ";"
    "}"
    "headerbar windowcontrols button.minimize {"
    "  background-color: " MX_YELLOW ";"
    "  color: " MX_CRUST ";"
    "}"
    "headerbar windowcontrols button.maximize {"
    "  background-color: " MX_GREEN ";"
    "  color: " MX_CRUST ";"
    "}"

    /* ── menubar (a GtkPopoverMenuBar: one widget for the whole row, so
          moving from one open menu to the next takes one click, not two) ── */
    ".mathrix-menubar {"
    "  background-color: " MX_MANTLE ";"
    "  padding: 4px 8px;"
    "}"
    ".mathrix-menubar > item {"
    "  color: " MX_TEXT ";"
    "  border-radius: 6px;"
    "  padding: 5px 14px;"
    "  font-size: 13px;"
    "  font-weight: 500;"
    "}"
    ".mathrix-menubar > item:hover,"
    ".mathrix-menubar > item:selected {"
    "  background-color: " MX_SURFACE0 ";"
    "  color: " MX_BLUE ";"
    "}"
    /* the old divider between Help and the module menus: a thin line
       left of the third item (File and Help are always first) */
    ".mathrix-menubar > item:nth-child(3) {"
    "  margin-left: 10px;"
    "  border-left: 1px solid " MX_SURFACE0 ";"
    "  border-radius: 0 6px 6px 0;"
    "}"

    /* ── command entry bar ── */
    ".mathrix-cmdbar {"
    "  background-color: " MX_MANTLE ";"
    "  border-bottom: 1px solid " MX_SURFACE0 ";"
    "  padding: 7px 14px;"
    "}"
    ".mathrix-cmdentry {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_TEXT ";"
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 8px;"
    "  padding: 6px 14px;"
    "  font-family: monospace;"
    "  font-size: 13px;"
    "  caret-color: " MX_BLUE ";"
    "}"
    ".mathrix-cmdentry:focus {"
    "  border-color: " MX_BLUE ";"
    "}"

    /* ── left panel — input form ── */
    ".mathrix-formpanel {"
    "  background-color: " MX_MANTLE ";"
    "  border-right: 1px solid " MX_SURFACE0 ";"
    "  padding: 16px 14px;"
    "}"
    ".mathrix-formpanel label {"
    "  color: " MX_SUBTEXT0 ";"
    "  font-size: 12px;"
    "}"
    ".mathrix-formpanel entry {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_TEXT ";"
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 5px;"
    "  padding: 4px 8px;"
    "  font-family: monospace;"
    "  font-size: 12px;"
    "  caret-color: " MX_BLUE ";"
    "}"
    ".mathrix-formpanel entry:focus {"
    "  border-color: " MX_BLUE ";"
    "}"
    ".mathrix-form-title {"
    "  color: " MX_BLUE ";"
    "  font-size: 14px;"
    "  font-weight: bold;"
    "  letter-spacing: 0.3px;"
    "  margin-bottom: 4px;"
    "}"
    ".mathrix-form-desc {"
    "  color: " MX_OVERLAY0 ";"
    "  font-size: 11px;"
    "  margin-bottom: 10px;"
    "  font-style: italic;"
    "}"

    /* ── run button ── */
    ".mathrix-run-btn {"
    "  background: linear-gradient(135deg, " MX_BLUE " 0%, " MX_SAPPHIRE " 100%);"
    "  color: " MX_CRUST ";"
    "  border: none;"
    "  border-radius: 8px;"
    "  padding: 8px 22px;"
    "  font-weight: bold;"
    "  font-size: 13px;"
    "  letter-spacing: 0.3px;"
    "}"
    ".mathrix-run-btn label {"
    "  color: " MX_CRUST ";"
    "  font-weight: bold;"
    "  font-size: 13px;"
    "}"
    ".mathrix-run-btn:hover {"
    "  background: linear-gradient(135deg, " MX_SKY " 0%, " MX_BLUE " 100%);"
    "}"
    ".mathrix-run-btn:hover label {"
    "  color: " MX_CRUST ";"
    "}"
    ".mathrix-run-btn:active {"
    "  background: linear-gradient(135deg, " MX_SAPPHIRE " 0%, " MX_BLUE " 100%);"
    "}"

    /* ── plot button ── */
    ".mathrix-plot-btn {"
    "  background: linear-gradient(135deg, " MX_GREEN " 0%, " MX_TEAL " 100%);"
    "  color: " MX_CRUST ";"
    "  border: none;"
    "  border-radius: 8px;"
    "  padding: 8px 18px;"
    "  font-weight: bold;"
    "  font-size: 13px;"
    "}"
    ".mathrix-plot-btn label {"
    "  color: " MX_CRUST ";"
    "  font-weight: bold;"
    "  font-size: 13px;"
    "}"
    ".mathrix-plot-btn:hover {"
    "  background: linear-gradient(135deg, " MX_TEAL " 0%, " MX_GREEN " 100%);"
    "}"
    ".mathrix-plot-btn:hover label {"
    "  color: " MX_CRUST ";"
    "}"

    /* ── right panel — output ── */
    ".mathrix-outpanel {"
    "  background-color: " MX_CRUST ";"
    "}"
    "textview.mathrix-output {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_TEXT ";"
    "  font-family: monospace;"
    "  font-size: 12px;"
    "}"
    "textview.mathrix-output text {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_TEXT ";"
    "}"

    /* ── graph window toolbar ── */
    ".graph-toolbar {"
    "  background-color: " MX_MANTLE ";"
    "  border-bottom: 1px solid " MX_SURFACE0 ";"
    "  padding: 5px 12px;"
    "}"
    ".graph-title-lbl {"
    "  color: " MX_SAPPHIRE ";"
    "  font-size: 13px;"
    "  font-weight: 600;"
    "  letter-spacing: 0.4px;"
    "}"

    /* ── status bar ── */
    ".mathrix-statusbar {"
    "  background-color: " MX_MANTLE ";"
    "  border-top: 1px solid " MX_SURFACE0 ";"
    "  padding: 3px 14px;"
    "  color: " MX_OVERLAY0 ";"
    "  font-size: 11px;"
    "}"

    /* ── dialogs ── */
    ".mathrix-dialog {"
    "  background-color: " MX_BASE ";"
    "}"
    ".mathrix-dialog label {"
    "  color: " MX_TEXT ";"
    "  font-size: 13px;"
    "}"

    /* ── separator ── */
    "separator {"
    "  background-color: " MX_SURFACE0 ";"
    "  min-height: 1px;"
    "  min-width: 1px;"
    "}"

    /* ── dropdown button face ── */
    "dropdown {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_BLACK ";" // bww new    
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 5px;"
    "  color: " MX_TEXT ";"
    "}"
    "dropdown > button {"
    "  background-color: " MX_CRUST ";"
    "  color: " MX_BLACK ";" // bww
    "  border: none;"
    "  border-radius: 5px;"
    "  padding: 4px 8px;"
    "}"
"dropdown > button > box > label,"
"dropdown > button label {"
"  color: " MX_BLACK ";"
"  font-size: 12px;"
"}"
"dropdown button label {"
"  color: " MX_BLACK ";"
"}"
"dropdown label {"
"  color: " MX_BLACK ";"
"}"
    "dropdown > button:hover {"
    "  background-color: " MX_SURFACE0 ";"
    "}"

    /* ── popover (dropdown list panel) ── */
    "popover > contents {"
    "  background-color: " MX_MANTLE ";"
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 8px;"
    "  padding: 4px;"
    "}"
    "popover label {"
    "  color: " MX_TEXT ";"
    "  font-size: 13px;"
    "}"
    "popover listview {"
    "  background-color: " MX_MANTLE ";"
    "  border-radius: 6px;"
    "}"
    "popover listview > row {"
    "  background-color: transparent;"
    "  color: " MX_TEXT ";"
    "  padding: 5px 10px;"
    "  border-radius: 5px;"
    "  min-height: 28px;"
    "}"
    "popover listview > row:hover {"
    "  background-color: " MX_SURFACE0 ";"
    "  color: " MX_BLUE ";"
    "}"
    "popover listview > row:selected {"
    "  background-color: " MX_SURFACE1 ";"
    "  color: " MX_BLUE ";"
    "}"
    "popover listview > row label {"
    "  color: inherit;"
    "  font-size: 13px;"
    "}"

    /* ── dropdown list (the list a dropdown opens) — cream ──
       The closed dropdown face renders cream with black text, so
       the list it drops open matches: cream background, black text.
       These rules start with "dropdown", which makes them more
       specific than the dark "popover ..." rules above, so they win
       for dropdown lists only — the File/Help and module menus keep
       their dark look.  Black text on a dark list was a fine way to
       hide your options; this is the way to show them. */
    "dropdown popover > contents,"
    "dropdown popover listview {"
    "  background-color: #fdf6e3;"          /* cream */
    "  border-color: " MX_SURFACE2 ";"
    "}"
    "dropdown popover label,"
    "dropdown popover listview > row,"
    "dropdown popover listview > row label {"
    "  color: " MX_BLACK ";"
    "}"
    "dropdown popover listview > row:hover {"
    "  background-color: #eee8d5;"          /* slightly darker cream */
    "  color: " MX_BLACK ";"
    "}"
    "dropdown popover listview > row:selected {"
    "  background-color: #e3d9bb;"          /* darker again for the pick */
    "  color: " MX_BLACK ";"
    "}"

    /* ── menu popover (File / Help menus) ── */
    "popover.menu > contents {"
    "  background-color: " MX_MANTLE ";"
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 8px;"
    "  padding: 4px;"
    "}"
    "popover.menu modelbutton {"
    "  border-radius: 5px;"
    "  padding: 6px 12px;"
    "  color: " MX_TEXT ";"
    "  min-height: 30px;"
    "}"
    /* :selected is GTK's own highlight for the item it pre-picks when a
       menu opens (the first one) — left to the system theme it was a
       near-white bar under our white text: a fine way to hide "Clear
       output" in plain sight.  Same look as hover now. */
    "popover.menu modelbutton:hover,"
    "popover.menu modelbutton:selected,"
    "popover.menu modelbutton:focus-visible {"
    "  background-color: " MX_SURFACE0 ";"
    "  color: " MX_BLUE ";"
    "}"
    "popover.menu modelbutton label {"
    "  color: inherit;"
    "  font-size: 13px;"
    "}"
    "popover.menu separator {"
    "  background-color: " MX_SURFACE0 ";"
    "  margin: 3px 6px;"
    "}"

    /* ── checkbutton ── */
    "checkbutton {"
    "  color: " MX_TEXT ";"
    "}"
    "checkbutton label {"
    "  color: " MX_TEXT ";"
    "  font-size: 12px;"
    "}"
    "checkbutton check {"
    "  background-color: " MX_CRUST ";"
    "  border: 1px solid " MX_SURFACE1 ";"
    "  border-radius: 4px;"
    "}"
    "checkbutton check:checked {"
    "  background-color: " MX_BLUE ";"
    "  border-color: " MX_BLUE ";"
    "  color: " MX_CRUST ";"
    "}"

    /* ── scrollbar ── */
    "scrollbar {"
    "  background-color: transparent;"
    "  border: none;"
    "}"
    "scrollbar slider {"
    "  background-color: " MX_SURFACE1 ";"
    "  border-radius: 4px;"
    "  min-width: 6px;"
    "  min-height: 6px;"
    "  margin: 2px;"
    "}"
    "scrollbar slider:hover {"
    "  background-color: " MX_SURFACE2 ";"
    "}"

    /* ── paned splitter ── */
    "paned > separator {"
    "  background-color: " MX_SURFACE0 ";"
    "  min-width: 2px;"
    "  min-height: 2px;"
    "}"
    "paned > separator:hover {"
    "  background-color: " MX_BLUE ";"
    "}";


/* ═══════════════════════════════════════════════════════════
   MENU BAR
   ═══════════════════════════════════════════════════════════ */

/* the File menu, kept so "Save output…" can turn into "Close output"
   and back — a GMenu item's label can't be changed in place, only
   swapped for a new item */
static GMenu *g_file_menu = NULL;

#define SAVE_LABEL   "Save output…"
#define CLOSE_LABEL  "Close output"

/*************************************************************
 * Function:    build_menu_bar
 * Input:       box (GtkWidget*) — vertical box to append into
 * Output:      void
 * Description: Builds the horizontal menu bar: File and Help,
 *              then one menu per module category (auto-built
 *              from the descriptor table), each listing the
 *              modules in that category.  Selecting a module
 *              triggers on_module_selected() via the app.module
 *              action, which loads the input form.
 *
 *              The whole row is one GtkPopoverMenuBar built from a
 *              GMenu model.  A row of separate GtkMenuButtons looks
 *              the same but each open menu swallows the next click
 *              to close itself, so every switch took two clicks.
 *************************************************************/
static void build_menu_bar(GtkWidget *box)
{
    GMenu            *model = g_menu_new();
    GMenu            *sub;
    GMenuItem        *item;
    GtkWidget        *menubar;
    const char       *cats[32];
    const ModuleDesc *mods[32];
    int               n_cats;
    int               n_mods;
    int               i;
    int               j;

    /* ── File menu.  Item 0 is Save / Close output; the menu is kept
          in g_file_menu so that item can be swapped ── */
    sub = g_menu_new();
    g_menu_append(sub, SAVE_LABEL,     "app.saveout");
    g_menu_append(sub, "Clear output", "app.clear");
    g_menu_append(sub, "Quit",         "app.quit");
    g_menu_append_submenu(model, "File", G_MENU_MODEL(sub));
    g_file_menu = sub;                  /* our reference; never freed, lives as long as the app */

    /* ── Help menu ── */
    sub = g_menu_new();
    g_menu_append(sub, "User Manual",   "app.manual");
    g_menu_append(sub, "About Mathrix", "app.about");
    g_menu_append_submenu(model, "Help", G_MENU_MODEL(sub));
    g_object_unref(sub);

    /* ── one menu per module category; each item fires app.module
          with the module's command name as its target ── */
    n_cats = md_categories(cats, 32);
    for (i = 0; i < n_cats; i++)
    {
        sub    = g_menu_new();
        n_mods = md_in_category(cats[i], mods, 32);
        for (j = 0; j < n_mods; j++)
        {
            item = g_menu_item_new(mods[j]->label, NULL);
            g_menu_item_set_action_and_target_value(
                item, "app.module", g_variant_new_string(mods[j]->command));
            g_menu_append_item(sub, item);
            g_object_unref(item);
        }
        g_menu_append_submenu(model, cats[i], G_MENU_MODEL(sub));
        g_object_unref(sub);
    }

    /* ── the bar itself; it keeps its own reference to the model ── */
    menubar = gtk_popover_menu_bar_new_from_model(G_MENU_MODEL(model));
    gtk_widget_add_css_class(menubar, "mathrix-menubar");
    gtk_box_append(GTK_BOX(box), menubar);
    g_object_unref(model);
}

/* ═══════════════════════════════════════════════════════════
   COMMAND BAR
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    build_command_bar
 * Input:       box (GtkWidget*) — vertical box to append into
 * Output:      void
 * Description: Builds the single-line command entry bar that
 *              lets power users type parse commands directly,
 *              bypassing the input form.  Pressing Enter sends
 *              the command to parse via on_cmd_activate().
 *************************************************************/
static void build_command_bar(GtkWidget *box)
{
    AppState  *st   = app_state_get();
    GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lbl  = gtk_label_new("< ");
    GtkWidget *entry= gtk_entry_new();

    gtk_widget_add_css_class(hbox,  "mathrix-cmdbar");
    gtk_widget_add_css_class(entry, "mathrix-cmdentry");
    gtk_widget_add_css_class(lbl,   "mathrix-cmdentry");

    gtk_label_set_use_markup(GTK_LABEL(lbl), FALSE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry),
        "Type a parse command and press Enter…");
    gtk_widget_set_hexpand(entry, TRUE);

    g_signal_connect(entry, "activate",
                     G_CALLBACK(on_cmd_activate), NULL);

    gtk_box_append(GTK_BOX(hbox), lbl);
    gtk_box_append(GTK_BOX(hbox), entry);
    gtk_box_append(GTK_BOX(box),  hbox);

    st->cmd_entry = entry;
}

/* ═══════════════════════════════════════════════════════════
   CENTER PANES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    build_center_panes
 * Input:       box (GtkWidget*) — vertical box to append into
 * Output:      void
 * Description: Builds the two-column center area with a
 *              GtkPaned splitter.  The left pane holds the
 *              form_box (populated by input_form.c when a
 *              module is selected).  The right pane holds a
 *              scrolled GtkTextView for parse output.
 *************************************************************/
static void build_center_panes(GtkWidget *box)
{
    AppState      *st      = app_state_get();
    GtkWidget     *paned   = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    GtkWidget     *left_scroll;
    GtkWidget     *right_scroll;
    GtkWidget     *form_viewport;
    GtkWidget     *output_view;
    GtkTextBuffer *out_buf;

    /* ── left pane — input form ── */
    st->form_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(st->form_box, "mathrix-formpanel");
    gtk_widget_set_size_request(st->form_box, 280, -1);

    left_scroll    = gtk_scrolled_window_new();
    form_viewport  = gtk_viewport_new(NULL, NULL);
    gtk_viewport_set_child(GTK_VIEWPORT(form_viewport), st->form_box);
    gtk_scrolled_window_set_child(
        GTK_SCROLLED_WINDOW(left_scroll), form_viewport);
    gtk_scrolled_window_set_policy(
        GTK_SCROLLED_WINDOW(left_scroll),
        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(left_scroll, TRUE);

    /* placeholder text until a module is selected */
    {
        GtkWidget *ph = gtk_label_new(
            "Select a module from the menu\nor type a command above");
        gtk_widget_add_css_class(ph, "mathrix-form-desc");
        gtk_label_set_justify(GTK_LABEL(ph), GTK_JUSTIFY_CENTER);
        gtk_widget_set_valign(ph, GTK_ALIGN_CENTER);
        gtk_widget_set_vexpand(ph, TRUE);
        gtk_box_append(GTK_BOX(st->form_box), ph);
    }

    /* ── right pane — output view ── */
    out_buf     = gtk_text_buffer_new(NULL);
    output_view = gtk_text_view_new_with_buffer(out_buf);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(output_view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(output_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(output_view), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(output_view), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(output_view), 8);
    gtk_widget_add_css_class(output_view, "mathrix-output");

    right_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(
        GTK_SCROLLED_WINDOW(right_scroll), output_view);
    gtk_scrolled_window_set_policy(
        GTK_SCROLLED_WINDOW(right_scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(right_scroll, TRUE);
    gtk_widget_set_vexpand(right_scroll, TRUE);
    gtk_widget_add_css_class(right_scroll, "mathrix-outpanel");

    st->output_view = output_view;
    st->output_buf  = out_buf;

    gtk_paned_set_start_child(GTK_PANED(paned), left_scroll);
    gtk_paned_set_end_child(GTK_PANED(paned),   right_scroll);
    gtk_paned_set_position(GTK_PANED(paned), 300);

    /* never squeeze the form pane below its natural minimum width.
       GtkPaned's default (shrink = TRUE) lets the divider eat into a
       wide form — Load CSV with its entry + browse button is one —
       and GTK keeps the RIGHT edge in view, quietly sliding the left
       edge of every label off-screen.  With shrink off, the divider
       simply stops where the form says "no further". */
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_widget_set_vexpand(paned, TRUE);

    gtk_box_append(GTK_BOX(box), paned);
}

/* ═══════════════════════════════════════════════════════════
   STATUS BAR
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    build_status_bar
 * Input:       box (GtkWidget*) — vertical box to append into
 * Output:      void
 * Description: Builds the thin status label at the bottom of
 *              the window showing parse connection status and
 *              the last action performed.
 *************************************************************/
static void build_status_bar(GtkWidget *box)
{
    AppState  *st  = app_state_get();
    GtkWidget *lbl = gtk_label_new("Connecting to parse…");

    gtk_widget_add_css_class(lbl, "mathrix-statusbar");
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_box_append(GTK_BOX(box), lbl);
    st->status_bar = lbl;
}

/* ═══════════════════════════════════════════════════════════
   SIGNAL HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    on_cmd_activate
 * Input:       entry     (GtkEntry*) — the command entry widget
 *              user_data (gpointer)  — unused
 * Output:      void
 * Description: Called when the user presses Enter in the
 *              command entry bar.  Sends the command to parse,
 *              appends the response to the output panel, and
 *              clears the entry ready for the next command.
 *************************************************************/
static void on_cmd_activate(GtkEntry *entry, gpointer user_data)
{
    AppState   *st  = app_state_get();
    const char *txt = gtk_editable_get_text(GTK_EDITABLE(entry));
    char       *cmd;

    if (!txt || txt[0] == '\0') return;

    /* any length: a cut-off line would lose its newline, and parse
       would wait politely for the rest of it for ever */
    cmd = g_strdup_printf("%s\n", txt);
    app_output_append("< ");
    app_output_append(txt);
    app_output_append("\n");

    if (pipe_ask(cmd, st->response_buf, RESPONSE_BUFSIZE))
    {
        app_output_append(st->response_buf);

        /* a full buffer means there was more: say so, rather than
           let half a number pass for a whole one */
        if (strlen(st->response_buf) == RESPONSE_BUFSIZE - 1)
            app_output_append("\n(That answer is too long to show in full.)\n");
    }
    else
        app_output_append("(no response — is parse running?)\n");
    g_free(cmd);

    gtk_editable_set_text(GTK_EDITABLE(entry), "");
    app_status_set("Command sent: %s", txt);
}

/*************************************************************
 * Function:    on_module_selected
 * Input:       action    (GSimpleAction*) — the triggered action
 *              param     (GVariant*)      — string = command name
 *              user_data (gpointer)       — unused
 * Output:      void
 * Description: Called when the user selects a module from a
 *              category menu.  Looks up the ModuleDesc and
 *              calls input_form_load() to rebuild the left pane.
 *************************************************************/
static void on_module_selected(GSimpleAction *action, GVariant *param,
                                gpointer user_data)
{
    const char       *command = g_variant_get_string(param, NULL);
    const ModuleDesc *desc    = md_find(command);
    AppState         *st      = app_state_get();

    if (!desc) return;
    st->current_module = desc;
    input_form_load(desc, st->form_box);
    app_status_set("Module: %s", desc->label);
}

/*************************************************************
 * Function:    on_about
 * Input:       action    (GSimpleAction*) — unused
 *              param     (GVariant*)      — unused
 *              user_data (gpointer)       — unused
 * Output:      void
 * Description: Shows the About dialog with Mathrix version,
 *              parse version, and contact information.
 *************************************************************/
static void on_about(GSimpleAction *action, GVariant *param,
                     gpointer user_data)
{
    AppState  *st  = app_state_get();
    char       msg[512];
    GtkWidget *dialog;
    GtkWidget *lbl;
    GtkWidget *btn;
    GtkWidget *vbox;
    GtkWidget *hbox;
    GtkWidget *logo;

    snprintf(msg, sizeof(msg),
        "<big><b>Mathrix</b></big>  v%s\n\n"
        "Math &amp; Engineering Shell GUI\n\n"
        "Parse engine:  %s\n\n"
        "Contact:  bwilcutt@yahoo.com",
        MATHRIX_VERSION,
        st->parse_version[0] ? st->parse_version : "unknown");

    dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "About Mathrix");
    gtk_window_set_transient_for(GTK_WINDOW(dialog),
                                  GTK_WINDOW(st->window));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(dialog), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 520, 240);
    gtk_widget_add_css_class(dialog, "mathrix-dialog");

    /* ── headerbar so title always shows ── */
    {
        GtkWidget *hdr = gtk_header_bar_new();
        gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(hdr), TRUE);
        gtk_window_set_titlebar(GTK_WINDOW(dialog), hdr);
    }

    /* ── outer vertical box ── */
    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(vbox,  24);
    gtk_widget_set_margin_end(vbox,    24);
    gtk_widget_set_margin_top(vbox,    24);
    gtk_widget_set_margin_bottom(vbox, 24);

    /* ── horizontal box: text left, logo right ── */
    hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
    gtk_widget_set_vexpand(hbox, TRUE);

    /* text label */
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), msg);
    gtk_label_set_justify(GTK_LABEL(lbl), GTK_JUSTIFY_LEFT);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_widget_set_valign(lbl, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(hbox), lbl);

    /* logo — load from file next to the binary */
    logo = gtk_image_new_from_file("logo.png");
    gtk_image_set_pixel_size(GTK_IMAGE(logo), 175);
    gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(logo, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(hbox), logo);

    gtk_box_append(GTK_BOX(vbox), hbox);

    /* close button */
    btn = gtk_button_new_with_label("Close");
    gtk_widget_add_css_class(btn, "mathrix-run-btn");
    gtk_widget_set_halign(btn, GTK_ALIGN_CENTER);
    g_signal_connect_swapped(btn, "clicked",
                              G_CALLBACK(gtk_window_destroy), dialog);
    gtk_box_append(GTK_BOX(vbox), btn);

    gtk_window_set_child(GTK_WINDOW(dialog), vbox);
    gtk_window_present(GTK_WINDOW(dialog));
}

/* the manual's file name, looked for in the places listed in
   find_manual() below */
#define MANUAL_FILE  "Mathrix_User_Manual.pdf"

/*************************************************************
 * Function:    find_manual
 * Input:       out    (char*)  — receives the full path when found
 *              outlen (size_t) — capacity of out
 * Output:      gboolean — TRUE if the manual was found
 * Description: Looks for the manual in the same spirit as
 *              resolve_parse_path(): inside the snap first (its
 *              doc/ folder, where snapcraft.yaml installs it), then
 *              beside the Mathrix program itself, then in the
 *              folder Mathrix was started from (a dev build run
 *              from ~/FreeCode/Mathrix), then a normal install's
 *              documentation folder.  First one that exists wins.
 *************************************************************/
static gboolean find_manual(char *out, size_t outlen)
{
    const char *snap_dir = getenv("SNAP");
    char       *snap_doc = (snap_dir && snap_dir[0])
                           ? g_build_filename(snap_dir, "doc", NULL) : NULL;
    char       *exe_path = g_file_read_link("/proc/self/exe", NULL);
    char       *exe_dir  = exe_path ? g_path_get_dirname(exe_path) : NULL;
    char       *cwd      = g_get_current_dir();
    const char *dirs[4];
    int         n = 0;
    int         i;
    gboolean    found = FALSE;

    /* candidate folders, best first; a missing one is just skipped */
    if (snap_doc)                dirs[n++] = snap_doc;
    if (exe_dir)                 dirs[n++] = exe_dir;
    dirs[n++] = cwd;
    dirs[n++] = "/usr/share/doc/mathrix";

    for (i = 0; i < n && !found; i++)
    {
        snprintf(out, outlen, "%s/%s", dirs[i], MANUAL_FILE);
        found = g_file_test(out, G_FILE_TEST_IS_REGULAR);
    }

    g_free(snap_doc);
    g_free(exe_path);
    g_free(exe_dir);
    g_free(cwd);
    return found;
}

/*************************************************************
 * Function:    on_manual_opened
 * Input:       source    (GObject*)      — the GtkFileLauncher
 *              result    (GAsyncResult*) — outcome of the launch
 *              user_data (gpointer)      — unused
 * Output:      void
 * Description: Reports whether the PDF viewer actually started.
 *              The usual failure is a computer with no PDF viewer
 *              installed, which no amount of retrying will fix.
 *************************************************************/
static void on_manual_opened(GObject *source, GAsyncResult *result,
                             gpointer user_data)
{
    GError *err = NULL;

    (void)user_data;
    if (gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(source), result, &err))
        app_status_set("User manual opened");
    else
    {
        app_status_set("Could not open the user manual — is a PDF viewer installed?");
        g_clear_error(&err);
    }
    g_object_unref(source);
}

/*************************************************************
 * Function:    on_manual
 * Input:       action    (GSimpleAction*) — unused
 *              param     (GVariant*)      — unused
 *              user_data (gpointer)       — unused
 * Output:      void
 * Description: Help → User Manual.  Finds the PDF and hands it to
 *              the computer's own PDF viewer.  GtkFileLauncher goes
 *              through the desktop portal, so this works from inside
 *              the snap too.
 *************************************************************/
static void on_manual(GSimpleAction *action, GVariant *param,
                      gpointer user_data)
{
    AppState        *st = app_state_get();
    char             path[1024];
    GFile           *file;
    GtkFileLauncher *launcher;

    (void)action;
    (void)param;
    (void)user_data;

    if (!find_manual(path, sizeof(path)))
    {
        /* say what is missing and where it should go */
        app_status_set("User manual not found — put " MANUAL_FILE
                       " in the same folder as the Mathrix program");
        app_output_append("Could not find the user manual (" MANUAL_FILE ").\n"
                          "It belongs in the same folder as the Mathrix program.\n\n");
        return;
    }

    /* the launcher is freed in on_manual_opened once the viewer starts */
    file     = g_file_new_for_path(path);
    launcher = gtk_file_launcher_new(file);
    g_object_unref(file);
    gtk_file_launcher_launch(launcher, GTK_WINDOW(st->window), NULL,
                             on_manual_opened, NULL);
}

/*************************************************************
 * Function:    on_clear
 * Input:       action    (GSimpleAction*) — unused
 *              param     (GVariant*)      — unused
 *              user_data (gpointer)       — unused
 * Output:      void
 * Description: Clears the output panel.
 *************************************************************/
static void on_clear(GSimpleAction *action, GVariant *param,
                     gpointer user_data)
{
    app_output_clear();
    app_status_set("Output cleared");
}

/*************************************************************
 * Function:    set_save_menu_label
 * Input:       saving (gboolean) — TRUE while a file is open
 * Output:      void
 * Description: Swaps File menu item 0 between "Save output…" and
 *              "Close output".  Same action either way; the action
 *              looks at whether a file is open to decide what to do.
 *************************************************************/
static void set_save_menu_label(gboolean saving)
{
    if (!g_file_menu) return;
    g_menu_remove(g_file_menu, 0);
    g_menu_insert(g_file_menu, 0, saving ? CLOSE_LABEL : SAVE_LABEL, "app.saveout");
}

/*************************************************************
 * Function:    on_save_file_chosen
 * Input:       source    (GObject*)      — the GtkFileDialog
 *              result    (GAsyncResult*) — the user's choice
 *              user_data (gpointer)      — unused
 * Output:      void
 * Description: The file picker closed.  A file: open it and start
 *              saving.  Cancel: nothing changes.
 *************************************************************/
static void on_save_file_chosen(GObject *source, GAsyncResult *result,
                                gpointer user_data)
{
    GFile *file;
    char  *path;

    (void)user_data;
    file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, NULL);
    g_object_unref(source);
    if (!file) return;                  /* cancelled — fine, nothing to do */

    path = g_file_get_path(file);
    g_object_unref(file);
    if (!path)
    {
        app_status_set("That location can't be written to — pick a folder on this computer");
        return;
    }

    if (app_output_save_open(path))
    {
        set_save_menu_label(TRUE);
        app_status_set("Saving output to %s", path);
    }
    else
        app_status_set("Could not open %s for writing — check the folder's permissions", path);
    g_free(path);
}

/*************************************************************
 * Function:    on_save_output
 * Input:       action    (GSimpleAction*) — unused
 *              param     (GVariant*)      — unused
 *              user_data (gpointer)       — unused
 * Output:      void
 * Description: File → Save output… / Close output.  Not saving:
 *              open a file picker; everything that appears on the
 *              calculation screen from then on also goes into the
 *              chosen file.  Saving: close the file.
 *************************************************************/
static void on_save_output(GSimpleAction *action, GVariant *param,
                           gpointer user_data)
{
    AppState      *st = app_state_get();
    GtkFileDialog *dialog;
    char           path[sizeof(st->out_path)];

    (void)action;
    (void)param;
    (void)user_data;

    /* ── already saving: this is Close output ── */
    if (app_output_saving())
    {
        g_strlcpy(path, st->out_path, sizeof(path));
        app_output_save_close();
        set_save_menu_label(FALSE);
        app_status_set("Output saved to %s", path);
        return;
    }

    /* ── pick a file; the dialog is freed in on_save_file_chosen ── */
    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save output to");
    gtk_file_dialog_set_modal(dialog, TRUE);
    gtk_file_dialog_set_initial_name(dialog, "mathrix_output.txt");
    gtk_file_dialog_save(dialog, GTK_WINDOW(st->window), NULL,
                         on_save_file_chosen, NULL);
}

/*************************************************************
 * Function:    on_quit
 * Input:       action    (GSimpleAction*) — unused
 *              param     (GVariant*)      — unused
 *              user_data (gpointer)       — the GtkApplication
 * Output:      void
 * Description: Closes the saved-output file (if any) and the
 *              pipe, then quits the application.
 *************************************************************/
static void on_quit(GSimpleAction *action, GVariant *param,
                    gpointer user_data)
{
    app_output_save_close();            /* finish the saved file, if any */
    pipe_close();
    g_application_quit(G_APPLICATION(user_data));
}

/* ═══════════════════════════════════════════════════════════
   PARSE CONNECTION
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    resolve_parse_path
 * Input:       out    (char*)  — destination for the full path
 *              outlen (size_t) — capacity of out
 * Output:      const char* — out, holding the parse path to run
 * Description: Works out where the parse binary lives.  When
 *              Mathrix runs as a snap, snapd sets $SNAP to the
 *              snap's read-only install folder and parse sits at
 *              $SNAP/bin/parse beside us.  Otherwise (a normal
 *              /usr/bin install or a dev build) fall back to
 *              PARSE_BINARY from app_state.h.  Either way the
 *              installing computer's PATH is never consulted.
 *************************************************************/
static const char *resolve_parse_path(char *out, size_t outlen)
{
    const char *snap_dir = getenv("SNAP");

    /* inside a snap: parse ships in the same box, so look there
       first — /usr/bin is the host's, and the snap can't see it
       anyway, which is rather the point of a snap */
    if (snap_dir && snap_dir[0])
    {
        snprintf(out, outlen, "%s/bin/parse", snap_dir);
        return out;
    }

    /* not a snap: use the compiled-in location */
    snprintf(out, outlen, "%s", PARSE_BINARY);
    return out;
}

/*************************************************************
 * Function:    connect_to_parse
 * Input:       void
 * Output:      gboolean — TRUE on success, FALSE on failure
 * Description: Spawns the parse binary via pipe_open(), then
 *              consumes the startup prompt.  Returns FALSE and
 *              shows an error dialog if parse cannot be started.
 *************************************************************/
static gboolean connect_to_parse(void)
{
    AppState *st = app_state_get();
    char      startup[256];
    char      parse_path[512];

    /* pick the parse binary for this install (snap or /usr/bin) */
    resolve_parse_path(parse_path, sizeof(parse_path));

    if (!pipe_open(parse_path))
    {
        GtkWidget *dlg  = gtk_window_new();
        GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
        GtkWidget *lbl;
        GtkWidget *btn;
        char       errmsg[640];

        /* report the path we actually tried, not the default */
        snprintf(errmsg, sizeof(errmsg),
                 "Could not start parse binary:\n%s", parse_path);

        gtk_window_set_title(GTK_WINDOW(dlg), "Error");
        gtk_window_set_transient_for(GTK_WINDOW(dlg),
                                      GTK_WINDOW(st->window));
        gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
        gtk_window_set_resizable(GTK_WINDOW(dlg), FALSE);
        gtk_widget_add_css_class(dlg, "mathrix-dialog");

        {
            GtkWidget *hdr = gtk_header_bar_new();
            gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(hdr), TRUE);
            gtk_window_set_titlebar(GTK_WINDOW(dlg), hdr);
        }

        gtk_widget_set_margin_start(vbox,  24);
        gtk_widget_set_margin_end(vbox,    24);
        gtk_widget_set_margin_top(vbox,    24);
        gtk_widget_set_margin_bottom(vbox, 24);

        lbl = gtk_label_new(errmsg);
        gtk_box_append(GTK_BOX(vbox), lbl);

        btn = gtk_button_new_with_label("Close");
        gtk_widget_set_halign(btn, GTK_ALIGN_CENTER);
        g_signal_connect_swapped(btn, "clicked",
                                  G_CALLBACK(gtk_window_destroy), dlg);
        gtk_box_append(GTK_BOX(vbox), btn);

        gtk_window_set_child(GTK_WINDOW(dlg), vbox);
        gtk_window_present(GTK_WINDOW(dlg));
        return FALSE;
    }

    /* consume the startup prompt */
    pipe_recv(startup, sizeof(startup));
    return TRUE;
}

/*************************************************************
 * Function:    query_parse_version
 * Input:       void
 * Output:      void
 * Description: Sends "version\n" to parse and stores the
 *              response in app_state->parse_version for
 *              display in the About dialog.
 *************************************************************/
static void query_parse_version(void)
{
    AppState *st = app_state_get();
    char      buf[128];
    char     *nl;

    if (!pipe_transact("version\n", buf, sizeof(buf))) return;

    /* strip trailing newline */
    nl = strchr(buf, '\n');
    if (nl) *nl = '\0';
    strncpy(st->parse_version, buf, sizeof(st->parse_version) - 1);
}

/* ═══════════════════════════════════════════════════════════
   APPLICATION ACTIVATE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    on_activate
 * Input:       app       (GtkApplication*) — the application
 *              user_data (gpointer)         — unused
 * Output:      void
 * Description: Called by GTK when the application starts.
 *              Builds the complete main window, registers
 *              actions, applies CSS, connects to parse, and
 *              shows the window.
 *************************************************************/
static void on_activate(GtkApplication *app, gpointer user_data)
{
    AppState         *st;
    GtkWidget        *window;
    GtkWidget        *vbox;
    GtkCssProvider   *css;
    GSimpleAction    *act;
    const GActionEntry app_actions[] = {
        { "about",  on_about,  NULL, NULL, NULL },
        { "manual", on_manual, NULL, NULL, NULL },
        { "clear",  on_clear,  NULL, NULL, NULL },
        { "saveout", on_save_output, NULL, NULL, NULL },
        { "quit",   on_quit,   NULL, NULL, NULL },
        { "module", on_module_selected, "s", NULL, NULL },
    };

    app_state_init();
    st = app_state_get();

    /* ── main window ── */
    window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(window), "Mathrix");
    gtk_window_set_default_size(GTK_WINDOW(window), 1280, 700);
    st->window = window;

    /* ── CSS ── */
    css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, CSS);
    gtk_style_context_add_provider_for_display(
        gtk_widget_get_display(window),
        GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    /* ── actions ── */
    g_action_map_add_action_entries(G_ACTION_MAP(app),
        app_actions, G_N_ELEMENTS(app_actions), app);

    /* ── layout ── */
    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    build_menu_bar(vbox);
    build_command_bar(vbox);
    build_center_panes(vbox);
    build_status_bar(vbox);
    gtk_window_set_child(GTK_WINDOW(window), vbox);

    /* ── connect to parse ── */
    if (connect_to_parse())
    {
        query_parse_version();
        app_status_set("Connected to parse %s — ready",
                        st->parse_version);
        app_output_append("Mathrix v" MATHRIX_VERSION
                          " — parse engine connected\n\n");
    }
    else
    {
        app_status_set("ERROR: could not connect to parse");
    }

    gtk_window_present(GTK_WINDOW(window));
}

/* ═══════════════════════════════════════════════════════════
   MAIN
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    main
 * Input:       argc (int)    — argument count
 *              argv (char**) — argument vector
 * Output:      int — exit status
 * Description: Creates the GtkApplication, connects the
 *              activate signal, and runs the GTK main loop.
 *              On exit the saved-output file (if any) is closed
 *              and pipe_close() cleanly shuts down parse.
 *************************************************************/
int main(int argc, char *argv[])
{
    GtkApplication *app;
    int             status;

    app = gtk_application_new("com.mathrix.app",
                               G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    status = g_application_run(G_APPLICATION(app), argc, argv);
    app_output_save_close();            /* window closed with a file still open */
    pipe_close();
    g_object_unref(app);
    return status;
}
