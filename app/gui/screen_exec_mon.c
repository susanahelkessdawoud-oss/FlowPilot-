/* Screen 4 (Execution Monitor — live task states, attempts, PIDs, exit/signal details & cancel)
 * and Screen 5 (Process Monitor — live /proc/<pid>/stat CPU%, RSS KiB, VSZ KiB, state). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/process.h"
#include "flowpilot/protocol.h"
#include "gui.h"

static void clear_box_list(GtkListBox *lb)
{
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(GTK_WIDGET(lb))) != NULL) {
        gtk_list_box_remove(lb, ch);
    }
}

static GtkWidget *cell(const char *text, int width, const char *css, float xalign)
{
    GtkWidget *l = gtk_label_new(text);
    if (width > 0) {
        gtk_widget_set_size_request(l, width, -1);
    } else {
        gtk_widget_set_hexpand(l, TRUE);
    }
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    if (css) {
        gtk_widget_add_css_class(l, css);
    }
    return l;
}

typedef struct {
    const char *title;
    int width; /* 0 = expands */
} col_def;

static GtkWidget *table_head(const col_def *cols, size_t n)
{
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(h, "fp-table-head");
    for (size_t i = 0; i < n; i++) {
        gtk_box_append(GTK_BOX(h), cell(cols[i].title, cols[i].width, "fp-field-label", 0.0f));
    }
    return h;
}

static GtkWidget *stat_tile(const char *title, GtkWidget *value)
{
    GtkWidget *t = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(t, "fp-card-flat");
    gtk_widget_add_css_class(t, "fp-tile");
    gtk_widget_set_hexpand(t, TRUE);
    GtkWidget *l = gtk_label_new(title);
    gtk_widget_add_css_class(l, "fp-kpi-lbl");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_widget_set_halign(value, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(t), l);
    gtk_box_append(GTK_BOX(t), value);
    return t;
}

static GtkLabel *value_label(const char *css)
{
    GtkLabel *l = GTK_LABEL(gtk_label_new("—"));
    gtk_widget_add_css_class(GTK_WIDGET(l), css);
    gtk_label_set_xalign(l, 0.0f);
    gtk_label_set_ellipsize(l, PANGO_ELLIPSIZE_END);
    return l;
}

/* =============================== Screen 4: Executions =============================== */

typedef struct {
    fp_gui_app *app;
    GtkSpinButton *exec_spin;
    GtkWidget *status_badge;
    GtkWidget *cancel_btn;
    GtkLabel *v_wf, *v_started, *v_dur, *v_policy, *v_conc;
    GtkLabel *c_running, *c_ok, *c_failed, *c_skipped, *c_pending;
    GtkListBox *task_list;
    GtkStack *stack;
} exec_view;

static exec_view g_ex;

static void set_count(GtkLabel *l, int n)
{
    char b[16];
    snprintf(b, sizeof b, "%d", n);
    gtk_label_set_text(l, b);
}

static void reset_summary(void)
{
    gtk_label_set_text(g_ex.v_wf, "—");
    gtk_label_set_text(g_ex.v_started, "—");
    gtk_label_set_text(g_ex.v_dur, "—");
    gtk_label_set_text(g_ex.v_policy, "—");
    gtk_label_set_text(g_ex.v_conc, "—");
    set_count(g_ex.c_running, 0);
    set_count(g_ex.c_ok, 0);
    set_count(g_ex.c_failed, 0);
    set_count(g_ex.c_skipped, 0);
    set_count(g_ex.c_pending, 0);
}

static void on_exec_status_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    clear_box_list(g_ex.task_list);
    if (!ok) {
        reset_summary();
        fp_gui_update_state_badge(g_ex.status_badge, "IDLE");
        gtk_widget_set_sensitive(g_ex.cancel_btn, FALSE);
        gtk_stack_set_visible_child_name(g_ex.stack, "empty");
        return;
    }
    gtk_stack_set_visible_child_name(g_ex.stack, "list");
    JsonObject *eo = json_object_get_object_member(d, "execution");
    const char *st = fp_json_str(eo, "status", "UNKNOWN");
    fp_gui_update_state_badge(g_ex.status_badge, st);
    gtk_widget_set_sensitive(g_ex.cancel_btn, strcmp(st, "RUNNING") == 0);

    char ts[32], b[64];
    fp_gui_format_ts(fp_json_int(eo, "started_at_ms", 0), ts, sizeof ts);
    gtk_label_set_text(g_ex.v_wf, fp_json_str(eo, "workflow_name", "—"));
    gtk_label_set_text(g_ex.v_started, ts);
    snprintf(b, sizeof b, "%lld ms", (long long)fp_json_int(eo, "duration_ms", 0));
    gtk_label_set_text(g_ex.v_dur, b);
    gtk_label_set_text(g_ex.v_policy, fp_json_str(eo, "failure_policy", "—"));
    snprintf(b, sizeof b, "%lld", (long long)fp_json_int(eo, "max_concurrency", 1));
    gtk_label_set_text(g_ex.v_conc, b);

    int n_run = 0, n_ok = 0, n_fail = 0, n_skip = 0, n_pend = 0;
    JsonArray *tasks = json_object_get_array_member(d, "tasks");
    for (guint i = 0; tasks && i < json_array_get_length(tasks); i++) {
        JsonObject *t = json_array_get_object_element(tasks, i);
        const char *tk = fp_json_str(t, "task_key", "");
        const char *nm = fp_json_str(t, "name", tk);
        const char *tst = fp_json_str(t, "state", "PENDING");
        int64_t att = fp_json_int(t, "attempts", 0);
        int64_t pid = fp_json_int(t, "pid", 0);

        if (strcmp(tst, "RUNNING") == 0 || strcmp(tst, "RETRY_WAIT") == 0) {
            n_run++;
        } else if (strcmp(tst, "SUCCEEDED") == 0) {
            n_ok++;
        } else if (strcmp(tst, "FAILED") == 0 || strcmp(tst, "TIMED_OUT") == 0 ||
                   strcmp(tst, "CANCELLED") == 0 || strcmp(tst, "INTERRUPTED") == 0) {
            n_fail++;
        } else if (strcmp(tst, "SKIPPED") == 0) {
            n_skip++;
        } else {
            n_pend++;
        }

        char res[200] = "";
        size_t u = 0;
        if (fp_json_has_int(t, "exit_code")) {
            u += (size_t)snprintf(res + u, sizeof res - u, "exit %lld",
                                  (long long)fp_json_int(t, "exit_code", 0));
        }
        if (fp_json_has_int(t, "term_signal")) {
            int sig = (int)fp_json_int(t, "term_signal", 0);
            u += (size_t)snprintf(res + u, sizeof res - u, "%ssignal %s (%d)", u ? ", " : "",
                                  fp_signal_name(sig), sig);
        }
        const char *err = fp_json_str(t, "error", NULL);
        if (err && *err) {
            snprintf(res + u, sizeof res - u, "%s%s", u ? " · " : "", err);
        }
        if (!res[0]) {
            snprintf(res, sizeof res, "—");
        }

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        gtk_widget_set_hexpand(left, TRUE);
        GtkWidget *nl = gtk_label_new(nm);
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(nl), PANGO_ELLIPSIZE_END);
        GtkWidget *kl = gtk_label_new(tk);
        gtk_widget_add_css_class(kl, "fp-mono");
        gtk_widget_add_css_class(kl, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(kl), 0.0f);
        gtk_box_append(GTK_BOX(left), nl);
        gtk_box_append(GTK_BOX(left), kl);
        gtk_box_append(GTK_BOX(row), left);

        GtkWidget *bdg = fp_gui_make_badge(tst, NULL);
        fp_gui_update_state_badge(bdg, tst);
        GtkWidget *bw = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(bw, 120, -1);
        gtk_widget_set_valign(bw, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(bw), bdg);
        gtk_box_append(GTK_BOX(row), bw);

        snprintf(b, sizeof b, "%lld", (long long)att);
        gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono", 0.0f));
        if (pid > 0) {
            snprintf(b, sizeof b, "%lld", (long long)pid);
        } else {
            snprintf(b, sizeof b, "—");
        }
        gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono", 0.0f));
        GtkWidget *rl = cell(res, 300, "fp-mono", 0.0f);
        gtk_widget_set_tooltip_text(rl, res);
        gtk_box_append(GTK_BOX(row), rl);
        gtk_list_box_append(g_ex.task_list, row);
    }
    set_count(g_ex.c_running, n_run);
    set_count(g_ex.c_ok, n_ok);
    set_count(g_ex.c_failed, n_fail);
    set_count(g_ex.c_skipped, n_skip);
    set_count(g_ex.c_pending, n_pend);
}

static void refresh_executions(fp_gui_app *app)
{
    if (app->active_exec_id > 0 &&
        gtk_spin_button_get_value_as_int(g_ex.exec_spin) != (int)app->active_exec_id) {
        gtk_spin_button_set_value(g_ex.exec_spin, (double)app->active_exec_id);
    }
    int64_t eid = gtk_spin_button_get_value_as_int(g_ex.exec_spin);
    if (eid <= 0) {
        on_exec_status_resp(NULL, false, NULL);
        return;
    }
    app->active_exec_id = eid;
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", eid);
    fp_gui_conn_call(app->conn, "GET_EXECUTION_STATUS", fp_json_object_node(p), on_exec_status_resp,
                     NULL);
}

static void on_exec_spin_changed(GtkSpinButton *s, gpointer ud)
{
    fp_gui_app *app = ud;
    app->active_exec_id = gtk_spin_button_get_value_as_int(s);
    refresh_executions(app);
}

static void on_cancel_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Cancel failed"), true);
        return;
    }
    fp_gui_toast(app, "Sent graceful cancellation (SIGTERM → grace → SIGKILL) to process groups",
                 false);
    refresh_executions(app);
}

static void do_cancel_exec(void *ud)
{
    fp_gui_app *app = ud;
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "execution_id", app->active_exec_id);
    fp_gui_conn_call(app->conn, "CANCEL_WORKFLOW", fp_json_object_node(p), on_cancel_resp, app);
}

static void on_cancel_exec_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    if (app->active_exec_id <= 0) {
        return;
    }
    fp_gui_confirm(app->win, "Cancel Running Execution",
                   "Send SIGTERM to all active task process groups (followed by SIGKILL if they do "
                   "not exit within the grace period)?",
                   do_cancel_exec, app);
}

static void on_open_logs_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    fp_gui_inspect_execution(app, app->active_exec_id, "logs");
}

static void on_exec_refresh_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    refresh_executions(ud);
}

GtkWidget *fp_screen_executions_new(fp_gui_app *app)
{
    memset(&g_ex, 0, sizeof g_ex);
    g_ex.app = app;
    app->refresh_executions = refresh_executions;

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 18);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);

    GtkWidget *top = fp_gui_wrap_row();
    GtkWidget *tcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(tcol, TRUE);
    GtkWidget *title = gtk_label_new("Execution Monitor");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    GtkWidget *sub = gtk_label_new("Live task states, attempts, PIDs, exit codes and signals. "
                                   "Updates as the engine reports events.");
    gtk_widget_add_css_class(sub, "fp-page-sub");
    gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_box_append(GTK_BOX(tcol), title);
    gtk_box_append(GTK_BOX(tcol), sub);

    g_ex.exec_spin = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 1000000, 1));
    gtk_widget_set_valign(GTK_WIDGET(g_ex.exec_spin), GTK_ALIGN_CENTER);
    g_signal_connect(g_ex.exec_spin, "value-changed", G_CALLBACK(on_exec_spin_changed), app);
    GtkWidget *el = gtk_label_new("Execution #");
    gtk_widget_add_css_class(el, "fp-field-label");

    g_ex.status_badge = fp_gui_make_badge("IDLE", "fp-badge-idle");
    gtk_widget_set_valign(g_ex.status_badge, GTK_ALIGN_CENTER);
    GtkWidget *b_ref = fp_gui_button("view-refresh-symbolic", "Refresh", NULL);
    GtkWidget *b_logs = fp_gui_button("text-x-generic-symbolic", "View Execution Logs", NULL);
    g_ex.cancel_btn = fp_gui_button("process-stop-symbolic", "Cancel Execution", "fp-btn-danger");
    gtk_widget_set_sensitive(g_ex.cancel_btn, FALSE);
    g_signal_connect(b_ref, "clicked", G_CALLBACK(on_exec_refresh_clicked), app);
    g_signal_connect(b_logs, "clicked", G_CALLBACK(on_open_logs_clicked), app);
    g_signal_connect(g_ex.cancel_btn, "clicked", G_CALLBACK(on_cancel_exec_clicked), app);

    GtkWidget *ctl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(ctl), el);
    gtk_box_append(GTK_BOX(ctl), GTK_WIDGET(g_ex.exec_spin));
    gtk_box_append(GTK_BOX(ctl), g_ex.status_badge);
    gtk_box_append(GTK_BOX(ctl), b_ref);
    gtk_box_append(GTK_BOX(ctl), b_logs);
    gtk_box_append(GTK_BOX(ctl), g_ex.cancel_btn);
    gtk_flow_box_append(GTK_FLOW_BOX(top), tcol);
    gtk_flow_box_append(GTK_FLOW_BOX(top), ctl);
    gtk_box_append(GTK_BOX(root), top);

    /* summary tiles — row 1: execution facts, row 2: live task counters */
    g_ex.v_wf = value_label("fp-section-title");
    g_ex.v_started = value_label("fp-mono");
    g_ex.v_dur = value_label("fp-mono");
    g_ex.v_policy = value_label("fp-mono");
    g_ex.v_conc = value_label("fp-mono");
    GtkWidget *r1 = fp_gui_tile_row();
    gtk_flow_box_append(GTK_FLOW_BOX(r1), stat_tile("WORKFLOW", GTK_WIDGET(g_ex.v_wf)));
    gtk_flow_box_append(GTK_FLOW_BOX(r1), stat_tile("STARTED", GTK_WIDGET(g_ex.v_started)));
    gtk_flow_box_append(GTK_FLOW_BOX(r1), stat_tile("DURATION", GTK_WIDGET(g_ex.v_dur)));
    gtk_flow_box_append(GTK_FLOW_BOX(r1), stat_tile("FAILURE POLICY", GTK_WIDGET(g_ex.v_policy)));
    gtk_flow_box_append(GTK_FLOW_BOX(r1), stat_tile("MAX CONCURRENCY", GTK_WIDGET(g_ex.v_conc)));
    gtk_box_append(GTK_BOX(root), r1);

    g_ex.c_running = value_label("fp-kpi-val");
    g_ex.c_ok = value_label("fp-kpi-val");
    g_ex.c_failed = value_label("fp-kpi-val");
    g_ex.c_skipped = value_label("fp-kpi-val");
    g_ex.c_pending = value_label("fp-kpi-val");
    GtkWidget *r2 = fp_gui_tile_row();
    gtk_flow_box_append(GTK_FLOW_BOX(r2), stat_tile("RUNNING", GTK_WIDGET(g_ex.c_running)));
    gtk_flow_box_append(GTK_FLOW_BOX(r2), stat_tile("SUCCEEDED", GTK_WIDGET(g_ex.c_ok)));
    gtk_flow_box_append(GTK_FLOW_BOX(r2),
                        stat_tile("FAILED / CANCELLED", GTK_WIDGET(g_ex.c_failed)));
    gtk_flow_box_append(GTK_FLOW_BOX(r2), stat_tile("SKIPPED", GTK_WIDGET(g_ex.c_skipped)));
    gtk_flow_box_append(GTK_FLOW_BOX(r2), stat_tile("PENDING", GTK_WIDGET(g_ex.c_pending)));
    gtk_box_append(GTK_BOX(root), r2);
    reset_summary();

    /* task table */
    static const col_def cols[] = {
        {"TASK", 0}, {"STATE", 120}, {"ATTEMPTS", 80}, {"PID", 80}, {"RESULT", 300}};
    GtkWidget *table = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(table, "fp-card");
    gtk_widget_set_vexpand(table, TRUE);
    gtk_box_append(GTK_BOX(table), table_head(cols, sizeof cols / sizeof *cols));
    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(lb, "fp-list");
    g_ex.task_list = GTK_LIST_BOX(lb);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), lb);
    GtkWidget *stk = gtk_stack_new();
    gtk_widget_set_vexpand(stk, TRUE);
    gtk_stack_add_named(GTK_STACK(stk), sc, "list");
    gtk_stack_add_named(GTK_STACK(stk),
                        fp_gui_empty_state("media-playback-start-symbolic", "No execution selected",
                                           "Pick an execution number above, or press Save & Run "
                                           "in the Workflow Designer to start one."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(stk), "empty");
    g_ex.stack = GTK_STACK(stk);
    gtk_box_append(GTK_BOX(table), stk);
    gtk_box_append(GTK_BOX(root), table);

    return root;
}

/* =============================== Screen 5: Process Monitor =============================== */

typedef struct {
    fp_gui_app *app;
    GtkListBox *proc_list;
    GtkStack *stack;
    GtkLabel *count;
    guint timer;
} mon_view;

static mon_view g_mon;

static void on_metrics_resp(void *ud, bool ok, JsonObject *d)
{
    (void)ud;
    clear_box_list(g_mon.proc_list);
    if (!ok) {
        return;
    }
    JsonArray *arr = json_object_get_array_member(d, "processes");
    guint n = arr ? json_array_get_length(arr) : 0;
    char cb[48];
    snprintf(cb, sizeof cb, "%u process%s", n, n == 1 ? "" : "es");
    gtk_label_set_text(g_mon.count, cb);
    gtk_stack_set_visible_child_name(g_mon.stack, n ? "list" : "empty");
    for (guint i = 0; i < n; i++) {
        JsonObject *p = json_array_get_object_element(arr, i);
        double cpu = json_object_has_member(p, "cpu_percent")
                         ? json_object_get_double_member(p, "cpu_percent")
                         : 0.0;
        char b[96];
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

        GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        gtk_widget_set_hexpand(left, TRUE);
        GtkWidget *nl = gtk_label_new(fp_json_str(p, "task_key", ""));
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(nl), PANGO_ELLIPSIZE_END);
        snprintf(b, sizeof b, "Exec #%lld · %s", (long long)fp_json_int(p, "execution_id", 0),
                 fp_json_str(p, "workflow_name", ""));
        GtkWidget *wl = gtk_label_new(b);
        gtk_widget_add_css_class(wl, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(wl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(wl), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(left), nl);
        gtk_box_append(GTK_BOX(left), wl);
        gtk_box_append(GTK_BOX(row), left);

        snprintf(b, sizeof b, "%lld", (long long)fp_json_int(p, "pid", 0));
        gtk_box_append(GTK_BOX(row), cell(b, 64, "fp-mono", 0.0f));
        snprintf(b, sizeof b, "%lld", (long long)fp_json_int(p, "ppid", 0));
        gtk_box_append(GTK_BOX(row), cell(b, 64, "fp-mono", 0.0f));
        gtk_box_append(GTK_BOX(row), cell(fp_json_str(p, "state", "?"), 56, "fp-mono", 0.0f));
        snprintf(b, sizeof b, "%lld ms", (long long)fp_json_int(p, "runtime_ms", 0));
        gtk_box_append(GTK_BOX(row), cell(b, 84, "fp-mono", 0.0f));
        snprintf(b, sizeof b, "%.1f %%", cpu);
        gtk_box_append(GTK_BOX(row), cell(b, 64, "fp-mono", 0.0f));
        snprintf(b, sizeof b, "%.1f MiB", (double)fp_json_int(p, "rss_kb", 0) / 1024.0);
        gtk_box_append(GTK_BOX(row), cell(b, 84, "fp-mono", 0.0f));
        snprintf(b, sizeof b, "%.1f MiB", (double)fp_json_int(p, "vsz_kb", 0) / 1024.0);
        gtk_box_append(GTK_BOX(row), cell(b, 84, "fp-mono", 0.0f));
        gtk_list_box_append(g_mon.proc_list, row);
    }
}

static void refresh_monitor(fp_gui_app *app)
{
    fp_gui_conn_call(app->conn, "GET_PROCESS_METRICS", NULL, on_metrics_resp, NULL);
}

/* Sample automatically while the screen is visible so metrics are live without clicking. */
static gboolean on_mon_tick(gpointer ud)
{
    fp_gui_app *app = ud;
    if (gtk_widget_get_mapped(GTK_WIDGET(g_mon.proc_list)) && fp_gui_conn_is_connected(app->conn)) {
        refresh_monitor(app);
    }
    return G_SOURCE_CONTINUE;
}

static void on_mon_refresh_btn(GtkButton *b, gpointer ud)
{
    (void)b;
    refresh_monitor(ud);
}

GtkWidget *fp_screen_monitor_new(fp_gui_app *app)
{
    memset(&g_mon, 0, sizeof g_mon);
    g_mon.app = app;
    app->refresh_monitor = refresh_monitor;

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 18);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *tcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(tcol, TRUE);
    GtkWidget *title = gtk_label_new("Process Monitor");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    GtkWidget *sub = gtk_label_new("Live OS processes started by the engine, sampled from "
                                   "/proc/<pid>/stat once per second while this page is open.");
    gtk_widget_add_css_class(sub, "fp-page-sub");
    gtk_label_set_wrap(GTK_LABEL(sub), TRUE);
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_box_append(GTK_BOX(tcol), title);
    gtk_box_append(GTK_BOX(tcol), sub);
    g_mon.count = GTK_LABEL(gtk_label_new("0 processes"));
    gtk_widget_add_css_class(GTK_WIDGET(g_mon.count), "fp-muted");
    GtkWidget *b_ref = fp_gui_button("view-refresh-symbolic", "Sample Now", NULL);
    g_signal_connect(b_ref, "clicked", G_CALLBACK(on_mon_refresh_btn), app);
    gtk_box_append(GTK_BOX(top), tcol);
    gtk_box_append(GTK_BOX(top), GTK_WIDGET(g_mon.count));
    gtk_box_append(GTK_BOX(top), b_ref);
    gtk_box_append(GTK_BOX(root), top);

    GtkWidget *note = gtk_label_new(
        "CPU % = Δ(utime+stime) / (Δ wall-clock × CLK_TCK) × 100, unnormalised: 100 % is one full "
        "core. Memory columns show resident set size (RSS) and virtual size (VSZ).");
    gtk_widget_add_css_class(note, "fp-muted");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0.0f);
    gtk_box_append(GTK_BOX(root), note);

    static const col_def cols[] = {
        {"TASK / EXECUTION", 0}, {"PID", 64}, {"PPID", 64}, {"STATE", 56},
        {"RUNTIME", 84},         {"CPU", 64}, {"RSS", 84},  {"VSZ", 84}};
    GtkWidget *table = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(table, "fp-card");
    gtk_widget_set_vexpand(table, TRUE);
    gtk_box_append(GTK_BOX(table), table_head(cols, sizeof cols / sizeof *cols));
    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(lb, "fp-list");
    g_mon.proc_list = GTK_LIST_BOX(lb);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), lb);
    GtkWidget *stk = gtk_stack_new();
    gtk_widget_set_vexpand(stk, TRUE);
    gtk_stack_add_named(GTK_STACK(stk), sc, "list");
    gtk_stack_add_named(GTK_STACK(stk),
                        fp_gui_empty_state("view-reveal-symbolic", "No running processes",
                                           "No child OS processes are running right now. Start a "
                                           "workflow or a command to watch live telemetry."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(stk), "empty");
    g_mon.stack = GTK_STACK(stk);
    gtk_box_append(GTK_BOX(table), stk);
    gtk_box_append(GTK_BOX(root), table);

    g_mon.timer = g_timeout_add_seconds(1, on_mon_tick, app);
    return root;
}
