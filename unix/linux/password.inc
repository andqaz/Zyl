// Поле GTK сохраняет текст и позицию курсора при переключении видимости.
// Обе подсказки берутся из активной локализации приложения.
static void toggle_password(GtkEntry *field, GtkEntryIconPosition position,
                            GdkEvent *event, gpointer unused) {
  gboolean visible = !gtk_entry_get_visibility(field);
  gtk_entry_set_visibility(field, visible);
  gtk_entry_set_icon_from_icon_name(field, GTK_ENTRY_ICON_SECONDARY,
                                    visible ? "view-conceal-symbolic"
                                            : "view-reveal-symbolic");
  gtk_entry_set_icon_tooltip_text(
      field, GTK_ENTRY_ICON_SECONDARY,
      tr(visible ? "HidePassword" : "ShowPassword"));
}

static GtkWidget *password_field(void) {
  GtkWidget *field = gtk_entry_new();
  gtk_entry_set_visibility(GTK_ENTRY(field), FALSE);
  gtk_entry_set_icon_from_icon_name(GTK_ENTRY(field), GTK_ENTRY_ICON_SECONDARY,
                                    "view-reveal-symbolic");
  gtk_entry_set_icon_tooltip_text(GTK_ENTRY(field), GTK_ENTRY_ICON_SECONDARY,
                                  tr("ShowPassword"));
  g_signal_connect(field, "icon-release", G_CALLBACK(toggle_password), NULL);
  return field;
}

// Пароль хранится в памяти только для одного пути и не попадает в настройки.
static char *password_path;
static GtkEntryBuffer *archive_password;

static const char *password_for(const char *path) {
    return archive_password && !g_strcmp0(path, password_path)
        ? gtk_entry_buffer_get_text(archive_password) : "";
}

static gboolean request_password(const char *path) {
    GtkWidget *dialog = gtk_dialog_new_with_buttons(tr("Pass"), GTK_WINDOW(window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, tr("Cancel"), GTK_RESPONSE_CANCEL,
        "OK", GTK_RESPONSE_OK, NULL);
    GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    GtkWidget *field = password_field();
    gtk_entry_set_activates_default(GTK_ENTRY(field), TRUE);
    atk_object_set_name(gtk_widget_get_accessible(field), tr("Pass"));
    gtk_box_pack_start(GTK_BOX(box), field, FALSE, FALSE, 0);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    gtk_widget_show_all(dialog);
    gtk_widget_grab_focus(field);
    gboolean accepted = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    if (accepted) {
        g_set_object(&archive_password, gtk_entry_get_buffer(GTK_ENTRY(field)));
        g_free(password_path);
        password_path = g_strdup(path);
    }
    gtk_widget_destroy(dialog);
    return accepted;
}
