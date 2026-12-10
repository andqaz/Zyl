// Компактная страница для действий файлового менеджера. Она использует ту же
// операцию и тот же канал отмены, что и полное окно просмотра.
static gboolean compact;
static GtkWidget *pages, *quickPage, *quickIcon, *quickTitle, *quickName, *quickBar, *quickValue, *quickCancel;

static void quick_stop(GtkWidget *button, gpointer unused) {
    cancelled = TRUE;
    zyl_cancel(&job);
}

static GtkWidget *make_quick(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10),
              *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    quickIcon = gtk_image_new();
    quickTitle = gtk_label_new("");
    quickName = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(quickTitle), 0);
    gtk_label_set_xalign(GTK_LABEL(quickName), 0);
    PangoAttrList *style = pango_attr_list_new();
    pango_attr_list_insert(style, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(quickTitle), style);
    pango_attr_list_unref(style);
    gtk_label_set_ellipsize(GTK_LABEL(quickName), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(top), quickIcon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), labels, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(labels), quickTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(labels), quickName, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);
    quickBar = gtk_progress_bar_new();
    GtkWidget *meter=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    quickValue=gtk_label_new("");
    gtk_widget_set_valign(quickBar,GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(meter),quickBar,TRUE,TRUE,0);
    gtk_box_pack_end(GTK_BOX(meter),quickValue,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(box),meter,FALSE,FALSE,0);
    quickCancel = gtk_button_new_with_label(tr("Cancel"));
    gtk_widget_set_halign(quickCancel, GTK_ALIGN_END);
    g_signal_connect(quickCancel, "clicked", G_CALLBACK(quick_stop), NULL);
    gtk_box_pack_end(GTK_BOX(box), quickCancel, FALSE, FALSE, 0);
    return box;
}

static void show_quick(const char *mode, const char *file) {
    if (archive || !pages)
        return;
    compact = TRUE;
    gtk_stack_set_visible_child(GTK_STACK(pages), quickPage);
    GList *buttons = gtk_container_get_children(GTK_CONTAINER(bar));
    for (GList *i = buttons; i; i = i->next)
        gtk_widget_hide(i->data);
    g_list_free(buttons);
    const char *label = tr(!strcmp(mode, "extract") ? "Extract" : "Create");
    gtk_header_bar_set_title(GTK_HEADER_BAR(bar), label);
    g_autofree char *leaf = g_path_get_basename(file);
    gtk_label_set_text(GTK_LABEL(quickTitle), label);
    gtk_label_set_text(GTK_LABEL(quickName), leaf);
    const ZylFormat *type = zylFormatForPath(file);
    g_autofree char *asset = g_strconcat(type ? type->asset : "Zyl", ".png", NULL);
    g_autofree char *icon = g_build_filename(home, asset, NULL);
    GdkPixbuf *pix = gdk_pixbuf_new_from_file_at_scale(icon, 48, 48, TRUE, NULL);
    if (pix) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(quickIcon), pix);
        g_object_unref(pix);
    }
    gtk_widget_show_all(quickPage);
    gtk_window_set_default_size(GTK_WINDOW(window), 420, 168);
    gtk_window_resize(GTK_WINDOW(window), 420, 168);
    gtk_widget_grab_focus(quickCancel);
}
