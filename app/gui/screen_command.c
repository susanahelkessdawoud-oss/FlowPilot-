/* Screen: Command Runner (catalog Project 71). Runs ONE command through the engine's
 * RUN_COMMAND message (fork/exec/wait inside the engine; the GUI never spawns anything), streams
 * stdout/stderr live from `task_log` events and reports exit status / signal / resource usage
 * read back from the engine (GET_EXECUTION_STATUS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/util.h"
#include "gui.h"

typedef struct {
    fp_gui_app *app;
    GtkEntry *cmd;
    GtkEntry *cwd;
    GtkEntry *env;
    GtkSpinButton *timeout;
    GtkButton *run_btn;
    GtkButton *cancel_btn;
    GtkWidget *status_badge;
    GtkLabel *hint;
    GtkLabel *m_exit;
    GtkLabel *m_dur;
    GtkLabel *m_cpu;
    GtkLabel *m_mem;
    GtkTextBuffer *buf;
    GtkTextTag *tag_out;
    GtkTextTag *tag_err;
    GtkTextTag *tag_sys;
    GtkWidget *empty;
    int64_t exec_id; /* 0 = nothing running */
} cmd_view;

static cmd_view g_cmd;

static void set_running(bool running)
{
    gtk_widget_set_sensitive(GTK_WIDGET(g_cmd.run_btn), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(g_cmd.cancel_btn), running);
}

static void reset_metrics(void)
{
    gtk_label_set_text(g_cmd.m_exit, "—");
    gtk_label_set_text(g_cmd.m_dur, "—");
    gtk_label_set_text(g_cmd.m_cpu, "—");
    gtk_label_set_text(g_cmd.m_mem, "—");
}

static void append_line(const char *stream, const char *line)
{
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_cmd.buf, &end);
    GtkTextTag *tag = g_cmd.tag_out;
    const char *prefix = "";
    if (strcmp(stream, "stderr") == 0) {
        tag = g_cmd.tag_err;
        prefix = "[stderr] ";
    } else if (strcmp(stream, "system") == 0) {
        tag = g_cmd.tag_sys;
        prefix = "[system] ";
    }
    gtk_text_buffer_insert_with_tags(g_cmd.buf, &end, prefix, -1, g_cmd.tag_sys, NULL);
    gtk_text_buffer_insert_with_tags(g_cmd.buf, &end, line, -1, tag, NULL);
    gtk_text_buffer_insert(g_cmd.buf, &end, "\n", -1);
    gtk_widget_set_visible(g_cmd.empty, FALSE);
}

static void on_result_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok || !d || !json_object_has_member(d, "attempts")) {
        return;
    }
    JsonArray *at = json_object_get_array_member(d, "attempts");
    if (json_array_get_length(at) < 1) {
        return;
    }
    JsonObject *a = json_array_get_object_element(at, 0);
    char buf[128];
    if (json_object_has_member(a, "term_signal") &&
        !json_object_get_null_member(a, "term_signal")) {
        snprintf(buf, sizeof buf, "signal %d", (int)fp_json_int(a, "term_signal", 0));
    } else if (json_object_has_member(a, "exit_code") &&
               !json_object_get_null_member(a, "exit_code")) {
        snprintf(buf, sizeof buf, "%d", (int)fp_json_int(a, "exit_code", 0));
    } else {
        const char *err = fp_json_str(a, "error", "");
        snprintf(buf, sizeof buf, "%s", err[0] ? err : "did not start");
    }
    gtk_label_set_text(g_cmd.m_exit, buf);
    if (json_object_has_member(a, "max_rss_kb") && !json_object_get_null_member(a, "max_rss_kb")) {
        snprintf(buf, sizeof buf, "%lld ms user + %lld ms sys",
                 (long long)fp_json_int(a, "cpu_user_ms", 0),
                 (long long)fp_json_int(a, "cpu_sys_ms", 0));
        gtk_label_set_text(g_cmd.m_cpu, buf);
        snprintf(buf, sizeof buf, "%.1f MiB", (double)fp_json_int(a, "max_rss_kb", 0) / 1024.0);
        gtk_label_set_text(g_cmd.m_mem, buf);
    } else {
        gtk_label_set_text(g_cmd.m_cpu, "n/a");
        gtk_label_set_text(g_cmd.m_mem, "n/a");
    }
}

void fp_command_handle_event(const char *ev, JsonObject *pl)
{
    if (!g_cmd.app || g_cmd.exec_id == 0 || fp_json_int(pl, "execution_id", 0) != g_cmd.exec_id) {
        return;
    }
    if (strcmp(ev, "task_log") == 0) {
        append_line(fp_json_str(pl, "stream", "stdout"), fp_json_str(pl, "line", ""));
    } else if (strcmp(ev, "execution_finished") == 0) {
        const char *st = fp_json_str(pl, "status", "FAILED");
        fp_gui_update_state_badge(g_cmd.status_badge, st);
        char buf[64];
        snprintf(buf, sizeof buf, "%lld ms", (long long)fp_json_int(pl, "duration_ms", 0));
        gtk_label_set_text(g_cmd.m_dur, buf);
        gtk_label_set_text(g_cmd.hint, "Finished");
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "execution_id", g_cmd.exec_id);
        fp_gui_conn_call(g_cmd.app->conn, "GET_EXECUTION_STATUS", fp_json_object_node(p),
                         on_result_resp, NULL);
        g_cmd.exec_id = 0;
        set_running(false);
    }
}

static void on_run_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        set_running(false);
        fp_gui_update_state_badge(g_cmd.status_badge, "FAILED");
        gtk_label_set_text(g_cmd.hint, fp_json_str(d, "message", "Engine rejected the command"));
        fp_gui_toast(g_cmd.app, fp_json_str(d, "message", "Command rejected"), true);
        return;
    }
    g_cmd.exec_id = fp_json_int(d, "execution_id", 0);
    g_cmd.app->active_exec_id = g_cmd.exec_id;
}

static void on_run_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    fp_gui_app *app = g_cmd.app;
    if (!fp_gui_conn_is_connected(app->conn)) {
        fp_gui_toast(app, "Engine is not connected", true);
        return;
    }
    const char *text = gtk_editable_get_text(GTK_EDITABLE(g_cmd.cmd));
    gint argc = 0;
    gchar **argv = NULL;
    GError *gerr = NULL;
    /* g_shell_parse_argv only splits quotes/escapes into words; NO shell is ever run. */
    if (!text[0] || !g_shell_parse_argv(text, &argc, &argv, &gerr) || argc < 1) {
        gtk_label_set_text(g_cmd.hint, gerr ? gerr->message : "Enter a command to run");
        gtk_widget_add_css_class(GTK_WIDGET(g_cmd.cmd), "error");
        if (gerr) {
            g_error_free(gerr);
        }
        g_strfreev(argv);
        return;
    }
    gtk_widget_remove_css_class(GTK_WIDGET(g_cmd.cmd), "error");

    JsonObject *p = json_object_new();
    JsonArray *av = json_array_new();
    for (gint i = 0; i < argc; i++) {
        json_array_add_string_element(av, argv[i]);
    }
    g_strfreev(argv);
    json_object_set_array_member(p, "argv", av);
    const char *cwd = gtk_editable_get_text(GTK_EDITABLE(g_cmd.cwd));
    if (cwd[0]) {
        json_object_set_string_member(p, "cwd", cwd);
    }
    int t = gtk_spin_button_get_value_as_int(g_cmd.timeout);
    if (t > 0) {
        json_object_set_int_member(p, "timeout_ms", t);
    }
    const char *env = gtk_editable_get_text(GTK_EDITABLE(g_cmd.env));
    if (env[0]) {
        JsonObject *eo = json_object_new();
        gchar **parts = g_strsplit(env, ";", -1);
        for (gchar **s = parts; *s; s++) {
            gchar *eq = strchr(*s, '=');
            if (eq && eq != *s) {
                *eq = '\0';
                json_object_set_string_member(eo, *s, eq + 1);
            }
        }
        g_strfreev(parts);
        json_object_set_object_member(p, "env", eo);
    }

    gtk_text_buffer_set_text(g_cmd.buf, "", -1);
    gtk_widget_set_visible(g_cmd.empty, FALSE);
    reset_metrics();
    gtk_label_set_text(g_cmd.hint, "Running…");
    fp_gui_update_state_badge(g_cmd.status_badge, "RUNNING");
    set_running(true);
    fp_gui_conn_call(app->conn, "RUN_COMMAND", fp_json_object_node(p), on_run_resp, NULL);
}

static void on_cancel_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    if (!ok) {
        fp_gui_toast(g_cmd.app, fp_json_str(d, "message", "Cancel failed"), true);
    }
}

static void on_cancel_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    if (g_cmd.exec_id == 0) {
        return;
    }
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", g_cmd.exec_id);
    gtk_label_set_text(g_cmd.hint, "Cancelling (SIGTERM, then SIGKILL after the grace period)…");
    fp_gui_conn_call(g_cmd.app->conn, "CANCEL_WORKFLOW", fp_json_object_node(p), on_cancel_resp,
                     NULL);
}

static void on_cmd_activate(GtkEntry *e, gpointer ud)
{
    (void)e;
    if (gtk_widget_get_sensitive(GTK_WIDGET(g_cmd.run_btn))) {
        on_run_clicked(NULL, ud);
    }
}

static void on_clear_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    gtk_text_buffer_set_text(g_cmd.buf, "", -1);
    gtk_widget_set_visible(g_cmd.empty, TRUE);
}

static GtkWidget *field(const char *label, GtkWidget *w, const char *helper)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_add_css_class(l, "fp-field-label");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_box_append(GTK_BOX(b), l);
    gtk_box_append(GTK_BOX(b), w);
    if (helper) {
        GtkWidget *h = gtk_label_new(helper);
        gtk_widget_add_css_class(h, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(h), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(h), TRUE);
        gtk_box_append(GTK_BOX(b), h);
    }
    return b;
}

static GtkWidget *metric_tile(const char *title, const char *icon, GtkLabel **out)
{
    GtkWidget *t = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_add_css_class(t, "fp-card-flat");
    gtk_widget_add_css_class(t, "fp-tile");
    gtk_widget_set_hexpand(t, TRUE);
    GtkWidget *ic = fp_gui_icon(icon, 20);
    gtk_widget_add_css_class(ic, "fp-kpi-icon");
    gtk_widget_set_valign(ic, GTK_ALIGN_CENTER);
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *l = gtk_label_new(title);
    gtk_widget_add_css_class(l, "fp-kpi-lbl");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    *out = GTK_LABEL(gtk_label_new("—"));
    gtk_widget_add_css_class(GTK_WIDGET(*out), "fp-mono");
    gtk_label_set_xalign(*out, 0.0f);
    gtk_label_set_ellipsize(*out, PANGO_ELLIPSIZE_END);
    gtk_label_set_selectable(*out, TRUE);
    gtk_box_append(GTK_BOX(col), l);
    gtk_box_append(GTK_BOX(col), GTK_WIDGET(*out));
    gtk_box_append(GTK_BOX(t), ic);
    gtk_box_append(GTK_BOX(t), col);
    return t;
}

static GtkWidget *legend_item(const char *text, const char *css)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *d = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(d, "fp-dot");
    gtk_widget_add_css_class(d, css);
    gtk_widget_set_valign(d, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(d, 8, 8);
    GtkWidget *l = gtk_label_new(text);
    gtk_widget_add_css_class(l, "fp-muted");
    gtk_box_append(GTK_BOX(b), d);
    gtk_box_append(GTK_BOX(b), l);
    return b;
}

void fp_command_prefill_and_run(const char *cmdline)
{
    gtk_editable_set_text(GTK_EDITABLE(g_cmd.cmd), cmdline);
    on_run_clicked(NULL, NULL);
}

static void refresh_command(fp_gui_app *app)
{
    (void)app;
}

GtkWidget *fp_screen_command_new(fp_gui_app *app)
{
    memset(&g_cmd, 0, sizeof g_cmd);
    g_cmd.app = app;
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);
    gtk_widget_set_margin_top(root, 18);
    gtk_widget_set_margin_bottom(root, 16);

    GtkWidget *title = gtk_label_new("Command Runner");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_box_append(GTK_BOX(root), title);
    GtkWidget *sub = gtk_label_new(
        "Run a single program through the engine (fork → exec → wait). Output is captured live; "
        "the exit status, signal and resource usage come from the operating system.");
    gtk_widget_add_css_class(sub, "fp-page-sub");
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
    gtk_box_append(GTK_BOX(root), sub);

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(card, "fp-card");

    g_cmd.cmd = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_cmd.cmd, "ls -la /tmp");
    gtk_entry_set_icon_from_icon_name(g_cmd.cmd, GTK_ENTRY_ICON_PRIMARY,
                                      "utilities-terminal-symbolic");
    gtk_widget_set_hexpand(GTK_WIDGET(g_cmd.cmd), TRUE);
    g_signal_connect(g_cmd.cmd, "activate", G_CALLBACK(on_cmd_activate), NULL);
    gtk_box_append(GTK_BOX(card),
                   field("Command and arguments", GTK_WIDGET(g_cmd.cmd),
                         "Words are split like a shell would (quotes allowed) but no shell is "
                         "started: pipes, redirects and $VARIABLES are not interpreted."));

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    g_cmd.cwd = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_cmd.cwd, "(inherit engine directory)");
    gtk_widget_set_hexpand(GTK_WIDGET(g_cmd.cwd), TRUE);
    g_cmd.env = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_cmd.env, "KEY=VALUE;KEY2=VALUE2");
    gtk_widget_set_hexpand(GTK_WIDGET(g_cmd.env), TRUE);
    g_cmd.timeout = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 3600000, 100));
    gtk_box_append(GTK_BOX(row),
                   field("Working directory (absolute)", GTK_WIDGET(g_cmd.cwd), NULL));
    gtk_box_append(GTK_BOX(row), field("Extra environment", GTK_WIDGET(g_cmd.env), NULL));
    gtk_box_append(GTK_BOX(row), field("Timeout (ms, 0 = none)", GTK_WIDGET(g_cmd.timeout), NULL));
    gtk_box_append(GTK_BOX(card), row);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    g_cmd.run_btn =
        GTK_BUTTON(fp_gui_button("media-playback-start-symbolic", "Run Command", "fp-btn-primary"));
    g_signal_connect(g_cmd.run_btn, "clicked", G_CALLBACK(on_run_clicked), NULL);
    g_cmd.cancel_btn =
        GTK_BUTTON(fp_gui_button("process-stop-symbolic", "Cancel", "fp-btn-danger"));
    gtk_widget_set_sensitive(GTK_WIDGET(g_cmd.cancel_btn), FALSE);
    gtk_widget_set_tooltip_text(GTK_WIDGET(g_cmd.cancel_btn),
                                "Available while a command is running");
    g_signal_connect(g_cmd.cancel_btn, "clicked", G_CALLBACK(on_cancel_clicked), NULL);
    GtkWidget *clear = fp_gui_button("edit-clear-all-symbolic", "Clear Output", NULL);
    g_signal_connect(clear, "clicked", G_CALLBACK(on_clear_clicked), NULL);
    g_cmd.status_badge = fp_gui_make_badge("IDLE", "fp-badge-idle");
    g_cmd.hint = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_cmd.hint), "fp-muted");
    gtk_widget_set_hexpand(GTK_WIDGET(g_cmd.hint), TRUE);
    gtk_label_set_xalign(g_cmd.hint, 0.0f);
    gtk_box_append(GTK_BOX(actions), GTK_WIDGET(g_cmd.run_btn));
    gtk_box_append(GTK_BOX(actions), GTK_WIDGET(g_cmd.cancel_btn));
    gtk_box_append(GTK_BOX(actions), clear);
    gtk_box_append(GTK_BOX(actions), g_cmd.status_badge);
    gtk_box_append(GTK_BOX(actions), GTK_WIDGET(g_cmd.hint));
    gtk_box_append(GTK_BOX(card), actions);
    gtk_box_append(GTK_BOX(root), card);

    /* Result tiles: all values come from the engine / the OS */
    GtkWidget *tiles = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(tiles), TRUE);
    gtk_box_append(GTK_BOX(tiles),
                   metric_tile("EXIT STATUS", "utilities-terminal-symbolic", &g_cmd.m_exit));
    gtk_box_append(GTK_BOX(tiles),
                   metric_tile("DURATION", "document-open-recent-symbolic", &g_cmd.m_dur));
    gtk_box_append(GTK_BOX(tiles), metric_tile("CPU TIME", "system-run-symbolic", &g_cmd.m_cpu));
    gtk_box_append(GTK_BOX(tiles),
                   metric_tile("PEAK MEMORY", "drive-harddisk-symbolic", &g_cmd.m_mem));
    gtk_box_append(GTK_BOX(root), tiles);

    /* Output panel */
    GtkWidget *outcard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(outcard, "fp-card");
    gtk_widget_set_vexpand(outcard, TRUE);
    GtkWidget *oh = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    GtkWidget *ot = gtk_label_new("Output");
    gtk_widget_add_css_class(ot, "fp-section-title");
    gtk_widget_set_hexpand(ot, TRUE);
    gtk_label_set_xalign(GTK_LABEL(ot), 0.0f);
    gtk_box_append(GTK_BOX(oh), ot);
    gtk_box_append(GTK_BOX(oh), legend_item("stdout", "fp-dot-ok"));
    gtk_box_append(GTK_BOX(oh), legend_item("stderr", "fp-dot-warn"));
    gtk_box_append(GTK_BOX(oh), legend_item("system", "fp-dot-err"));
    gtk_box_append(GTK_BOX(outcard), oh);

    GtkWidget *tv = gtk_text_view_new();
    fp_gui_a11y_name(tv, "Command output");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(tv, "fp-log-view");
    g_cmd.buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    g_cmd.tag_out = gtk_text_buffer_create_tag(g_cmd.buf, "out", "foreground", "#DCE5F5", NULL);
    g_cmd.tag_err = gtk_text_buffer_create_tag(g_cmd.buf, "err", "foreground", "#FBBF24", NULL);
    g_cmd.tag_sys = gtk_text_buffer_create_tag(g_cmd.buf, "sys", "foreground", "#7DB2FF", NULL);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), tv);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_widget_set_size_request(sc, -1, 140);

    GtkWidget *ov = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(ov), sc);
    g_cmd.empty = gtk_label_new("No output yet. Enter a command above and press Run Command.");
    gtk_widget_add_css_class(g_cmd.empty, "fp-muted");
    gtk_widget_set_halign(g_cmd.empty, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(g_cmd.empty, GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(g_cmd.empty, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(ov), g_cmd.empty);
    gtk_widget_set_vexpand(ov, TRUE);
    gtk_box_append(GTK_BOX(outcard), ov);
    gtk_box_append(GTK_BOX(root), outcard);

    (void)refresh_command;
    return root;
}
