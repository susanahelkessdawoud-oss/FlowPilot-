/* Accessible names for form controls (GTK4 accessibility API). */
#include "gui.h"

void fp_gui_a11y_name(GtkWidget *w, const char *name)
{
    if (!w || !name || !name[0]) {
        return;
    }
    g_object_set_data(G_OBJECT(w), "fp-a11y-set", GINT_TO_POINTER(1));
    g_object_set_data_full(G_OBJECT(w), "fp-a11y-name", g_strdup(name), g_free);
    gtk_accessible_update_property(GTK_ACCESSIBLE(w), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
    if (GTK_IS_EDITABLE(w)) {
        GtkEditable *d = gtk_editable_get_delegate(GTK_EDITABLE(w));
        if (d && GTK_IS_WIDGET(d) && GTK_WIDGET(d) != w) {
            gtk_accessible_update_property(GTK_ACCESSIBLE(d), GTK_ACCESSIBLE_PROPERTY_LABEL, name,
                                           -1);
        }
    }
}

/* Text of the first label found in `w` (itself or a descendant); NULL if there is none. */
static const char *first_label_text(GtkWidget *w, int depth)
{
    if (GTK_IS_LABEL(w)) {
        const char *t = gtk_label_get_text(GTK_LABEL(w));
        return (t && t[0]) ? t : NULL;
    }
    if (depth > 3 || GTK_IS_EDITABLE(w) || GTK_IS_BUTTON(w) || GTK_IS_DROP_DOWN(w)) {
        return NULL;
    }
    for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        const char *t = first_label_text(c, depth + 1);
        if (t) {
            return t;
        }
    }
    return NULL;
}

static bool is_field(GtkWidget *w)
{
    return GTK_IS_ENTRY(w) || GTK_IS_SPIN_BUTTON(w) || GTK_IS_DROP_DOWN(w);
}

static void name_field(GtkWidget *w)
{
    const char *name = NULL;
    if (g_object_get_data(G_OBJECT(w), "fp-a11y-set")) {
        return; /* named explicitly */
    }
    for (GtkWidget *p = gtk_widget_get_prev_sibling(w); p && !name;
         p = gtk_widget_get_prev_sibling(p)) {
        if (GTK_IS_LABEL(p) || GTK_IS_BOX(p)) {
            name = first_label_text(p, 0);
        }
        break; /* only the closest preceding sibling is the field's caption */
    }
    if (!name && GTK_IS_ENTRY(w)) {
        name = gtk_entry_get_placeholder_text(GTK_ENTRY(w));
    }
    if (!name) {
        name = gtk_widget_get_tooltip_text(w);
    }
    if (name) {
        char *copy = g_strdup(name);
        g_strstrip(copy);
        fp_gui_a11y_name(w, copy);
        g_object_set_data(G_OBJECT(w), "fp-a11y-set", NULL); /* derived, not explicit */
        g_free(copy);
    }
}

void fp_gui_a11y_label_fields(GtkWidget *root)
{
    if (is_field(root)) {
        name_field(root);
        return;
    }
    for (GtkWidget *c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        fp_gui_a11y_label_fields(c);
    }
}
