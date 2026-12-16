/*
 * Адаптер отложенной передачи файлов GDK к рабочей очереди GTK.
 * Хранит callback и user_data в нативном GTask: при вызове виртуального
 * метода через PyGObject контекст получателя может быть потерян.
 * Python получает поток и задачу через сигнал и завершает её после записи.
 */
#include <gdk/gdk.h>

typedef GdkContentProvider ZylFileProvider;
typedef GdkContentProviderClass ZylFileProviderClass;

G_DEFINE_TYPE(ZylFileProvider, zyl_file_provider, GDK_TYPE_CONTENT_PROVIDER)

static guint write_files;

static GdkContentFormats *formats(GdkContentProvider *provider) {
  const char *types[] = {"text/uri-list"};
  return gdk_content_formats_new(types, G_N_ELEMENTS(types));
}

static void write_async(GdkContentProvider *provider, const char *mime,
                        GOutputStream *stream, int priority,
                        GCancellable *cancel, GAsyncReadyCallback callback,
                        gpointer data) {
  GTask *task = g_task_new(provider, cancel, callback, data);
  g_task_set_priority(task, priority);
  g_signal_emit(provider, write_files, 0, stream, task);
  g_object_unref(task);
}

static gboolean write_finish(GdkContentProvider *provider, GAsyncResult *result,
                             GError **error) {
  g_return_val_if_fail(g_task_is_valid(result, provider), FALSE);
  return g_task_propagate_boolean(G_TASK(result), error);
}

static void zyl_file_provider_class_init(ZylFileProviderClass *klass) {
  klass->ref_formats = formats;
  klass->write_mime_type_async = write_async;
  klass->write_mime_type_finish = write_finish;
  write_files = g_signal_new("write-files", G_TYPE_FROM_CLASS(klass),
                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                             G_TYPE_NONE, 2, G_TYPE_OUTPUT_STREAM, G_TYPE_TASK);
}

static void zyl_file_provider_init(ZylFileProvider *self) {}
