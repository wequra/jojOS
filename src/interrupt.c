#include "header/interrupt/interrupt.h"
#include "header/cpu/portio.h"

// Activate PIC mask for keyboard only
void activate_keyboard_interrupt(void) {
    // Enable only IRQ1 (keyboard) on master PIC, disable all on slave PIC
    out(PIC1_DATA, PIC_DISABLE_ALL_MASK & ~(1 << 1));
    out(PIC2_DATA, PIC_DISABLE_ALL_MASK);
}

// I/O port wait, around 1-4 microsecond, for I/O synchronization purpose
void io_wait(void){
    out(0x80, 0);
}

// Send ACK to PIC - @param irq Interrupt request number destination, note: ACKED_IRQ = irq+PIC1_OFFSET
void pic_ack(uint8_t irq){
    if (irq >= 8) out(PIC2_COMMAND, PIC_ACK);
    out(PIC1_COMMAND, PIC_ACK);
}

// Shift PIC interrupt number to PIC1_OFFSET and PIC2_OFFSET (master and slave)
void pic_remap(void){
    // Starts the initialization sequence in cascade mode
    out(PIC1_COMMAND, ICW1_INIT | ICW1_ICW4);
    io_wait();
    out(PIC2_COMMAND, ICW1_INIT | ICW1_ICW4);
    io_wait();
    out(PIC1_DATA, PIC1_OFFSET); // ICW2: Master PIC vector offset
    io_wait();
    out(PIC2_DATA, PIC2_OFFSET); // ICW2: Slave PIC vector offset
    io_wait();
    out(PIC1_DATA, 0b0100); // ICW3: tell Master PIC, slave PIC at IRQ2 (0000 0100)
    io_wait();
    out(PIC2_DATA, 0b0010); // ICW3: tell Slave PIC its cascade identity (0000 0010)
    io_wait();
    out(PIC1_DATA, ICW4_8086);
    io_wait();
    out(PIC2_DATA, ICW4_8086);
    io_wait();
    // Disable all interrupts
    out(PIC1_DATA, PIC_DISABLE_ALL_MASK);
    out(PIC2_DATA, PIC_DISABLE_ALL_MASK);
}

/**
 * Main interrupt handler when any interrupt / exception is raised.
 * DO NOT CALL THIS FUNCTION.
 * 
 * This function will be called first if any INT 0x00 - 0x40 is raised, 
 * and will call proper ISR for respective interrupt / exception.
 * 
 * If inter-privilege interrupt raised, SS and ESP is automatically out of main_interrupt_handler()
 * parameter. Can be checked with ((int*) info) + 4 for user $esp, 5 for user $ss
 * 
 * Again, this function is not for normal function call, all parameter will be automatically set when interrupt is called.
 * @param frame Information about CPU during interrupt is raised
 */
void main_interrupt_handler(struct InterruptFrame frame) {
    switch (frame.int_number) {
        case IRQ_TIMER:
            // optional timer tick
            pic_ack(frame.int_number - PIC1_OFFSET);
            break;

        case IRQ_KEYBOARD:
            // optional keyboard read from 0x60
            pic_ack(frame.int_number - PIC1_OFFSET);
            break;

        default:
            if (frame.int_number >= PIC1_OFFSET && frame.int_number < PIC1_OFFSET + 16) {
                pic_ack(frame.int_number - PIC1_OFFSET);
            }
            break;
    }
}