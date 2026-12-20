/* Screen 3: Visual Workflow Designer — interactive Cairo DAG canvas (drag nodes,
 * connect/remove dependency edges, cycle & topological order feedback, critical path
 * highlighting) paired with a structured argv/env/timeout/retry task inspector. */
#include <cairo.h>
#include <math.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "flowpilot/graph.h"
#include "flowpilot/protocol.h"
#include "flowpilot/util.h"
#include "gui.h"

#define NODE_W 184.0
#define NODE_H 64.0

/* Live state of one task of the run currently shown (from real engine events) */
typedef struct {
    char state[20];
    int attempts;
    int pid;
    bool has_metrics;
    double cpu;
    int64_t rss_kb;
} rt_info;

typedef struct {
    fp_gui_app *app;
    GtkEntry *wf_name;
    GtkEntry *wf_desc;
    GtkSpinButton *wf_conc;
    GtkDropDown *wf_policy;
    GtkDrawingArea *canvas;
    GtkLabel *val_status;

    /* task inspector widgets */
    GtkEntry *t_id;
    GtkEntry *t_name;
    GtkEntry *t_exe;
    GtkEntry *t_args; /* newline/pipe separated structured tokens: one arg per '|' */
    GtkEntry *t_cwd;
    GtkEntry *t_env; /* KEY=VAL separated by ';' */
    GtkSpinButton *t_prio;
    GtkSpinButton *t_timeout;
    GtkSpinButton *t_retries;
    GtkCheckButton *t_retry_inherit; /* retries unset: use the default_retries setting */
    GtkCheckButton *t_allow_failure;
    GtkWidget *inspector; /* whole task form: disabled until a task node is selected */
    GtkSpinButton *t_rl_cpu;
    GtkSpinButton *t_rl_as_mb;
    GtkSpinButton *t_rl_nofile;
    GtkSpinButton *t_delay;
    GtkCheckButton *t_backoff;
    GtkSpinButton *t_est;
    GtkLabel *t_deps_lbl;

    /* live run overlay, bottom panel, inspector chrome */
    int64_t run_exec_id;
    int64_t run_wf_id;
    GHashTable *rt; /* task id -> rt_info */
    GtkTextBuffer *log_buf;
    GtkTextView *log_view;
    GtkLabel *run_title;
    GtkWidget *run_badge;
    GtkListBox *status_list;
    GtkStack *insp_stack;
    GtkLabel *t_title;
    GtkLabel *t_err;
    GtkNotebook *bottom;

    bool dragging;
    int drag_idx;
    double drag_start_x, drag_start_y;
    bool updating_form;
    bool has_cycle;
    bool on_crit[FP_MAX_TASKS];
} des_view;

static des_view g_des;

static void begin_run(int64_t eid, int64_t wf_id);
static void reset_run(void);
static void render_status(void);

static void ensure_wf(fp_gui_app *app)
{
    if (!app->designer_wf) {
        app->designer_wf = fp_workflow_new();
        app->designer_wf->name = fp_strdup("New Workflow");
        app->designer_wf_id = 0;
        app->selected_task_idx = -1;
        app->connect_from_idx = -1;
    }
}

static void rebuild_wf_index(fp_workflow *w)
{
    fp_ht_free(w->index, NULL);
    w->index = fp_ht_new();
    for (size_t i = 0; i < w->n_tasks; i++) {
        fp_ht_put(w->index, w->tasks[i].id, (void *)(uintptr_t)(i + 1));
    }
}

/* Sizes the canvas to the node bounding box (plus margin) so it scrolls instead of clipping. */
static void update_canvas_extent(void)
{
    fp_workflow *w = g_des.app->designer_wf;
    double mw = 320.0, mh = 200.0;
    for (size_t i = 0; w && i < w->n_tasks; i++) {
        mw = fmax(mw, w->tasks[i].x + NODE_W + 80.0);
        mh = fmax(mh, w->tasks[i].y + NODE_H + 80.0);
    }
    gtk_drawing_area_set_content_width(g_des.canvas, (int)mw);
    gtk_drawing_area_set_content_height(g_des.canvas, (int)mh);
}

static void update_validation_banner(void)
{
    update_canvas_extent();
    fp_workflow *w = g_des.app->designer_wf;
    memset(g_des.on_crit, 0, sizeof g_des.on_crit);
    g_des.has_cycle = false;
    if (!w) {
        return;
    }
    char err[256] = "";
    int rc = fp_workflow_check(w, err, sizeof err);
    if (rc != 0) {
        g_des.has_cycle = (rc == FP_ECYCLE);
        char msg[320];
        snprintf(msg, sizeof msg, "⚠ Invalid DAG: %s (execution blocked until fixed)", err);
        gtk_label_set_text(g_des.val_status, msg);
        gtk_widget_add_css_class(GTK_WIDGET(g_des.val_status), "fp-status-err");
        return;
    }
    gtk_widget_remove_css_class(GTK_WIDGET(g_des.val_status), "fp-status-err");
    fp_graph *g = NULL;
    if (fp_graph_from_workflow(w, &g) == 0) {
        size_t n = w->n_tasks ? w->n_tasks : 1;
        size_t *ord = calloc(n, sizeof *ord);
        size_t *cp = calloc(n, sizeof *cp);
        int64_t *dur = calloc(n, sizeof *dur);
        size_t nord = 0, ncp = 0;
        int64_t total_ms = 0;
        fp_graph_toposort(g, ord, &nord);
        for (size_t i = 0; i < w->n_tasks; i++) {
            dur[i] = w->tasks[i].estimated_ms > 0 ? w->tasks[i].estimated_ms : 0;
        }
        fp_graph_critical_path(g, dur, cp, &ncp, &total_ms);
        for (size_t i = 0; i < ncp; i++) {
            if (cp[i] < FP_MAX_TASKS) {
                g_des.on_crit[cp[i]] = true;
            }
        }
        char obuf[384] = "✓ Valid DAG  •  Topological Order: ";
        size_t u = strlen(obuf);
        for (size_t i = 0; i < nord && u < sizeof obuf - 80; i++) {
            u += (size_t)snprintf(obuf + u, sizeof obuf - u, "%s%s", i ? " → " : "",
                                  w->tasks[ord[i]].id);
        }
        if (w->n_tasks == 0) {
            snprintf(obuf, sizeof obuf, "✓ Empty workflow — click '+ Add Task' to add nodes.");
        } else {
            snprintf(obuf + u, sizeof obuf - u, "  •  Est. Critical Path: %lld ms (estimate only)",
                     (long long)total_ms);
        }
        gtk_label_set_text(g_des.val_status, obuf);
        free(ord);
        free(cp);
        free(dur);
        fp_graph_free(g);
    }
}

static void populate_task_inspector(void)
{
    g_des.updating_form = true;
    fp_workflow *w = g_des.app->designer_wf;
    int idx = g_des.app->selected_task_idx;
    if (!w || idx < 0 || (size_t)idx >= w->n_tasks) {
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_id), "");
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_name), "");
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_exe), "");
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_args), "");
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_cwd), "");
        gtk_editable_set_text(GTK_EDITABLE(g_des.t_env), "");
        gtk_label_set_text(g_des.t_deps_lbl, "Select a task node on the canvas to edit.");
        gtk_spin_button_set_value(g_des.t_prio, 0);
        gtk_spin_button_set_value(g_des.t_timeout, 0);
        gtk_spin_button_set_value(g_des.t_retries, 0);
        gtk_spin_button_set_value(g_des.t_delay, 0);
        gtk_spin_button_set_value(g_des.t_est, 0);
        gtk_spin_button_set_value(g_des.t_rl_cpu, 0);
        gtk_spin_button_set_value(g_des.t_rl_as_mb, 0);
        gtk_spin_button_set_value(g_des.t_rl_nofile, 0);
        gtk_check_button_set_active(g_des.t_allow_failure, false);
        gtk_check_button_set_active(g_des.t_retry_inherit, true);
        gtk_widget_set_sensitive(g_des.inspector, FALSE);
        gtk_stack_set_visible_child_name(g_des.insp_stack, "empty");
        g_des.updating_form = false;
        return;
    }
    gtk_widget_set_sensitive(g_des.inspector, TRUE);
    gtk_stack_set_visible_child_name(g_des.insp_stack, "form");
    const fp_task *t = &w->tasks[idx];
    gtk_label_set_text(g_des.t_title, t->name && t->name[0] ? t->name : t->id);
    gtk_label_set_text(g_des.t_err, "");
    gtk_widget_remove_css_class(GTK_WIDGET(g_des.t_id), "error");
    gtk_widget_remove_css_class(GTK_WIDGET(g_des.t_exe), "error");
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_id), t->id ? t->id : "");
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_name), t->name ? t->name : "");
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_exe), t->executable ? t->executable : "");
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_cwd), t->cwd ? t->cwd : "");

    /* join args with ' | ' */
    fp_buf ab;
    fp_buf_init(&ab);
    for (size_t i = 0; i < t->n_args; i++) {
        if (i) {
            fp_buf_append(&ab, " | ", 3);
        }
        fp_buf_append(&ab, t->args[i], strlen(t->args[i]));
    }
    fp_buf_append(&ab, "", 1);
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_args), ab.data ? ab.data : "");
    fp_buf_free(&ab);

    fp_buf eb;
    fp_buf_init(&eb);
    for (size_t i = 0; i < t->n_env; i++) {
        if (i) {
            fp_buf_append(&eb, ";", 1);
        }
        fp_buf_append(&eb, t->env[i], strlen(t->env[i]));
    }
    fp_buf_append(&eb, "", 1);
    gtk_editable_set_text(GTK_EDITABLE(g_des.t_env), eb.data ? eb.data : "");
    fp_buf_free(&eb);

    gtk_spin_button_set_value(g_des.t_prio, t->priority);
    gtk_spin_button_set_value(g_des.t_timeout, (double)t->timeout_ms);
    bool inherit = t->retries == FP_RETRIES_INHERIT;
    gtk_check_button_set_active(g_des.t_retry_inherit, inherit);
    gtk_spin_button_set_value(g_des.t_retries, inherit ? 0 : t->retries);
    gtk_widget_set_sensitive(GTK_WIDGET(g_des.t_retries), !inherit);
    gtk_check_button_set_active(g_des.t_allow_failure, t->allow_failure);
    gtk_spin_button_set_value(g_des.t_rl_cpu, (double)t->rlimit_cpu_s);
    gtk_spin_button_set_value(g_des.t_rl_as_mb, (double)(t->rlimit_as_bytes / (1024 * 1024)));
    gtk_spin_button_set_value(g_des.t_rl_nofile, (double)t->rlimit_nofile);
    gtk_spin_button_set_value(g_des.t_delay, (double)t->retry_delay_ms);
    gtk_check_button_set_active(g_des.t_backoff, t->backoff);
    gtk_spin_button_set_value(g_des.t_est, (double)t->estimated_ms);

    char dbuf[256] = "Depends on: ";
    if (t->n_deps == 0) {
        snprintf(dbuf, sizeof dbuf, "Depends on: (none — root task)");
    } else {
        size_t u = strlen(dbuf);
        for (size_t i = 0; i < t->n_deps && u < sizeof dbuf - 32; i++) {
            u += (size_t)snprintf(dbuf + u, sizeof dbuf - u, "%s%s", i ? ", " : "", t->deps[i]);
        }
    }
    gtk_label_set_text(g_des.t_deps_lbl, dbuf);
    g_des.updating_form = false;
}

static void refresh_designer(fp_gui_app *app)
{
    ensure_wf(app);
    if (g_des.run_wf_id != app->designer_wf_id) {
        reset_run();
    }
    g_des.updating_form = true;
    fp_workflow *w = app->designer_wf;
    gtk_editable_set_text(GTK_EDITABLE(g_des.wf_name), w->name ? w->name : "");
    gtk_editable_set_text(GTK_EDITABLE(g_des.wf_desc), w->description ? w->description : "");
    gtk_spin_button_set_value(g_des.wf_conc, w->max_concurrency);
    gtk_drop_down_set_selected(g_des.wf_policy, (guint)w->failure_policy);
    g_des.updating_form = false;

    populate_task_inspector();
    update_validation_banner();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

/* ---------------------------- Cairo DAG Canvas ---------------------------- */

static int hit_node(const fp_workflow *w, double x, double y)
{
    if (!w) {
        return -1;
    }
    for (int i = (int)w->n_tasks - 1; i >= 0; i--) {
        double nx = w->tasks[i].x, ny = w->tasks[i].y;
        if (x >= nx && x <= nx + NODE_W && y >= ny && y <= ny + NODE_H) {
            return i;
        }
    }
    return -1;
}

typedef struct {
    double bg[3], dot[3], card[3], card_sel[3], border[3], text[3], dim[3], edge[3], accent[3];
} des_pal;

static const des_pal PAL_DARK = {{0.043, 0.071, 0.133}, {0.30, 0.37, 0.50}, {0.082, 0.125, 0.208},
                                 {0.12, 0.20, 0.34},    {0.20, 0.27, 0.40}, {0.94, 0.96, 0.99},
                                 {0.62, 0.69, 0.80},    {0.42, 0.52, 0.70}, {0.31, 0.51, 0.96}};
static const des_pal PAL_LIGHT = {{0.94, 0.96, 0.985}, {0.68, 0.74, 0.83}, {1.0, 1.0, 1.0},
                                  {0.90, 0.94, 1.0},   {0.72, 0.78, 0.88}, {0.06, 0.10, 0.20},
                                  {0.33, 0.39, 0.52},  {0.45, 0.52, 0.66}, {0.15, 0.39, 0.92}};

/* Live run state -> colour + short label (the label keeps state readable without colour). */
static bool state_style(const char *s, double c[3], const char **label)
{
    static const struct {
        const char *name, *label;
        double rgb[3];
    } map[] = {
        {"RUNNING", "RUNNING", {0.31, 0.51, 0.96}},
        {"STARTING", "STARTING", {0.31, 0.51, 0.96}},
        {"SUCCEEDED", "SUCCESS", {0.13, 0.77, 0.37}},
        {"FAILED", "FAILED", {0.94, 0.27, 0.27}},
        {"TIMED_OUT", "TIMEOUT", {0.94, 0.27, 0.27}},
        {"SKIPPED", "SKIPPED", {0.58, 0.64, 0.74}},
        {"RETRY_WAIT", "RETRY", {0.96, 0.62, 0.04}},
        {"CANCELLED", "CANCELLED", {0.96, 0.62, 0.04}},
        {"INTERRUPTED", "STOPPED", {0.96, 0.62, 0.04}},
        {"READY", "READY", {0.58, 0.64, 0.74}},
        {"PENDING", "PENDING", {0.58, 0.64, 0.74}},
    };
    if (!s) {
        return false;
    }
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) {
        if (strcmp(map[i].name, s) == 0) {
            c[0] = map[i].rgb[0];
            c[1] = map[i].rgb[1];
            c[2] = map[i].rgb[2];
            *label = map[i].label;
            return true;
        }
    }
    return false;
}

/* Copies `s` into `out`, shortening with an ellipsis until it fits `maxw` pixels. */
static void fit_text(cairo_t *cr, const char *s, double maxw, char *out, size_t outsz)
{
    if (!s) {
        s = "";
    }
    snprintf(out, outsz, "%s", s);
    cairo_text_extents_t te;
    cairo_text_extents(cr, out, &te);
    if (te.x_advance <= maxw) {
        return;
    }
    for (glong n = g_utf8_strlen(s, -1) - 1; n > 0; n--) {
        const char *end = g_utf8_offset_to_pointer(s, n);
        char tmp[200];
        snprintf(tmp, sizeof tmp, "%.*s…", (int)(end - s), s);
        cairo_text_extents(cr, tmp, &te);
        if (te.x_advance <= maxw) {
            g_strlcpy(out, tmp, outsz);
            return;
        }
    }
    snprintf(out, outsz, "…");
}

static void centered_text(cairo_t *cr, const char *s, double cx, double y)
{
    cairo_text_extents_t te;
    cairo_text_extents(cr, s, &te);
    cairo_move_to(cr, cx - te.x_advance / 2.0, y);
    cairo_show_text(cr, s);
}

static void draw_arrow(cairo_t *cr, double x1, double y1, double x2, double y2)
{
    cairo_move_to(cr, x1, y1);
    double cx1 = x1 + fabs(x2 - x1) * 0.45 + 20.0;
    double cx2 = x2 - fabs(x2 - x1) * 0.45 - 20.0;
    cairo_curve_to(cr, cx1, y1, cx2, y2, x2, y2);
    cairo_stroke(cr);

    double ang = atan2(y2 - y1, x2 - cx2);
    double al = 10.0;
    cairo_move_to(cr, x2 + 4.0, y2);
    cairo_line_to(cr, x2 + 4.0 - al * cos(ang - 0.42), y2 - al * sin(ang - 0.42));
    cairo_line_to(cr, x2 + 4.0 - al * cos(ang + 0.42), y2 - al * sin(ang + 0.42));
    cairo_close_path(cr);
    cairo_fill(cr);
}

static void node_path(cairo_t *cr, double x, double y)
{
    double r = 10.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + NODE_W - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + NODE_W - r, y + NODE_H - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + NODE_H - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 1.5 * M_PI);
    cairo_close_path(cr);
}

static void on_canvas_draw(GtkDrawingArea *da, cairo_t *cr, int width, int height, gpointer ud)
{
    (void)da;
    (void)ud;
    const des_pal *P = fp_gui_is_light() ? &PAL_LIGHT : &PAL_DARK;
    cairo_set_source_rgb(cr, P->bg[0], P->bg[1], P->bg[2]);
    cairo_paint(cr);
    cairo_set_source_rgba(cr, P->dot[0], P->dot[1], P->dot[2], 0.55);
    for (int gx = 20; gx < width; gx += 24) {
        for (int gy = 20; gy < height; gy += 24) {
            cairo_rectangle(cr, gx, gy, 1.6, 1.6);
        }
    }
    cairo_fill(cr);

    fp_workflow *w = g_des.app->designer_wf;
    cairo_select_font_face(cr, "Ubuntu Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    if (!w || w->n_tasks == 0) {
        cairo_set_source_rgb(cr, P->text[0], P->text[1], P->text[2]);
        cairo_set_font_size(cr, 17.0);
        centered_text(cr, "Your canvas is empty", (double)width / 2.0, (double)height / 2.0 - 6.0);
        cairo_select_font_face(cr, "Ubuntu Sans", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_source_rgb(cr, P->dim[0], P->dim[1], P->dim[2]);
        cairo_set_font_size(cr, 12.5);
        centered_text(cr, "Pick a node from the library on the left, or press Add Task.",
                      (double)width / 2.0, (double)height / 2.0 + 16.0);
        return;
    }

    /* edges (prerequisite -> dependent) */
    for (size_t i = 0; i < w->n_tasks; i++) {
        const fp_task *t = &w->tasks[i];
        for (size_t d = 0; d < t->n_deps; d++) {
            int di = fp_workflow_task_index(w, t->deps[d]);
            if (di < 0) {
                continue;
            }
            const fp_task *src = &w->tasks[di];
            if (g_des.has_cycle) {
                cairo_set_source_rgb(cr, 0.94, 0.27, 0.27);
                cairo_set_line_width(cr, 2.4);
            } else if (g_des.on_crit[i] && g_des.on_crit[di]) {
                cairo_set_source_rgb(cr, 0.13, 0.77, 0.37);
                cairo_set_line_width(cr, 2.6);
            } else {
                cairo_set_source_rgb(cr, P->edge[0], P->edge[1], P->edge[2]);
                cairo_set_line_width(cr, 1.9);
            }
            draw_arrow(cr, src->x + NODE_W + 4.0, src->y + NODE_H / 2.0, t->x - 4.0,
                       t->y + NODE_H / 2.0);
        }
    }

    /* nodes */
    for (size_t i = 0; i < w->n_tasks; i++) {
        const fp_task *t = &w->tasks[i];
        bool sel = ((int)i == g_des.app->selected_task_idx);
        bool csrc = ((int)i == g_des.app->connect_from_idx);
        double x = t->x, y = t->y;
        const rt_info *ri = g_des.rt ? g_hash_table_lookup(g_des.rt, t->id) : NULL;
        double sc[3] = {P->border[0], P->border[1], P->border[2]};
        const char *slabel = NULL;
        /* A task that has not produced any engine event yet is waiting to run: while a run is
         * shown, draw it as PENDING (previously only tasks with an event entry got a label). */
        bool has_state = ri ? state_style(ri->state, sc, &slabel)
                            : (g_des.run_exec_id > 0 && state_style("PENDING", sc, &slabel));

        if (sel || csrc) { /* soft glow */
            node_path(cr, x, y);
            if (csrc) {
                cairo_set_source_rgba(cr, 0.96, 0.62, 0.04, 0.28);
            } else {
                cairo_set_source_rgba(cr, P->accent[0], P->accent[1], P->accent[2], 0.28);
            }
            cairo_set_line_width(cr, 7.0);
            cairo_stroke(cr);
        }
        node_path(cr, x, y);
        const double *fill = sel ? P->card_sel : P->card;
        cairo_set_source_rgb(cr, fill[0], fill[1], fill[2]);
        cairo_fill_preserve(cr);
        cairo_save(cr);
        cairo_clip(cr);
        if (has_state) {
            cairo_set_source_rgb(cr, sc[0], sc[1], sc[2]);
        } else if (g_des.on_crit[i]) {
            cairo_set_source_rgb(cr, 0.13, 0.77, 0.37);
        } else {
            cairo_set_source_rgb(cr, P->edge[0], P->edge[1], P->edge[2]);
        }
        cairo_rectangle(cr, x, y, 5.0, NODE_H);
        cairo_fill(cr);
        cairo_restore(cr);
        node_path(cr, x, y);

        if (csrc) {
            cairo_set_source_rgb(cr, 0.96, 0.62, 0.04);
            cairo_set_line_width(cr, 2.4);
        } else if (sel) {
            cairo_set_source_rgb(cr, P->accent[0], P->accent[1], P->accent[2]);
            cairo_set_line_width(cr, 2.2);
        } else if (has_state) {
            cairo_set_source_rgba(cr, sc[0], sc[1], sc[2], 0.85);
            cairo_set_line_width(cr, 1.6);
        } else {
            cairo_set_source_rgb(cr, P->border[0], P->border[1], P->border[2]);
            cairo_set_line_width(cr, 1.3);
        }
        cairo_stroke(cr);

        /* ports */
        for (int side = 0; side < 2; side++) {
            cairo_arc(cr, x + (side ? NODE_W : 0.0), y + NODE_H / 2.0, 4.5, 0.0, 2.0 * M_PI);
            cairo_set_source_rgb(cr, P->card[0], P->card[1], P->card[2]);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, P->edge[0], P->edge[1], P->edge[2]);
            cairo_set_line_width(cr, 1.6);
            cairo_stroke(cr);
        }

        char buf[96];
        cairo_select_font_face(cr, "Ubuntu Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 12.5);
        cairo_set_source_rgb(cr, P->text[0], P->text[1], P->text[2]);
        fit_text(cr, t->name && t->name[0] ? t->name : t->id, NODE_W - 28.0, buf, sizeof buf);
        cairo_move_to(cr, x + 14.0, y + 22.0);
        cairo_show_text(cr, buf);

        cairo_select_font_face(cr, "Ubuntu Sans Mono", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 10.5);
        cairo_set_source_rgb(cr, P->dim[0], P->dim[1], P->dim[2]);
        char sub[120];
        snprintf(sub, sizeof sub, "%s  p=%d", t->id, t->priority);
        fit_text(cr, sub, NODE_W - 28.0 - (has_state ? 62.0 : 0.0), buf, sizeof buf);
        cairo_move_to(cr, x + 14.0, y + 39.0);
        cairo_show_text(cr, buf);

        cairo_set_font_size(cr, 10.0);
        fit_text(cr, t->executable ? t->executable : "", NODE_W - 28.0, buf, sizeof buf);
        cairo_move_to(cr, x + 14.0, y + 54.0);
        cairo_show_text(cr, buf);

        if (has_state) {
            cairo_select_font_face(cr, "Ubuntu Sans", CAIRO_FONT_SLANT_NORMAL,
                                   CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 9.5);
            cairo_text_extents_t te;
            cairo_text_extents(cr, slabel, &te);
            double px = x + NODE_W - 12.0 - te.x_advance;
            cairo_arc(cr, px - 8.0, y + 36.0, 3.0, 0.0, 2.0 * M_PI);
            /* darker state colour for the pill text on the light card (contrast >= 4.5:1) */
            const double k = fp_gui_is_light() ? 0.62 : 1.0;
            cairo_set_source_rgb(cr, sc[0] * k, sc[1] * k, sc[2] * k);
            cairo_fill(cr);
            cairo_move_to(cr, px, y + 39.5);
            cairo_show_text(cr, slabel);
        }
    }

    if (gtk_widget_has_visible_focus(GTK_WIDGET(da))) { /* keyboard focus indicator */
        cairo_set_source_rgb(cr, P->accent[0], P->accent[1], P->accent[2]);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, 1.0, 1.0, width - 2.0, height - 2.0);
        cairo_stroke(cr);
    }

    if (g_des.app->connect_from_idx >= 0 && (size_t)g_des.app->connect_from_idx < w->n_tasks) {
        char hint[160];
        snprintf(hint, sizeof hint, "Connecting from “%s” — click the task that depends on it",
                 w->tasks[g_des.app->connect_from_idx].id);
        cairo_select_font_face(cr, "Ubuntu Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgb(cr, 0.96, 0.62, 0.04);
        cairo_move_to(cr, 14.0, (double)height - 14.0);
        cairo_show_text(cr, hint);
    }
}

static void toggle_edge(fp_workflow *w, int src_idx, int dst_idx);

void fp_designer_print_probe(GtkWidget *window)
{
    graphene_point_t in = GRAPHENE_POINT_INIT(0.f, 0.f);
    graphene_point_t out;
    fp_workflow *w = g_des.app->designer_wf;
    if (!w || !gtk_widget_compute_point(GTK_WIDGET(g_des.canvas), window, &in, &out)) {
        return;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        printf("PROBE node %zu %.0f %.0f\n", i, (double)out.x + w->tasks[i].x + NODE_W / 2.0,
               (double)out.y + w->tasks[i].y + NODE_H / 2.0);
    }
    fflush(stdout);
}

static gboolean on_canvas_key(GtkEventControllerKey *c, guint keyval, guint keycode,
                              GdkModifierType state, gpointer ud);

void fp_designer_script_select(int idx)
{
    fp_workflow *w = g_des.app ? g_des.app->designer_wf : NULL;
    if (w && idx >= 0 && (size_t)idx < w->n_tasks) {
        g_des.app->selected_task_idx = idx;
        populate_task_inspector();
        gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
    }
}

/* Verification aid: delivers a key press to the canvas key handler. */
void fp_designer_script_key(unsigned keyval, bool shift)
{
    gtk_widget_grab_focus(GTK_WIDGET(g_des.canvas));
    on_canvas_key(NULL, keyval, 0, shift ? GDK_SHIFT_MASK : 0, NULL);
}

void fp_designer_script_show_tab(int page)
{
    if (g_des.bottom) {
        gtk_notebook_set_current_page(g_des.bottom, page);
    }
}

void fp_designer_script_connect(int from_idx, int to_idx)
{
    if (g_des.app && g_des.app->designer_wf) {
        toggle_edge(g_des.app->designer_wf, from_idx, to_idx);
        gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
    }
}

static void toggle_edge(fp_workflow *w, int src_idx, int dst_idx)
{
    if (src_idx < 0 || dst_idx < 0 || src_idx == dst_idx) {
        return;
    }
    fp_task *dst = &w->tasks[dst_idx];
    const char *sid = w->tasks[src_idx].id;
    for (size_t i = 0; i < dst->n_deps; i++) {
        if (strcmp(dst->deps[i], sid) == 0) {
            /* remove existing dependency */
            free(dst->deps[i]);
            for (size_t k = i; k + 1 < dst->n_deps; k++) {
                dst->deps[k] = dst->deps[k + 1];
            }
            dst->n_deps--;
            return;
        }
    }
    fp_task_add_dep(dst, sid);
}

static void on_drag_begin(GtkGestureDrag *g, double x, double y, gpointer ud)
{
    (void)g;
    (void)ud;
    fp_workflow *w = g_des.app->designer_wf;
    int hit = hit_node(w, x, y);
    if (g_des.app->connect_from_idx >= 0 && hit >= 0) {
        toggle_edge(w, g_des.app->connect_from_idx, hit);
        g_des.app->connect_from_idx = -1;
        g_des.app->selected_task_idx = hit;
        populate_task_inspector();
        update_validation_banner();
        gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
        return;
    }
    gtk_widget_grab_focus(GTK_WIDGET(g_des.canvas));
    g_des.app->connect_from_idx = -1;
    g_des.app->selected_task_idx = hit;
    g_des.drag_idx = hit;
    if (hit >= 0) {
        g_des.dragging = true;
        g_des.drag_start_x = w->tasks[hit].x;
        g_des.drag_start_y = w->tasks[hit].y;
    }
    populate_task_inspector();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static void on_drag_update(GtkGestureDrag *g, double ox, double oy, gpointer ud)
{
    (void)g;
    (void)ud;
    if (!g_des.dragging || g_des.drag_idx < 0) {
        return;
    }
    fp_task *t = &g_des.app->designer_wf->tasks[g_des.drag_idx];
    t->x = fmax(8.0, g_des.drag_start_x + ox);
    t->y = fmax(8.0, g_des.drag_start_y + oy);
    update_canvas_extent();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static void on_drag_end(GtkGestureDrag *g, double ox, double oy, gpointer ud)
{
    (void)g;
    (void)ox;
    (void)oy;
    (void)ud;
    g_des.dragging = false;
    g_des.drag_idx = -1;
}

static void on_remove_task_clicked(GtkButton *b, gpointer ud);

/* Keyboard alternative to the mouse: arrows select a task, Shift+arrows move it, Enter completes
 * a connection started with "Connect/Toggle Edge", Escape cancels it, Delete removes the task. */
static gboolean on_canvas_key(GtkEventControllerKey *c, guint keyval, guint keycode,
                              GdkModifierType state, gpointer ud)
{
    (void)c;
    (void)keycode;
    (void)ud;
    fp_workflow *w = g_des.app->designer_wf;
    if (!w || w->n_tasks == 0) {
        return FALSE;
    }
    int sel = g_des.app->selected_task_idx;
    int dx = 0, dy = 0, step = 0;
    switch (keyval) {
    case GDK_KEY_Left:
    case GDK_KEY_Up:
        step = -1;
        dx = keyval == GDK_KEY_Left ? -16 : 0;
        dy = keyval == GDK_KEY_Up ? -16 : 0;
        break;
    case GDK_KEY_Right:
    case GDK_KEY_Down:
        step = 1;
        dx = keyval == GDK_KEY_Right ? 16 : 0;
        dy = keyval == GDK_KEY_Down ? 16 : 0;
        break;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_space:
        if (g_des.app->connect_from_idx >= 0 && sel >= 0 && sel != g_des.app->connect_from_idx) {
            toggle_edge(w, g_des.app->connect_from_idx, sel);
            g_des.app->connect_from_idx = -1;
            populate_task_inspector();
            update_validation_banner();
            gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
            return TRUE;
        }
        return FALSE;
    case GDK_KEY_Escape:
        if (g_des.app->connect_from_idx >= 0) {
            g_des.app->connect_from_idx = -1;
            gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
            return TRUE;
        }
        return FALSE;
    case GDK_KEY_Delete:
        if (sel >= 0) {
            on_remove_task_clicked(NULL, NULL);
            return TRUE;
        }
        return FALSE;
    default:
        return FALSE;
    }
    if ((state & GDK_SHIFT_MASK) && sel >= 0 && (size_t)sel < w->n_tasks) {
        fp_task *t = &w->tasks[sel];
        t->x = fmax(8.0, t->x + dx);
        t->y = fmax(8.0, t->y + dy);
        update_canvas_extent();
    } else {
        int n = (int)w->n_tasks;
        sel = sel < 0 ? (step > 0 ? 0 : n - 1) : (sel + step + n) % n;
        g_des.app->selected_task_idx = sel;
        populate_task_inspector();
    }
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
    return TRUE;
}

/* -------------------------- Form & Toolbar Actions ------------------------ */

static void sync_wf_header_from_ui(void)
{
    if (g_des.updating_form || !g_des.app->designer_wf) {
        return;
    }
    fp_workflow *w = g_des.app->designer_wf;
    free(w->name);
    w->name = fp_strdup(gtk_editable_get_text(GTK_EDITABLE(g_des.wf_name)));
    free(w->description);
    w->description = fp_strdup(gtk_editable_get_text(GTK_EDITABLE(g_des.wf_desc)));
    w->max_concurrency = gtk_spin_button_get_value_as_int(g_des.wf_conc);
    w->failure_policy = (fp_failure_policy)gtk_drop_down_get_selected(g_des.wf_policy);
    update_validation_banner();
}

static void replace_strv_split(char ***arr, size_t *n, const char *raw, const char *delim)
{
    for (size_t i = 0; i < *n; i++) {
        free((*arr)[i]);
    }
    free(*arr);
    *arr = NULL;
    *n = 0;
    if (!raw || !*raw) {
        return;
    }
    gchar **parts = g_strsplit(raw, delim, -1);
    for (int i = 0; parts && parts[i]; i++) {
        gchar *s = g_strstrip(parts[i]);
        if (*s) {
            *arr = realloc(*arr, (*n + 1) * sizeof **arr);
            (*arr)[(*n)++] = fp_strdup(s);
        }
    }
    g_strfreev(parts);
}

static void on_apply_task_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    fp_workflow *w = g_des.app->designer_wf;
    int idx = g_des.app->selected_task_idx;
    if (!w || idx < 0 || (size_t)idx >= w->n_tasks) {
        return;
    }
    fp_task *t = &w->tasks[idx];
    {
        const char *vid = gtk_editable_get_text(GTK_EDITABLE(g_des.t_id));
        const char *vexe = gtk_editable_get_text(GTK_EDITABLE(g_des.t_exe));
        const char *msg = NULL;
        GtkWidget *bad = NULL;
        gtk_widget_remove_css_class(GTK_WIDGET(g_des.t_id), "error");
        gtk_widget_remove_css_class(GTK_WIDGET(g_des.t_exe), "error");
        if (!vid || !*vid) {
            msg = "Task ID is required.";
            bad = GTK_WIDGET(g_des.t_id);
        } else {
            for (const char *c = vid; *c; c++) {
                if (!isalnum((unsigned char)*c) && *c != '_' && *c != '.' && *c != '-') {
                    msg = "Task ID may only contain letters, digits, '_', '.' and '-'.";
                    bad = GTK_WIDGET(g_des.t_id);
                    break;
                }
            }
        }
        if (!msg && (!vexe || !*vexe)) {
            msg = "Executable path / command is required.";
            bad = GTK_WIDGET(g_des.t_exe);
        }
        gtk_label_set_text(g_des.t_err, msg ? msg : "");
        if (msg) {
            gtk_widget_add_css_class(bad, "error");
            gtk_widget_grab_focus(bad);
            /* the inline message sits below the fold of the inspector: also toast it */
            fp_gui_toast(g_des.app, msg, true);
            return;
        }
    }
    const char *new_id = gtk_editable_get_text(GTK_EDITABLE(g_des.t_id));
    if (new_id && *new_id && strcmp(new_id, t->id) != 0) {
        int conflict = fp_workflow_task_index(w, new_id);
        if (conflict >= 0 && conflict != idx) {
            fp_gui_toast(g_des.app, "Task ID already exists in this workflow", true);
            return;
        }
        /* update references in other tasks' deps */
        for (size_t i = 0; i < w->n_tasks; i++) {
            for (size_t d = 0; d < w->tasks[i].n_deps; d++) {
                if (strcmp(w->tasks[i].deps[d], t->id) == 0) {
                    free(w->tasks[i].deps[d]);
                    w->tasks[i].deps[d] = fp_strdup(new_id);
                }
            }
        }
        free(t->id);
        t->id = fp_strdup(new_id);
        rebuild_wf_index(w);
    }
    free(t->name);
    t->name = fp_strdup(gtk_editable_get_text(GTK_EDITABLE(g_des.t_name)));
    free(t->executable);
    t->executable = fp_strdup(gtk_editable_get_text(GTK_EDITABLE(g_des.t_exe)));
    free(t->cwd);
    t->cwd = fp_strdup(gtk_editable_get_text(GTK_EDITABLE(g_des.t_cwd)));

    replace_strv_split(&t->args, &t->n_args, gtk_editable_get_text(GTK_EDITABLE(g_des.t_args)),
                       "|");
    replace_strv_split(&t->env, &t->n_env, gtk_editable_get_text(GTK_EDITABLE(g_des.t_env)), ";");

    t->priority = gtk_spin_button_get_value_as_int(g_des.t_prio);
    t->timeout_ms = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_timeout);
    t->retries = gtk_check_button_get_active(g_des.t_retry_inherit)
                     ? FP_RETRIES_INHERIT
                     : gtk_spin_button_get_value_as_int(g_des.t_retries);
    t->allow_failure = gtk_check_button_get_active(g_des.t_allow_failure);
    t->rlimit_cpu_s = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_rl_cpu);
    t->rlimit_as_bytes = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_rl_as_mb) * 1024 * 1024;
    t->rlimit_nofile = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_rl_nofile);
    t->retry_delay_ms = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_delay);
    t->backoff = gtk_check_button_get_active(g_des.t_backoff);
    t->estimated_ms = (int64_t)gtk_spin_button_get_value_as_int(g_des.t_est);

    update_validation_banner();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
    fp_gui_toast(g_des.app, "Applied task changes", false);
}

static void next_free_slot(const fp_workflow *w, double *ox, double *oy)
{
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 5; col++) {
            double x = 30.0 + (double)col * 236.0, y = 30.0 + (double)row * 100.0;
            bool clash = false;
            for (size_t i = 0; i < w->n_tasks; i++) {
                if (fabs(w->tasks[i].x - x) < NODE_W + 10.0 &&
                    fabs(w->tasks[i].y - y) < NODE_H + 10.0) {
                    clash = true;
                }
            }
            if (!clash) {
                *ox = x;
                *oy = y;
                return;
            }
        }
    }
    *ox = 30.0;
    *oy = 30.0 + 100.0 * (double)w->n_tasks;
}

/* Adds one ordinary, fully editable task (used by the toolbar and the node library). */
static void add_task_full(const char *name, const char *exe, const char *a1, const char *a2,
                          int est_ms)
{
    ensure_wf(g_des.app);
    fp_workflow *w = g_des.app->designer_wf;
    char id[32];
    int n = (int)w->n_tasks + 1;
    do {
        snprintf(id, sizeof id, "task_%d", n++);
    } while (fp_workflow_task_index(w, id) >= 0);

    fp_task t;
    fp_task_init(&t);
    t.id = fp_strdup(id);
    t.name = fp_strdup(name);
    t.executable = fp_strdup(exe);
    if (a1) {
        fp_task_add_arg(&t, a1);
    }
    if (a2) {
        fp_task_add_arg(&t, a2);
    }
    next_free_slot(w, &t.x, &t.y);
    t.estimated_ms = est_ms;
    fp_workflow_add_task(w, &t);
    fp_task_clear(&t);

    g_des.app->selected_task_idx = (int)w->n_tasks - 1;
    populate_task_inspector();
    update_validation_banner();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static void on_add_task_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    ensure_wf(g_des.app);
    char nm[48];
    snprintf(nm, sizeof nm, "Task %zu", g_des.app->designer_wf->n_tasks + 1);
    add_task_full(nm, "/bin/echo", nm, NULL, 100);
}

static void on_connect_dep_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    if (g_des.app->selected_task_idx < 0) {
        fp_gui_toast(g_des.app, "Select the prerequisite task first, then click Connect Edge",
                     true);
        return;
    }
    g_des.app->connect_from_idx = g_des.app->selected_task_idx;
    fp_gui_toast(g_des.app,
                 "Click target dependent task on canvas to add/remove edge (prerequisite → target)",
                 false);
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static void do_remove_task(void *ud)
{
    (void)ud;
    fp_workflow *w = g_des.app->designer_wf;
    int idx = g_des.app->selected_task_idx;
    if (!w || idx < 0 || (size_t)idx >= w->n_tasks) {
        return;
    }
    char *dead = fp_strdup(w->tasks[idx].id);
    fp_task_clear(&w->tasks[idx]);
    for (size_t i = (size_t)idx; i + 1 < w->n_tasks; i++) {
        w->tasks[i] = w->tasks[i + 1];
    }
    w->n_tasks--;
    for (size_t i = 0; i < w->n_tasks; i++) {
        fp_task *t = &w->tasks[i];
        for (size_t d = 0; d < t->n_deps;) {
            if (strcmp(t->deps[d], dead) == 0) {
                free(t->deps[d]);
                for (size_t k = d; k + 1 < t->n_deps; k++) {
                    t->deps[k] = t->deps[k + 1];
                }
                t->n_deps--;
            } else {
                d++;
            }
        }
    }
    free(dead);
    rebuild_wf_index(w);
    g_des.app->selected_task_idx = -1;
    populate_task_inspector();
    update_validation_banner();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static void on_remove_task_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    fp_workflow *w = g_des.app->designer_wf;
    int idx = g_des.app->selected_task_idx;
    if (!w || idx < 0 || (size_t)idx >= w->n_tasks) {
        fp_gui_toast(g_des.app, "Select a task on the canvas first", true);
        return;
    }
    char body[240];
    snprintf(body, sizeof body,
             "Remove task '%s' and every dependency edge that references it? This changes the "
             "workflow until you save it.",
             w->tasks[idx].id);
    fp_gui_confirm(g_des.app->win, "Remove task", body, do_remove_task, NULL);
}

static void on_save_wf_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Save failed"), true);
        return;
    }
    app->designer_wf_id = fp_json_int(d, "id", app->designer_wf_id);
    app->designer_wf->id = app->designer_wf_id;
    char msg[96];
    snprintf(msg, sizeof msg, "Saved workflow #%lld", (long long)app->designer_wf_id);
    fp_gui_toast(app, msg, false);
    if (app->refresh_workflows) {
        app->refresh_workflows(app);
    }
}

static void on_save_wf_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    sync_wf_header_from_ui();
    char err[256] = "";
    if (fp_workflow_check(app->designer_wf, err, sizeof err) != 0) {
        fp_gui_toast(app, err, true);
        return;
    }
    JsonObject *p = json_object_new();
    if (app->designer_wf_id > 0) {
        json_object_set_int_member(p, "id", app->designer_wf_id);
    }
    json_object_set_member(p, "workflow", fp_workflow_to_json(app->designer_wf));
    fp_gui_conn_call(app->conn, app->designer_wf_id > 0 ? "UPDATE_WORKFLOW" : "CREATE_WORKFLOW",
                     fp_json_object_node(p), on_save_wf_resp, app);
}

static void on_run_from_designer_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Execution rejected"), true);
        return;
    }
    int64_t eid = fp_json_int(d, "execution_id", 0);
    if (eid != g_des.run_exec_id) {
        begin_run(eid, app->designer_wf_id);
    }
    char msg[96];
    snprintf(msg, sizeof msg, "Execution #%lld started — live output is in the panel below",
             (long long)eid);
    fp_gui_toast(app, msg, false);
}

static void on_save_then_run_resp(void *ud, bool ok, JsonObject *d)
{
    fp_gui_app *app = ud;
    if (!ok) {
        fp_gui_toast(app, fp_json_str(d, "message", "Save failed"), true);
        return;
    }
    app->designer_wf_id = fp_json_int(d, "id", app->designer_wf_id);
    JsonObject *rp = json_object_new();
    json_object_set_int_member(rp, "workflow_id", app->designer_wf_id);
    fp_gui_conn_call(app->conn, "RUN_WORKFLOW", fp_json_object_node(rp), on_run_from_designer_resp,
                     app);
}

static void on_designer_run_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    fp_gui_app *app = ud;
    sync_wf_header_from_ui();
    char err[256] = "";
    if (fp_workflow_check(app->designer_wf, err, sizeof err) != 0) {
        fp_gui_toast(app, err, true);
        return;
    }
    JsonObject *p = json_object_new();
    if (app->designer_wf_id > 0) {
        json_object_set_int_member(p, "id", app->designer_wf_id);
    }
    json_object_set_member(p, "workflow", fp_workflow_to_json(app->designer_wf));
    fp_gui_conn_call(app->conn, app->designer_wf_id > 0 ? "UPDATE_WORKFLOW" : "CREATE_WORKFLOW",
                     fp_json_object_node(p), on_save_then_run_resp, app);
}

static void on_hdr_changed(GtkWidget *w, gpointer ud)
{
    (void)w;
    (void)ud;
    sync_wf_header_from_ui();
}

static void on_retry_inherit_toggled(GtkCheckButton *cb, gpointer ud)
{
    (void)ud;
    gtk_widget_set_sensitive(GTK_WIDGET(g_des.t_retries), !gtk_check_button_get_active(cb));
}

static GtkWidget *labeled_row(const char *lbl, GtkWidget *ctrl)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *l = gtk_label_new(lbl);
    gtk_widget_add_css_class(l, "fp-field-label");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_box_append(GTK_BOX(b), l);
    gtk_box_append(GTK_BOX(b), ctrl);
    gtk_widget_set_hexpand(b, TRUE);
    return b;
}

static GtkWidget *insp_section(const char *title)
{
    GtkWidget *l = gtk_label_new(title);
    gtk_widget_add_css_class(l, "fp-insp-section");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    return l;
}

static GtkWidget *two_cols(GtkWidget *a, GtkWidget *b)
{
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_set_homogeneous(GTK_BOX(r), TRUE);
    gtk_box_append(GTK_BOX(r), a);
    gtk_box_append(GTK_BOX(r), b);
    return r;
}

/* ------------------------------ Node library ------------------------------ */
/* Templates for ordinary tasks: each one inserts a normal, fully editable task that runs a
 * real, installed program. They add no task types; they only save typing. */
typedef struct {
    const char *cat, *name, *desc, *icon, *exe, *a1, *a2;
    int est_ms;
} lib_item;

static const lib_item LIB[] = {
    {"BASIC", "Shell command", "Run a command line via /bin/sh -c", "utilities-terminal-symbolic",
     "/bin/sh", "-c", "echo hello", 200},
    {"BASIC", "Echo message", "Print text with /bin/echo", "text-x-generic-symbolic", "/bin/echo",
     "Hello from FlowPilot", NULL, 50},
    {"BASIC", "Wait", "Pause one second with /bin/sleep", "document-open-recent-symbolic",
     "/bin/sleep", "1", NULL, 1000},
    {"SYSTEM", "Kernel info", "Show kernel and host with uname -a", "computer-symbolic",
     "/bin/uname", "-a", NULL, 50},
    {"SYSTEM", "Disk usage", "Report file-system usage with df -h", "drive-harddisk-symbolic",
     "/bin/df", "-h", NULL, 100},
    {"SYSTEM", "List directory", "List files with ls -la", "folder-symbolic", "/bin/ls", "-la",
     NULL, 50},
    {"SYSTEM", "Date and time", "Print the current date with /bin/date",
     "x-office-calendar-symbolic", "/bin/date", NULL, NULL, 50},
    {"TESTING", "Always succeeds", "/bin/true exits with status 0", "emblem-ok-symbolic",
     "/bin/true", NULL, NULL, 20},
    {"TESTING", "Always fails", "/bin/false exits with status 1", "dialog-error-symbolic",
     "/bin/false", NULL, NULL, 20},
};
#define LIB_N (sizeof LIB / sizeof LIB[0])

static GtkWidget *g_lib_btn[LIB_N];
static GtkWidget *g_lib_hdr[LIB_N]; /* category header shown before the first item of a group */

static void on_lib_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    const lib_item *it = &LIB[GPOINTER_TO_UINT(ud)];
    add_task_full(it->name, it->exe, it->a1, it->a2, it->est_ms);
}

static bool contains_ci(const char *hay, const char *needle_lc)
{
    char *h = g_utf8_strdown(hay, -1);
    bool r = g_strrstr(h, needle_lc) != NULL;
    g_free(h);
    return r;
}

static void on_lib_search_changed(GtkEditable *e, gpointer ud)
{
    (void)ud;
    char *q = g_utf8_strdown(gtk_editable_get_text(e), -1);
    g_strstrip(q);
    bool vis[LIB_N];
    for (size_t i = 0; i < LIB_N; i++) {
        vis[i] = !*q || contains_ci(LIB[i].name, q) || contains_ci(LIB[i].desc, q) ||
                 contains_ci(LIB[i].cat, q);
        gtk_widget_set_visible(g_lib_btn[i], vis[i]);
    }
    for (size_t i = 0; i < LIB_N; i++) {
        if (!g_lib_hdr[i]) {
            continue;
        }
        bool any = false;
        for (size_t j = i; j < LIB_N && strcmp(LIB[j].cat, LIB[i].cat) == 0; j++) {
            any = any || vis[j];
        }
        gtk_widget_set_visible(g_lib_hdr[i], any);
    }
    g_free(q);
}

static GtkWidget *build_library(void)
{
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(panel, "fp-card-flat");
    gtk_widget_set_size_request(panel, 204, -1);
    gtk_widget_set_margin_end(panel, 0);

    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_top(head, 12);
    gtk_widget_set_margin_start(head, 12);
    gtk_widget_set_margin_end(head, 12);
    GtkWidget *t = gtk_label_new("Node Library");
    gtk_widget_add_css_class(t, "fp-section-title");
    gtk_label_set_xalign(GTK_LABEL(t), 0.0f);
    GtkWidget *s = gtk_label_new("Click a template to add a task");
    gtk_widget_add_css_class(s, "fp-muted");
    gtk_label_set_xalign(GTK_LABEL(s), 0.0f);
    gtk_box_append(GTK_BOX(head), t);
    gtk_box_append(GTK_BOX(head), s);
    gtk_box_append(GTK_BOX(panel), head);

    GtkWidget *se = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(se), "Search nodes…");
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(se), GTK_ENTRY_ICON_PRIMARY, "edit-find-symbolic");
    gtk_widget_set_margin_start(se, 12);
    gtk_widget_set_margin_end(se, 12);
    fp_gui_a11y_name(se, "Search node library");
    g_signal_connect(se, "changed", G_CALLBACK(on_lib_search_changed), NULL);
    gtk_box_append(GTK_BOX(panel), se);

    GtkWidget *items = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_start(items, 10);
    gtk_widget_set_margin_end(items, 10);
    gtk_widget_set_margin_bottom(items, 10);
    const char *last_cat = "";
    for (size_t i = 0; i < LIB_N; i++) {
        if (strcmp(last_cat, LIB[i].cat) != 0) {
            GtkWidget *h = gtk_label_new(LIB[i].cat);
            gtk_widget_add_css_class(h, "fp-nav-section");
            gtk_label_set_xalign(GTK_LABEL(h), 0.0f);
            gtk_box_append(GTK_BOX(items), h);
            g_lib_hdr[i] = h;
            last_cat = LIB[i].cat;
        }
        GtkWidget *b = gtk_button_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *ic = fp_gui_icon(LIB[i].icon, 18);
        gtk_widget_add_css_class(ic, "fp-kpi-icon");
        gtk_widget_set_valign(ic, GTK_ALIGN_CENTER);
        GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *nl = gtk_label_new(LIB[i].name);
        gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
        GtkWidget *dl = gtk_label_new(LIB[i].desc);
        gtk_widget_add_css_class(dl, "fp-muted");
        gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(dl), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(dl), 22);
        gtk_box_append(GTK_BOX(col), nl);
        gtk_box_append(GTK_BOX(col), dl);
        gtk_box_append(GTK_BOX(row), ic);
        gtk_box_append(GTK_BOX(row), col);
        gtk_button_set_child(GTK_BUTTON(b), row);
        gtk_widget_add_css_class(b, "fp-lib-item");
        char tip[320];
        snprintf(tip, sizeof tip, "%s — runs %s", LIB[i].desc, LIB[i].exe);
        gtk_widget_set_tooltip_text(b, tip);
        g_signal_connect(b, "clicked", G_CALLBACK(on_lib_clicked), GUINT_TO_POINTER((guint)i));
        g_lib_btn[i] = b;
        gtk_box_append(GTK_BOX(items), b);
    }
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), items);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_box_append(GTK_BOX(panel), sc);
    return panel;
}

/* ------------------- live run overlay (real engine events) ------------------- */

static void log_append(const char *stream, const char *task, int64_t ts_ms, const char *line)
{
    GtkTextBuffer *buf = g_des.log_buf;
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    char ts[16] = "--:--:--";
    if (ts_ms > 0) {
        time_t sec = (time_t)(ts_ms / 1000);
        struct tm tmv;
        localtime_r(&sec, &tmv);
        strftime(ts, sizeof ts, "%H:%M:%S", &tmv);
    }
    const char *sev = strcmp(stream, "stderr") == 0   ? "ERR"
                      : strcmp(stream, "system") == 0 ? "SYS"
                                                      : "OUT";
    char head[96];
    snprintf(head, sizeof head, "%s  %s  %-14.14s  ", ts, sev, task ? task : "");
    gtk_text_buffer_insert_with_tags_by_name(buf, &end, head, -1, "dim", NULL);
    const char *tag = strcmp(stream, "stderr") == 0   ? "err"
                      : strcmp(stream, "system") == 0 ? "sys"
                                                      : "out";
    gtk_text_buffer_insert_with_tags_by_name(buf, &end, line ? line : "", -1, tag, NULL);
    gtk_text_buffer_insert(buf, &end, "\n", 1);
    if (gtk_text_buffer_get_line_count(buf) > 4000) {
        GtkTextIter s, e;
        gtk_text_buffer_get_start_iter(buf, &s);
        gtk_text_buffer_get_iter_at_line(buf, &e, 1000);
        gtk_text_buffer_delete(buf, &s, &e);
    }
    gtk_text_buffer_get_end_iter(buf, &end);
    GtkTextMark *m = gtk_text_buffer_get_mark(buf, "fp-end");
    if (m) {
        gtk_text_buffer_move_mark(buf, m, &end);
        gtk_text_view_scroll_to_mark(g_des.log_view, m, 0.0, FALSE, 0.0, 0.0);
    }
}

static void clear_children(GtkListBox *lb)
{
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(GTK_WIDGET(lb))) != NULL) {
        gtk_list_box_remove(lb, ch);
    }
}

static GtkWidget *cell(const char *text, int width, const char *css, float xalign)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_widget_set_size_request(l, width, -1);
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    if (css) {
        gtk_widget_add_css_class(l, css);
    }
    return l;
}

static void render_status(void)
{
    clear_children(g_des.status_list);
    fp_workflow *w = g_des.app->designer_wf;
    if (!w || w->n_tasks == 0 || g_des.run_exec_id == 0) {
        gtk_list_box_append(g_des.status_list,
                            fp_gui_empty_state("system-run-symbolic", "No run yet",
                                               "Press Save & Run to execute this workflow. Live "
                                               "task states and CPU / memory appear here."));
        return;
    }
    for (size_t i = 0; i < w->n_tasks; i++) {
        const rt_info *ri = g_hash_table_lookup(g_des.rt, w->tasks[i].id);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_box_append(GTK_BOX(row), cell(w->tasks[i].id, 190, "fp-mono", 0.0f));
        GtkWidget *badge = fp_gui_make_badge("PENDING", NULL);
        fp_gui_update_state_badge(badge, ri ? ri->state : "PENDING");
        GtkWidget *bw = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(bw, 130, -1);
        gtk_box_append(GTK_BOX(bw), badge);
        gtk_box_append(GTK_BOX(row), bw);
        char b[32];
        snprintf(b, sizeof b, "%d", ri ? ri->attempts : 0);
        gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono", 0.0f));
        if (ri && ri->pid > 0) {
            snprintf(b, sizeof b, "%d", ri->pid);
        } else {
            snprintf(b, sizeof b, "—");
        }
        gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono", 0.0f));
        if (ri && ri->has_metrics) {
            snprintf(b, sizeof b, "%.1f %%", ri->cpu);
            gtk_box_append(GTK_BOX(row), cell(b, 80, "fp-mono", 0.0f));
            snprintf(b, sizeof b, "%.1f MiB", (double)ri->rss_kb / 1024.0);
            gtk_box_append(GTK_BOX(row), cell(b, 100, "fp-mono", 0.0f));
        } else {
            gtk_box_append(GTK_BOX(row), cell("n/a", 80, "fp-muted", 0.0f));
            gtk_box_append(GTK_BOX(row), cell("n/a", 100, "fp-muted", 0.0f));
        }
        gtk_list_box_append(g_des.status_list, row);
    }
}

static void set_run_header(const char *title, const char *status)
{
    gtk_label_set_text(g_des.run_title, title);
    fp_gui_update_state_badge(g_des.run_badge, status);
}

static void clear_log_with_hint(const char *hint)
{
    gtk_text_buffer_set_text(g_des.log_buf, "", 0);
    if (hint) {
        GtkTextIter end;
        gtk_text_buffer_get_end_iter(g_des.log_buf, &end);
        gtk_text_buffer_insert_with_tags_by_name(g_des.log_buf, &end, hint, -1, "dim", NULL);
    }
}

static void reset_run(void)
{
    g_des.run_exec_id = 0;
    g_des.run_wf_id = g_des.app->designer_wf_id;
    g_hash_table_remove_all(g_des.rt);
    clear_log_with_hint("No execution yet — press Save & Run to run this workflow and watch its "
                        "live output here.");
    set_run_header("No execution yet", "IDLE");
    render_status();
}

static void begin_run(int64_t eid, int64_t wf_id)
{
    g_des.run_exec_id = eid;
    g_des.run_wf_id = wf_id;
    g_hash_table_remove_all(g_des.rt);
    clear_log_with_hint(NULL);
    char t[64];
    snprintf(t, sizeof t, "Execution #%lld", (long long)eid);
    set_run_header(t, "RUNNING");
    render_status();
    gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
}

static rt_info *rt_get(const char *key)
{
    rt_info *ri = g_hash_table_lookup(g_des.rt, key);
    if (!ri) {
        ri = g_new0(rt_info, 1);
        snprintf(ri->state, sizeof ri->state, "PENDING");
        g_hash_table_insert(g_des.rt, g_strdup(key), ri);
    }
    return ri;
}

void fp_designer_handle_event(const char *ev, JsonObject *p)
{
    if (!g_des.app || !g_des.rt) {
        return;
    }
    int64_t eid = fp_json_int(p, "execution_id", 0);
    if (strcmp(ev, "execution_started") == 0) {
        int64_t wf = fp_json_int(p, "workflow_id", 0);
        if (wf > 0 && wf == g_des.app->designer_wf_id) {
            begin_run(eid, wf);
        }
        return;
    }
    if (eid == 0 || eid != g_des.run_exec_id) {
        return;
    }
    if (strcmp(ev, "task_state") == 0) {
        rt_info *ri = rt_get(fp_json_str(p, "task_key", ""));
        snprintf(ri->state, sizeof ri->state, "%s", fp_json_str(p, "state", "PENDING"));
        ri->attempts = (int)fp_json_int(p, "attempts", ri->attempts);
        ri->pid = (int)fp_json_int(p, "pid", ri->pid);
        if (strcmp(ri->state, "RUNNING") != 0) {
            ri->has_metrics = ri->has_metrics && ri->pid > 0;
        }
        render_status();
        gtk_widget_queue_draw(GTK_WIDGET(g_des.canvas));
    } else if (strcmp(ev, "task_log") == 0) {
        log_append(fp_json_str(p, "stream", "stdout"), fp_json_str(p, "task_key", ""),
                   fp_json_int(p, "ts_ms", 0), fp_json_str(p, "line", ""));
    } else if (strcmp(ev, "task_metrics") == 0) {
        rt_info *ri = rt_get(fp_json_str(p, "task_key", ""));
        ri->has_metrics = true;
        ri->cpu = json_object_has_member(p, "cpu_percent")
                      ? json_object_get_double_member(p, "cpu_percent")
                      : 0.0;
        ri->rss_kb = fp_json_int(p, "rss_kb", 0);
        ri->pid = (int)fp_json_int(p, "pid", ri->pid);
        render_status();
    } else if (strcmp(ev, "execution_finished") == 0) {
        const char *st = fp_json_str(p, "status", "UNKNOWN");
        char t[64], msg[96];
        snprintf(t, sizeof t, "Execution #%lld", (long long)eid);
        set_run_header(t, st);
        snprintf(msg, sizeof msg, "execution finished: %s (%lld ms)", st,
                 (long long)fp_json_int(p, "duration_ms", 0));
        log_append("system", "engine", fp_wall_ms(), msg);
        render_status();
    }
}

static void on_open_in_monitor(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    if (g_des.run_exec_id > 0) {
        fp_gui_inspect_execution(g_des.app, g_des.run_exec_id, "executions");
    } else {
        fp_gui_toast(g_des.app, "No execution has been started from this workflow yet", true);
    }
}

static void on_clear_run_view(GtkButton *b, gpointer ud)
{
    (void)b;
    (void)ud;
    clear_log_with_hint(NULL);
}

static GtkWidget *build_bottom_panel(void)
{
    GtkWidget *nb = gtk_notebook_new();
    gtk_widget_add_css_class(nb, "fp-card-flat");
    gtk_widget_set_size_request(nb, -1, 130);
    g_des.bottom = GTK_NOTEBOOK(nb);

    /* tab 1: execution logs */
    GtkWidget *lv = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(lv, 8);
    gtk_widget_set_margin_bottom(lv, 8);
    gtk_widget_set_margin_start(lv, 10);
    gtk_widget_set_margin_end(lv, 10);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_des.run_title = GTK_LABEL(gtk_label_new("No execution yet"));
    gtk_widget_add_css_class(GTK_WIDGET(g_des.run_title), "fp-section-title");
    g_des.run_badge = fp_gui_make_badge("IDLE", "fp-badge-idle");
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *b_mon = fp_gui_button("find-location-symbolic", "Open in Monitor", "fp-btn-ghost");
    GtkWidget *b_clr = fp_gui_button("edit-clear-all-symbolic", "Clear", "fp-btn-ghost");
    g_signal_connect(b_mon, "clicked", G_CALLBACK(on_open_in_monitor), NULL);
    g_signal_connect(b_clr, "clicked", G_CALLBACK(on_clear_run_view), NULL);
    gtk_box_append(GTK_BOX(bar), GTK_WIDGET(g_des.run_title));
    gtk_box_append(GTK_BOX(bar), g_des.run_badge);
    gtk_box_append(GTK_BOX(bar), sp);
    gtk_box_append(GTK_BOX(bar), b_mon);
    gtk_box_append(GTK_BOX(bar), b_clr);
    gtk_box_append(GTK_BOX(lv), bar);

    GtkWidget *tv = gtk_text_view_new();
    fp_gui_a11y_name(tv, "Execution log of the current run");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(tv, "fp-log-view");
    g_des.log_view = GTK_TEXT_VIEW(tv);
    g_des.log_buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_create_tag(g_des.log_buf, "dim", "foreground", "#7F8FAE", NULL);
    gtk_text_buffer_create_tag(g_des.log_buf, "out", "foreground", "#DCE5F5", NULL);
    gtk_text_buffer_create_tag(g_des.log_buf, "err", "foreground", "#FBBF24", NULL);
    gtk_text_buffer_create_tag(g_des.log_buf, "sys", "foreground", "#7DB2FF", "style",
                               PANGO_STYLE_ITALIC, NULL);
    GtkTextIter it;
    gtk_text_buffer_get_end_iter(g_des.log_buf, &it);
    gtk_text_buffer_create_mark(g_des.log_buf, "fp-end", &it, FALSE);
    GtkWidget *lsc = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(lsc, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(lsc), tv);
    gtk_box_append(GTK_BOX(lv), lsc);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), lv, gtk_label_new("Execution Logs"));

    /* tab 2: task status & metrics */
    GtkWidget *sv = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *hd = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_start(hd, 12);
    const struct {
        const char *t;
        int w;
    } cols[] = {{"TASK", 190}, {"STATE", 130}, {"ATTEMPTS", 80},
                {"PID", 80},   {"CPU", 80},    {"MEMORY", 100}};
    for (size_t i = 0; i < sizeof cols / sizeof *cols; i++) {
        gtk_box_append(GTK_BOX(hd), cell(cols[i].t, cols[i].w, "fp-field-label", 0.0f));
    }
    gtk_widget_add_css_class(hd, "fp-table-head");
    gtk_box_append(GTK_BOX(sv), hd);
    GtkWidget *lb = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_NONE);
    g_des.status_list = GTK_LIST_BOX(lb);
    GtkWidget *ssc = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(ssc, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(ssc), lb);
    gtk_box_append(GTK_BOX(sv), ssc);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), sv, gtk_label_new("Task Status & Metrics"));
    return nb;
}

/* --------------------------------- screen --------------------------------- */

GtkWidget *fp_screen_designer_new(fp_gui_app *app)
{
    g_des.app = app;
    g_des.drag_idx = -1;
    g_des.rt = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    app->refresh_designer = refresh_designer;
    ensure_wf(app);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 18);
    gtk_widget_set_margin_bottom(root, 14);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);

    /* Title row: title + live validation line (left), actions (right) */
    GtkWidget *top = fp_gui_wrap_row();
    GtkWidget *tcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(tcol, TRUE);
    GtkWidget *title = gtk_label_new("Workflow Designer");
    gtk_widget_add_css_class(title, "fp-page-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    g_des.val_status = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_des.val_status), "fp-page-sub");
    gtk_label_set_xalign(g_des.val_status, 0.0f);
    gtk_label_set_ellipsize(g_des.val_status, PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(tcol), title);
    gtk_box_append(GTK_BOX(tcol), GTK_WIDGET(g_des.val_status));

    GtkWidget *b_add = fp_gui_button("list-add-symbolic", "Add Task", NULL);
    GtkWidget *b_edge = fp_gui_button("insert-link-symbolic", "Connect/Toggle Edge", NULL);
    GtkWidget *b_del = fp_gui_button("user-trash-symbolic", "Remove Task", "fp-btn-danger");
    GtkWidget *b_save = fp_gui_button("document-save-symbolic", "Save", NULL);
    GtkWidget *b_run =
        fp_gui_button("media-playback-start-symbolic", "Save & Run", "fp-btn-primary");
    gtk_widget_set_tooltip_text(b_edge, "Select the prerequisite task, press this, then click the "
                                        "dependent task (click again to remove the edge)");
    g_signal_connect(b_add, "clicked", G_CALLBACK(on_add_task_clicked), NULL);
    g_signal_connect(b_edge, "clicked", G_CALLBACK(on_connect_dep_clicked), NULL);
    g_signal_connect(b_del, "clicked", G_CALLBACK(on_remove_task_clicked), NULL);
    g_signal_connect(b_save, "clicked", G_CALLBACK(on_save_wf_clicked), app);
    g_signal_connect(b_run, "clicked", G_CALLBACK(on_designer_run_clicked), app);
    GtkWidget *acts = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(acts), b_add);
    gtk_box_append(GTK_BOX(acts), b_edge);
    gtk_box_append(GTK_BOX(acts), b_del);
    gtk_box_append(GTK_BOX(acts), b_save);
    gtk_box_append(GTK_BOX(acts), b_run);
    gtk_flow_box_append(GTK_FLOW_BOX(top), tcol);
    gtk_flow_box_append(GTK_FLOW_BOX(top), acts);
    gtk_box_append(GTK_BOX(root), top);

    /* Workflow metadata */
    GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_add_css_class(meta, "fp-card-flat");
    gtk_widget_set_margin_bottom(meta, 0);
    g_des.wf_name = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_des.wf_name, "Workflow name");
    fp_gui_a11y_name(GTK_WIDGET(g_des.wf_name), "Workflow name");
    gtk_widget_set_hexpand(GTK_WIDGET(g_des.wf_name), TRUE);
    g_des.wf_desc = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_des.wf_desc, "Description (optional)");
    fp_gui_a11y_name(GTK_WIDGET(g_des.wf_desc), "Workflow description");
    gtk_widget_set_hexpand(GTK_WIDGET(g_des.wf_desc), TRUE);
    g_des.wf_conc = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(1, 64, 1));
    gtk_widget_set_tooltip_text(GTK_WIDGET(g_des.wf_conc),
                                "Maximum tasks of this workflow running at once");
    /* M1: three first-class policies (RETRY_THEN_APPLY_POLICY is only a legacy input alias) */
    static const char *const pols[] = {"STOP_WORKFLOW", "CONTINUE_INDEPENDENT", "SKIP_DEPENDENTS",
                                       NULL};
    g_des.wf_policy = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(pols));
    gtk_widget_set_tooltip_text(GTK_WIDGET(g_des.wf_policy),
                                "What happens to the rest of the workflow when a task fails "
                                "after its retries");
    g_signal_connect(g_des.wf_name, "changed", G_CALLBACK(on_hdr_changed), NULL);
    g_signal_connect(g_des.wf_desc, "changed", G_CALLBACK(on_hdr_changed), NULL);
    g_signal_connect(g_des.wf_conc, "value-changed", G_CALLBACK(on_hdr_changed), NULL);
    g_signal_connect(g_des.wf_policy, "notify::selected", G_CALLBACK(on_hdr_changed), NULL);
    gtk_box_append(GTK_BOX(meta), GTK_WIDGET(g_des.wf_name));
    gtk_box_append(GTK_BOX(meta), GTK_WIDGET(g_des.wf_desc));
    GtkWidget *cl = gtk_label_new("Max concurrency");
    gtk_widget_add_css_class(cl, "fp-field-label");
    gtk_box_append(GTK_BOX(meta), cl);
    gtk_box_append(GTK_BOX(meta), GTK_WIDGET(g_des.wf_conc));
    GtkWidget *pl = gtk_label_new("On failure");
    gtk_widget_add_css_class(pl, "fp-field-label");
    gtk_box_append(GTK_BOX(meta), pl);
    gtk_box_append(GTK_BOX(meta), GTK_WIDGET(g_des.wf_policy));
    gtk_box_append(GTK_BOX(root), meta);

    /* Canvas */
    GtkWidget *da = gtk_drawing_area_new();
    gtk_widget_set_hexpand(da, TRUE);
    gtk_widget_set_vexpand(da, TRUE);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(da), 160);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(da), 200);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(da), on_canvas_draw, NULL, NULL);
    g_des.canvas = GTK_DRAWING_AREA(da);
    GtkGesture *drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), NULL);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), NULL);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end), NULL);
    gtk_widget_add_controller(da, GTK_EVENT_CONTROLLER(drag));
    gtk_widget_set_focusable(da, TRUE);
    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_canvas_key), NULL);
    gtk_widget_add_controller(da, kc);
    fp_gui_a11y_name(da, "Workflow canvas");
    gtk_accessible_update_property(GTK_ACCESSIBLE(da), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
                                   "Arrow keys select a task, Shift plus arrow keys move it, "
                                   "Enter completes a connection, Delete removes the task.",
                                   -1);
    GtkWidget *cframe = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(cframe, "fp-panel");
    gtk_widget_set_overflow(cframe, GTK_OVERFLOW_HIDDEN);
    GtkWidget *csc = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(csc, TRUE);
    gtk_widget_set_vexpand(csc, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(csc), da);
    gtk_box_append(GTK_BOX(cframe), csc);

    /* Properties inspector */
    GtkWidget *insp_panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(insp_panel, "fp-card-flat");
    gtk_widget_set_size_request(insp_panel, 290, -1);
    GtkWidget *ih = gtk_label_new("Properties");
    gtk_widget_add_css_class(ih, "fp-section-title");
    gtk_label_set_xalign(GTK_LABEL(ih), 0.0f);
    gtk_widget_set_margin_top(ih, 12);
    gtk_widget_set_margin_start(ih, 14);
    gtk_widget_set_margin_bottom(ih, 6);
    gtk_box_append(GTK_BOX(insp_panel), ih);

    GtkWidget *insp = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(insp, 14);
    gtk_widget_set_margin_end(insp, 14);
    gtk_widget_set_margin_bottom(insp, 14);
    g_des.inspector = insp;

    g_des.t_title = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_des.t_title), "fp-page-title");
    gtk_label_set_xalign(g_des.t_title, 0.0f);
    gtk_label_set_ellipsize(g_des.t_title, PANGO_ELLIPSIZE_END);
    g_des.t_deps_lbl = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_des.t_deps_lbl), "fp-muted");
    gtk_label_set_wrap(g_des.t_deps_lbl, TRUE);
    gtk_label_set_xalign(g_des.t_deps_lbl, 0.0f);
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_title));
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_deps_lbl));

    g_des.t_id = GTK_ENTRY(gtk_entry_new());
    g_des.t_name = GTK_ENTRY(gtk_entry_new());
    g_des.t_exe = GTK_ENTRY(gtk_entry_new());
    g_des.t_args = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_des.t_args, "arg1 | arg2 | arg with spaces");
    g_des.t_cwd = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_des.t_cwd, "/tmp (optional absolute path)");
    g_des.t_env = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(g_des.t_env, "KEY1=VAL1;KEY2=VAL2");
    g_des.t_prio = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(-100, 100, 1));
    g_des.t_timeout = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 3600000, 100));
    g_des.t_retries = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 10, 1));
    g_des.t_retry_inherit =
        GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Use the default retries setting"));
    g_signal_connect(g_des.t_retry_inherit, "toggled", G_CALLBACK(on_retry_inherit_toggled), NULL);
    g_des.t_allow_failure = GTK_CHECK_BUTTON(
        gtk_check_button_new_with_label("Allow failure (workflow tolerates this task failing)"));
    g_des.t_rl_cpu = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 86400, 1));
    g_des.t_rl_as_mb = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 65536, 16));
    g_des.t_rl_nofile = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 65536, 1));
    g_des.t_delay = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 600000, 100));
    g_des.t_backoff = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Exponential backoff"));
    g_des.t_est = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(0, 3600000, 50));

    gtk_box_append(GTK_BOX(insp), insp_section("GENERAL"));
    gtk_box_append(GTK_BOX(insp),
                   labeled_row("Task ID  (letters, digits, _ . -)", GTK_WIDGET(g_des.t_id)));
    gtk_box_append(GTK_BOX(insp), labeled_row("Display name", GTK_WIDGET(g_des.t_name)));
    gtk_box_append(GTK_BOX(insp),
                   labeled_row("Executable path / command", GTK_WIDGET(g_des.t_exe)));
    gtk_box_append(GTK_BOX(insp), labeled_row("Arguments  (‘|’ separated argv elements)",
                                              GTK_WIDGET(g_des.t_args)));
    gtk_box_append(GTK_BOX(insp), labeled_row("Working directory", GTK_WIDGET(g_des.t_cwd)));
    gtk_box_append(GTK_BOX(insp),
                   labeled_row("Environment  (KEY=V;KEY2=V2)", GTK_WIDGET(g_des.t_env)));

    gtk_box_append(GTK_BOX(insp), insp_section("EXECUTION"));
    gtk_box_append(GTK_BOX(insp),
                   two_cols(labeled_row("Priority", GTK_WIDGET(g_des.t_prio)),
                            labeled_row("Timeout (ms)", GTK_WIDGET(g_des.t_timeout))));
    gtk_box_append(GTK_BOX(insp), labeled_row("Estimated duration (ms) — for critical path",
                                              GTK_WIDGET(g_des.t_est)));

    gtk_box_append(GTK_BOX(insp), insp_section("RETRY & FAILURE"));
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_retry_inherit));
    gtk_box_append(GTK_BOX(insp),
                   two_cols(labeled_row("Max retries (0-10)", GTK_WIDGET(g_des.t_retries)),
                            labeled_row("Retry delay (ms)", GTK_WIDGET(g_des.t_delay))));
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_backoff));
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_allow_failure));

    GtkWidget *rl_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *rl_note =
        gtk_label_new("Per-process limits applied with setrlimit; 0 = unchanged. Not a sandbox: "
                      "they do not restrict files, network or system calls.");
    gtk_widget_add_css_class(rl_note, "fp-muted");
    gtk_label_set_wrap(GTK_LABEL(rl_note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(rl_note), 0.0f);
    gtk_box_append(GTK_BOX(rl_box), rl_note);
    gtk_box_append(GTK_BOX(rl_box),
                   labeled_row("CPU time limit (seconds)", GTK_WIDGET(g_des.t_rl_cpu)));
    gtk_box_append(GTK_BOX(rl_box),
                   labeled_row("Address space limit (MiB)", GTK_WIDGET(g_des.t_rl_as_mb)));
    gtk_box_append(GTK_BOX(rl_box), labeled_row("Open files limit", GTK_WIDGET(g_des.t_rl_nofile)));
    GtkWidget *rl_exp = gtk_expander_new("Resource limits (optional)");
    gtk_expander_set_child(GTK_EXPANDER(rl_exp), rl_box);
    gtk_box_append(GTK_BOX(insp), rl_exp);

    g_des.t_err = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(g_des.t_err), "fp-status-err");
    gtk_label_set_wrap(g_des.t_err, TRUE);
    gtk_label_set_xalign(g_des.t_err, 0.0f);
    gtk_box_append(GTK_BOX(insp), GTK_WIDGET(g_des.t_err));
    GtkWidget *b_apply =
        fp_gui_button("object-select-symbolic", "Apply Task Properties", "fp-btn-primary");
    g_signal_connect(b_apply, "clicked", G_CALLBACK(on_apply_task_clicked), NULL);
    gtk_box_append(GTK_BOX(insp), b_apply);

    GtkWidget *fsc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fsc), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fsc), insp);
    GtkWidget *stk = gtk_stack_new();
    gtk_widget_set_vexpand(stk, TRUE);
    gtk_stack_add_named(GTK_STACK(stk), fsc, "form");
    gtk_stack_add_named(GTK_STACK(stk),
                        fp_gui_empty_state("view-grid-symbolic", "No task selected",
                                           "Click a node on the canvas to edit its properties."),
                        "empty");
    gtk_stack_set_visible_child_name(GTK_STACK(stk), "empty");
    g_des.insp_stack = GTK_STACK(stk);
    gtk_box_append(GTK_BOX(insp_panel), stk);

    /* centre row = canvas | inspector (resizable), left = library */
    GtkWidget *hp = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(hp), cframe);
    gtk_paned_set_end_child(GTK_PANED(hp), insp_panel);
    gtk_paned_set_resize_start_child(GTK_PANED(hp), TRUE);
    gtk_paned_set_resize_end_child(GTK_PANED(hp), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(hp), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(hp), FALSE);
    gtk_paned_set_position(GTK_PANED(hp), 760);
    gtk_widget_set_hexpand(hp, TRUE);

    GtkWidget *mainrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(mainrow), build_library());
    gtk_box_append(GTK_BOX(mainrow), hp);

    GtkWidget *vp = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_vexpand(vp, TRUE);
    gtk_paned_set_start_child(GTK_PANED(vp), mainrow);
    gtk_paned_set_end_child(GTK_PANED(vp), build_bottom_panel());
    gtk_paned_set_resize_start_child(GTK_PANED(vp), TRUE);
    gtk_paned_set_resize_end_child(GTK_PANED(vp), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(vp), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(vp), FALSE);
    gtk_paned_set_position(GTK_PANED(vp), 470);
    gtk_box_append(GTK_BOX(root), vp);

    reset_run();
    refresh_designer(app);
    return root;
}
