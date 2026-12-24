#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/text/framebuffer.h"
#include "header/stdlib/string.h"
#include "header/cpu/portio.h"

void framebuffer_set_cursor(uint8_t r, uint8_t c) {
    // TODO : Implement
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
    // TODO : Implement
}
