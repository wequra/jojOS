#ifndef _IDT_H
#define _IDT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define IDT_MAX_ENTRY_COUNT    256
#define ISR_STUB_TABLE_LIMIT   64
#define INTERRUPT_GATE_R_BIT_1 0b000
#define INTERRUPT_GATE_R_BIT_2 0b110
#define INTERRUPT_GATE_R_BIT_3 0b0

/* 1. COMPLETE DEFINITION FIRST (6 bytes, packed) */
struct IDTR {
    uint16_t size;
    uint32_t address;
} __attribute__((packed));

/* 2. THEN the extern variable */
extern struct IDTR _idt_idtr;

extern void *isr_stub_table[ISR_STUB_TABLE_LIMIT];

struct IDTGate {
    uint16_t offset_low;
    uint16_t segment_selector;

    uint8_t _reserved : 5;
    uint8_t _r_bit_1  : 3; // INTERRUPT_GATE_R_BIT_1 (0b000)

    uint8_t _r_bit_2  : 3; // INTERRUPT_GATE_R_BIT_2 (0b110)
    uint8_t gate_32   : 1; // 1 = 32-bit interrupt gate
    uint8_t _r_bit_3  : 1; // INTERRUPT_GATE_R_BIT_3 (0b0)
    uint8_t dpl       : 2;
    uint8_t valid_bit : 1; // P bit = 1

    uint16_t offset_hi;
} __attribute__((packed));


struct InterruptDescriptorTable {
    struct IDTGate table[IDT_MAX_ENTRY_COUNT];
} __attribute__((packed));

extern struct InterruptDescriptorTable interrupt_descriptor_table;
extern void *isr_stub_table[ISR_STUB_TABLE_LIMIT];  

void set_interrupt_gate(uint8_t int_vector, void *handler_address,
                        uint16_t gdt_seg_selector, uint8_t privilege);
void initialize_idt(void);

#endif