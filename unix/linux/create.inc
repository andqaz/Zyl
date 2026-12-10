// Управляет созданием архива из черновика, выбором параметров и места
// сохранения. После подтверждения передаёт выбранные пути штатному обработчику
// упаковки.
static void create(GtkWidget *item, gpointer folder) {
  GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
  if (draft_sources(paths)) {
    g_autofree char *parent = g_path_get_dirname(paths->pdata[0]),
                    *name = g_path_get_basename(
                        paths->len == 1 ? paths->pdata[0] : parent);
    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        tr("Format"), GTK_WINDOW(window), GTK_DIALOG_MODAL, tr("Cancel"),
        GTK_RESPONSE_CANCEL, tr("Create"), GTK_RESPONSE_ACCEPT, NULL);
    GtkWidget *combo = gtk_combo_box_text_new();
    gboolean single =
        paths->len == 1 && g_file_test(paths->pdata[0], G_FILE_TEST_IS_REGULAR);
    for (size_t i = 0; i < ZYL_FORMAT_COUNT; i++) {
      const ZylFormat *type = &zylFormats[i];
      if (!strcmp(type->role, "alias") || !strcmp(type->role, "view") ||
          (!single && !strcmp(type->role, "single")))
        continue;
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), type->ext,
                                type->ext);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), g_getenv("ZYL_FORMAT"));
    GtkWidget *grid = gtk_grid_new(), *level = gtk_combo_box_text_new(),
              *secret = password_field();
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    const char *levels[] = {"1", "5", "9"};
    for (int i = 0; i < 3; i++)
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(level), levels[i],
                                levels[i]);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(level), g_getenv("ZYL_LEVEL"));
    GtkWidget *icon = gtk_image_new();
    gtk_grid_attach(GTK_GRID(grid), icon, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new(tr("SaveArchiveHint")), 1, 0,
                    1, 1);
    GtkWidget *fields[] = {combo, level, secret, icon};
    g_signal_connect(combo, "changed", G_CALLBACK(draft_format_changed),
                     fields);
    draft_format_changed(GTK_COMBO_BOX(combo), fields);
    const char *labels[] = {"Format", "Level", "OptionalPassword"};
    for (int i = 0; i < 3; i++) {
      GtkWidget *label = gtk_label_new(tr(labels[i]));
      gtk_widget_set_halign(label, GTK_ALIGN_START);
      gtk_grid_attach(GTK_GRID(grid), label, 0, i + 1, 1, 1);
      gtk_grid_attach(GTK_GRID(grid), fields[i], 1, i + 1, 1, 1);
    }
    gtk_container_add(
        GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), grid);
    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
      const char *ext = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));
      g_autofree char *suggested = g_strconcat(name, ".", ext, NULL);
      g_autofree char *target =
          choose(GTK_FILE_CHOOSER_ACTION_SAVE, tr("Create"), suggested, FALSE);
      if (target) {
        g_autofree char *oldLevel = g_strdup(g_getenv("ZYL_LEVEL"));
        g_autofree char *oldPass =
            g_strdup(gtk_entry_get_text(GTK_ENTRY(password)));
        g_setenv("ZYL_LEVEL", gtk_combo_box_get_active_id(GTK_COMBO_BOX(level)),
                 TRUE);
        gtk_entry_set_text(GTK_ENTRY(password),
                           gtk_entry_get_text(GTK_ENTRY(secret)));
        show_quick("pack", target);
        pack_paths((char **)paths->pdata, paths->len, target);
        gtk_entry_set_text(GTK_ENTRY(password), oldPass);
        g_setenv("ZYL_LEVEL", oldLevel, TRUE);
      }
    }
    gtk_widget_destroy(dialog);
  }
  g_ptr_array_free(paths, TRUE);
}
