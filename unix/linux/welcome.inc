// Стартовая панель GTK повторно использует команды и состояние основной
// панели. Выбор типа исходных объектов открывается рядом с кнопкой создания.
static GtkWidget *welcome_panel(const char *icon) {
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_halign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(panel, GTK_ALIGN_CENTER);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_new_from_file_at_scale(icon, 64, 64, TRUE, NULL);
    gtk_box_pack_start(GTK_BOX(panel), gtk_image_new_from_pixbuf(image), FALSE, FALSE, 0);
    GtkWidget *title = gtk_label_new(tr("Choose"));
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    pango_attr_list_insert(attrs, pango_attr_scale_new(1.5));
    gtk_label_set_attributes(GTK_LABEL(title), attrs);
    pango_attr_list_unref(attrs);
    gtk_box_pack_start(GTK_BOX(panel), title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), gtk_label_new(tr("DropArchive")), FALSE, FALSE, 0);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_CENTER);
    GtkWidget *open = gtk_button_new_with_label(tr("Open"));
    g_signal_connect(open, "clicked", G_CALLBACK(open_archive), NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(open), "suggested-action");
    GtkWidget *pack = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(pack), tr("Create"));
    GtkWidget *menu = gtk_menu_new();
    for (int folder = 0; folder < 2; folder++) {
        GtkWidget *choice = gtk_menu_item_new_with_label(tr(folder ? "PickFolder" : "PickFile"));
        g_signal_connect(choice, "activate", G_CALLBACK(create), GINT_TO_POINTER(folder));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), choice);
    }
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(pack), menu);
    g_object_bind_property(openButton, "sensitive", open, "sensitive", G_BINDING_SYNC_CREATE);
    g_object_bind_property(newButton, "sensitive", pack, "sensitive", G_BINDING_SYNC_CREATE);
    gtk_box_pack_start(GTK_BOX(buttons), open, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(buttons), pack, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), buttons, FALSE, FALSE, 0);
    return panel;
}
