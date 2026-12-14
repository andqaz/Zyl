// Панель команд архива. Использует те же обработчики, что контекстное меню и
// клавиатура. При узком окне горизонтальная прокрутка сохраняет доступ к
// командам.
static void view_selection(GtkWidget *button, gpointer unused) {
    GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
    GList *paths = gtk_tree_selection_get_selected_rows(selection, NULL);
    if (paths && !paths->next)
        save_entry(GTK_TREE_VIEW(list), paths->data, NULL, NULL);
    g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
}

static GtkWidget *command_button(const char *icon, GCallback callback, gpointer data) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
    g_signal_connect(button, "clicked", callback, data);
    return button;
}

static GtkWidget *archive_toolbar(void) {
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    addButton = command_button("list-add-symbolic", G_CALLBACK(edit_action), "add");
    removeButton = command_button("edit-delete-symbolic", G_CALLBACK(edit_action), "delete");
    viewButton = command_button("document-open-symbolic", G_CALLBACK(view_selection), NULL);
    saveButton = command_button("document-save-symbolic", G_CALLBACK(save_queue), NULL);
    propertiesButton = command_button("document-properties-symbolic", G_CALLBACK(utility), "Properties");
    settingsButton = command_button("preferences-system-symbolic", G_CALLBACK(utility), "Settings");
    GtkWidget *help = command_button("help-browser-symbolic", G_CALLBACK(utility), "HelpGuide");
    GtkWidget *about = command_button("help-about-symbolic", G_CALLBACK(utility), "About");
    struct {
        GtkWidget *button;
        const char *key;
    } items[] = {{openButton, "Open"},
                 {newButton, "Create"},
                 {addButton, "ToolAdd"},
                 {removeButton, "ToolDelete"},
                 {NULL, NULL},
                 {extract, "Extract"},
                 {verify, "TestArchive"},
                 {viewButton, "ToolView"},
                 {NULL, NULL},
                 {saveButton, "ToolSave"},
                 {NULL, NULL},
                 {propertiesButton, "Properties"},
                 {settingsButton, "Settings"},
                 {NULL, NULL},
                 {help, "HelpGuide"},
                 {about, "About"}};
    for (guint i = 0; i < G_N_ELEMENTS(items); ++i) {
        GtkWidget *button = items[i].button;
        if (!button) {
            gtk_box_pack_start(GTK_BOX(line), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 2);
            continue;
        }
        GtkButton *b = GTK_BUTTON(button);
        gtk_widget_set_tooltip_text(button, tr(items[i].key));
        atk_object_set_name(gtk_widget_get_accessible(button), tr(items[i].key));
        gtk_button_set_always_show_image(b, TRUE);
        gtk_button_set_relief(b, GTK_RELIEF_NONE);
        gtk_box_pack_start(GTK_BOX(line), button, FALSE, FALSE, 0);
    }
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_container_add(GTK_CONTAINER(scroll), line);
    return scroll;
}
