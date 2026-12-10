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
