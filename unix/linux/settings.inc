// Хранит настройки GTK в профиле XDG. Перед запуском задания дочерний процесс
// наследует выбранные параметры; смена кодировки перечитывает каталог на месте.
#include "../preferences.h"
static GKeyFile *prefs;
static char *prefsFile;
static const char *language;

static void load_settings(void) {
    prefs = g_key_file_new();
    prefsFile = g_build_filename(g_get_user_config_dir(), "zyl", "desktop.ini", NULL);
    g_key_file_load_from_file(prefs, prefsFile, G_KEY_FILE_NONE, NULL);
    for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
        const ZylPreference *p = &preferences[i];
        g_autofree char *v = g_key_file_get_string(prefs, "Desktop", p->env, NULL);
        const char *value = p->values[0];
        for (int j = 0; v && p->values[j]; j++)
            if (!strcmp(v, p->values[j]))
                value = p->values[j];
        g_setenv(p->env, value, TRUE);
    }
}

static void theme(void) {
    GtkSettings *settings = gtk_settings_get_default();
    const char *v = g_getenv("ZYL_THEME");
    if (!strcmp(v, "System"))
        gtk_settings_reset_property(settings, "gtk-application-prefer-dark-theme");
    else
        g_object_set(settings, "gtk-application-prefer-dark-theme", !strcmp(v, "Dark"), NULL);
}

static void settings_dialog(void) {
    GtkWidget *d =
        gtk_dialog_new_with_buttons(tr("Settings"), GTK_WINDOW(window), GTK_DIALOG_MODAL, tr("Cancel"),
                                    GTK_RESPONSE_CANCEL, "OK", GTK_RESPONSE_OK, NULL);
    GtkWidget *tabs = gtk_notebook_new(), *pages[PreferenceGroupCount], *fields[ZYL_PREF_COUNT];
    int row[PreferenceGroupCount] = {0};
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), tabs);
    for (int g = 0; g < PreferenceGroupCount; ++g) {
        pages[g] = gtk_grid_new();
        gtk_container_set_border_width(GTK_CONTAINER(pages[g]), 14);
        gtk_grid_set_row_spacing(GTK_GRID(pages[g]), 6);
        gtk_grid_set_column_spacing(GTK_GRID(pages[g]), 14);
        gtk_notebook_append_page(GTK_NOTEBOOK(tabs), pages[g], gtk_label_new(tr(groupLabels[g])));
    }
    for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
        const ZylPreference *p = &preferences[i];
        GtkWidget *grid = pages[p->group];
        int line = row[p->group]++;
        if (p->group==Updates) {
            fields[i]=gtk_check_button_new_with_label(tr(p->label));
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fields[i]),!strcmp(g_getenv(p->env),"Enabled"));
            gtk_widget_set_tooltip_text(fields[i],tr("UpdateScheduleHint"));
            gtk_grid_attach(GTK_GRID(grid),fields[i],0,line,2,1);
            continue;
        }
        fields[i] = gtk_combo_box_text_new();
        gtk_grid_attach(GTK_GRID(grid), gtk_label_new(tr(p->label)), 0, line, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), fields[i], 1, line, 1, 1);
        for (int j = 0; p->values[j]; j++)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(fields[i]), p->values[j],
                                      !strcmp(p->values[j], "0") ? tr("AutoEncoding") : tr(p->values[j]));
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(fields[i]), g_getenv(p->env));
    }
    gtk_grid_attach(GTK_GRID(pages[Appearance]), gtk_label_new(tr("LanguageRestart")), 0, row[Appearance],
                    2, 1);
    const char *state=update_status();
    const char *symbol=!strcmp(state,"UpdateState_current") || !strcmp(state,"UpdateState_activated")?"emblem-ok-symbolic":"view-refresh-symbolic";
    GtkWidget *updateRow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_box_pack_start(GTK_BOX(updateRow),gtk_image_new_from_icon_name(symbol,GTK_ICON_SIZE_MENU),FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(updateRow),gtk_label_new(tr(state)),FALSE,FALSE,0);
    gtk_grid_attach(GTK_GRID(pages[Updates]),updateRow,0,row[Updates],2,1);
    gtk_widget_show_all(tabs);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
            const char *v = preferences[i].group==Updates ? (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fields[i]))?"Enabled":"Disabled") : gtk_combo_box_get_active_id(GTK_COMBO_BOX(fields[i]));
            g_setenv(preferences[i].env, v, TRUE);
            g_key_file_set_string(prefs, "Desktop", preferences[i].env, v);
        }
        g_autofree char *dir = g_path_get_dirname(prefsFile);
        GError *err = NULL;
        if (g_mkdir_with_parents(dir, 0700) || !g_key_file_save_to_file(prefs, prefsFile, &err))
            message(err ? err->message : g_strerror(errno));
        g_clear_error(&err);
        update_preference(!strcmp(g_getenv("ZYL_AUTO_UPDATE"),"Enabled"));
        theme();
        if (archive)
            start("catalog", archive, NULL);
    }
    gtk_widget_destroy(d);
}

static void utility(GtkMenuItem *item, gpointer data) {
    const char *key = data;
    if (!strcmp(key, "CheckUpdates")) {
        if (!job.pid && !queue.count) {
            silentUpdate = FALSE;
            start("update-info", "-", NULL);
        }
        return;
    }
    if (!strcmp(key, "AssociateArchives")) {
        GDesktopAppInfo *app = g_desktop_app_info_new("io.github.andqaz.Zyl.desktop");
        if (!app) {
            message(tr("Error"));
            return;
        }
        GError *err = NULL;
        const char *const *types = g_app_info_get_supported_types(G_APP_INFO(app));
        for (; types && *types; ++types) {
            if (!g_app_info_set_as_default_for_type(G_APP_INFO(app), *types, &err)) {
                message(err->message);
                g_error_free(err);
                break;
            }
        }
        g_object_unref(app);
        return;
    }
    if (!strcmp(key, "Settings")) {
        if (!job.pid && !queue.count)
            settings_dialog();
        return;
    }
    if (!strcmp(key, "HelpGuide")) {
        g_autofree char *file = g_strdup_printf("%s/Help/%s.html", home, language);
        g_autofree char *uri = g_filename_to_uri(file, NULL, NULL);
        GError *e = NULL;
        if (!gtk_show_uri_on_window(GTK_WINDOW(window), uri, GDK_CURRENT_TIME, &e)) {
            message(e->message);
            g_error_free(e);
        }
        return;
    }
    if (!strcmp(key, "About")) {
        g_autofree char *version=g_strdup_printf("1.6.2 (%s)",tr(update_status()));
        g_autofree char *icon_path = g_build_filename(home, "Zyl.png", NULL);
        g_autoptr(GError) error = NULL;
        g_autoptr(GdkPixbuf) logo = gdk_pixbuf_new_from_file_at_scale(icon_path, 64, 64, TRUE, &error);
        if (!logo)
            g_warning("About dialog icon: %s", error->message);
        gtk_show_about_dialog(GTK_WINDOW(window), "logo", logo, "program-name", "Zyl", "version", version, "copyright",
                              "Copyright © 2026 Andrey Komarov", "license", "Zyl Source Available License 1.0\nhttps://github.com/andqaz/Zyl/blob/v1.6.2/LICENSE",
                              "website", "https://github.com/andqaz/Zyl", NULL);
        return;
    }
    if (!archive)
        return;
    GStatBuf st;
    if (g_stat(archive, &st)) {
        message(g_strerror(errno));
        return;
    }
    g_autofree char *size = g_format_size(st.st_size);
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                                          GTK_BUTTONS_CLOSE, "%s", archive);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s · %d", size,
                                             (int)(allRows ? json_array_get_length(allRows) : 0));
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static void utility_menu(void) {
    GtkWidget *b = gtk_menu_button_new(), *m = gtk_menu_new();
    gtk_button_set_image(GTK_BUTTON(b),
                         gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON));
    const char *keys[] = {"Settings", "Properties",   "HelpGuide",
                          "About",    "CheckUpdates", "AssociateArchives"};
    for (int i = 0; i < 6; i++) {
        GtkWidget *item = gtk_menu_item_new_with_label(tr(keys[i]));
        g_signal_connect(item, "activate", G_CALLBACK(utility), (gpointer)keys[i]);
        gtk_menu_shell_append(GTK_MENU_SHELL(m), item);
    }
    gtk_widget_show_all(m);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(b), m);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), b);
}
