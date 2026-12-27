#include "idt.h"
#include "gdt.h"
#include "io.h"
#include "serial.h"
#include "framebuffer.h"
#include "sched.h"

/* Legacy 8259 PIC ports */
#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1
#define PIC_EOI    0x20

/* PIT 8253/8254 ports */
#define PIT_CMD    0x43
#define PIT_CH0    0x40
#define PIT_BASE_HZ 1193182U

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry g_idt[IDT_ENTRY_COUNT];
static struct idt_ptr   g_idt_ptr;
static irq_handler_t    g_irq_handlers[PIC_IRQ_COUNT];
static volatile uint64_t g_pit_ticks = 0;

/* Exception stub declarations from isr.S */
extern void isr_stub_0(void);
extern void isr_stub_1(void);
extern void isr_stub_2(void);
extern void isr_stub_3(void);
extern void isr_stub_4(void);
extern void isr_stub_5(void);
extern void isr_stub_6(void);
extern void isr_stub_7(void);
extern void isr_stub_8(void);
extern void isr_stub_9(void);
extern void isr_stub_10(void);
extern void isr_stub_11(void);
extern void isr_stub_12(void);
extern void isr_stub_13(void);
extern void isr_stub_14(void);
extern void isr_stub_15(void);
extern void isr_stub_16(void);
extern void isr_stub_17(void);
extern void isr_stub_18(void);
extern void isr_stub_19(void);
extern void isr_stub_20(void);
extern void isr_stub_21(void);
extern void isr_stub_22(void);
extern void isr_stub_23(void);
extern void isr_stub_24(void);
extern void isr_stub_25(void);
extern void isr_stub_26(void);
extern void isr_stub_27(void);
extern void isr_stub_28(void);
extern void isr_stub_29(void);
extern void isr_stub_30(void);
extern void isr_stub_31(void);

/* IRQ stub declarations from isr.S */
extern void irq_stub_0(void);
extern void irq_stub_1(void);
extern void irq_stub_2(void);
extern void irq_stub_3(void);
extern void irq_stub_4(void);
extern void irq_stub_5(void);
extern void irq_stub_6(void);
extern void irq_stub_7(void);
extern void irq_stub_8(void);
extern void irq_stub_9(void);
extern void irq_stub_10(void);
extern void irq_stub_11(void);
extern void irq_stub_12(void);
extern void irq_stub_13(void);
extern void irq_stub_14(void);
extern void irq_stub_15(void);

static const char *const g_exception_names[32] = {
    "Division Error (#DE)",
    "Debug (#DB)",
    "Non-Maskable Interrupt (NMI)",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved (15)",
    "x87 Floating-Point Exception (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point Exception (#XM)",
    "Virtualization Exception (#VE)",
    "Control Protection Exception (#CP)",
    "Reserved (22)",
    "Reserved (23)",
    "Reserved (24)",
    "Reserved (25)",
    "Reserved (26)",
    "Reserved (27)",
    "Hypervisor Injection Exception (#HV)",
    "VMM Communication Exception (#VC)",
    "Security Exception (#SX)",
    "Reserved (31)"
};

static void idt_set_gate(uint8_t vector, uint64_t handler, uint8_t type_attr) {
    g_idt[vector].offset_low  = (uint16_t)(handler & 0xFFFF);
    g_idt[vector].selector    = GDT_KERNEL_CODE_SEL;
    g_idt[vector].ist         = 0;
    g_idt[vector].type_attr   = type_attr;
    g_idt[vector].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    g_idt[vector].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    g_idt[vector].zero        = 0;
}

static void pic_remap(void) {
    /* ICW1: start initialization sequence in cascade mode */
    outb(PIC1_CMD, 0x11);
    io_wait();
    outb(PIC2_CMD, 0x11);
    io_wait();

    /* ICW2: vector offsets (master -> 0x20, slave -> 0x28) */
    outb(PIC1_DATA, IRQ_BASE_VECTOR);
    io_wait();
    outb(PIC2_DATA, IRQ_BASE_VECTOR + 8);
    io_wait();

    /* ICW3: tell master slave is at IRQ2 (0x04), slave cascade identity (0x02) */
    outb(PIC1_DATA, 0x04);
    io_wait();
    outb(PIC2_DATA, 0x02);
    io_wait();

    /* ICW4: 8086/88 mode */
    outb(PIC1_DATA, 0x01);
    io_wait();
    outb(PIC2_DATA, 0x01);
    io_wait();

    /* Unmask only IRQ0 (PIT timer), IRQ1 (keyboard), and IRQ2 (slave cascade) */
    outb(PIC1_DATA, 0xF8);
    outb(PIC2_DATA, 0xFF);
}

static void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
}

void pic_unmask_irq(uint8_t irq) {
    uint16_t port;
    uint8_t  bit;
    if (irq < 8) {
        port = PIC1_DATA;
        bit  = irq;
    } else if (irq < 16) {
        port = PIC2_DATA;
        bit  = (uint8_t)(irq - 8);
    } else {
        return;
    }
    uint8_t mask = inb(port);
    mask &= (uint8_t)~(1u << bit);
    outb(port, mask);
}

static void pit_init(uint32_t hz) {
    uint32_t divisor = PIT_BASE_HZ / hz;
    outb(PIT_CMD, 0x36); /* Channel 0, lobyte/hibyte, mode 3 (square wave) */
    outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));
}

static void pit_irq_handler(struct interrupt_frame *frame) {
    (void)frame;
    g_pit_ticks++;
    sched_on_tick(g_pit_ticks);
}

static void panic_exception(struct interrupt_frame *frame) {
    const char *name = (frame->vector < 32) ? g_exception_names[frame->vector] : "Unknown";
    uint64_t cr2 = 0;

    if (frame->vector == 14) {
        __asm__ volatile ("movq %%cr2, %0" : "=r"(cr2));
    }

    /* Ring 3 fault isolation: kill ONLY the offending user task, keep kernel/desktop alive */
    if ((frame->cs & 3ULL) == 3ULL) {
        const task_t *self = sched_get_current_task();
        serial_print("[FAULT] Ring 3 pid=");
        serial_print_dec(self ? self->id : 0);
        serial_print(" (");
        serial_print(self ? self->name : "?");
        serial_print(") ");
        serial_print(name);
        serial_print(" vec=");
        serial_print_dec(frame->vector);
        serial_print(" err=");
        serial_print_hex(frame->error_code);
        serial_print(" rip=");
        serial_print_hex(frame->rip);
        if (frame->vector == 14) {
            serial_print(" cr2=");
            serial_print_hex(cr2);
        }
        serial_print(" - killed\n");

        fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
        fb_print("  [FAULT]");
        fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
        fb_print(" Ring 3 pid=");
        fb_print_dec(self ? self->id : 0);
        fb_print(" (");
        fb_print(self ? self->name : "?");
        fb_print(") ");
        fb_print(name);
        if (frame->vector == 14) {
            fb_print(" cr2=");
            fb_print_hex(cr2);
        }
        fb_print(" - killed\n");

        task_exit();
        return;
    }

    /* Serial panic report (Ring 0 kernel fault) */
    serial_print("\n[FATAL] CPU EXCEPTION: ");
    serial_print(name);
    serial_print("\n  Vector : ");
    serial_print_dec(frame->vector);
    serial_print("  Error: ");
    serial_print_hex(frame->error_code);
    serial_print("\n  RIP    : ");
    serial_print_hex(frame->rip);
    serial_print("\n  CS     : ");
    serial_print_hex(frame->cs);
    serial_print("  RFLAGS: ");
    serial_print_hex(frame->rflags);
    serial_print("\n  RSP    : ");
    serial_print_hex(frame->rsp);
    if (frame->vector == 14) {
        serial_print("\n  CR2    : ");
        serial_print_hex(cr2);
    }
    serial_print("\nSystem halted.\n");

    /* Framebuffer crimson panic report */
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("\n  [FATAL] CPU EXCEPTION: ");
    fb_print(name);
    fb_print("\n");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    fb_print("  Vector: ");
    fb_print_dec(frame->vector);
    fb_print("  Error: ");
    fb_print_hex(frame->error_code);
    fb_print("\n  RIP   : ");
    fb_print_hex(frame->rip);
    fb_print("\n  RSP   : ");
    fb_print_hex(frame->rsp);
    if (frame->vector == 14) {
        fb_print("\n  CR2   : ");
        fb_print_hex(cr2);
    }
    fb_set_colors(NYX_COLOR_MUTED, NYX_COLOR_OBSIDIAN);
    fb_print("\n  System halted safely (cli; hlt).\n");

    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void isr_dispatch(struct interrupt_frame *frame) {
    if (frame->vector < 32) {
        panic_exception(frame);
        return;
    }

    if (frame->vector >= IRQ_BASE_VECTOR &&
        frame->vector < IRQ_BASE_VECTOR + PIC_IRQ_COUNT) {
        uint8_t irq = (uint8_t)(frame->vector - IRQ_BASE_VECTOR);
        if (irq == 0) {
            /* Send EOI BEFORE calling the PIT handler so a preemptive context
             * switch never leaves the 8259 PIC blocked on IRQ0. */
            pic_send_eoi(0);
            if (g_irq_handlers[0]) {
                g_irq_handlers[0](frame);
            }
        } else {
            if (g_irq_handlers[irq]) {
                g_irq_handlers[irq](frame);
            }
            pic_send_eoi(irq);
        }
    }
}

void irq_register_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < PIC_IRQ_COUNT) {
        g_irq_handlers[irq] = handler;
    }
}

uint64_t pit_get_ticks(void) {
    return g_pit_ticks;
}

void idt_init(void) {
    static void (*const isr_stubs[32])(void) = {
        isr_stub_0,  isr_stub_1,  isr_stub_2,  isr_stub_3,
        isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7,
        isr_stub_8,  isr_stub_9,  isr_stub_10, isr_stub_11,
        isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15,
        isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19,
        isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23,
        isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27,
        isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31
    };

    static void (*const irq_stubs[16])(void) = {
        irq_stub_0,  irq_stub_1,  irq_stub_2,  irq_stub_3,
        irq_stub_4,  irq_stub_5,  irq_stub_6,  irq_stub_7,
        irq_stub_8,  irq_stub_9,  irq_stub_10, irq_stub_11,
        irq_stub_12, irq_stub_13, irq_stub_14, irq_stub_15
    };

    for (int i = 0; i < IDT_ENTRY_COUNT; i++) {
        g_idt[i].offset_low  = 0;
        g_idt[i].selector    = 0;
        g_idt[i].ist         = 0;
        g_idt[i].type_attr   = 0;
        g_idt[i].offset_mid  = 0;
        g_idt[i].offset_high = 0;
        g_idt[i].zero        = 0;
    }

    for (int i = 0; i < PIC_IRQ_COUNT; i++) {
        g_irq_handlers[i] = 0;
    }

    /* Install CPU exception gates (0-31) */
    for (uint8_t i = 0; i < 32; i++) {
        idt_set_gate(i, (uint64_t)isr_stubs[i], 0x8E);
    }

    /* Install remapped IRQ gates (32-47) */
    for (uint8_t i = 0; i < 16; i++) {
        idt_set_gate((uint8_t)(IRQ_BASE_VECTOR + i), (uint64_t)irq_stubs[i], 0x8E);
    }

    g_idt_ptr.limit = (uint16_t)(sizeof(g_idt) - 1);
    g_idt_ptr.base  = (uint64_t)&g_idt;

    __asm__ volatile ("lidt %0" : : "m"(g_idt_ptr));

    pic_remap();
    irq_register_handler(0, pit_irq_handler);
    pit_init(PIT_TARGET_HZ);
}
