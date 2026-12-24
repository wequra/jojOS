#include "header/interrupt/idt.h"
#include "header/cpu/gdt.h"

struct InterruptDescriptorTable interrupt_descriptor_table;

struct IDTR _idt_idtr = {
    .size    = (uint16_t)(sizeof(interrupt_descriptor_table) - 1),
    .address = (uint32_t)(uintptr_t)&interrupt_descriptor_table,
};

void set_interrupt_gate(uint8_t int_vector, void *handler_address,
                        uint16_t gdt_seg_selector, uint8_t privilege) {
    struct IDTGate *g = &interrupt_descriptor_table.table[int_vector];
    uint32_t addr = (uint32_t)handler_address;

    g->offset_low       = (uint16_t)(addr & 0xFFFF);
    g->offset_hi        = (uint16_t)((addr >> 16) & 0xFFFF);
    g->segment_selector = gdt_seg_selector;

    g->_reserved  = 0;
    g->_r_bit_1   = INTERRUPT_GATE_R_BIT_1;
    g->_r_bit_2   = INTERRUPT_GATE_R_BIT_2;
    g->gate_32    = 1;
    g->_r_bit_3   = INTERRUPT_GATE_R_BIT_3;
    g->dpl        = privilege & 0b11;
    g->valid_bit  = 1;
}

void initialize_idt(void) {
    for (uint32_t i = 0; i < ISR_STUB_TABLE_LIMIT; i++) {
        set_interrupt_gate((uint8_t)i, isr_stub_table[i],
                           GDT_KERNEL_CODE_SEGMENT_SELECTOR, 0);
    }
    __asm__ volatile("lidt %0" : : "m"(_idt_idtr));
    __asm__ volatile("sti");
}