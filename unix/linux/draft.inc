// Редактор состава нового архива GTK. Пути остаются в памяти до сохранения;
// файловый диалог и перетаскивание дополняют одну и ту же модель.
typedef struct {
  GtkListStore *model;
  GtkWidget *list, *save;
} Draft;

static gint draft_sort(GtkTreeModel *model, GtkTreeIter *a, GtkTreeIter *b,
                       gpointer unused) {
  g_autofree char *an = NULL, *bn = NULL, *ai = NULL, *bi = NULL;
  gtk_tree_model_get(model, a, 0, &an, 2, &ai, -1);
  gtk_tree_model_get(model, b, 0, &bn, 2, &bi, -1);
  gboolean ad = !g_strcmp0(ai, "folder-symbolic"),
           bd = !g_strcmp0(bi, "folder-symbolic");
  if (ad != bd)
    return ad ? -1 : 1;
  g_autofree char *ak = g_utf8_collate_key_for_filename(an, -1),
                  *bk = g_utf8_collate_key_for_filename(bn, -1);
  return strcmp(ak, bk);
}

static void draft_add(Draft *d, const char *path) {
  GtkTreeIter it;
  GtkTreeModel *model = GTK_TREE_MODEL(d->model);
  for (gboolean ok = gtk_tree_model_get_iter_first(model, &it); ok;
       ok = gtk_tree_model_iter_next(model, &it)) {
    g_autofree char *existing = NULL;
    gtk_tree_model_get(model, &it, 1, &existing, -1);
    if (!g_strcmp0(existing, path))
      return;
  }
  gboolean dir = g_file_test(path, G_FILE_TEST_IS_DIR);
  g_autofree char *name = g_path_get_basename(path);
  gtk_list_store_insert_with_values(
      d->model, &it, -1, 0, name, 1, path, 2,
      dir ? "folder-symbolic" : "text-x-generic-symbolic", -1);
  gtk_widget_set_sensitive(d->save, TRUE);
}

static void draft_drop(GtkWidget *w, GdkDragContext *ctx, gint x, gint y,
                       GtkSelectionData *data, guint info, guint time,
                       gpointer user) {
  g_auto(GStrv) uris = gtk_selection_data_get_uris(data);
  for (int i = 0; uris && uris[i]; i++) {
    g_autofree char *path = g_filename_from_uri(uris[i], NULL, NULL);
    if (path)
      draft_add(user, path);
  }
  gtk_drag_finish(ctx, uris && uris[0], FALSE, time);
}

static void draft_format_changed(GtkComboBox *combo, gpointer data) {
  GtkWidget **fields = data;
  const char *ext = gtk_combo_box_get_active_id(combo);
  gboolean encrypt = !strcmp(ext, "zip") || !strcmp(ext, "7z");
  if (!encrypt)
    gtk_entry_set_text(GTK_ENTRY(fields[2]), "");
  gtk_widget_set_sensitive(fields[2], encrypt);
  gtk_widget_set_sensitive(fields[1], strcmp(ext, "tar") &&
                                          strcmp(ext, "dmg") &&
                                          strcmp(ext, "iso"));
  g_autofree char *filename = g_strconcat("draft.", ext, NULL);
  const ZylFormat *format = zylFormatForPath(filename);
  if (format) {
    g_autofree char *asset = g_strdup_printf("%s/%s.png", home, format->asset);
    g_autoptr(GdkPixbuf) icon =
        gdk_pixbuf_new_from_file_at_scale(asset, 36, 36, TRUE, NULL);
    gtk_image_set_from_pixbuf(GTK_IMAGE(fields[3]), icon);
  }
}

static gboolean draft_sources(GPtrArray *paths) {
  GtkWidget *dialog = gtk_dialog_new_with_buttons(
      tr("NewArchive"), GTK_WINDOW(window), GTK_DIALOG_MODAL, tr("PickFile"), 1,
      tr("PickFolder"), 2, tr("ToolDelete"), 3, tr("Cancel"),
      GTK_RESPONSE_CANCEL, tr("ToolSave"), GTK_RESPONSE_ACCEPT, NULL);
  gtk_window_set_default_size(GTK_WINDOW(dialog), 600, 360);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
  gtk_container_set_border_width(GTK_CONTAINER(box), 12);
  gtk_box_set_spacing(GTK_BOX(box), 8);
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new(tr("DraftHint")), FALSE, FALSE,
                     0);
  Draft draft = {0};
  draft.model =
      gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
  gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(draft.model), 0, draft_sort,
                                  NULL, NULL);
  gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(draft.model), 0,
                                       GTK_SORT_ASCENDING);
  draft.list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(draft.model));
  draft.save = gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog),
                                                  GTK_RESPONSE_ACCEPT);
  gtk_widget_set_sensitive(draft.save, FALSE);
  gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(draft.list), 1);
  GtkTreeViewColumn *column = gtk_tree_view_column_new();
  gtk_tree_view_column_set_title(column, tr("Name"));
  GtkCellRenderer *icon = gtk_cell_renderer_pixbuf_new(),
                  *label = gtk_cell_renderer_text_new();
  gtk_tree_view_column_pack_start(column, icon, FALSE);
  gtk_tree_view_column_add_attribute(column, icon, "icon-name", 2);
  gtk_tree_view_column_pack_start(column, label, TRUE);
  gtk_tree_view_column_add_attribute(column, label, "text", 0);
  gtk_tree_view_append_column(GTK_TREE_VIEW(draft.list), column);
  GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
  gtk_container_add(GTK_CONTAINER(scroll), draft.list);
  gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
  GtkTargetEntry target = {"text/uri-list", 0, 0};
  gtk_drag_dest_set(draft.list, GTK_DEST_DEFAULT_ALL, &target, 1,
                    GDK_ACTION_COPY);
  g_signal_connect(draft.list, "drag-data-received", G_CALLBACK(draft_drop),
                   &draft);
  gtk_widget_show_all(dialog);
  int response;
  while ((response = gtk_dialog_run(GTK_DIALOG(dialog))) > 0) {
    if (response == 3) {
      GtkTreeIter it;
      if (gtk_tree_selection_get_selected(
              gtk_tree_view_get_selection(GTK_TREE_VIEW(draft.list)), NULL,
              &it))
        gtk_list_store_remove(draft.model, &it);
      gtk_widget_set_sensitive(draft.save,
                               gtk_tree_model_iter_n_children(
                                   GTK_TREE_MODEL(draft.model), NULL) > 0);
      continue;
    }
    GtkFileChooserNative *pick = gtk_file_chooser_native_new(
        tr(response == 2 ? "PickFolder" : "PickFile"), GTK_WINDOW(dialog),
        response == 2 ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER
                      : GTK_FILE_CHOOSER_ACTION_OPEN,
        NULL, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(pick), TRUE);
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(pick)) == GTK_RESPONSE_ACCEPT) {
      GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(pick));
      for (GSList *f = files; f; f = f->next)
        draft_add(&draft, f->data);
      g_slist_free_full(files, g_free);
    }
    g_object_unref(pick);
  }
  if (response == GTK_RESPONSE_ACCEPT) {
    GtkTreeIter it;
    GtkTreeModel *model = GTK_TREE_MODEL(draft.model);
    for (gboolean ok = gtk_tree_model_get_iter_first(model, &it); ok;
         ok = gtk_tree_model_iter_next(model, &it)) {
      char *path = NULL;
      gtk_tree_model_get(model, &it, 1, &path, -1);
      g_ptr_array_add(paths, path);
    }
  }
  gtk_widget_destroy(dialog);
  g_object_unref(draft.model);
  return paths->len > 0;
}
