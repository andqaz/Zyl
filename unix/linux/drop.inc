// Системные цвета GTK используются для контуров зон и текста. Обычные файлы
// занимают всю область, архивы разделяют её на извлечение и создание.
static GtkWidget *dropOverlay;
static GdkPixbuf *welcomeIcon;
static gboolean overDrop, dropKnown, dropArchives, dropRequested;
static gint dropX;

static void paint_zone(GtkWidget *widget, cairo_t *cr, double x, double width, double height,
                       const char *label, gboolean active) {
    GtkStyleContext *style = gtk_widget_get_style_context(widget);
    GdkRGBA color;
    if (!gtk_style_context_lookup_color(style, "theme_selected_bg_color", &color))
        gtk_style_context_get_color(style, GTK_STATE_FLAG_NORMAL, &color);
    cairo_set_source_rgba(cr, color.red, color.green, color.blue, active ? .17 : .06);
    cairo_rectangle(cr, x + 5, 5, width - 10, height - 10);
    cairo_fill_preserve(cr);
    double dash[] = {6, 4};
    cairo_set_dash(cr, dash, 2, 0);
    cairo_set_line_width(cr, 2);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_stroke(cr);
    PangoLayout *text = gtk_widget_create_pango_layout(widget, label);
    int w, h;
    pango_layout_get_pixel_size(text, &w, &h);
    gtk_style_context_get_color(style, GTK_STATE_FLAG_NORMAL, &color);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_move_to(cr, x + (width - w) / 2, (height - h) / 2);
    pango_cairo_show_layout(cr, text);
    g_object_unref(text);
}

static gboolean draw_drop(GtkWidget *w, cairo_t *cr, gpointer unused) {
    double width = gtk_widget_get_allocated_width(w), height = gtk_widget_get_allocated_height(w);
    if (overDrop) {
        if (!archive && dropKnown && dropArchives) {
            paint_zone(w, cr, 0, width / 2, height, tr("DropExtract"), dropX < width / 2);
            paint_zone(w, cr, width / 2, width / 2, height, tr("DropPack"), dropX >= width / 2);
        } else
            paint_zone(w, cr, 0, width, height, tr(archive ? "AddFiles" : "DropPack"), TRUE);
    } else if (!archive) {
        if (welcomeIcon) {
            gdk_cairo_set_source_pixbuf(cr, welcomeIcon, (width - 64) / 2, height / 2 - 80);
            cairo_paint(cr);
        }
        PangoLayout *text = gtk_widget_create_pango_layout(w, tr("Choose"));
        PangoAttrList *attrs = pango_attr_list_new();
        pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        pango_attr_list_insert(attrs, pango_attr_scale_new(1.4));
        pango_layout_set_attributes(text, attrs);
        pango_attr_list_unref(attrs);
        int titleWidth;
        pango_layout_get_pixel_size(text, &titleWidth, NULL);
        gtk_render_layout(gtk_widget_get_style_context(w), cr, (width - titleWidth) / 2, height / 2 - 8,
                          text);
        pango_layout_set_attributes(text, NULL);
        pango_layout_set_text(text, tr("DropArchive"), -1);
        int tw, th;
        pango_layout_get_pixel_size(text, &tw, &th);
        gtk_render_layout(gtk_widget_get_style_context(w), cr, (width - tw) / 2, (height - th) / 2 + 36,
                          text);
        g_object_unref(text);
    }
    return FALSE;
}

static gboolean hover_drop(GtkWidget *w, GdkDragContext *ctx, gint x, gint y, guint time, gpointer unused) {
    if (job.pid || gtk_drag_get_source_widget(ctx) == w)
        return FALSE;
    if (!overDrop) {
        overDrop = TRUE;
        dropKnown = FALSE;
        gtk_drag_get_data(w, ctx, gdk_atom_intern_static_string("text/uri-list"), time);
    }
    dropX = x;
    gtk_widget_queue_draw(dropOverlay);
    gdk_drag_status(ctx, GDK_ACTION_COPY, time);
    return TRUE;
}

static void leave_drop(GtkWidget *w, GdkDragContext *ctx, guint time, gpointer unused) {
    overDrop = FALSE;
    gtk_widget_queue_draw(dropOverlay);
}

static gboolean accept_drop(GtkWidget *w, GdkDragContext *ctx, gint x, gint y, guint time,
                            gpointer unused) {
    if (job.pid || gtk_drag_get_source_widget(ctx) == w)
        return FALSE;
    dropRequested = TRUE;
    gtk_drag_get_data(w, ctx, gdk_atom_intern_static_string("text/uri-list"), time);
    return TRUE;
}
