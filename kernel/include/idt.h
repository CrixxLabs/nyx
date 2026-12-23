#ifndef NYX_IDT_H
#define NYX_IDT_H

#include <stdint.h>

#define IDT_ENTRY_COUNT 256
#define IRQ_BASE_VECTOR 0x20
#define PIC_IRQ_COUNT   16
#define PIT_TARGET_HZ   100

/* Must match push/pop order in kernel/src/isr.S */
struct interrupt_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t r11;
    uint64_t r10;
    uint64_t r9;
    uint64_t r8;
    uint64_t rbp;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t rdx;
    uint64_t rcx;
    uint64_t rbx;
    uint64_t rax;

    uint64_t vector;
    uint64_t error_code;

    /* Pushed automatically by CPU on interrupt entry */
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
} __attribute__((packed));

typedef void (*irq_handler_t)(struct interrupt_frame *frame);

void idt_init(void);
void irq_register_handler(uint8_t irq, irq_handler_t handler);
void pic_unmask_irq(uint8_t irq);
uint64_t pit_get_ticks(void);

#endif /* NYX_IDT_H */
