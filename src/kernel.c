#include <stdint.h>
#include "header/cpu/gdt.h"
#include "header/kernel-entrypoint.h"
#include "header/text/framebuffer.h"
#include "header/cpu/portio.h"
#include "header/interrupt/idt.h"
#include "header/interrupt/interrupt.h"
#include "header/keyboard/keyboard.h"
#include "header/driver/disk.h"
#include "header/stdlib/string.h"
#include "header/filesystem/ext2.h"

static void fb_puts(int r, int c, const char *s, uint8_t fg) {
    for (int i = 0; s[i]; i++) {
        framebuffer_write((uint8_t)r, (uint8_t)(c + i), s[i], fg, 0x00);
    }
}

static void fb_put_hex(int r, int c, uint8_t v, uint8_t fg) {
    const char *hex = "0123456789ABCDEF";
    framebuffer_write((uint8_t)r, (uint8_t)c,     hex[(v >> 4) & 0xF], fg, 0x00);
    framebuffer_write((uint8_t)r, (uint8_t)(c+1), hex[v & 0xF],        fg, 0x00);
}

void kernel_setup(void) {
    load_gdt(&_gdt_gdtr);
    pic_remap();
    initialize_idt();
    activate_keyboard_interrupt();
    framebuffer_clear();
    framebuffer_set_cursor(0, 0);

    initialize_filesystem_ext2();

    int ok = 1;
    char rb[1024];

    /* 1. write file "a.txt" */
    char wmsg[] = "hello ext2!";
    struct EXT2DriverRequest wreq;
    memset(&wreq, 0, sizeof(wreq));
    wreq.buf         = wmsg;
    wreq.name        = (char *)"a.txt";
    wreq.name_len    = 5;
    wreq.parent_inode = 1;
    wreq.buffer_size = 11;
    wreq.is_directory = false;

    int8_t res = write(&wreq);
    if (res != 0) ok = 0;
    fb_puts(1, 0, "write1:", 0x0F); fb_put_hex(1, 8, (uint8_t)res, 0x0E);

    /* 2. duplicate write -> expect 1 */
    res = write(&wreq);
    if (res != 1) ok = 0;
    fb_puts(2, 0, "dup:", 0x0F); fb_put_hex(2, 5, (uint8_t)res, 0x0E);

    /* 3. read back -> expect 0 + content */
    memset(rb, 0, sizeof(rb));
    struct EXT2DriverRequest rreq;
    memset(&rreq, 0, sizeof(rreq));
    rreq.buf          = rb;
    rreq.name         = (char *)"a.txt";
    rreq.name_len     = 5;
    rreq.parent_inode = 1;
    rreq.buffer_size  = sizeof(rb);
    rreq.is_directory = false;

    res = read(rreq);
    if (res != 0) ok = 0;
    if (memcmp(rb, wmsg, 11) != 0) ok = 0;
    fb_puts(3, 0, "read:", 0x0F); fb_put_hex(3, 6, (uint8_t)res, 0x0E);
    fb_puts(3, 12, rb, 0x0A);

    /* 4. too-small buffer -> expect 2 */
    char tiny[4];
    rreq.buf = tiny;
    rreq.buffer_size = sizeof(tiny);
    res = read(rreq);
    if (res != 2) ok = 0;
    fb_puts(4, 0, "small:", 0x0F); fb_put_hex(4, 7, (uint8_t)res, 0x0E);

    /* 5. create folder "d" */
    struct EXT2DriverRequest dreq;
    memset(&dreq, 0, sizeof(dreq));
    dreq.buf          = NULL;
    dreq.name         = (char *)"d";
    dreq.name_len     = 1;
    dreq.parent_inode = 1;
    dreq.buffer_size  = 0;
    dreq.is_directory = true;

    res = write(&dreq);
    if (res != 0) ok = 0;
    fb_puts(5, 0, "mkdir:", 0x0F); fb_put_hex(5, 7, (uint8_t)res, 0x0E);

    /* 6. read folder as file -> expect 1 */
    rreq.name     = (char *)"d";
    rreq.name_len = 1;
    res = read(rreq);
    if (res != 1) ok = 0;
    fb_puts(6, 0, "dirAsFile:", 0x0F); fb_put_hex(6, 11, (uint8_t)res, 0x0E);

    /* 7. read_directory "d" -> expect 0 */
    char db[512];
    memset(db, 0, sizeof(db));
    struct EXT2DriverRequest rdreq;
    memset(&rdreq, 0, sizeof(rdreq));
    rdreq.buf          = db;
    rdreq.name         = (char *)"d";
    rdreq.name_len     = 1;
    rdreq.parent_inode = 1;
    rdreq.buffer_size  = sizeof(db);
    rdreq.is_directory = true;

    res = read_directory(&rdreq);
    if (res != 0) ok = 0;
    fb_puts(7, 0, "readdir:", 0x0F); fb_put_hex(7, 9, (uint8_t)res, 0x0E);

    /* 8. delete "a.txt" -> expect 0 */
    struct EXT2DriverRequest delreq;
    memset(&delreq, 0, sizeof(delreq));
    delreq.buf          = NULL;
    delreq.name         = (char *)"a.txt";
    delreq.name_len     = 5;
    delreq.parent_inode = 1;
    delreq.buffer_size  = 0;
    delreq.is_directory = false;

    res = delete(delreq);
    if (res != 0) ok = 0;
    fb_puts(8, 0, "del:", 0x0F); fb_put_hex(8, 5, (uint8_t)res, 0x0E);

    /* 9. delete again -> expect 1 */
    res = delete(delreq);
    if (res != 1) ok = 0;
    fb_puts(9, 0, "del2:", 0x0F); fb_put_hex(9, 6, (uint8_t)res, 0x0E);

    /* verdict */
    fb_puts(11, 0, ok ? "EXT2 PASS" : "EXT2 FAIL", ok ? 0x0A : 0x0C);

    while (true);
}