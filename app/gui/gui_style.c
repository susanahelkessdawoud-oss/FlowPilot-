/* FlowPilot design-system module (GTK4): ONE stylesheet driven by colour tokens (@define-color) per
 * theme, shared widget helpers (icon buttons, cards, empty states), semantic state badges,
 * timestamp formatting and the confirmation dialog.
 *
 * Tokens:  fp_bg / fp_sidebar / fp_surface / fp_card / fp_card_hi   surfaces (low -> high)
 *          fp_border / fp_border_hi                                  separators
 *          fp_text / fp_text_dim / fp_muted                           text roles
 *          fp_accent / fp_accent_hi / fp_on_accent                    primary (electric blue)
 *          fp_ok / fp_warn / fp_err (+ _hi text variants)             status colours
 * Type: 13 px body; 10.5-11.5 labels, 12 muted/mono, 14-15 section titles, 19-20 brand and
 * page titles, 26 KPI values (see CSS_PARTS; design-system/flowpilot/MASTER.md lists them).
 * Radii: 7 (buttons, inputs) / 10 (nav, panels, library items) / 12 (cards) / 99 (badges, dots).
 * Fonts are the ones installed with Ubuntu (Ubuntu Sans, Ubuntu Sans Mono); fallbacks follow. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gui.h"

static bool g_light;

static const char *TOKENS_DARK = "@define-color fp_bg #0A1120;"
                                 "@define-color fp_sidebar #070C18;"
                                 "@define-color fp_surface #0E1830;"
                                 "@define-color fp_card #121E36;"
                                 "@define-color fp_card_hi #1A2848;"
                                 "@define-color fp_border #22314F;"
                                 "@define-color fp_border_hi #34496F;"
                                 "@define-color fp_text #E8EEF9;"
                                 "@define-color fp_text_dim #B4C0D8;"
                                 "@define-color fp_muted #8C9CBA;"
                                 "@define-color fp_accent #2F6FEB;"
                                 "@define-color fp_accent_hi #7DB2FF;"
                                 "@define-color fp_on_accent #FFFFFF;"
                                 "@define-color fp_ok #22C55E;"
                                 "@define-color fp_ok_hi #4ADE80;"
                                 "@define-color fp_warn #F59E0B;"
                                 "@define-color fp_warn_hi #FBBF24;"
                                 "@define-color fp_err #EF4444;"
                                 "@define-color fp_err_hi #FCA5A5;"
                                 "@define-color fp_input #0B1426;"
                                 "@define-color fp_log_bg #070C18;"
                                 "@define-color fp_log_text #DCE5F5;";

static const char *TOKENS_LIGHT = "@define-color fp_bg #F2F5FA;"
                                  "@define-color fp_sidebar #FFFFFF;"
                                  "@define-color fp_surface #FFFFFF;"
                                  "@define-color fp_card #FFFFFF;"
                                  "@define-color fp_card_hi #EEF3FB;"
                                  "@define-color fp_border #D6DEEB;"
                                  "@define-color fp_border_hi #AEBCD4;"
                                  "@define-color fp_text #0F1B33;"
                                  "@define-color fp_text_dim #34456A;"
                                  "@define-color fp_muted #526282;"
                                  "@define-color fp_accent #2563EB;"
                                  "@define-color fp_accent_hi #1D4ED8;"
                                  "@define-color fp_on_accent #FFFFFF;"
                                  "@define-color fp_ok #15803D;"
                                  "@define-color fp_ok_hi #166534;"
                                  "@define-color fp_warn #B45309;"
                                  "@define-color fp_warn_hi #92400E;"
                                  "@define-color fp_err #DC2626;"
                                  "@define-color fp_err_hi #B91C1C;"
                                  "@define-color fp_input #FFFFFF;"
                                  "@define-color fp_log_bg #0F1B33;"
                                  "@define-color fp_log_text #DCE5F5;";

static const char *const CSS_PARTS[] = {
    /* ---- base ---- */
    "window, .fp-root { background-color: @fp_bg; color: @fp_text; font-family: 'Ubuntu Sans', "
    "'Ubuntu', 'Cantarell', sans-serif; font-size: 13px; }"
    "label { color: inherit; }"
    "tooltip { background-color: @fp_card_hi; color: @fp_text; border: 1px solid @fp_border_hi; "
    "border-radius: 6px; }"
    "tooltip label { padding: 2px 4px; }"
    "separator { background-color: @fp_border; min-height: 1px; min-width: 1px; }"
    "paned > separator { background-color: @fp_border; background-image: none; }"
    /* ---- typography ---- */
    ".fp-page-title { font-size: 20px; font-weight: 700; color: @fp_text; }"
    ".fp-page-sub { font-size: 12px; color: @fp_muted; }"
    ".fp-section-title { font-size: 14px; font-weight: 600; color: @fp_text; }"
    ".fp-muted { color: @fp_muted; font-size: 12px; }"
    ".fp-mono { font-family: 'Ubuntu Sans Mono', 'DejaVu Sans Mono', monospace; font-size: "
    "12px; }"
    ".fp-field-label { font-size: 11.5px; font-weight: 600; color: @fp_muted; }",
    /* ---- sidebar ---- */
    ".fp-sidebar { background-color: @fp_sidebar; border-right: 1px solid @fp_border; "
    "padding: 14px 10px 12px 10px; }"
    ".fp-logo { background-image: linear-gradient(135deg, #3B82F6, #1D4ED8); color: #FFFFFF; "
    "border-radius: 10px; padding: 7px; box-shadow: 0 2px 8px alpha(@fp_accent, 0.45); }"
    ".fp-logo-img { border-radius: 10px; }"
    ".fp-brand { font-size: 19px; font-weight: 800; color: @fp_text; }"
    ".fp-brand-accent { color: @fp_accent_hi; }"
    ".fp-brand-sub { font-size: 11px; color: @fp_muted; }"
    ".fp-nav-section { font-size: 10.5px; font-weight: 700; color: @fp_muted; "
    "padding: 8px 10px 2px 10px; letter-spacing: 1px; }"
    "button.fp-nav-btn { background-image: none; background-color: transparent; box-shadow: "
    "none; border: 1px solid transparent; border-radius: 10px; padding: 6px 10px; margin: "
    "1px 0; color: @fp_text_dim; font-weight: 500; "
    "transition: background-color 120ms ease, color 120ms ease; }"
    "button.fp-nav-btn:hover { background-color: alpha(@fp_accent, 0.12); color: @fp_text; }"
    "button.fp-nav-btn.fp-nav-active { background-color: alpha(@fp_accent, 0.20); color: "
    "@fp_accent_hi; border-color: alpha(@fp_accent, 0.40); font-weight: 700; "
    "box-shadow: inset 3px 0 0 @fp_accent; }"
    "button.fp-nav-btn image { opacity: 0.9; }"
    ".fp-engine-panel { background-color: @fp_card; border: 1px solid @fp_border; "
    "border-radius: 12px; padding: 10px 12px; }"
    ".fp-eng-title { font-size: 10.5px; font-weight: 700; color: @fp_muted; letter-spacing: "
    "1px; }"
    ".fp-eng-key { font-size: 12px; color: @fp_muted; }"
    ".fp-eng-val { font-size: 12px; font-weight: 600; color: @fp_text; font-family: 'Ubuntu "
    "Sans Mono', monospace; }"
    ".fp-dot { min-width: 9px; min-height: 9px; border-radius: 99px; background-color: "
    "@fp_muted; }"
    ".fp-dot-ok { background-color: @fp_ok; box-shadow: 0 0 6px alpha(@fp_ok, 0.8); }"
    ".fp-dot-err { background-color: @fp_err; box-shadow: 0 0 6px alpha(@fp_err, 0.8); }"
    ".fp-dot-warn { background-color: @fp_warn; }"
    /* ---- header / status bar / banner ---- */
    ".fp-header { background-color: @fp_surface; border-bottom: 1px solid @fp_border; "
    "padding: 8px 18px; min-height: 34px; }"
    ".fp-crumb { font-size: 12px; color: @fp_muted; }"
    ".fp-crumb-cur { font-size: 13px; font-weight: 700; color: @fp_text; }"
    ".fp-statusbar { background-color: @fp_sidebar; color: @fp_muted; padding: 5px 16px; "
    "border-top: 1px solid @fp_border; font-size: 12px; }"
    ".fp-status-err { color: @fp_err_hi; font-weight: 600; }"
    ".fp-banner-err { background-color: alpha(@fp_err, 0.18); color: @fp_err_hi; padding: 8px "
    "16px; border-bottom: 1px solid alpha(@fp_err, 0.6); }",
    /* ---- cards ---- */
    ".fp-card { background-color: @fp_card; border: 1px solid @fp_border; border-radius: "
    "12px; padding: 14px 16px; box-shadow: 0 1px 3px alpha(black, 0.25); }"
    ".fp-card-flat { background-color: @fp_card; border: 1px solid @fp_border; "
    "border-radius: 12px; }"
    ".fp-panel { background-color: @fp_surface; border: 1px solid @fp_border; "
    "border-radius: 10px; }"
    ".fp-kpi-val { font-size: 26px; font-weight: 700; color: @fp_text; font-family: 'Ubuntu "
    "Sans Mono', 'DejaVu Sans Mono', monospace; }"
    ".fp-kpi-lbl { font-size: 11px; font-weight: 700; color: @fp_muted; letter-spacing: "
    "0.6px; }"
    ".fp-kpi-icon { padding: 9px; border-radius: 10px; background-color: alpha(@fp_accent, "
    "0.16); color: @fp_accent_hi; }"
    ".fp-kpi-icon-ok { background-color: alpha(@fp_ok, 0.16); color: @fp_ok_hi; }"
    ".fp-kpi-icon-err { background-color: alpha(@fp_err, 0.16); color: @fp_err_hi; }"
    ".fp-kpi-icon-warn { background-color: alpha(@fp_warn, 0.16); color: @fp_warn_hi; }"
    ".fp-empty { padding: 28px 16px; }"
    ".fp-empty image { color: @fp_muted; opacity: 0.8; }"
    ".fp-empty-title { font-size: 15px; font-weight: 600; color: @fp_text; }"
    /* ---- buttons ---- */
    "button { background-image: none; box-shadow: none; border-radius: 7px; padding: 6px "
    "12px; font-weight: 500; background-color: @fp_card_hi; color: @fp_text; border: 1px "
    "solid @fp_border_hi; min-height: 20px; "
    "transition: background-color 120ms ease, border-color 120ms ease; }"
    "button:hover { background-color: alpha(@fp_accent, 0.22); border-color: @fp_accent; }"
    "button:active { background-color: alpha(@fp_accent, 0.35); }"
    "button:disabled { opacity: 0.45; }"
    "button:focus-visible, entry:focus-visible, spinbutton:focus-within { outline: 2px solid "
    "@fp_accent_hi; outline-offset: 1px; }"
    "button.fp-btn-primary { background-color: @fp_accent; color: @fp_on_accent; "
    "border-color: alpha(@fp_accent_hi, 0.6); font-weight: 700; }"
    "button.fp-btn-primary:hover { background-color: shade(@fp_accent, 1.15); }"
    "button.fp-btn-primary:active { background-color: shade(@fp_accent, 0.88); }"
    "button.fp-btn-danger { background-color: alpha(@fp_err, 0.18); color: @fp_err_hi; "
    "border-color: alpha(@fp_err, 0.7); font-weight: 600; }"
    "button.fp-btn-danger:hover { background-color: @fp_err; color: #FFFFFF; }"
    "button.fp-btn-ghost { background-color: transparent; border-color: transparent; "
    "color: @fp_text_dim; }"
    "button.fp-btn-ghost:hover { background-color: alpha(@fp_accent, 0.14); color: @fp_text; "
    "border-color: transparent; }"
    "button.fp-icon-btn { padding: 6px; min-width: 20px; }"
    "button.fp-btn-success { background-color: @fp_ok; color: #FFFFFF; "
    "border-color: alpha(@fp_ok_hi, 0.6); font-weight: 700; }",
    /* ---- inputs ---- */
    "entry, spinbutton, textview text, dropdown > button { background-color: @fp_input; "
    "color: @fp_text; border: 1px solid @fp_border_hi; border-radius: 7px; padding: 5px 9px; "
    "min-height: 20px; }"
    "entry:focus-within, spinbutton:focus-within { border-color: @fp_accent; box-shadow: 0 0 "
    "0 2px alpha(@fp_accent, 0.30); }"
    "entry:disabled, spinbutton:disabled { opacity: 0.5; }"
    "entry.error { border-color: @fp_err; box-shadow: 0 0 0 2px alpha(@fp_err, 0.25); }"
    "entry placeholder, entry text placeholder { color: @fp_muted; }"
    "spinbutton button { background-image: none; border: none; box-shadow: none; "
    "background-color: transparent; padding: 0 4px; }"
    "textview { background-color: @fp_input; color: @fp_text; }"
    "popover > contents { background-color: @fp_card; border: 1px solid @fp_border_hi; "
    "border-radius: 10px; color: @fp_text; }"
    "popover modelbutton, popover row { padding: 6px 10px; border-radius: 6px; }"
    "popover modelbutton:hover { background-color: alpha(@fp_accent, 0.2); }"
    "check, radio { background-color: @fp_input; border: 1px solid @fp_border_hi; "
    "border-radius: 5px; min-width: 16px; min-height: 16px; }"
    "check:checked, radio:checked { background-color: @fp_accent; border-color: @fp_accent; "
    "color: @fp_on_accent; }"
    "switch { background-color: @fp_card_hi; border: 1px solid @fp_border_hi; border-radius: "
    "99px; }"
    "switch:checked { background-color: @fp_accent; border-color: @fp_accent_hi; }"
    "switch slider { background-color: @fp_text; border-radius: 99px; border: none; "
    "box-shadow: none; margin: 1px; }"
    "scale trough, progressbar trough { background-color: @fp_card_hi; border-radius: 99px; "
    "min-height: 6px; border: none; }"
    "scale highlight, progressbar progress { background-color: @fp_accent; border-radius: "
    "99px; min-height: 6px; border: none; }",
    /* ---- lists & tables ---- */
    "scrolledwindow { background-color: transparent; }"
    "list, listview, columnview, listbox { background-color: transparent; color: @fp_text; }"
    ".fp-list { background-color: @fp_card; border: 1px solid @fp_border; border-radius: "
    "10px; }"
    "row { padding: 8px 12px; border-bottom: 1px solid alpha(@fp_border, 0.7); "
    "transition: background-color 100ms ease; }"
    "row:hover { background-color: alpha(@fp_accent, 0.08); }"
    "row:selected { background-color: alpha(@fp_accent, 0.22); color: @fp_text; "
    "box-shadow: inset 3px 0 0 @fp_accent; }"
    ".fp-table-head { font-size: 11px; font-weight: 700; color: @fp_muted; letter-spacing: "
    "0.6px; padding: 6px 12px; border-bottom: 1px solid @fp_border; }"
    "notebook > header { background-color: @fp_surface; border-bottom: 1px solid "
    "@fp_border; }"
    "notebook > header tab { padding: 7px 14px; color: @fp_muted; border: none; }"
    "notebook > header tab:checked { color: @fp_accent_hi; box-shadow: inset 0 -2px 0 "
    "@fp_accent; }"
    "scrollbar slider { background-color: alpha(@fp_muted, 0.45); border-radius: 99px; "
    "min-width: 6px; min-height: 6px; }"
    "scrollbar slider:hover { background-color: alpha(@fp_muted, 0.8); }"
    "scrollbar trough { background-color: transparent; }",
    /* ---- designer ---- */
    ".fp-tile { padding: 12px 16px; }"
    ".fp-insp-section { font-size: 10.5px; font-weight: 700; color: @fp_accent_hi; "
    "letter-spacing: 1px; padding-top: 8px; border-bottom: 1px solid @fp_border; "
    "padding-bottom: 3px; }"
    "button.fp-lib-item { background-image: none; background-color: @fp_card_hi; "
    "border: 1px solid @fp_border; border-radius: 10px; padding: 7px 9px; box-shadow: none; "
    "font-weight: 600; }"
    "button.fp-lib-item:hover { border-color: @fp_accent; background-color: alpha(@fp_accent, "
    "0.18); }",
    /* ---- status badges ---- */
    ".fp-badge { border-radius: 99px; padding: 2px 10px; font-size: 11px; font-weight: 700; "
    "font-family: 'Ubuntu Sans Mono', 'DejaVu Sans Mono', monospace; }"
    ".fp-badge-ok { background-color: alpha(@fp_ok, 0.16); color: @fp_ok_hi; border: 1px "
    "solid alpha(@fp_ok, 0.55); }"
    ".fp-badge-run { background-color: alpha(@fp_accent, 0.18); color: @fp_accent_hi; "
    "border: 1px solid alpha(@fp_accent, 0.6); }"
    ".fp-badge-warn { background-color: alpha(@fp_warn, 0.16); color: @fp_warn_hi; border: "
    "1px solid alpha(@fp_warn, 0.6); }"
    ".fp-badge-err { background-color: alpha(@fp_err, 0.16); color: @fp_err_hi; border: 1px "
    "solid alpha(@fp_err, 0.6); }"
    ".fp-badge-idle { background-color: alpha(@fp_muted, 0.16); color: @fp_text_dim; "
    "border: 1px solid alpha(@fp_muted, 0.5); }"
    /* ---- log / output views ---- */
    ".fp-log-view, .fp-log-view text { background-color: @fp_log_bg; color: @fp_log_text; "
    "font-family: 'Ubuntu Sans Mono', 'DejaVu Sans Mono', monospace; font-size: 12px; }"
    ".fp-log-view { padding: 8px; border: 1px solid @fp_border; border-radius: 8px; }"
    /* ---- dialog ---- */
    ".fp-dialog { background-color: @fp_card; }"
    ".fp-dialog-title { font-size: 15px; font-weight: 700; }",
    NULL};

bool fp_gui_is_light(void)
{
    return g_light;
}

void fp_gui_apply_theme(fp_gui_app *app, const char *mode)
{
    g_light = mode && strcmp(mode, "light") == 0;
    GtkSettings *gs = gtk_settings_get_default();
    if (gs) {
        g_object_set(gs, "gtk-application-prefer-dark-theme", !g_light, NULL);
    }
    if (!app->css) {
        app->css = gtk_css_provider_new();
        gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                                   GTK_STYLE_PROVIDER(app->css),
                                                   GTK_STYLE_PROVIDER_PRIORITY_USER);
    }
    char *body = g_strjoinv("", (gchar **)(void *)CSS_PARTS);
    char *css = g_strconcat(g_light ? TOKENS_LIGHT : TOKENS_DARK, body, NULL);
    g_free(body);
    gtk_css_provider_load_from_string(app->css, css);
    g_free(css);
}

void fp_gui_toast(fp_gui_app *app, const char *msg, bool is_error)
{
    if (!app || !app->status_bar) {
        return;
    }
    gtk_label_set_text(app->status_bar, msg ? msg : "");
    if (is_error) {
        gtk_widget_add_css_class(GTK_WIDGET(app->status_bar), "fp-status-err");
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(app->status_bar), "fp-status-err");
    }
}

/* ------------------------------ reusable components ------------------------------ */

GtkWidget *fp_gui_icon(const char *name, int px)
{
    GtkWidget *img = gtk_image_new_from_icon_name(name);
    gtk_image_set_pixel_size(GTK_IMAGE(img), px);
    return img;
}

/* Button with a leading icon + text. The text stays discoverable through
 * fp_gui_button_label() (used by the scripted verification sessions). */
GtkWidget *fp_gui_button(const char *icon, const char *label, const char *css_class)
{
    GtkWidget *b = gtk_button_new();
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
    if (icon) {
        gtk_box_append(GTK_BOX(row), fp_gui_icon(icon, 16));
    }
    if (label && label[0]) {
        GtkWidget *l = gtk_label_new(label);
        gtk_box_append(GTK_BOX(row), l);
        g_object_set_data_full(G_OBJECT(b), "fp-label", g_strdup(label), g_free);
    } else {
        gtk_widget_add_css_class(b, "fp-icon-btn");
    }
    gtk_button_set_child(GTK_BUTTON(b), row);
    if (css_class) {
        gtk_widget_add_css_class(b, css_class);
    }
    return b;
}

const char *fp_gui_button_label(GtkWidget *w)
{
    const char *l = g_object_get_data(G_OBJECT(w), "fp-label");
    if (l) {
        return l;
    }
    return GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : NULL;
}

GtkWidget *fp_gui_card_new(void)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(b, "fp-card");
    return b;
}

GtkWidget *fp_gui_empty_state(const char *icon, const char *title, const char *hint)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(b, "fp-empty");
    gtk_widget_set_halign(b, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(b), fp_gui_icon(icon, 40));
    GtkWidget *t = gtk_label_new(title);
    gtk_widget_add_css_class(t, "fp-empty-title");
    gtk_box_append(GTK_BOX(b), t);
    if (hint) {
        GtkWidget *h = gtk_label_new(hint);
        gtk_widget_add_css_class(h, "fp-muted");
        gtk_label_set_wrap(GTK_LABEL(h), TRUE);
        gtk_label_set_justify(GTK_LABEL(h), GTK_JUSTIFY_CENTER);
        gtk_box_append(GTK_BOX(b), h);
    }
    return b;
}

GtkWidget *fp_gui_make_badge(const char *text, const char *css_class)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_widget_add_css_class(l, "fp-badge");
    gtk_widget_set_halign(l, GTK_ALIGN_START);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    if (css_class) {
        gtk_widget_add_css_class(l, css_class);
    }
    return l;
}

void fp_gui_update_state_badge(GtkWidget *label, const char *state)
{
    static const char *const classes[] = {"fp-badge-ok", "fp-badge-run", "fp-badge-warn",
                                          "fp-badge-err", "fp-badge-idle"};
    for (size_t i = 0; i < 5; i++) {
        gtk_widget_remove_css_class(label, classes[i]);
    }
    gtk_label_set_text(GTK_LABEL(label), state ? state : "-");
    if (!state) {
        gtk_widget_add_css_class(label, "fp-badge-idle");
    } else if (strcmp(state, "SUCCEEDED") == 0 || strcmp(state, "CONNECTED") == 0) {
        gtk_widget_add_css_class(label, "fp-badge-ok");
    } else if (strcmp(state, "RUNNING") == 0 || strcmp(state, "STARTING") == 0) {
        gtk_widget_add_css_class(label, "fp-badge-run");
    } else if (strcmp(state, "RETRY_WAIT") == 0 || strcmp(state, "READY") == 0 ||
               strcmp(state, "INTERRUPTED") == 0) {
        gtk_widget_add_css_class(label, "fp-badge-warn");
    } else if (strcmp(state, "FAILED") == 0 || strcmp(state, "TIMED_OUT") == 0 ||
               strcmp(state, "DISCONNECTED") == 0) {
        gtk_widget_add_css_class(label, "fp-badge-err");
    } else {
        gtk_widget_add_css_class(label, "fp-badge-idle");
    }
}

void fp_gui_format_ts(int64_t wall_ms, char *buf, size_t sz)
{
    if (wall_ms <= 0) {
        snprintf(buf, sz, "—");
        return;
    }
    time_t sec = (time_t)(wall_ms / 1000);
    struct tm tmv;
    localtime_r(&sec, &tmv);
    strftime(buf, sz, "%Y-%m-%d %H:%M:%S", &tmv);
}

typedef struct {
    GtkWindow *dlg;
    void (*on_yes)(void *);
    void *ud;
} confirm_ctx;

static void on_confirm_yes(GtkButton *b, gpointer data)
{
    (void)b;
    confirm_ctx *c = data;
    void (*fn)(void *) = c->on_yes;
    void *ud = c->ud;
    gtk_window_destroy(c->dlg);
    if (fn) {
        fn(ud);
    }
}

static void on_confirm_no(GtkButton *b, gpointer data)
{
    (void)b;
    confirm_ctx *c = data;
    gtk_window_destroy(c->dlg);
}

static gboolean on_confirm_key(GtkEventControllerKey *c, guint keyval, guint keycode,
                               GdkModifierType state, gpointer data)
{
    (void)c;
    (void)keycode;
    (void)state;
    if (keyval == GDK_KEY_Escape) {
        confirm_ctx *ctx = data;
        gtk_window_destroy(ctx->dlg);
        return TRUE;
    }
    return FALSE;
}

void fp_gui_confirm(GtkWindow *parent, const char *title, const char *body, void (*on_yes)(void *),
                    void *ud)
{
    GtkWidget *w = gtk_window_new();
    gtk_widget_add_css_class(w, "fp-dialog");
    gtk_window_set_transient_for(GTK_WINDOW(w), parent);
    gtk_window_set_modal(GTK_WINDOW(w), TRUE);
    gtk_window_set_title(GTK_WINDOW(w), title);
    gtk_window_set_default_size(GTK_WINDOW(w), 420, 170);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 22);
    gtk_widget_set_margin_end(box, 22);

    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *ic = fp_gui_icon("dialog-warning-symbolic", 22);
    gtk_widget_add_css_class(ic, "fp-kpi-icon-warn");
    GtkWidget *tl = gtk_label_new(title);
    gtk_widget_add_css_class(tl, "fp-dialog-title");
    gtk_label_set_xalign(GTK_LABEL(tl), 0.0f);
    gtk_box_append(GTK_BOX(head), ic);
    gtk_box_append(GTK_BOX(head), tl);
    gtk_box_append(GTK_BOX(box), head);

    GtkWidget *lbl = gtk_label_new(body);
    gtk_widget_add_css_class(lbl, "fp-muted");
    gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_set_vexpand(lbl, TRUE);
    gtk_box_append(GTK_BOX(box), lbl);

    GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_halign(btns, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *yes = gtk_button_new_with_label("Confirm");
    gtk_widget_add_css_class(yes, "fp-btn-danger");
    gtk_box_append(GTK_BOX(btns), cancel);
    gtk_box_append(GTK_BOX(btns), yes);
    gtk_box_append(GTK_BOX(box), btns);
    gtk_window_set_child(GTK_WINDOW(w), box);

    confirm_ctx *ctx = calloc(1, sizeof *ctx);
    ctx->dlg = GTK_WINDOW(w);
    ctx->on_yes = on_yes;
    ctx->ud = ud;
    g_signal_connect_swapped(w, "destroy", G_CALLBACK(free), ctx); /* any way of closing */
    g_signal_connect(yes, "clicked", G_CALLBACK(on_confirm_yes), ctx);
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_confirm_no), ctx);
    /* Escape cancels; the safe choice (Cancel) has the initial focus, so Enter never confirms
     * a destructive action by accident. */
    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_confirm_key), ctx);
    gtk_widget_add_controller(w, kc);
    gtk_window_set_focus(GTK_WINDOW(w), cancel);
    gtk_window_present(GTK_WINDOW(w));
}

/* A row that wraps onto several lines when the window is narrow (page headers). */
GtkWidget *fp_gui_wrap_row(void)
{
    GtkWidget *fb = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fb), GTK_SELECTION_NONE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fb), 4);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(fb), 10);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(fb), 8);
    gtk_widget_set_can_focus(fb, FALSE);
    return fb;
}

/* Equal-width tiles that wrap instead of forcing the window wider. */
GtkWidget *fp_gui_tile_row(void)
{
    GtkWidget *fb = fp_gui_wrap_row();
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(fb), TRUE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fb), 5);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fb), 3);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(fb), 12);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(fb), 12);
    return fb;
}
