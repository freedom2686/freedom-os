/* Тест fs.c на хості: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../fs.h"
#include "../mem.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

int main(void) {
    uint32_t hs = 1 << 20;
    void *buf = aligned_alloc(16, hs);
    heap_init(buf, hs);
    struct heap_stats h0, h1;
    heap_get_stats(&h0);
    fs_init();

    CHECK(fs_resolve(0, "/") == 0 && fs_resolve(0, "") == 0 && fs_resolve(0, "..") == 0);
    int a = fs_create(0, "/a", FS_DIR);
    int b = fs_create(0, "/a/b", FS_DIR);
    CHECK(a > 0 && b > 0);
    CHECK(fs_resolve(0, "/a/b/..") == a && fs_resolve(b, "../b/.") == b && fs_resolve(a, "b") == b);
    CHECK(fs_create(0, "/a", FS_DIR) == FS_EEXIST);
    CHECK(fs_create(0, "/zz/x", FS_FILE) == FS_ENOENT);
    CHECK(fs_create(0, "/a/", FS_DIR) == FS_EEXIST);
    CHECK(fs_create(0, "/a/..", FS_DIR) == FS_EINVAL);
    { char l[140] = "/"; memset(l + 1, 'n', 128); CHECK(fs_create(0, l, FS_FILE) == FS_EINVAL); l[128] = 0; int q = fs_create(0, l, FS_FILE); CHECK(q > 0 && strlen(fs_get(q)->name) == 127 && fs_remove(0, l, 0) == 0); }

    CHECK(fs_write_path(0, "/a/f.txt", "hello", 5, 0) == 0);
    CHECK(fs_write_path(a, "f.txt", " world", 6, 1) == 0);
    int f = fs_resolve(0, "/a/f.txt");
    CHECK(f > 0 && fs_get(f)->size == 11 && memcmp(fs_get(f)->data, "hello world", 11) == 0);
    CHECK(fs_create(0, "/a/f.txt/x", FS_FILE) == FS_ENOTDIR);
    CHECK(fs_write_path(0, "/a", "x", 1, 0) == FS_EISDIR);

    /* ріст файлу */
    char big[5000];
    for (int i = 0; i < 5000; i++) big[i] = (char)('A' + i % 26);
    CHECK(fs_write_path(0, "/big", big, 5000, 0) == 0);
    int bi = fs_resolve(0, "/big");
    CHECK(fs_get(bi)->size == 5000 && memcmp(fs_get(bi)->data, big, 5000) == 0);
    CHECK(fs_write_path(0, "/big", big, 5000, 1) == 0 && fs_get(bi)->size == 10000);
    CHECK(memcmp(fs_get(bi)->data + 5000, big, 5000) == 0);
    CHECK(fs_write_path(0, "/big", "x", 1, 0) == 0 && fs_get(bi)->size == 1);

    /* копіювання */
    CHECK(fs_copy(0, "/a/f.txt", "/a/b") == 0);
    int c = fs_resolve(0, "/a/b/f.txt");
    CHECK(c > 0 && fs_get(c)->size == 11);
    CHECK(fs_copy(0, "/a/f.txt", "/copy.txt") == 0);
    CHECK(fs_copy(0, "/a/f.txt", "/a/f.txt") == FS_EINVAL);
    CHECK(fs_copy(0, "/a", "/x") == FS_EISDIR);
    CHECK(fs_copy(0, "/nope", "/x") == FS_ENOENT);

    /* шляхи */
    char p[64];
    CHECK(fs_path(c, p, sizeof p) == 0 && strcmp(p, "/a/b/f.txt") == 0);
    CHECK(fs_path(0, p, sizeof p) == 0 && strcmp(p, "/") == 0);

    /* видалення */
    CHECK(fs_remove(0, "/a", 0) == FS_ENOTEMPTY);
    CHECK(fs_remove(0, "/", 0) == FS_EINVAL);
    CHECK(fs_remove(0, "/a/b", b) == FS_EBUSY);
    CHECK(fs_remove(0, "/a/b/f.txt", 0) == 0 && fs_resolve(0, "/a/b/f.txt") == FS_ENOENT);
    CHECK(fs_remove(0, "/a/b", 0) == 0);

    /* переповнення таблиці вузлів */
    int made = 0;
    for (int i = 0; i < 100; i++) {
        char nm[16]; snprintf(nm, sizeof nm, "/n%d", i);
        int r = fs_create(0, nm, FS_FILE);
        if (r < 0) { CHECK(r == FS_ENOSPC); break; }
        made++;
    }
    CHECK(made > 40);
    for (int i = 0; i < made; i++) {
        char nm[16]; snprintf(nm, sizeof nm, "/n%d", i);
        CHECK(fs_remove(0, nm, 0) == 0);
    }
    CHECK(fs_remove(0, "/a/f.txt", 0) == 0 && fs_remove(0, "/a", 0) == 0);
    CHECK(fs_remove(0, "/big", 0) == 0 && fs_remove(0, "/copy.txt", 0) == 0);

    /* захист /bin: ядро наповнює його, а звичайні операції відхиляються */
    fs_set_privileged(1);
    CHECK(fs_create(0, "/bin", FS_DIR) > 0);
    CHECK(fs_write_path(0, "/bin/tool", "T", 1, 0) == 0);
    CHECK(fs_create(0, "/bin/sub", FS_DIR) > 0);
    fs_set_privileged(0);
    CHECK(fs_is_protected(fs_resolve(0, "/bin")) && fs_is_protected(fs_resolve(0, "/bin/tool")));
    CHECK(fs_remove(0, "/bin/tool", 0) == FS_EPERM);
    CHECK(fs_remove(0, "/bin", 0) == FS_EPERM);
    CHECK(fs_remove_tree(0, "/bin", 0) == FS_EPERM);
    CHECK(fs_remove_tree(0, "/bin/sub", 0) == FS_EPERM);
    CHECK(fs_write_path(0, "/bin/tool", "X", 1, 0) == FS_EPERM);
    CHECK(fs_write_path(0, "/bin/tool", "X", 1, 1) == FS_EPERM);
    CHECK(fs_create(0, "/bin/new", FS_FILE) == FS_EPERM);
    CHECK(fs_create(0, "/bin/sub/deep", FS_FILE) == FS_EPERM);
    CHECK(fs_write(fs_resolve(0, "/bin/tool"), "", 0, 0) == FS_EPERM);          /* усікання теж заборонене */
    CHECK(fs_write_path(0, "/own.txt", "mine", 4, 0) == 0);
    CHECK(fs_copy(0, "/own.txt", "/bin") == FS_EPERM);
    CHECK(fs_copy(0, "/own.txt", "/bin/tool") == FS_EPERM);
    CHECK(fs_copy(0, "/own.txt", "/bin/copy") == FS_EPERM);
    CHECK(fs_copy(0, "/bin/tool", "/tool_copy") == 0);                           /* читати й копіювати З /bin можна */
    CHECK(fs_get(fs_resolve(0, "/bin/tool"))->size == 1);                        /* файл не змінився */
    CHECK(fs_remove(0, "/tool_copy", 0) == 0 && fs_remove(0, "/own.txt", 0) == 0);
    fs_set_privileged(1);                                                        /* ядро може і оновлювати, і чистити */
    CHECK(fs_write_path(0, "/bin/tool", "NEW", 3, 0) == 0);
    CHECK(fs_remove(0, "/bin/tool", 0) == 0 && fs_remove(0, "/bin/sub", 0) == 0 && fs_remove(0, "/bin", 0) == 0);
    fs_set_privileged(0);

    /* рекурсивне видалення */
    CHECK(fs_create(0, "/t", FS_DIR) > 0 && fs_create(0, "/t/a", FS_DIR) > 0 && fs_create(0, "/t/a/b", FS_DIR) > 0);
    CHECK(fs_write_path(0, "/t/a/b/f.txt", "deep", 4, 0) == 0 && fs_write_path(0, "/t/x.txt", "x", 1, 0) == 0);
    CHECK(fs_remove(0, "/t", 0) == FS_ENOTEMPTY);
    CHECK(fs_remove_tree(0, "/t/a/b", fs_resolve(0, "/t/a/b")) == FS_EBUSY);      /* поточний каталог захищений */
    CHECK(fs_remove_tree(0, "/t", fs_resolve(0, "/t/a/b")) == FS_EBUSY);          /* і його предки */
    CHECK(fs_remove_tree(0, "/t", 0) == 0);
    CHECK(fs_resolve(0, "/t") == FS_ENOENT && fs_resolve(0, "/t/a/b/f.txt") == FS_ENOENT);
    CHECK(fs_remove_tree(0, "/", 0) == FS_EINVAL);

    heap_get_stats(&h1);
    CHECK(h1.blocks == 1 && h1.free_bytes == h0.free_bytes && h1.used_bytes == 0);  /* без витоків */
    printf("fs ok\n");
    return 0;
}
