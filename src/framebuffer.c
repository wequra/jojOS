#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/text/framebuffer.h"
#include "header/stdlib/string.h"
#include "header/cpu/portio.h"

void framebuffer_set_cursor(uint8_t r, uint8_t c) {
    if(r >= 25 || c >= 80) return;
    uint32_t pos = c + 80*r;
    uint16_t hi_half = pos >> 8;
    uint16_t lo_half = pos & 0xFF;

    out(0x3D4, 0x0E);
	out(0x3D5, hi_half);

	out(0x3D4, 0x0F);
	out(0x3D5, lo_half);
}

void framebuffer_write(uint8_t row, uint8_t col, char c, uint8_t fg, uint8_t bg) {
    // Mastiin row sama kolom gak overboard, kita set 24x79
    if(row >= 25 || col >= 80) return;
    
    // Set index or posisi karakternya where
    uint32_t cell_index = col + 80*row;
    volatile uint8_t * mem = (volatile uint8_t *) FRAMEBUFFER_MEMORY_OFFSET;
    
    // Set offset memori
    uint32_t offset = cell_index*2;

    // Set warna background & teks
    uint8_t color = (uint8_t)(((bg << 4) | (fg & 0x0F)));

    // Set di memory, byte pertama karakter, byte kedua gambar
    mem[offset] = (uint8_t) c;
    mem[offset+1] = color; 
}

void framebuffer_clear(void) {
    for(int c=0;c<80;c++){
        for(int r=0;r<25;r++){
            framebuffer_write(r, c, ' ', 0x07, 0x00);
        }
    }
    framebuffer_set_cursor(0,0);
}
