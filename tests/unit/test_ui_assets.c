#include <gtk/gtk.h>
#include <gio/gio.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_gresource_bundle(void) {
    gsize size = 0;
    GError *error = NULL;

    /* 1. Kiểm tra CSS stylesheet */
    gboolean ok = g_resources_get_info("/org/pricegame/style.css",
                                       G_RESOURCE_LOOKUP_FLAGS_NONE,
                                       &size, NULL, &error);
    assert(ok && "style.css must be bundled in GResource");
    assert(size > 100);

    /* 2. Kiểm tra bộ ảnh catalogue và placeholder */
    const char *image_dir = "/org/pricegame/images";
    gchar **images = g_resources_enumerate_children(image_dir, G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
    assert(images != NULL && g_strv_length(images) >= 31);
    assert(g_strv_contains((const gchar *const *)images, "placeholder.svg"));

    for (size_t i = 0; images[i] != NULL; ++i) {
        gchar *path = g_strdup_printf("%s/%s", image_dir, images[i]);
        size = 0;
        ok = g_resources_get_info(path,
                                  G_RESOURCE_LOOKUP_FLAGS_NONE,
                                  &size, NULL, NULL);
        assert(ok && "Catalogue asset must be present in GResource");
        assert(size > 50 && "Asset content cannot be empty");

        GdkPixbuf *pixbuf = gdk_pixbuf_new_from_resource(path, NULL);
        assert(pixbuf != NULL && "Catalogue asset must decode as an image");
        g_object_unref(pixbuf);

        /* Kiểm tra nội dung không chứa dữ liệu giá bí mật */
        GBytes *bytes = g_resources_lookup_data(path,
                                               G_RESOURCE_LOOKUP_FLAGS_NONE,
                                               NULL);
        assert(bytes != NULL);
        gconstpointer data = g_bytes_get_data(bytes, &size);
        assert(g_strstr_len(data, (gssize)size, "price_vnd") == NULL);
        assert(g_strstr_len(data, (gssize)size, "secret") == NULL);
        g_bytes_unref(bytes);
        g_free(path);
    }
    g_strfreev(images);

    /* 3. Kiểm tra query tài nguyên không tồn tại trả về FALSE để logic fallback hoạt động */
    ok = g_resources_get_info("/org/pricegame/images/does_not_exist.svg",
                              G_RESOURCE_LOOKUP_FLAGS_NONE,
                              &size, NULL, NULL);
    assert(!ok && "Nonexistent resource must return FALSE");
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    test_gresource_bundle();

    printf("PASS: UI-09 GResource assets, SVG catalogue bundle, fallback integrity and privacy\n");
    return 0;
}
