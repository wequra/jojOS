#include <stdint.h>
#include "header/cpu/gdt.h"
#include "header/kernel-entrypoint.h"
#include "header/text/framebuffer.h"

void kernel_setup(void) {
 framebuffer_clear();
 framebuffer_write(3, 8, 'C', 0, 0xF);
 framebuffer_write(3, 9, 'i', 0, 0xF);
 framebuffer_write(3, 10, 'h', 0, 0xF);
 framebuffer_write(3, 11, 'u', 0, 0xF);
 framebuffer_write(3, 12, 'y', 0, 0xF);
 framebuffer_write(3, 13, ' ', 0, 0xF);
 framebuffer_write(3, 14, 'P', 0, 0xF);
 framebuffer_write(3, 15, 'e', 0, 0xF);
 framebuffer_write(3, 16, 'd', 0, 0xF);
 framebuffer_write(3, 17, 'a', 0, 0xF);
 framebuffer_write(3, 18, 's', 0, 0xF);
 framebuffer_write(3, 19, '!', 0, 0xF);
 framebuffer_set_cursor(3, 19);
 while (true);
}